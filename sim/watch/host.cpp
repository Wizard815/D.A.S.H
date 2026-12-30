// Runs the watch's own face and phone-link screens (WATCH/.../watch_face and
// watch_link) on LVGL, on a computer. The launcher and its apps are not built.
//
// stdin, one command per line:
//   frame            -> stdout "FRAME 410 502\n" + RGB565, big-endian
//   touch X Y | up   finger down at X,Y, or lifted
//   phone {json}     a frame from the paired phone (WATCH/docs/link.md)
//   pair CODE|0      show or close the pairing code
//   battery PCT
// stderr: logs and the frames the watch would send to the phone.
#include <poll.h>
#include <sys/time.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <thread>

#include "clock_keep.h"
#include "link_ble.h"
#include "lvgl.h"
#include "watch_face.h"
#include "watch_link.h"

int simBattery = 64;

// The watch sets its clock from the phone. Here that only moves this
// program's time, never the computer's (linked with --wrap).
static long clockShift = 0;
extern "C" time_t __real_time(time_t*);
extern "C" time_t __wrap_time(time_t* out) {
  time_t t = __real_time(nullptr) + clockShift;
  if (out) *out = t;
  return t;
}
extern "C" int __wrap_settimeofday(const timeval* tv, const void*) {
  clockShift = tv->tv_sec - __real_time(nullptr);
  return 0;
}

void clock_keep_start() {}  // the clock chip: nothing to keep here

static link_ble_callbacks_t phone;
bool link_ble_start(const link_ble_callbacks_t* c) {
  phone = *c;
  return true;
}
bool link_ble_send(const char* frame) {
  fprintf(stderr, "to phone: %s\n", frame);
  return true;
}

namespace {
constexpr int W = 410, H = 502;
uint16_t screen[W * H];
bool down = false;
int tx = 0, ty = 0;
std::string inbuf;

uint32_t ticks() {
  static const auto start = std::chrono::steady_clock::now();
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
}

void flush(lv_display_t* d, const lv_area_t* a, uint8_t* px) {
  const uint16_t* p = reinterpret_cast<const uint16_t*>(px);
  for (int y = a->y1; y <= a->y2; y++)
    for (int x = a->x1; x <= a->x2; x++, p++)
      if (x >= 0 && x < W && y >= 0 && y < H) screen[y * W + x] = *p;
  lv_display_flush_ready(d);
}

void touched(lv_indev_t*, lv_indev_data_t* data) {
  data->point.x = tx;
  data->point.y = ty;
  data->state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

void command(const std::string& line) {
  char word[16] = "";
  int used = 0;
  if (sscanf(line.c_str(), "%15s %n", word, &used) < 1) return;
  const std::string w = word, rest = line.substr(used);
  if (w == "frame") {
    static uint8_t out[W * H * 2];
    for (int i = 0; i < W * H; i++) out[2 * i] = screen[i] >> 8, out[2 * i + 1] = screen[i] & 0xFF;
    printf("FRAME %d %d\n", W, H);
    fwrite(out, 1, sizeof out, stdout);
    fflush(stdout);
  } else if (w == "up") {
    down = false;
  } else if (w == "touch") {
    if (sscanf(rest.c_str(), "%d %d", &tx, &ty) == 2) down = true;
  } else if (w == "phone") {
    if (phone.frame && rest.size() <= 240) phone.frame(rest.c_str());
  } else if (w == "pair") {
    if (phone.passkey) phone.passkey(strtoul(rest.c_str(), nullptr, 10));
  } else if (w == "battery") {
    simBattery = atoi(rest.c_str());
  }
}

void pump() {
  pollfd p{0, POLLIN, 0};
  while (poll(&p, 1, 0) > 0) {
    char b[1024];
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

int main() {
  setvbuf(stderr, nullptr, _IOLBF, 0);
  setenv("TZ", "EST5EDT,M3.2.0,M11.1.0", 1);
  tzset();
  lv_init();
  lv_tick_set_cb(ticks);
  lv_display_t* display = lv_display_create(W, H);
  static uint16_t buf[W * 60];
  lv_display_set_buffers(display, buf, nullptr, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(display, flush);
  lv_indev_t* indev = lv_indev_create();
  lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(indev, touched);

  // Behind the face, where the launcher would be.
  lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(0x101418), LV_PART_MAIN);
  lv_obj_t* note = lv_label_create(lv_screen_active());
  lv_label_set_text(note, "The apps are not in\nthe simulator.\nThe face comes back\nafter 30 seconds.");
  lv_obj_set_style_text_align(note, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
  lv_obj_set_style_text_font(note, &lv_font_montserrat_24, LV_PART_MAIN);
  lv_obj_set_style_text_color(note, lv_color_white(), LV_PART_MAIN);
  lv_obj_center(note);

  watch_face_start(display);
  watch_link_start(display);
  for (;;) {
    pump();
    lv_timer_handler();
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
}
