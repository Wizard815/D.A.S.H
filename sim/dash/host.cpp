// Runs the real D.A.S.H firmware (setup and loop from firmware/src/main.cpp)
// on a computer. The display bus is decoded into a picture, the touch chip is
// answered from the last touch command, and the radios are typed commands.
//
// stdin, one command per line:
//   frame            -> stdout "FRAME 320 480\n" + RGB565, big-endian
//   touch X Y | up   finger down at X,Y, or lifted
//   boot 1|0         the BOOT key held or let go
//   wifi home|truck|off
//   espnow [MAC] {json}   a frame arrives over ESP-NOW
//   pair CODE|0      show or close the Bluetooth pairing code
//   battery MV
// stderr: the firmware's Serial output and what it sends.
#include <poll.h>
#include <unistd.h>

#include <chrono>
#include <map>
#include <thread>

#include "Arduino.h"
#include "HTTPClient.h"
#include "Preferences.h"
#include "SD.h"
#include "SPI.h"
#include "Wire.h"
#include "esp_now.h"

extern void setup();
extern void loop();
#ifdef SIM_SKETCH
uint32_t simPasskey = 0;
#else
extern uint32_t simPasskey;
#endif

namespace {
constexpr int W = 320, H = 480;
constexpr int kPinDc = 2, kPinTouchCs = 33, kPinBoot = 0;

uint16_t screen[W * H];
int level[64];
bool touchDown = false, bootDown = false;
int touchX = 0, touchY = 0;
uint32_t batteryMv = 3900;
std::string air = "home";
uint32_t backlight = 255;
std::string inbuf;

// ---- the ST7796: CASET, PASET, RAMWR, 16-bit pixels, rotation 0 ----
struct {
  uint8_t cmd = 0, arg[4] = {};
  int n = 0, x0 = 0, x1 = W - 1, y0 = 0, y1 = H - 1, x = 0, y = 0, hi = -1;
} lcd;

void lcdByte(uint8_t v) {
  if (level[kPinDc] == LOW) {
    lcd.cmd = v;
    lcd.n = 0;
    lcd.hi = -1;
    if (v == 0x2C) lcd.x = lcd.x0, lcd.y = lcd.y0;
    return;
  }
  if (lcd.cmd == 0x2A || lcd.cmd == 0x2B) {
    if (lcd.n < 4) lcd.arg[lcd.n++] = v;
    if (lcd.n == 4) {
      int a = lcd.arg[0] << 8 | lcd.arg[1], b = lcd.arg[2] << 8 | lcd.arg[3];
      if (lcd.cmd == 0x2A) lcd.x0 = a, lcd.x1 = b;
      else lcd.y0 = a, lcd.y1 = b;
    }
    return;
  }
  if (lcd.cmd != 0x2C) return;
  if (lcd.hi < 0) {
    lcd.hi = v;
    return;
  }
  if (lcd.x >= 0 && lcd.x < W && lcd.y >= 0 && lcd.y < H) screen[lcd.y * W + lcd.x] = lcd.hi << 8 | v;
  lcd.hi = -1;
  if (++lcd.x > lcd.x1) {
    lcd.x = lcd.x0;
    if (++lcd.y > lcd.y1) lcd.y = lcd.y0;
  }
}

// ---- the XPT2046: a command byte, then its 12-bit answer in two bytes ----
uint8_t touchOut[2];
int touchLeft = 0;
uint8_t touchByte(uint8_t in) {
  uint8_t out = touchLeft > 0 ? touchOut[2 - touchLeft--] : 0;
  if (in & 0x80) {
    uint16_t v = 0;
#ifdef SIM_SKETCH
    // Raw values that TFT_eSPI's built-in calibration turns back into the
    // tapped point (a sketch that calls setTouch() will read it elsewhere).
    const int rawX = 300 + (touchY * 3600 + 479) / H, rawY = 300 + ((W - touchX) * 3600 + 319) / W;
#else
    const int rawX = touchX, rawY = touchY;
#endif
    switch (in & 0xF0) {
      case 0xD0: v = rawX; break;
      case 0x90: v = rawY; break;
      case 0xB0: v = touchDown ? 2000 : 0; break;     // Z1
      case 0xC0: v = touchDown ? 1000 : 4095; break;  // Z2
    }
    v <<= 3;
    touchOut[0] = v >> 8;
    touchOut[1] = v & 0xFF;
    touchLeft = 2;
  }
  return out;
}

// ---- commands ----
esp_now_recv_cb_t onRecv = nullptr;

bool mac(const char* t, uint8_t out[6]) {
  unsigned v[6];
  if (sscanf(t, "%x:%x:%x:%x:%x:%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6) return false;
  for (int i = 0; i < 6; i++) out[i] = v[i];
  return true;
}

void sendFrame() {
  static uint8_t out[W * H * 2];
  for (int i = 0; i < W * H; i++) {
    // A dim backlight looks dim.
    uint16_t c = screen[i];
    if (backlight < 128) c = (c >> 1) & 0x7BEF;
    out[2 * i] = c >> 8;
    out[2 * i + 1] = c & 0xFF;
  }
  printf("FRAME %d %d\n", W, H);
  fwrite(out, 1, sizeof out, stdout);
  fflush(stdout);
}

void command(const std::string& line) {
  char word[16] = "";
  int used = 0;
  if (sscanf(line.c_str(), "%15s %n", word, &used) < 1) return;
  std::string rest = line.substr(used);
  std::string w = word;
  if (w == "frame") sendFrame();
  else if (w == "up") touchDown = false;
  else if (w == "touch") {
    int x, y;
    if (sscanf(rest.c_str(), "%d %d", &x, &y) == 2) touchX = constrain(x, 1, W - 1), touchY = constrain(y, 1, H - 1), touchDown = true;
  } else if (w == "boot") bootDown = rest == "1";
  else if (w == "wifi") air = rest;
  else if (w == "battery") batteryMv = constrain(atoi(rest.c_str()), 3000, 5000);
  else if (w == "pair") simPasskey = strtoul(rest.c_str(), nullptr, 10) % 1000000;
  else if (w == "espnow") {
    uint8_t from[6] = {0x02, 0, 0, 0, 0, 0x01};
    size_t brace = rest.find('{');
    if (brace == std::string::npos) return;
    if (brace > 0) mac(rest.substr(0, brace).c_str(), from);
    std::string json = rest.substr(brace);
    if (onRecv) onRecv(from, (const uint8_t*)json.data(), json.size());
    else fprintf(stderr, "sim: ESP-NOW is not started, frame dropped\n");
  }
}

// Reads whatever has arrived; runs from delay() and between loop() passes.
void pump() {
  pollfd p{0, POLLIN, 0};
  while (poll(&p, 1, 0) > 0) {
    char b[4096];
    ssize_t n = read(0, b, sizeof b);
    if (n <= 0) exit(0);  // the server went away
    inbuf.append(b, n);
    size_t nl;
    while ((nl = inbuf.find('\n')) != std::string::npos) {
      std::string line = inbuf.substr(0, nl);
      inbuf.erase(0, nl + 1);
      command(line);
    }
  }
}
}  // namespace

// ---- the shim's functions ----
HardwareSerial Serial;
EspClass ESP;
SPIClass SPI;
TwoWire Wire;
SDFS SD;
fs::FS SPIFFS;
WiFiClass WiFi;

size_t HardwareSerial::write(uint8_t c) { return fputc(c, stderr) == EOF ? 0 : 1; }

static const auto start = std::chrono::steady_clock::now();
uint32_t micros() { return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count(); }
uint32_t millis() { return micros() / 1000; }
void delayMicroseconds(uint32_t us) { std::this_thread::sleep_for(std::chrono::microseconds(us)); }
// In short slices, so the screen stays live during a long delay().
void delay(uint32_t ms) {
  const uint32_t from = millis();
  do {
    pump();
    uint32_t done = millis() - from;
    if (done >= ms) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(std::min(ms - done, 10u)));
  } while (true);
}

void pinMode(int, int) {}
void digitalWrite(int pin, int v) {
  if (pin < 0 || pin >= 64) return;
#ifdef SIM_SKETCH
  // A plain sketch: show its pins in the log (not the screen's own).
  if (level[pin] != v && pin != kPinDc && pin != kPinTouchCs && pin != 15) fprintf(stderr, "pin %d %s\n", pin, v ? "HIGH" : "LOW");
#endif
  level[pin] = v;
}
int digitalRead(int pin) { return pin == kPinBoot ? (bootDown ? LOW : HIGH) : HIGH; }
int analogRead(int) { return 0; }
uint32_t analogReadMilliVolts(int) { return batteryMv / 2; }
double ledcSetup(uint8_t, double f, uint8_t) { return f; }
void ledcAttachPin(uint8_t, uint8_t) {}
void ledcWrite(uint8_t, uint32_t duty) { backlight = duty; }
uint32_t esp_random() { return (uint32_t)rand(); }
void esp_fill_random(void* b, size_t n) {
  for (size_t i = 0; i < n; i++) ((uint8_t*)b)[i] = rand();
}
void configTzTime(const char* tz, const char*, const char*, const char*) {
  setenv("TZ", tz, 1);
  tzset();
}

uint8_t SPIClass::transfer(uint8_t v) {
  if (bus_ != VSPI) return 0;  // the SD card's own bus
  if (level[kPinTouchCs] == LOW) return touchByte(v);
  touchLeft = 0;
  lcdByte(v);
  return 0;
}

wl_status_t WiFiClass::status() {
  bool there = (air == "home" && ssid_ == "sim-home") || (air == "truck" && ssid_ == "sim-truck");
  return there ? WL_CONNECTED : WL_DISCONNECTED;
}

int HTTPClient::request(const char* method, const std::string& body) {
  client_->stop();
  size_t a = url_.find("://");
  a = a == std::string::npos ? 0 : a + 3;
  size_t slash = url_.find('/', a);
  std::string host = url_.substr(a, slash - a), path = slash == std::string::npos ? "/" : url_.substr(slash);
  fprintf(stderr, "sim http: %s %s%s %s\n", method, host.c_str(), path.c_str(), body.c_str());
  host = host.substr(0, host.find(':'));
  std::string name = path.substr(1, path.find('?') - 1);
  for (auto& c : name)
    if (c == '/') c = '_';
  if (host.find('/') != std::string::npos || host.find("..") != std::string::npos || name.find("..") != std::string::npos) return 404;
  const char* dir = getenv("DASH_SIM_FIXTURES");
  if (!dir || WiFi.status() != WL_CONNECTED) return HTTPC_ERROR_CONNECTION_REFUSED;
  FILE* f = fopen((std::string(dir) + "/" + host + "/" + name + ".json").c_str(), "rb");
  if (!f) return 404;
  char b[4096];
  size_t n;
  while ((n = fread(b, 1, sizeof b, f)) > 0) client_->body.append(b, n);
  fclose(f);
  return 200;
}

// ---- ESP-NOW ----
static std::map<std::string, esp_now_peer_info_t> peerList;
static std::string key(const uint8_t* m) { return std::string((const char*)m, 6); }
esp_err_t esp_now_init() { return ESP_OK; }
esp_err_t esp_now_register_recv_cb(esp_now_recv_cb_t cb) { onRecv = cb; return ESP_OK; }
esp_err_t esp_now_set_pmk(const uint8_t*) { return ESP_OK; }
esp_err_t esp_now_add_peer(const esp_now_peer_info_t* p) { peerList[key(p->peer_addr)] = *p; return ESP_OK; }
esp_err_t esp_now_get_peer(const uint8_t* m, esp_now_peer_info_t* p) {
  auto it = peerList.find(key(m));
  if (it == peerList.end()) return ESP_FAIL;
  *p = it->second;
  return ESP_OK;
}
bool esp_now_is_peer_exist(const uint8_t* m) { return peerList.count(key(m)) > 0; }
esp_err_t esp_now_send(const uint8_t* m, const uint8_t* d, size_t n) {
  char to[18] = "all";
  if (m) snprintf(to, sizeof to, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
  fprintf(stderr, "espnow to %s: %.*s\n", to, (int)n, (const char*)d);
  return ESP_OK;
}

int main() {
  setvbuf(stderr, nullptr, _IOLBF, 0);
  srand(time(nullptr));
  for (int& l : level) l = HIGH;
  // Already calibrated, so the raw touch values are screen pixels.
  uint16_t cal[5] = {0, W, 0, H, 0};
  Preferences().putBytes("touch_cal", cal, sizeof cal);
  setup();
  for (;;) {
    pump();
    loop();
  }
}
