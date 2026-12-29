#include "screens_mod.h"

#if DASH_MOD_SCREENS
#include <Arduino.h>
#include <WiFi.h>
#include <string.h>
#include <time.h>

#include "atlas.h"
#include "battery.h"
#include "config.h"
#include "espnow_bus.h"
#include "gfx.h"
#include "hw.h"
#include "net.h"
#include "report.h"

using namespace gfx;

namespace {
constexpr int kN = dash::ScreenFeed::kScreens;
constexpr uint32_t kLiveMs = 150000;   // the watch says its battery once a minute
constexpr uint32_t kReqGapMs = 2000;   // a chatty screen can't make DASH flood
const char* const kNames[kN] = {"Watch", "Truck screen"};
const char* const kMacs[kN] = {DASH_WATCH_PEER_MAC, DASH_SCREEN_PEER_MAC};
const char* const kOffOn[] = {"Off", "On"};

struct Peer {
  uint8_t mac[6] = {};
  bool set = false, heard = false;
  uint32_t at = 0, reqAt = 0;
  int pct = -1;
};
Peer peers[kN];
dash::ScreenFeed feed;
bool sendFaith = false;
char faithLine[96] = "";  // kept while the setting is off, so turning it on sends it

uint32_t unixNow() { return net::timeValid() ? (uint32_t)time(nullptr) : 0; }
}  // namespace

namespace screens {

void summary(const char* mod, const char* text) {
  if (mod && !strcmp(mod, "faith")) {
    snprintf(faithLine, sizeof faithLine, "%s", text ? text : "");
    if (!sendFaith) return;
  }
  feed.summary(mod, text);
}

void atlasAlert(const char* json, size_t len, const dash::AtlasState& s) {
  if (json && len && len <= dash::kFrameMax) {
    feed.alert(json, len, s.alertLvl != 0);
    return;
  }
  char f[dash::kFrameMax + 1];
  size_t n = dash::atlasAlertFrame(s, unixNow(), f, sizeof f);
  if (n) feed.alert(f, n, s.alertLvl != 0);
}

bool take(const uint8_t from[6], const char* json, size_t len, uint32_t now) {
  for (int i = 0; i < kN; i++) {
    Peer& p = peers[i];
    if (!p.set || memcmp(p.mac, from, 6)) continue;
    uint8_t pct = 0;
    dash::ScreenMsg m = dash::parseScreenFrame(json, len, pct);
    if (m == dash::ScreenMsg::None) return true;  // from a screen, but not for anyone
    p.heard = true;
    p.at = now;
    if (m == dash::ScreenMsg::Bat) p.pct = pct;
    if (m == dash::ScreenMsg::Req && (!p.reqAt || now - p.reqAt >= kReqGapMs)) {
      p.reqAt = now ? now : 1;
      feed.refresh(i);
    }
    return true;
  }
  return false;
}

}  // namespace screens

ScreensMod::ScreensMod() : faith_{"faith", "FAITH line", kOffOn, 2, 0} {}

void ScreensMod::begin() {
  configError_ = false;
  sendFaith = faith_.value == 1;
  if (!*DASH_WATCH_PEER_MAC && !*DASH_SCREEN_PEER_MAC) {
    enabled = false;  // no screen in secrets.h: nothing to show
    return;
  }
  bool up = espnow::begin(DASH_ESPNOW_KEY);
  for (int i = 0; i < kN; i++) {
    if (!*kMacs[i]) continue;
    peers[i].set = up && espnow::parseMac(kMacs[i], peers[i].mac) && espnow::addScreenPeer(kMacs[i]);
    if (!peers[i].set) configError_ = true;
  }
  snprintf(detail_, sizeof detail_, "%s", configError_ ? "check the screen MACs in secrets.h" : "sending");
}

void ScreensMod::settingChanged(int) {
  sendFaith = faith_.value == 1;
  feed.summary("faith", sendFaith ? faithLine : "");
}

void ScreensMod::loop(uint32_t now, bool) {
  if (now - lastBat_ >= 1000) {
    lastBat_ = now;
    uint32_t mv = hw::batteryMv();
    feed.battery(mv, dash::batteryPercent(mv));
  }
  char f[dash::kFrameMax + 1];
  for (int i = 0; i < kN; i++) {
    if (!peers[i].set) continue;
    size_t n = feed.next(i, now, unixNow(), f, sizeof f);
    if (n) espnow::send(peers[i].mac, f, n);
  }
}

bool ScreensMod::live(int i, uint32_t now) const { return peers[i].heard && now - peers[i].at < kLiveMs; }

dash::LinkState ScreensMod::state() const {
  if (configError_) return dash::LinkState::Error;
  uint32_t now = millis();
  for (int i = 0; i < kN; i++)
    if (live(i, now)) return dash::LinkState::Up;
  return dash::LinkState::Waiting;
}

void ScreensMod::words(int i, uint32_t now, char* out, size_t n) const {
  const Peer& p = peers[i];
  if (!*kMacs[i]) snprintf(out, n, "not set up");
  else if (!p.set) snprintf(out, n, "bad MAC in secrets.h");
  else if (!p.heard) snprintf(out, n, "not heard yet");
  else {
    uint32_t s = (now - p.at) / 1000;
    int o = s < 90 ? snprintf(out, n, "heard %u s ago", (unsigned)s) : snprintf(out, n, "heard %u min ago", (unsigned)(s / 60));
    if (p.pct >= 0 && o > 0 && (size_t)o < n) snprintf(out + o, n - o, ", battery %d%%", p.pct);
  }
}

bool ScreensMod::homeCard(dash::HomeCard& c, uint32_t now) const {
  snprintf(c.title, sizeof c.title, "Screens");
  int i = *DASH_WATCH_PEER_MAC ? 0 : 1;
  char w[40];
  words(i, now, w, sizeof w);
  snprintf(c.line, sizeof c.line, "%s: %s", kNames[i], w);
  c.attention = configError_;
  return true;
}

bool ScreensMod::dirty(uint32_t now) { return now - drawnAt_ >= 5000; }

void ScreensMod::draw(uint32_t now, bool) {
  drawnAt_ = now;
  clearContent();
  heading("Screens");
  int y = kTop + 56;
  char w[56];
  for (int i = 0; i < kN; i++) {
    tft.fillRoundRect(12, y, W - 24, 58, 8, CARD);
    textOn(kNames[i], 24, y + 8, 4, TEXT, CARD);
    words(i, now, w, sizeof w);
    textOn(w, 24, y + 38, 2, live(i, now) ? GOOD : MUTED, CARD);
    y += 68;
  }
  // What a screen's own config needs to reach DASH.
  snprintf(w, sizeof w, "DASH MAC %s", WiFi.macAddress().c_str());
  text(w, 16, y + 8, 2, MUTED);
  snprintf(w, sizeof w, "Wi-Fi channel %d", (int)WiFi.channel());
  text(w, 16, y + 30, 2, MUTED);
  wrap("A screen hears DASH only on the same channel.", 16, y + 56, W - 32, 2, MUTED, BG, 2);
}

#endif  // DASH_MOD_SCREENS
