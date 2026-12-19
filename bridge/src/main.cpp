// Atlas bridge (ESP32-C3, or a classic ESP32). Two jobs on one small chip:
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
// light sync, a start (Bluetooth or scheduled: truckd logs it and watches
// the run), or ignition. On ignition off (after 60 s for the last sync), low
// battery, or when a wake's job is done, it asks truckd to shut down with
// {"m":"bridge","t":"off","why":"acc|lowbatt|done"} on the UART. It drops
// EN only after the awake pin has been low for 10 s, never while it's high.
// See A.T.L.A.S docs/system-map.md, "Power: lowest draw".
//
// The fob: a spare key fob wired to this board through optocouplers. The
// bridge presses its buttons for a remote start, lock or unlock, from truckd
// (UART), from a phone over Bluetooth (signed), or from its own schedule,
// which runs with the Pi off. The rules a start must pass are in
// lib/fob_core. Every action is logged to truckd when the Pi is up.
//
// Remote start over Bluetooth, also in scan mode: every few seconds it wakes,
// listens on BLE, and sleeps again. A phone writes a signed start; the bridge
// checks the signature and the start rules and presses the fob at once.
// See docs/mods/atlas.md, "Remote start over Bluetooth".
//
// Frames for the bridge itself use "m":"bridge": ping -> pong,
// {"m":"bridge","t":"need","sync":1} to say there is (or isn't) data waiting,
// "sched" to set the schedule, "fob" to press now, and the bridge's own
// "off" to truckd. truckd's frames carry
// "ts", which sets the bridge's clock (and the DS3231, when there is one).
#include <Arduino.h>
#include <ArduinoJson.h>
#include <WiFi.h>
#include <driver/gpio.h>
#include <esp_now.h>
#include <esp_sleep.h>
#include <esp_wifi.h>
#if !CONFIG_IDF_TARGET_ESP32C3
#include <driver/rtc_io.h>
#endif
#include <mbedtls/base64.h>
#include <mbedtls/md.h>
#include <mbedtls/sha256.h>
#include <Update.h>
#include <Preferences.h>
#include <Wire.h>
#include <fob_core.h>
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
// The fob, the ignition sense and the clock chip: -1 when not wired.
#ifndef BRIDGE_FOB_LOCK_PIN
#define BRIDGE_FOB_LOCK_PIN -1
#endif
#ifndef BRIDGE_FOB_UNLOCK_PIN
#define BRIDGE_FOB_UNLOCK_PIN -1
#endif
#ifndef BRIDGE_FOB_START_PIN
#define BRIDGE_FOB_START_PIN -1
#endif
#ifndef BRIDGE_ACC_PIN
#define BRIDGE_ACC_PIN -1
#endif
#ifndef BRIDGE_RTC_SDA
#define BRIDGE_RTC_SDA -1
#define BRIDGE_RTC_SCL -1
#endif
#ifndef BRIDGE_TZ
#define BRIDGE_TZ "EST5EDT,M3.2.0,M11.1.0"
#endif
#ifndef BRIDGE_HOME_IS_OUTSIDE
#define BRIDGE_HOME_IS_OUTSIDE 0
#endif
#ifndef BRIDGE_LTE_SYNC_EVERY_H
#define BRIDGE_LTE_SYNC_EVERY_H 0
#endif
// The 5 V buck's EN. Older configs call it BRIDGE_WAKE_PIN (the Witty Pi
// switch line it used to pulse); it is now held high while the Pi is on.
#ifndef BRIDGE_POWER_PIN
#ifdef BRIDGE_WAKE_PIN
#define BRIDGE_POWER_PIN BRIDGE_WAKE_PIN
#elif CONFIG_IDF_TARGET_ESP32C3
#define BRIDGE_POWER_PIN 4
#else
#define BRIDGE_POWER_PIN 25
#endif
#endif
#ifndef BRIDGE_LOWBATT_SOC
#define BRIDGE_LOWBATT_SOC 15
#endif
#ifndef BRIDGE_AWAKE_MAX_MIN
#define BRIDGE_AWAKE_MAX_MIN 30
#endif
// The box button, wired to the bridge (pulled up, the button pulls it low).
// Held 10 s it turns on emergency mode without the Pi. -1: not wired.
// C3: GPIO 0-5 only (it wakes the chip); classic ESP32: an RTC pin.
#ifndef BRIDGE_BUTTON_PIN
#define BRIDGE_BUTTON_PIN -1
#endif

namespace {
constexpr size_t kFrameMax = 240;
constexpr uint32_t kAsleepAfterMs = 10000;  // awake pin low this long: the Pi is off, drop EN
constexpr uint32_t kAccGraceMs = 60000;     // after ignition off: time for the last sync
constexpr uint32_t kStuckMs = 45UL * 60UL * 1000UL;  // asked to shut down, still up: alert, leave it on
constexpr int64_t kBootTimeoutS = 300;      // turned on but never came up: turn it off again

// Why the Pi is on (kept across sleep, for the off rules and the log).
enum class Why : uint8_t { None, Home, Lte, Start, Acc, Fob, Emergency, Unknown };
const char* whyText(Why w) {
  switch (w) {
    case Why::Home: return "home";
    case Why::Lte: return "lte";
    case Why::Start: return "start";
    case Why::Acc: return "acc";
    case Why::Fob: return "fob";
    case Why::Emergency: return "emergency";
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
// Fob actions taken while the Pi was off, for truckd when it's back.
RTC_DATA_ATTR char logq[4][120];
RTC_DATA_ATTR uint8_t nLog = 0;
RTC_DATA_ATTR int64_t lastStart = -100000;
RTC_DATA_ATTR uint32_t startsDay = 0;   // yyyymmdd of startsToday
RTC_DATA_ATTR uint8_t startsToday = 0;  // scheduled starts that day
RTC_DATA_ATTR uint32_t ranDay[fob::kMaxEntries];
RTC_DATA_ATTR uint32_t usedNonces[8];  // fingerprints of nonces already taken
RTC_DATA_ATTR uint8_t usedAt = 0;
RTC_DATA_ATTR int64_t lastBleWake = -1000;
RTC_DATA_ATTR bool powerOn = false;     // EN held high
RTC_DATA_ATTR int64_t powerOnAt = 0;    // when it was turned on (RTC seconds)
RTC_DATA_ATTR Why powerWhy = Why::None;
RTC_DATA_ATTR int8_t lastSoc = -1;
// Emergency mode (A.T.L.A.S docs/power.md): below the usual shutdown, wake
// the Pi briefly every few minutes until the floor, so you can still reach it.
RTC_DATA_ATTR bool emergOn = false;
RTC_DATA_ATTR uint8_t emergFloor = 3, emergEveryMin = 30, emergAwakeMin = 2;
RTC_DATA_ATTR int64_t nextEmergAt = 0;      // the reserve pack's charge from truckd's pwr frames; -1 unknown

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
  char data[kFrameMax + 1];
};
Slot ring[8];
volatile int head = 0, tail = 0;
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

void onRecv(const uint8_t* mac, const uint8_t* data, int len) {
  if (len <= 0 || len > (int)kFrameMax) return;
  if (haveDash && memcmp(mac, dashMac, 6) != 0) return;  // only DASH
  portENTER_CRITICAL(&mux);
  int next = (head + 1) % 8;
  if (next != tail) {
    memcpy(ring[head].data, data, len);
    ring[head].data[len] = 0;
    ring[head].len = len;
    head = next;
  }
  portEXIT_CRITICAL(&mux);
}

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
#if CONFIG_IDF_TARGET_ESP32C3
  esp_deep_sleep_enable_gpio_wakeup(1ULL << BRIDGE_AWAKE_PIN, ESP_GPIO_WAKEUP_GPIO_HIGH);
#else
  // Classic ESP32: wake on an RTC pin going high, pulled down while asleep
  // so a Pi that's off (pin floating) doesn't wake it.
  rtc_gpio_pullup_dis((gpio_num_t)BRIDGE_AWAKE_PIN);
  rtc_gpio_pulldown_en((gpio_num_t)BRIDGE_AWAKE_PIN);
  esp_sleep_enable_ext0_wakeup((gpio_num_t)BRIDGE_AWAKE_PIN, 1);
#endif
#if BRIDGE_BUTTON_PIN >= 0
#if CONFIG_IDF_TARGET_ESP32C3
  esp_deep_sleep_enable_gpio_wakeup(1ULL << BRIDGE_BUTTON_PIN, ESP_GPIO_WAKEUP_GPIO_LOW);
#else
  rtc_gpio_pullup_en((gpio_num_t)BRIDGE_BUTTON_PIN);
  rtc_gpio_pulldown_dis((gpio_num_t)BRIDGE_BUTTON_PIN);
  esp_sleep_enable_ext1_wakeup(1ULL << BRIDGE_BUTTON_PIN, ESP_EXT1_WAKEUP_ALL_LOW);
#endif
#endif
  if (withTimer) esp_sleep_enable_timer_wakeup((uint64_t)seconds * 1000000ULL);
  Serial.flush();
  esp_deep_sleep_start();
}

// ---------- the Pi's power ----------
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

bool batteryLow() {
  if (emergOn) return lastSoc >= 0 && lastSoc <= emergFloor;
  return lastSoc >= 0 && lastSoc < BRIDGE_LOWBATT_SOC;
}

int clampInt(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

void setEmergency(bool on, int floor, int everyMin, int awakeMin, const char* from) {
  if (on) {
    emergFloor = (uint8_t)clampInt(floor, 1, BRIDGE_LOWBATT_SOC - 1);
    emergEveryMin = (uint8_t)clampInt(everyMin, 5, 240);
    emergAwakeMin = (uint8_t)clampInt(awakeMin, 1, 15);
    if (!emergOn) nextEmergAt = 0;  // the first check-in now
  }
  if (emergOn != on) Serial.printf("emergency: %s (%s)\n", on ? "on" : "off", from);
  emergOn = on;
}

// Charging (the key on, or truckd says the reserve is charging) ends it.
void emergencyCharging(const char* why) {
  if (emergOn) setEmergency(false, 0, 0, 0, why);
}


// ---------- clock ----------
// The ESP32's own clock drifts minutes a day in deep sleep and is lost when
// power is. A DS3231 chip on I2C keeps it for the schedule.
bool haveRtcChip() { return BRIDGE_RTC_SDA >= 0 && BRIDGE_RTC_SCL >= 0; }

uint8_t bcd(uint8_t v) { return (uint8_t)((v / 10) << 4 | (v % 10)); }
uint8_t unbcd(uint8_t v) { return (uint8_t)((v >> 4) * 10 + (v & 0x0F)); }

void rtcChipWrite(time_t t) {
  if (!haveRtcChip()) return;
  struct tm u;
  gmtime_r(&t, &u);
  Wire.begin(BRIDGE_RTC_SDA, BRIDGE_RTC_SCL);
  Wire.beginTransmission(0x68);
  Wire.write(0);
  Wire.write(bcd(u.tm_sec));
  Wire.write(bcd(u.tm_min));
  Wire.write(bcd(u.tm_hour));
  Wire.write(bcd(u.tm_wday + 1));
  Wire.write(bcd(u.tm_mday));
  Wire.write(bcd(u.tm_mon + 1));
  Wire.write(bcd(u.tm_year - 100));
  Wire.endTransmission();
}

// Sets the clock from the DS3231 (it holds UTC). False when there's none.
bool rtcChipRead() {
  if (!haveRtcChip()) return false;
  Wire.begin(BRIDGE_RTC_SDA, BRIDGE_RTC_SCL);
  Wire.beginTransmission(0x68);
  Wire.write(0);
  if (Wire.endTransmission() != 0 || Wire.requestFrom(0x68, 7) != 7) return false;
  uint8_t r[7];
  for (uint8_t& b : r) b = Wire.read();
  struct tm u = {};
  u.tm_sec = unbcd(r[0] & 0x7F);
  u.tm_min = unbcd(r[1]);
  u.tm_hour = unbcd(r[2] & 0x3F);
  u.tm_mday = unbcd(r[4]);
  u.tm_mon = unbcd(r[5] & 0x1F) - 1;
  u.tm_year = unbcd(r[6]) + 100;
  // mktime reads local time; with TZ set to UTC for a moment it reads UTC.
  setenv("TZ", "UTC0", 1);
  tzset();
  time_t t = mktime(&u);
  setenv("TZ", BRIDGE_TZ, 1);
  tzset();
  if (t < 1700000000) return false;  // never set, or the battery died
  struct timeval tv = {t, 0};
  settimeofday(&tv, nullptr);
  return true;
}

void setClock(long long ts) {
  struct timeval tv = {(time_t)ts, 0};
  int64_t was = nowS();
  settimeofday(&tv, nullptr);
  nextScanAt += nowS() - was;  // keep the next look the same distance away
  if (nextLteAt) nextLteAt += nowS() - was;
  if (lastStart > 0) lastStart += nowS() - was;
  if (powerOn) powerOnAt += nowS() - was;
  if (!clockSet || llabs(nowS() - was) > 30) rtcChipWrite((time_t)ts);
  clockSet = true;
}

bool localNow(struct tm& out) {
  if (!clockSet) return false;
  time_t t = (time_t)nowS();
  localtime_r(&t, &out);
  return true;
}

// ---------- the fob ----------
bool fobWired() { return BRIDGE_FOB_LOCK_PIN >= 0 && BRIDGE_FOB_UNLOCK_PIN >= 0 && BRIDGE_FOB_START_PIN >= 0; }

bool ignitionOn() {
#if BRIDGE_ACC_PIN >= 0
  return digitalRead(BRIDGE_ACC_PIN) == LOW;  // the ACC optocoupler pulls it low
#else
  return false;  // unknown: the truck's own remote start refuses with the key on
#endif
}

fob::Schedule sched;
bool schedLoaded = false;

void loadSched() {
  if (schedLoaded) return;
  schedLoaded = true;
  Preferences p;
  p.begin("bridge", true);
  fob::Schedule s;
  if (p.getBytesLength("sched") == sizeof s && p.getBytes("sched", &s, sizeof s) == sizeof s && s.version == 1) sched = s;
  p.end();
}

bool storeSched(const fob::Schedule& s) {
  Preferences p;
  p.begin("bridge", false);
  bool ok = p.putBytes("sched", &s, sizeof s) == sizeof s;
  p.end();
  if (ok) {
    sched = s;
    schedLoaded = true;
  }
  return ok;
}

// A new schedule from truckd: entries start fresh.
bool saveSched(const fob::Schedule& s) {
  if (!storeSched(s)) return false;
  for (uint32_t& d : ranDay) d = 0;
  return true;
}

// One line for truckd: now when the Pi is up, else kept for later.
void logAction(bool piUp, const char* line) {
  Serial.println(line);
  if (piUp) {
    sendLine(line);
    return;
  }
  if (nLog == 4) {  // full: drop the oldest
    memmove(logq[0], logq[1], 3 * sizeof logq[0]);
    nLog = 3;
  }
  snprintf(logq[nLog++], sizeof logq[0], "%s", line);
}

void flushLog() {
  for (int i = 0; i < nLog; i++) sendLine(logq[i]);
  nLog = 0;
}

bool homeInRange();

// Presses the fob for one action, after the start rules. Returns what
// happened in plain words and logs it. via: app, ble, schedule.
const char* runAction(uint8_t action, const char* via, bool piUp) {
  static char msg[96];
  const char* refused = nullptr;
  bool scheduled = !strcmp(via, "schedule");
  struct tm lt;
  bool haveTime = localNow(lt);
  if (haveTime && startsDay != fob::ymd(lt)) {
    startsDay = fob::ymd(lt);
    startsToday = 0;
  }
  if (!fobWired()) {
    refused = "no fob is wired to the bridge";
  } else if (action == fob::kStart) {
    fob::Guard g;
    g.ignitionOn = ignitionOn();
    g.scheduled = scheduled;
    g.homeOutside = BRIDGE_HOME_IS_OUTSIDE;
    g.atHome = scheduled && !g.homeOutside && homeInRange();
    g.lastStart = lastStart;
    g.startsToday = startsToday;
    refused = fob::refuseStart(g, nowS());
  }
  if (!refused) {
    static const int pins[3] = {BRIDGE_FOB_LOCK_PIN, BRIDGE_FOB_UNLOCK_PIN, BRIDGE_FOB_START_PIN};
    fob::Press ps[3];
    int n = fob::presses(action, ps);
    for (int i = 0; i < n; i++) {
      if (i) delay(fob::kGapMs);
      digitalWrite(pins[ps[i].button], HIGH);  // lights the optocoupler: button held
      delay(ps[i].holdMs);
      digitalWrite(pins[ps[i].button], LOW);
    }
    if (action == fob::kStart) {
      lastStart = nowS();
      if (scheduled) startsToday++;
      // The truck is running: turn the Pi on so truckd logs it at once and
      // watches the run (it asks to shut down again with "done").
      if (!piUp) piOn(scheduled ? Why::Fob : Why::Start);
    }
    snprintf(msg, sizeof msg, "ok: %s done", fob::actionName(action));
  } else {
    snprintf(msg, sizeof msg, "refused: %s", refused);
  }
  char line[120];
  snprintf(line, sizeof line, "{\"m\":\"bridge\",\"t\":\"fob\",\"a\":\"%s\",\"via\":\"%s\",\"ok\":%d,\"msg\":\"%s\",\"ts\":%lld}",
           fob::actionName(action), via, refused ? 0 : 1, refused ? refused : "done", (long long)nowS());
  logAction(piUp, line);
  return msg;
}

// Runs a schedule entry that's due. Returns seconds until the next one, or 0.
uint32_t checkSchedule(bool piUp) {
  loadSched();
  struct tm lt;
  if (!sched.n || !localNow(lt)) return 0;
  int i = fob::dueEntry(sched, lt, ranDay);
  if (i >= 0) {
    ranDay[i] = fob::ymd(lt);
    if (fob::dayOff(sched, lt, nowS())) {
      Serial.println("fob: day off; skipping the scheduled action");
    } else if (sched.skipNext) {
      sched.skipNext = false;
      storeSched(sched);
      char line[100];
      snprintf(line, sizeof line, "{\"m\":\"bridge\",\"t\":\"fob\",\"a\":\"%s\",\"via\":\"schedule\",\"ok\":0,\"msg\":\"skipped (skip next)\"}",
               fob::actionName(sched.e[i].action));
      logAction(piUp, line);
    } else {
      runAction(sched.e[i].action, "schedule", piUp);
    }
    localNow(lt);
  }
  return fob::secondsToNext(sched, lt);
}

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

bool sigOk(const char* what, const char* nonce, long long exp, const char* sigHex) {
  uint8_t key[32], mac[32];
  if (!hexKey(key) || strlen(sigHex) != 64) return false;
  char msg[96];
  int n = snprintf(msg, sizeof msg, "%s|%s|%lld", what, nonce, exp);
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

// Checks a signed request: "remote_start" (pressed by the BLE loop, since
// pressing takes seconds) or "emergency" (emergency mode on, no Pi needed).
// Both sign "<c>|<nonce>|<exp>" with the start key.
bool bleEmergency = false;  // the request just taken was "emergency"
const char* takeStart(const char* json, size_t len) {
  JsonDocument doc;
  if (deserializeJson(doc, json, len)) return "refused: not JSON";
  const char* c = doc["c"] | "";
  bool emerg = !strcmp(c, "emergency");
  if (strcmp(c, "remote_start") && !emerg) return "refused: only remote_start or emergency";
  const char* nonce = doc["nonce"] | "";
  const char* sig = doc["sig"] | "";
  long long exp = doc["exp"] | 0LL;
  size_t nl = strlen(nonce);
  if (nl < 16 || nl > 40) return "refused: nonce must be 16-40 characters";
  for (const char* p = nonce; *p; p++)
    if (!isalnum((unsigned char)*p) && *p != '-' && *p != '_') return "refused: nonce has odd characters";
  if (!sigOk(c, nonce, exp, sig)) return "refused: bad signature";
  if (clockSet) {
    int64_t now = nowS();
    if (exp < now) return "refused: expired; check the phone's clock";
    if (exp > now + kExpAheadS) return "refused: exp too far ahead";
  }
  uint32_t f = fnv(nonce);
  for (uint32_t u : usedNonces)
    if (u == f) return "refused: already used";
  if (emerg) {
    usedNonces[usedAt++ % 8] = f;
    bleEmergency = true;
    return "ok";
  }
  if (nowS() - lastBleWake < 60) return "busy: wait a minute between starts";
  usedNonces[usedAt++ % 8] = f;
  lastBleWake = nowS();
  bleEmergency = false;
  return "ok";
}

volatile bool bleClient = false, bleWantStart = false;
bool blePiUp = false;  // bridge mode: log to truckd at once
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
    // A good request answers once the fob is pressed (or the start rules
    // refuse it), so the phone's first answer is the real one.
    if (!strncmp(answer, "ok", 2) && bleEmergency) {
      bleEmergency = false;
      setEmergency(true, 3, 30, 2, "ble");
      statusChr->setValue("ok: emergency mode on");
      statusChr->notify();
      return;
    }
    if (!strncmp(answer, "ok", 2)) {
      bleWantStart = true;
      return;
    }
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
  statusChr->setValue(fobWired() ? "ready" : "refused: no fob is wired to the bridge");
  svc->start();
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  adv->addServiceUUID(kSvcUuid);
  adv->setMinInterval(160);  // 100 ms: found quickly in a short window
  adv->setMaxInterval(240);
  adv->start();
  uint32_t t0 = millis();
  while (millis() - t0 < BRIDGE_BLE_LISTEN_MS || (bleClient && millis() - t0 < 30000)) {
    if (bleWantStart) {
      bleWantStart = false;
      delay(300);  // let the notify go out first
      const char* r = runAction(fob::kStart, "ble", blePiUp);
      statusChr->setValue(r);
      statusChr->notify();
      delay(300);
    }
    delay(20);
  }
  NimBLEDevice::deinit(true);
}

// ---------- scan mode ----------
// Looks for a home Wi-Fi name. In bridge mode it puts ESP-NOW's channel back.
bool homeInRange() {
  static const char* const homes[] = BRIDGE_HOME_SSIDS;
  WiFi.mode(WIFI_STA);
  int n = WiFi.scanNetworks(false, true);
  bool found = false;
  for (int i = 0; i < n && !found; i++)
    for (const char* h : homes)
      if (*h && WiFi.SSID(i) == h) found = true;
  WiFi.scanDelete();
  esp_wifi_set_channel(BRIDGE_CHANNEL, WIFI_SECOND_CHAN_NONE);
  return found;
}

void scanMode() {
  if (bleOn()) bleWindow();
  uint32_t nextFob = checkSchedule(false);

  int64_t now = nowS();
  if (ignitionOn()) {
    piOn(Why::Acc);  // the key powers it anyway; hold it for the shutdown after
    emergencyCharging("ignition on");
  }
  // Turned on but it never came up (no awake pin): turn it off again.
  if (powerOn && !ignitionOn() && now - powerOnAt > kBootTimeoutS) piOff("it didn't come up in 5 min");
  bool floorHit = batteryLow();
  // In emergency mode only the emergency check-ins wake the Pi.
  bool low = floorHit || emergOn;
  if (floorHit && needSync) Serial.println("scan: reserve battery low; no sync wakes until it charges");
  uint32_t nextEmerg = 0;
  if (emergOn && !floorHit) {
    if (!powerOn && now >= nextEmergAt) {
      Serial.println("emergency: check-in; turning the Pi on");
      piOn(Why::Emergency);
      nextEmergAt = now + (int64_t)emergEveryMin * 60;
    }
    nextEmerg = nextEmergAt > now ? (uint32_t)(nextEmergAt - now) : 1;
  } else if (emergOn && floorHit) {
    Serial.println("emergency: at the floor; no more check-ins");
  }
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
        if (homeInRange()) {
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
  uint32_t next = needSync ? (nextWifi ? nextWifi : 1) : 0;
  if (nextFob && (!next || nextFob < next)) next = nextFob;
  if (nextEmerg && (!next || nextEmerg < next)) next = nextEmerg;
  if (powerOn) {
    // Check back when the boot timeout runs out (the awake pin wakes it sooner).
    int64_t left = powerOnAt + kBootTimeoutS + 1 - now;
    uint32_t l = left < 1 ? 1 : (uint32_t)left;
    if (!next || l < next) next = l;
  }
  if (next) sleepNow(true, next);
  Serial.println("scan: nothing waiting; sleeping until the Pi turns on");
  sleepNow(false, 0);
}

// ---------- firmware updates from truckd (A.T.L.A.S docs/updates.md) ----------
// UART only. truckd sends {"m":"bridge","t":"ota","size":N,"sha":"<64 hex>"}
// then {"m":"bridge","t":"otad","o":offset,"d":"<base64, <=128 bytes>"} one at a
// time; each gets {"m":"bridge","t":"ota","ok":1,"next":<bytes so far>}. The
// image goes to the spare OTA slot; only when every byte is in and the
// SHA-256 matches does the bridge switch to it and restart. A wrong offset
// just answers "next" again, so truckd can resend after a lost line.
struct Ota {
  bool on;
  size_t size, got;
  uint8_t want[32];
  uint32_t lastMs;
  mbedtls_sha256_context sha;
} ota = {};
constexpr uint32_t kOtaIdleMs = 30000;

void otaAnswer(bool ok, const char* err, size_t next, bool done) {
  char out[128];
  if (ok)
    snprintf(out, sizeof out, "{\"m\":\"bridge\",\"t\":\"ota\",\"ok\":1,\"next\":%u%s}", (unsigned)next, done ? ",\"done\":1" : "");
  else
    snprintf(out, sizeof out, "{\"m\":\"bridge\",\"t\":\"ota\",\"ok\":0,\"err\":\"%s\"}", err);
  sendLine(out);
}

void otaStop() {
  if (!ota.on) return;
  Update.abort();
  mbedtls_sha256_free(&ota.sha);
  ota.on = false;
}

void otaFail(const char* err) {
  otaStop();
  Serial.printf("ota: %s; the old firmware keeps running\n", err);
  otaAnswer(false, err, 0, false);
}

void otaStart(JsonDocument& doc) {
  otaStop();
  size_t size = doc["size"] | 0;
  const char* sha = doc["sha"] | "";
  if (!size || !isHexKey(sha)) return otaFail("need size and a 64-hex sha");
  for (int i = 0; i < 32; i++) {
    char h[3] = {sha[i * 2], sha[i * 2 + 1], 0};
    ota.want[i] = (uint8_t)strtoul(h, nullptr, 16);
  }
  if (!Update.begin(size, U_FLASH)) return otaFail("no room for that image in the spare slot");
  mbedtls_sha256_init(&ota.sha);
  mbedtls_sha256_starts(&ota.sha, 0);
  ota.on = true;
  ota.size = size;
  ota.got = 0;
  ota.lastMs = millis();
  Serial.printf("ota: taking %u bytes (%s)\n", (unsigned)size, (const char*)(doc["v"] | "?"));
  otaAnswer(true, nullptr, 0, false);
}

void otaData(JsonDocument& doc) {
  if (!ota.on) return otaFail("no update started");
  size_t off = doc["o"] | (size_t)-1;
  if (off != ota.got) return otaAnswer(true, nullptr, ota.got, false);
  const char* d = doc["d"] | "";
  uint8_t buf[192];
  size_t n = 0;
  if (mbedtls_base64_decode(buf, sizeof buf, &n, (const uint8_t*)d, strlen(d)) != 0 || n == 0) return otaFail("bad data");
  if (ota.got + n > ota.size) return otaFail("more data than the size");
  if (Update.write(buf, n) != n) return otaFail("couldn't write the flash");
  mbedtls_sha256_update(&ota.sha, buf, n);
  ota.got += n;
  ota.lastMs = millis();
  if (ota.got < ota.size) return otaAnswer(true, nullptr, ota.got, false);
  uint8_t sum[32];
  mbedtls_sha256_finish(&ota.sha, sum);
  if (memcmp(sum, ota.want, 32) != 0) return otaFail("sha doesn't match");
  mbedtls_sha256_free(&ota.sha);
  ota.on = false;
  if (!Update.end(true)) return otaFail("the new image didn't check out");
  otaAnswer(true, nullptr, ota.got, true);
  Serial.println("ota: new firmware in; restarting");
  uart.flush();
  delay(200);
  ESP.restart();
}

// ---------- bridge mode ----------
void handleOwn(JsonDocument& doc) {
  const char* t = doc["t"] | "";
  if (!strcmp(t, "ping")) {
    char out[96];
    snprintf(out, sizeof out, "{\"m\":\"bridge\",\"t\":\"pong\",\"mac\":\"%s\",\"dash\":%s}", WiFi.macAddress().c_str(), haveDash ? "true" : "false");
    sendLine(out);
  } else if (!strcmp(t, "ota")) {
    otaStart(doc);
  } else if (!strcmp(t, "otad")) {
    otaData(doc);
  } else if (!strcmp(t, "key")) {
    // A new start key from truckd (POST /api/start-key/rotate). Only over the
    // UART, the wire from the Pi: never over ESP-NOW or Bluetooth.
    bool ok = setStartKey(doc["k"] | "");
    sendLine(ok ? "{\"m\":\"bridge\",\"t\":\"key\",\"ok\":1}" : "{\"m\":\"bridge\",\"t\":\"key\",\"ok\":0,\"err\":\"need 64 hex characters\"}");
  } else if (!strcmp(t, "need")) {
    needSync = (doc["sync"] | 1) != 0;
    if (!needSync) wakesTried = 0;
  } else if (!strcmp(t, "fob")) {
    // Press now, from truckd (the owner already checked there). UART only.
    uint8_t a = fob::actionFrom(doc["a"] | "");
    if (a == fob::kNone) sendLine("{\"m\":\"bridge\",\"t\":\"fob\",\"ok\":0,\"msg\":\"unknown action\"}");
    else runAction(a, "app", true);
  } else if (!strcmp(t, "sched")) {
    // {"e":[[days,minute,"start"],...],"skip":0|1,"until":unix,"off":[yyyymmdd,...]}
    fob::Schedule s;
    bool ok = true;
    for (JsonArrayConst e : doc["e"].as<JsonArrayConst>()) {
      if (s.n == fob::kMaxEntries) {
        ok = false;
        break;
      }
      fob::Entry en = {(uint8_t)(e[0] | 0), (uint16_t)(e[1] | 9999), fob::actionFrom(e[2] | "")};
      if (!fob::validEntry(en)) {
        ok = false;
        break;
      }
      s.e[s.n++] = en;
    }
    s.skipNext = (doc["skip"] | 0) != 0;
    s.pauseUntil = doc["until"] | 0LL;
    int k = 0;
    for (uint32_t d : doc["off"].as<JsonArrayConst>())
      if (k < fob::kMaxSkipDays) s.skipDays[k++] = d;
    ok = ok && saveSched(s);
    char out[80];
    snprintf(out, sizeof out, "{\"m\":\"bridge\",\"t\":\"sched\",\"ok\":%d,\"n\":%d}", ok ? 1 : 0, ok ? s.n : 0);
    sendLine(out);
  }
}

void fromPi(char* line, size_t len) {
  if (len == 0 || line[0] != '{') return;
  JsonDocument doc;
  if (deserializeJson(doc, line, len)) return;
  const char* m = doc["m"] | "";
  long long ts = doc["ts"] | 0LL;
  if (ts > 1700000000LL) setClock(ts);
  if (!strcmp(m, "bridge")) {
    handleOwn(doc);
    return;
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
  if (!strcmp(t, "emerg")) {
    setEmergency((doc["on"] | 0) != 0, doc["floor"] | 3, doc["every_min"] | 30, doc["awake_min"] | 2, "truckd");
    char ack[96];
    snprintf(ack, sizeof ack, "{\"m\":\"bridge\",\"t\":\"emerg\",\"on\":%d,\"floor\":%d,\"every_min\":%d}", emergOn ? 1 : 0,
             emergFloor, emergEveryMin);
    sendLine(ack);
  }
  if (!strcmp(t, "pwr")) {
    if ((doc["chg"] | 0) != 0) emergencyCharging("charging");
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
  piOn(ignitionOn() ? Why::Acc : powerWhy == Why::None ? Why::Unknown : powerWhy);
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
  Serial.printf("bridge: MAC %s, channel %d, DASH %s\n", WiFi.macAddress().c_str(), BRIDGE_CHANNEL, haveDash ? BRIDGE_DASH_MAC : "any (broadcast)");
  char hi[96];
  snprintf(hi, sizeof hi, "{\"m\":\"bridge\",\"t\":\"hi\",\"mac\":\"%s\"}", WiFi.macAddress().c_str());
  sendLine(hi);
  // What the fob did while the Pi was off.
  flushLog();
  uint32_t lastSchedMs = 0;

  char line[512];
  size_t n = 0;
  uint32_t lowSince = 0;
  uint32_t upAt = millis(), accOffAt = 0, offAskedAt = 0;
  const char* offWhy = "";
  bool hadAcc = ignitionOn(), alerted = false;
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
      sendLine(s.data);
    }
    // The schedule runs with the Pi on too (parked, syncing).
    if (millis() - lastSchedMs > 20000) {
      lastSchedMs = millis();
      checkSchedule(true);
    }
    // When to ask truckd to shut down.
    uint32_t now = millis();
    bool acc = ignitionOn() || piIgn;
    if (acc) {
      hadAcc = true;
      accOffAt = 0;
      if (offAskedAt) Serial.println("power: ignition on again; the off request no longer stands");
      offAskedAt = 0;
      alerted = false;
      powerWhy = Why::Acc;
      emergencyCharging("ignition on");
    } else if (ota.on) {
      // Never ask for a shutdown in the middle of a firmware update.
      if (millis() - ota.lastMs > kOtaIdleMs) otaFail("truckd stopped sending");
    } else if (!offAskedAt) {
      if (hadAcc && !accOffAt) accOffAt = now | 1;
      if (batteryLow()) offWhy = "lowbatt";
      else if (accOffAt && now - accOffAt >= kAccGraceMs) offWhy = "acc";
      // A wake the bridge made (not the key, not unknown) is done after its
      // sync, or after BRIDGE_AWAKE_MAX_MIN.
      else if (!hadAcc && (powerWhy == Why::Home || powerWhy == Why::Lte || powerWhy == Why::Start || powerWhy == Why::Fob) &&
               ((syncEnded && (powerWhy == Why::Home || powerWhy == Why::Lte)) ||
                now - upAt >= (uint32_t)BRIDGE_AWAKE_MAX_MIN * 60000UL))
        offWhy = "done";
      // An emergency check-in is short: long enough to send and be reached.
      else if (!hadAcc && powerWhy == Why::Emergency && now - upAt >= (uint32_t)emergAwakeMin * 60000UL)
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
        otaStop();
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
#if !CONFIG_IDF_TARGET_ESP32C3
  rtc_gpio_deinit((gpio_num_t)BRIDGE_AWAKE_PIN);  // hand the pin back from deep sleep's RTC wake
#endif
  pinMode(BRIDGE_AWAKE_PIN, INPUT_PULLDOWN);
  delay(5);
  // Keep the power as it was across deep sleep and resets (RTC memory). A
  // reset while the Pi runs must not cut it: the awake pin says it's up.
  if (digitalRead(BRIDGE_AWAKE_PIN) == HIGH) powerOn = true;
  applyPower();
  if (fobWired()) {
    for (int pin : {BRIDGE_FOB_LOCK_PIN, BRIDGE_FOB_UNLOCK_PIN, BRIDGE_FOB_START_PIN}) {
      digitalWrite(pin, LOW);
      pinMode(pin, OUTPUT);  // low: optocoupler dark, button not pressed
    }
  }
#if BRIDGE_ACC_PIN >= 0
  pinMode(BRIDGE_ACC_PIN, INPUT_PULLUP);
#endif
  setenv("TZ", BRIDGE_TZ, 1);
  tzset();
  if (rtcChipRead()) clockSet = true;  // the DS3231 beats the ESP's own drifting clock
#if BRIDGE_BUTTON_PIN >= 0
#if !CONFIG_IDF_TARGET_ESP32C3
  rtc_gpio_deinit((gpio_num_t)BRIDGE_BUTTON_PIN);
#endif
  pinMode(BRIDGE_BUTTON_PIN, INPUT_PULLUP);
  delay(5);
  if (digitalRead(BRIDGE_BUTTON_PIN) == LOW) {
    // Held 10 s: emergency mode on. Shorter presses belong to the Pi.
    uint32_t t0 = millis();
    while (digitalRead(BRIDGE_BUTTON_PIN) == LOW && millis() - t0 < 10000) delay(20);
    if (millis() - t0 >= 10000) {
      setEmergency(true, 3, 30, 2, "button");
      while (digitalRead(BRIDGE_BUTTON_PIN) == LOW) delay(20);  // wait for the release
    }
  }
#endif
  delay(20);
  if (digitalRead(BRIDGE_AWAKE_PIN) == HIGH) bridgeMode();
  else scanMode();
}

void loop() {}
