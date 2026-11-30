// Atlas bridge (ESP32-C3). Two jobs on one small chip:
//
// Bridge mode, while the Pi's awake pin is high: every line of JSON on the
// UART (a dash-mod frame from truckd) goes out over ESP-NOW to DASH, and
// every ESP-NOW frame from DASH comes out on the UART as one line.
//
// Scan mode, while the Pi is off: if the last sync frame it relayed wasn't
// "synced", it looks for a home Wi-Fi name every few minutes and, when one
// shows up, turns the Pi on. Between looks it sleeps (about 10 uA), and it
// wakes at once when the Pi turns on.
//
// The Pi's power: the bridge holds BRIDGE_POWER_PIN (the 5 V buck's EN) high
// while the Pi should be on; the hardware ORs it with ignition, so the key
// always powers the Pi. The bridge turns the Pi on for a home sync, the LTE
// light sync, a Bluetooth start, or ignition. On ignition off (after 60 s for
// the last sync), low battery, or when a wake's job is done, it asks truckd
// to shut down with {"m":"bridge","t":"off","why":"acc|lowbatt|done"} on the
// UART. It drops EN only after the awake pin has been low for 10 s, never
// while it's high. See A.T.L.A.S docs/system-map.md, "Power: lowest draw".
//
// Remote start over Bluetooth, also in scan mode: every few seconds it wakes,
// listens on BLE, and sleeps again. A phone writes a signed start; the bridge
// checks the signature, wakes the Pi, and hands the request to truckd on the
// UART once the Pi is up. truckd checks it again and does the fob press and
// the safety checks. See docs/mods/atlas.md, "Remote start over Bluetooth".
//
// Frames for the bridge itself use "m":"bridge": ping -> pong,
// {"m":"bridge","t":"need","sync":1} to say there is (or isn't) data waiting,
// and the bridge's own {"m":"bridge","t":"off","why":...} to truckd.
// truckd's "hi" frames carry "ts", which sets the bridge's clock.
#include <Arduino.h>
#include <ArduinoJson.h>
#include <WiFi.h>
#include <driver/gpio.h>
#include <esp_now.h>
#include <esp_sleep.h>
#include <esp_wifi.h>
#include <mbedtls/md.h>
#include <Preferences.h>
#include <sys/time.h>

#include <NimBLEDevice.h>

#if __has_include("bridge_config.h")
#include "bridge_config.h"
#else
#warning "include/bridge_config.h not found: using bridge_config.example.h"
#include "bridge_config.example.h"
#endif
// Settings added after a bridge_config.h was made: off unless set.
#ifndef BRIDGE_START_KEY
#define BRIDGE_START_KEY ""
#endif
#ifndef BRIDGE_BLE_NAME
#define BRIDGE_BLE_NAME "Atlas"
#endif
#ifndef BRIDGE_BLE_EVERY_S
#define BRIDGE_BLE_EVERY_S 6
#endif
#ifndef BRIDGE_BLE_LISTEN_MS
#define BRIDGE_BLE_LISTEN_MS 1500
#endif
#ifndef BRIDGE_FOB_MAC
#define BRIDGE_FOB_MAC ""
#endif
#ifndef BRIDGE_LTE_SYNC_EVERY_H
#define BRIDGE_LTE_SYNC_EVERY_H 0
#endif
// The 5 V buck's EN. Older configs call it BRIDGE_WAKE_PIN (the Witty Pi
// switch line it used to pulse); it is now held high while the Pi is on.
#ifndef BRIDGE_POWER_PIN
#ifdef BRIDGE_WAKE_PIN
#define BRIDGE_POWER_PIN BRIDGE_WAKE_PIN
#else
#define BRIDGE_POWER_PIN 4
#endif
#endif
#ifndef BRIDGE_HAS_ACC
#define BRIDGE_HAS_ACC 0
#endif
#ifndef BRIDGE_ACC_PIN
#define BRIDGE_ACC_PIN 10
#endif
#ifndef BRIDGE_LOWBATT_SOC
#define BRIDGE_LOWBATT_SOC 15
#endif
#ifndef BRIDGE_AWAKE_MAX_MIN
#define BRIDGE_AWAKE_MAX_MIN 30
#endif

namespace {
constexpr size_t kFrameMax = 240;
constexpr uint32_t kAsleepAfterMs = 10000;  // awake pin low this long: the Pi is off, drop EN
constexpr uint32_t kAccGraceMs = 60000;     // after ignition off: time for the last sync
constexpr uint32_t kStuckMs = 45UL * 60UL * 1000UL;  // asked to shut down, still up: alert, leave it on
constexpr int64_t kBootTimeoutS = 300;      // turned on but never came up: turn it off again

// Why the Pi is on (kept across sleep, for truckd's log and the off rules).
enum class Why : uint8_t { None, Home, Lte, Start, Acc, Fob, Unknown };
const char* whyText(Why w) {
  switch (w) {
    case Why::Home: return "home";
    case Why::Lte: return "lte";
    case Why::Start: return "start";
    case Why::Acc: return "acc";
    case Why::Fob: return "fob";
    case Why::None: return "none";
    default: return "unknown";
  }
}

// Kept across deep sleep.
RTC_DATA_ATTR bool needSync = true;  // first power-on: look, to be safe
RTC_DATA_ATTR uint8_t wakesTried = 0;
RTC_DATA_ATTR int64_t nextScanAt = 0;  // seconds on the RTC clock; 0: look now
RTC_DATA_ATTR int64_t nextLteAt = 0;  // next LTE sync wake while parked
RTC_DATA_ATTR bool clockSet = false;   // set from truckd's "ts", kept across sleep
RTC_DATA_ATTR char pending[232] = "";  // a checked start waiting for the Pi
RTC_DATA_ATTR uint32_t usedNonces[8];  // fingerprints of nonces already taken
RTC_DATA_ATTR uint8_t usedAt = 0;
RTC_DATA_ATTR int64_t lastBleWake = -1000;
RTC_DATA_ATTR bool powerOn = false;     // EN held high
RTC_DATA_ATTR int64_t powerOnAt = 0;    // when it was turned on (RTC seconds)
RTC_DATA_ATTR Why powerWhy = Why::None;
RTC_DATA_ATTR int8_t lastSoc = -1;      // the reserve pack's charge from truckd's pwr frames; -1 unknown

int64_t nowS() {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  return tv.tv_sec;
}

HardwareSerial uart(1);
bool syncEnded = false;  // a sync frame said the sync is over (this time the Pi is up)
bool piIgn = false;      // truckd's hi frames say the ignition is on (works without ACC sense)
uint8_t dashMac[6];
bool haveDash = false;
const uint8_t kBroadcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

// ESP-NOW receive queue (the callback runs in the Wi-Fi task).
struct Slot {
  uint8_t len;
  bool fob;  // from the fob module (else DASH)
  char data[kFrameMax + 1];
};
Slot ring[8];
volatile int head = 0, tail = 0;
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

uint8_t fobMac[6];
bool haveFob = false;

void onRecv(const uint8_t* mac, const uint8_t* data, int len) {
  if (len <= 0 || len > (int)kFrameMax) return;
  bool fob = haveFob && memcmp(mac, fobMac, 6) == 0;
  if (!fob && haveDash && memcmp(mac, dashMac, 6) != 0) return;  // only DASH and the fob module
  portENTER_CRITICAL(&mux);
  int next = (head + 1) % 8;
  if (next != tail) {
    memcpy(ring[head].data, data, len);
    ring[head].data[len] = 0;
    ring[head].len = len;
    ring[head].fob = fob;
    head = next;
  }
  portEXIT_CRITICAL(&mux);
}

// truckd's frames for the fob module wait here for its next poll (it sleeps
// between polls, every 10 s parked). Kept 30 s, like the commands' expiry.
struct FobOut {
  char data[kFrameMax + 1];
  uint8_t len;
  uint32_t atMs;
};
FobOut fobOut[4];
int nFobOut = 0;

bool parseMac(const char* t, uint8_t out[6]) {
  unsigned v[6];
  if (!t || sscanf(t, "%x:%x:%x:%x:%x:%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6) return false;
  for (int i = 0; i < 6; i++) out[i] = (uint8_t)v[i];
  return true;
}

void sendLine(const char* s) {
  uart.print(s);
  uart.print('\n');
}

// ---------- scan mode ----------
void sleepNow(bool withTimer, uint32_t seconds) {
  WiFi.mode(WIFI_OFF);
  esp_deep_sleep_enable_gpio_wakeup(1ULL << BRIDGE_AWAKE_PIN, ESP_GPIO_WAKEUP_GPIO_HIGH);
  if (withTimer) esp_sleep_enable_timer_wakeup((uint64_t)seconds * 1000000ULL);
  Serial.flush();
  esp_deep_sleep_start();
}

// Drives EN and holds the level through deep sleep (the pad keeps it while
// the chip sleeps).
void applyPower() {
  gpio_hold_dis((gpio_num_t)BRIDGE_POWER_PIN);
  pinMode(BRIDGE_POWER_PIN, OUTPUT);
  digitalWrite(BRIDGE_POWER_PIN, powerOn ? HIGH : LOW);
  gpio_hold_en((gpio_num_t)BRIDGE_POWER_PIN);
  gpio_deep_sleep_hold_en();
}

void piOn(Why why) {
  if (!powerOn) {
    powerOnAt = nowS();
    powerWhy = why;
    Serial.printf("power: Pi on (%s)\n", whyText(why));
  }
  powerOn = true;
  applyPower();
}

void piOff(const char* because) {
  if (powerOn) Serial.printf("power: Pi off (%s)\n", because);
  powerOn = false;
  powerWhy = Why::None;
  applyPower();
}

bool accOn() {
#if BRIDGE_HAS_ACC
  return digitalRead(BRIDGE_ACC_PIN) == LOW;  // PC817 pulls it low with the key on
#else
  return false;
#endif
}

bool batteryLow() { return lastSoc >= 0 && lastSoc < BRIDGE_LOWBATT_SOC; }

// ---------- remote start over BLE ----------
// The phone writes {"c":"remote_start","nonce":"<16-40 chars>","exp":<unix s>,
// "sig":"<hex HMAC-SHA256 of remote_start|nonce|exp with the start key>"}.
// The bridge can't trust the phone, so it checks the signature itself: a
// stranger's writes can't wake the Pi and run the battery down.
// The start key: one truckd sent (it rotates it), kept in flash; else the
// one in bridge_config.h.
char startKeyHex[65] = "";

bool isHexKey(const char* k) {
  if (!k || strlen(k) != 64) return false;
  for (const char* p = k; *p; p++)
    if (!isxdigit((unsigned char)*p)) return false;
  return true;
}

const char* startKey() {
  if (!*startKeyHex) {
    Preferences p;
    p.begin("bridge", true);
    String k = p.getString("startkey", "");
    p.end();
    snprintf(startKeyHex, sizeof startKeyHex, "%s", isHexKey(k.c_str()) ? k.c_str() : BRIDGE_START_KEY);
  }
  return startKeyHex;
}

bool setStartKey(const char* k) {
  if (!isHexKey(k)) return false;
  Preferences p;
  p.begin("bridge", false);
  bool ok = p.putString("startkey", k) == 64;
  p.end();
  if (ok) snprintf(startKeyHex, sizeof startKeyHex, "%s", k);
  return ok;
}
constexpr int kExpAheadS = 120;  // the Pi takes ~30-60 s to boot
const char* kSvcUuid = "6a7c0001-4a1e-4d4b-9a54-41544c415331";
const char* kCmdUuid = "6a7c0002-4a1e-4d4b-9a54-41544c415331";
const char* kStatusUuid = "6a7c0003-4a1e-4d4b-9a54-41544c415331";

bool bleOn() { return isHexKey(startKey()); }

uint32_t fnv(const char* s) {
  uint32_t h = 2166136261u;
  while (*s) h = (h ^ (uint8_t)*s++) * 16777619u;
  return h ? h : 1;
}

bool hexKey(uint8_t out[32]) {
  for (int i = 0; i < 32; i++) {
    unsigned v;
    if (sscanf(startKey() + 2 * i, "%2x", &v) != 1) return false;
    out[i] = (uint8_t)v;
  }
  return true;
}

bool sigOk(const char* nonce, long long exp, const char* sigHex) {
  uint8_t key[32], mac[32];
  if (!hexKey(key) || strlen(sigHex) != 64) return false;
  char msg[96];
  int n = snprintf(msg, sizeof msg, "remote_start|%s|%lld", nonce, exp);
  const mbedtls_md_info_t* md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  if (mbedtls_md_hmac(md, key, sizeof key, (const uint8_t*)msg, n, mac)) return false;
  uint8_t diff = 0;
  for (int i = 0; i < 32; i++) {
    unsigned v;
    if (sscanf(sigHex + 2 * i, "%2x", &v) != 1) return false;
    diff |= mac[i] ^ (uint8_t)v;
  }
  return diff == 0;
}

// Checks a start request. On success it's stored for truckd; the answer is
// what the phone sees.
const char* takeStart(const char* json, size_t len) {
  JsonDocument doc;
  if (deserializeJson(doc, json, len)) return "refused: not JSON";
  if (strcmp(doc["c"] | "", "remote_start")) return "refused: only remote_start";
  const char* nonce = doc["nonce"] | "";
  const char* sig = doc["sig"] | "";
  long long exp = doc["exp"] | 0LL;
  size_t nl = strlen(nonce);
  if (nl < 16 || nl > 40) return "refused: nonce must be 16-40 characters";
  for (const char* p = nonce; *p; p++)
    if (!isalnum((unsigned char)*p) && *p != '-' && *p != '_') return "refused: nonce has odd characters";
  if (!sigOk(nonce, exp, sig)) return "refused: bad signature";
  if (clockSet) {
    int64_t now = nowS();
    if (exp < now) return "refused: expired; check the phone's clock";
    if (exp > now + kExpAheadS) return "refused: exp too far ahead";
  }
  uint32_t f = fnv(nonce);
  for (uint32_t u : usedNonces)
    if (u == f) return "refused: already used";
  if (*pending) return "busy: a start is already waiting for the Pi";
  if (nowS() - lastBleWake < 60) return "busy: wait a minute between starts";
  usedNonces[usedAt++ % 8] = f;
  snprintf(pending, sizeof pending, "{\"m\":\"bridge\",\"t\":\"cmd\",\"c\":\"remote_start\",\"nonce\":\"%s\",\"exp\":%lld,\"sig\":\"%s\",\"via\":\"ble\"}",
           nonce, exp, sig);
  lastBleWake = nowS();
  return "ok: waking the Pi";
}

volatile bool bleClient = false, bleWantWake = false;
NimBLECharacteristic* statusChr = nullptr;

class ServerCb : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer*) override { bleClient = true; }
  void onDisconnect(NimBLEServer*) override { bleClient = false; }
};

class CmdCb : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* c) override {
    std::string v = c->getValue();
    const char* answer = takeStart(v.data(), v.size());
    Serial.printf("ble: %s\n", answer);
    if (!strncmp(answer, "ok", 2)) bleWantWake = true;
    statusChr->setValue(answer);
    statusChr->notify();
  }
};

// One listening window: advertise, and if a phone connects, stay until it
// leaves (at most 30 s).
void bleWindow() {
  NimBLEDevice::init(BRIDGE_BLE_NAME);
  NimBLEDevice::setPower(ESP_PWR_LVL_P9);
  NimBLEServer* srv = NimBLEDevice::createServer();
  srv->setCallbacks(new ServerCb());
  NimBLEService* svc = srv->createService(kSvcUuid);
  NimBLECharacteristic* cmd = svc->createCharacteristic(kCmdUuid, NIMBLE_PROPERTY::WRITE);
  cmd->setCallbacks(new CmdCb());
  statusChr = svc->createCharacteristic(kStatusUuid, NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
  statusChr->setValue(*pending ? "busy: a start is waiting for the Pi" : "ready");
  svc->start();
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  adv->addServiceUUID(kSvcUuid);
  adv->setMinInterval(160);  // 100 ms: found quickly in a short window
  adv->setMaxInterval(240);
  adv->start();
  uint32_t t0 = millis();
  while (millis() - t0 < BRIDGE_BLE_LISTEN_MS || (bleClient && millis() - t0 < 30000)) {
    if (bleWantWake) {
      bleWantWake = false;
      delay(300);  // let the notify go out first
      piOn(Why::Start);
    }
    delay(20);
  }
  NimBLEDevice::deinit(true);
}

// ---------- scan mode ----------
void scanMode() {
  // A start the Pi never came up for is dropped after 5 minutes.
  if (*pending && nowS() - lastBleWake > 300) {
    Serial.println("scan: the Pi didn't come up for the start; dropped it");
    pending[0] = 0;
  }
  if (bleOn()) bleWindow();

  int64_t now = nowS();
  if (accOn()) piOn(Why::Acc);  // the key powers it anyway; hold it for the shutdown after
  // Turned on but it never came up (no awake pin): turn it off again.
  if (powerOn && !accOn() && now - powerOnAt > kBootTimeoutS) piOff("it didn't come up in 5 min");
  bool low = batteryLow();
  if (low && needSync) Serial.println("scan: reserve battery low; no sync wakes until it charges");
  uint32_t nextWifi = 0;  // seconds until the next Wi-Fi look; 0: none planned
  if (needSync) {
    if (powerOn || low) {
      // On already, or saving the battery: no look now.
    } else if (now >= nextScanAt) {
      if (wakesTried >= BRIDGE_MAX_WAKES) {
        // It woke the Pi this many times and no sync came back: look hourly.
        Serial.println("scan: many wakes without a sync; next look in an hour");
        wakesTried = BRIDGE_MAX_WAKES - 1;
        nextScanAt = now + 3600;
      } else {
        WiFi.mode(WIFI_STA);
        int n = WiFi.scanNetworks(false, true);
        static const char* const homes[] = BRIDGE_HOME_SSIDS;
        bool found = false;
        for (int i = 0; i < n && !found; i++)
          for (const char* h : homes)
            if (*h && WiFi.SSID(i) == h) found = true;
        WiFi.scanDelete();
        if (found) {
          Serial.println("scan: home in range; turning the Pi on");
          wakesTried++;
          piOn(Why::Home);
          // The Pi raises the awake pin when it's up, which starts bridge mode.
          // If it doesn't, try again on the next look.
        } else {
          Serial.println("scan: no home Wi-Fi yet");
        }
        nextScanAt = now + BRIDGE_SCAN_EVERY_S;
      }
    }
    nextWifi = (uint32_t)(nextScanAt - now);
#if BRIDGE_LTE_SYNC_EVERY_H > 0
    // The Pi has its own LTE: every few hours it may sync without home.
    if (nextLteAt == 0) nextLteAt = now + (int64_t)BRIDGE_LTE_SYNC_EVERY_H * 3600;
    if (now >= nextLteAt) {
      nextLteAt = now + (int64_t)BRIDGE_LTE_SYNC_EVERY_H * 3600;
      if (!powerOn && !low) {
        Serial.println("scan: LTE sync time; turning the Pi on");
        piOn(Why::Lte);
      }
    }
    if ((uint32_t)(nextLteAt - now) < nextWifi) nextWifi = (uint32_t)(nextLteAt - now);
#endif
  }
  if (bleOn()) sleepNow(true, BRIDGE_BLE_EVERY_S);
  if (powerOn) {
    // Check back when the boot timeout runs out (the awake pin wakes it sooner).
    uint32_t left = (uint32_t)(powerOnAt + kBootTimeoutS + 1 - now);
    if (left > kBootTimeoutS + 1) left = 1;
    if (needSync && nextWifi && nextWifi < left) left = nextWifi;
    sleepNow(true, left);
  }
  if (needSync) sleepNow(true, nextWifi ? nextWifi : 1);
  Serial.println("scan: nothing waiting to sync; sleeping until the Pi turns on");
  sleepNow(false, 0);
}

// ---------- bridge mode ----------
void handleOwn(JsonDocument& doc) {
  const char* t = doc["t"] | "";
  if (!strcmp(t, "ping")) {
    char out[96];
    snprintf(out, sizeof out, "{\"m\":\"bridge\",\"t\":\"pong\",\"mac\":\"%s\",\"dash\":%s}", WiFi.macAddress().c_str(), haveDash ? "true" : "false");
    sendLine(out);
  } else if (!strcmp(t, "key")) {
    // A new start key from truckd (POST /api/start-key/rotate). Only over the
    // UART, the wire from the Pi: never over ESP-NOW or Bluetooth.
    bool ok = setStartKey(doc["k"] | "");
    sendLine(ok ? "{\"m\":\"bridge\",\"t\":\"key\",\"ok\":1}" : "{\"m\":\"bridge\",\"t\":\"key\",\"ok\":0,\"err\":\"need 64 hex characters\"}");
  } else if (!strcmp(t, "need")) {
    needSync = (doc["sync"] | 1) != 0;
    if (!needSync) wakesTried = 0;
  }
}

void fromPi(char* line, size_t len) {
  if (len == 0 || line[0] != '{') return;
  JsonDocument doc;
  if (deserializeJson(doc, line, len)) return;
  const char* m = doc["m"] | "";
  if (!strcmp(m, "bridge")) {
    handleOwn(doc);
    return;
  }
  // Module-protocol frames for the fob module ("id":"fob") wait for its poll.
  if (!strcmp(doc["id"] | "", "fob")) {
    if (!haveFob || len > kFrameMax) return;
    if (nFobOut == 4) {  // full: drop the oldest
      memmove(fobOut, fobOut + 1, 3 * sizeof(FobOut));
      nFobOut = 3;
    }
    memcpy(fobOut[nFobOut].data, line, len);
    fobOut[nFobOut].len = len;
    fobOut[nFobOut].atMs = millis();
    nFobOut++;
    return;
  }
  // truckd's clock: lets the bridge check a start's expiry while the Pi is off.
  long long ts = doc["ts"] | 0LL;
  if (ts > 1700000000LL) {
    struct timeval tv = {(time_t)ts, 0};
    int64_t was = nowS();
    settimeofday(&tv, nullptr);
    nextScanAt += nowS() - was;  // keep the next look the same distance away
    if (nextLteAt) nextLteAt += nowS() - was;
    clockSet = true;
  }
  // Remember sync state for scan mode.
  const char* t = doc["t"] | "";
  if (!strcmp(t, "sync")) {
    const char* st = doc["st"] | "";
    needSync = strcmp(st, "synced") != 0;
    if (!needSync) wakesTried = 0;
    // A sync wake's job is over once a sync ends one way or another.
    if (!strcmp(st, "synced") || !strcmp(st, "partial") || !strcmp(st, "failed") || !strcmp(st, "off")) syncEnded = true;
  }
  if (!strcmp(t, "hi")) piIgn = (doc["ign"] | 0) != 0;
  if (!strcmp(t, "pwr")) {
    JsonVariantConst soc = doc["soc"];
    if (soc.is<float>() || soc.is<int>()) {
      float v = soc.as<float>();
      lastSoc = v < 0 ? 0 : v > 100 ? 100 : (int8_t)v;
    }
  }
  if (len > kFrameMax) return;  // too big for ESP-NOW; truckd keeps frames under 240
  esp_now_send(haveDash ? dashMac : kBroadcast, (const uint8_t*)line, len);
}

void askOff(const char* why) {
  char out[64];
  snprintf(out, sizeof out, "{\"m\":\"bridge\",\"t\":\"off\",\"why\":\"%s\"}", why);
  sendLine(out);
  Serial.printf("power: asked truckd to shut down (%s)\n", why);
}

// To DASH (ESP-NOW) and truckd's log (UART): the Pi didn't shut down.
void stuckAlert(const char* why) {
  char out[200];
  snprintf(out, sizeof out,
           "{\"m\":\"atlas\",\"t\":\"alert\",\"id\":\"b_off\",\"k\":\"power\",\"lvl\":2,"
           "\"msg\":\"The Pi didn't shut down 45 min after being asked (%s). Power left on\"}",
           why);
  sendLine(out);
  esp_now_send(haveDash ? dashMac : kBroadcast, (const uint8_t*)out, strlen(out));
  Serial.println("power: the Pi is still up 45 min after the off request; leaving it on");
}

void bridgeMode() {
  // The Pi is up: hold its power on, so ignition off doesn't cut it before
  // it shuts down cleanly.
  piOn(accOn() ? Why::Acc : powerWhy == Why::None ? Why::Unknown : powerWhy);
  uart.begin(115200, SERIAL_8N1, BRIDGE_UART_RX, BRIDGE_UART_TX);
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_channel(BRIDGE_CHANNEL, WIFI_SECOND_CHAN_NONE);
  if (esp_now_init() != ESP_OK) {
    Serial.println("bridge: ESP-NOW didn't start; restarting");
    delay(1000);
    ESP.restart();
  }
  esp_now_register_recv_cb(onRecv);
  // A key longer than 16 characters fails to build here, on purpose.
  static const char key[17] = BRIDGE_ESPNOW_KEY;
  bool encrypt = strlen(key) == 16;
  if (encrypt) esp_now_set_pmk((const uint8_t*)key);
  esp_now_peer_info_t p = {};
  p.channel = BRIDGE_CHANNEL;
  p.ifidx = WIFI_IF_STA;
  haveDash = parseMac(BRIDGE_DASH_MAC, dashMac);
  if (haveDash) {
    memcpy(p.peer_addr, dashMac, 6);
    p.encrypt = encrypt;
    if (encrypt) memcpy(p.lmk, key, 16);
  } else {
    memcpy(p.peer_addr, kBroadcast, 6);  // broadcast can't be encrypted
  }
  esp_now_add_peer(&p);
  haveFob = parseMac(BRIDGE_FOB_MAC, fobMac);
  if (haveFob) {
    esp_now_peer_info_t f = {};
    f.channel = BRIDGE_CHANNEL;
    f.ifidx = WIFI_IF_STA;
    memcpy(f.peer_addr, fobMac, 6);
    f.encrypt = encrypt;
    if (encrypt) memcpy(f.lmk, key, 16);
    esp_now_add_peer(&f);
  }
  Serial.printf("bridge: MAC %s, channel %d, DASH %s\n", WiFi.macAddress().c_str(), BRIDGE_CHANNEL, haveDash ? BRIDGE_DASH_MAC : "any (broadcast)");
  char hi[96];
  snprintf(hi, sizeof hi, "{\"m\":\"bridge\",\"t\":\"hi\",\"mac\":\"%s\"}", WiFi.macAddress().c_str());
  sendLine(hi);
  // A start that came over Bluetooth while the Pi was off.
  if (*pending) {
    sendLine(pending);
    Serial.println("bridge: handed the waiting start to truckd");
    pending[0] = 0;
  }

  char line[512];
  size_t n = 0;
  uint32_t lowSince = 0;
  uint32_t upAt = millis(), accOffAt = 0, offAskedAt = 0;
  const char* offWhy = "";
  bool hadAcc = accOn(), alerted = false;
  for (;;) {
    while (uart.available()) {
      char c = uart.read();
      if (c == '\r') continue;
      if (c == '\n') {
        line[n] = 0;
        fromPi(line, n);
        n = 0;
      } else if (n + 1 < sizeof line) {
        line[n++] = c;
      }
    }
    for (;;) {
      Slot s;
      bool got = false;
      portENTER_CRITICAL(&mux);
      if (tail != head) {
        s = ring[tail];
        tail = (tail + 1) % 8;
        got = true;
      }
      portEXIT_CRITICAL(&mux);
      if (!got) break;
      bool poll = false;
      if (s.fob) {
        JsonDocument d;
        poll = !deserializeJson(d, s.data, s.len) && !strcmp(d["kind"] | "", "poll");
      }
      if (poll) {
        // The fob module is awake for a moment: hand it what's waiting.
        // Polls aren't passed to truckd (one every 10 s).
        uint32_t now = millis();
        for (int i = 0; i < nFobOut; i++)
          if (now - fobOut[i].atMs < 30000) esp_now_send(fobMac, (const uint8_t*)fobOut[i].data, fobOut[i].len);
        nFobOut = 0;
        continue;
      }
      sendLine(s.data);
    }
    // When to ask truckd to shut down.
    uint32_t now = millis();
    bool acc = accOn() || piIgn;
    if (acc) {
      hadAcc = true;
      accOffAt = 0;
      if (offAskedAt) Serial.println("power: ignition on again; the off request no longer stands");
      offAskedAt = 0;
      alerted = false;
      powerWhy = Why::Acc;
    } else if (!offAskedAt) {
      if (hadAcc && !accOffAt) accOffAt = now | 1;
      if (batteryLow()) offWhy = "lowbatt";
      else if (accOffAt && now - accOffAt >= kAccGraceMs) offWhy = "acc";
      // A wake the bridge made (not the key, not unknown) is done after its sync, or
      // after BRIDGE_AWAKE_MAX_MIN.
      else if (!hadAcc && (powerWhy == Why::Home || powerWhy == Why::Lte || powerWhy == Why::Start || powerWhy == Why::Fob) &&
               ((syncEnded && (powerWhy == Why::Home || powerWhy == Why::Lte)) ||
                now - upAt >= (uint32_t)BRIDGE_AWAKE_MAX_MIN * 60000UL))
        offWhy = "done";
      else offWhy = "";
      if (*offWhy) {
        askOff(offWhy);
        offAskedAt = now | 1;
      }
    } else if (!alerted && now - offAskedAt >= kStuckMs && digitalRead(BRIDGE_AWAKE_PIN) == HIGH) {
      // Never cut a running Pi: say so and leave it on.
      stuckAlert(offWhy);
      alerted = true;
    }
    // The Pi turned off (awake low for 10 s): drop its power, then scan mode.
    if (digitalRead(BRIDGE_AWAKE_PIN) == LOW) {
      if (!lowSince) lowSince = millis() | 1;
      if (millis() - lowSince > kAsleepAfterMs) {
        esp_now_deinit();
        piOff("the Pi shut down");
        Serial.println("bridge: the Pi is off; scan mode");
        scanMode();
      }
    } else {
      lowSince = 0;
    }
    delay(2);
  }
}
}  // namespace

void setup() {
  Serial.begin(115200);
  pinMode(BRIDGE_AWAKE_PIN, INPUT_PULLDOWN);
#if BRIDGE_HAS_ACC
  pinMode(BRIDGE_ACC_PIN, INPUT_PULLUP);
#endif
  // Keep what it was across deep sleep and resets (RTC memory). A reset while
  // the Pi runs must not cut it: the awake pin says it's up.
  if (digitalRead(BRIDGE_AWAKE_PIN) == HIGH) powerOn = true;
  applyPower();
  delay(20);
  if (digitalRead(BRIDGE_AWAKE_PIN) == HIGH) bridgeMode();
  else scanMode();
}

void loop() {}
