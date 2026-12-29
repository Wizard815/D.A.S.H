#include "screens.h"

#include <ArduinoJson.h>
#include <stdio.h>
#include <string.h>

#include "report.h"

namespace dash {

namespace {
const char* const kMods[] = {"atlas", "titan", "faith"};
}

ScreenMsg parseScreenFrame(const char* json, size_t len, uint8_t& pct) {
  char m[12], t[12];
  if (!peekFrame(json, len, m, sizeof m, t, sizeof t)) return ScreenMsg::None;
  if (strcmp(m, "watch") && strcmp(m, "screen")) return ScreenMsg::None;
  if (!strcmp(t, "req")) return ScreenMsg::Req;
  if (strcmp(t, "bat")) return ScreenMsg::None;
  JsonDocument doc;
  if (deserializeJson(doc, json, len) || !doc["pct"].is<int>()) return ScreenMsg::None;
  int v = doc["pct"].as<int>();
  if (v < 0 || v > 100) return ScreenMsg::None;
  pct = (uint8_t)v;
  return ScreenMsg::Bat;
}

void ScreenFeed::summary(const char* mod, const char* text) {
  if (!mod) return;
  for (int i = 0; i < kSums; i++) {
    if (strcmp(mod, kMods[i])) continue;
    char cut[sizeof sum_[i]];
    snprintf(cut, sizeof cut, "%s", text ? text : "");
    if (!strcmp(cut, sum_[i])) return;
    memcpy(sum_[i], cut, sizeof cut);
    rev_[i] = *cut ? ++serial_ : 0;
    return;
  }
}

void ScreenFeed::alert(const char* json, size_t len, bool open) {
  if (!json || !len || len > kFrameMax) return;
  memcpy(alert_, json, len);
  alertLen_ = len;
  alertOpen_ = open;
  rev_[kAlert] = ++serial_;
}

void ScreenFeed::battery(uint32_t mv, uint8_t pct) {
  bool changed = !rev_[kBat] || pct != pct_;
  mv_ = mv;
  pct_ = pct;
  if (changed) rev_[kBat] = ++serial_;
}

void ScreenFeed::refresh(int screen) {
  if (screen < 0 || screen >= kScreens) return;
  for (int i = 0; i < kItems; i++) sent_[screen][i] = Sent();
  // A cleared alert isn't news to a screen that just woke.
  if (!alertOpen_) sent_[screen][kAlert].rev = rev_[kAlert];
}

size_t ScreenFeed::next(int screen, uint32_t now, uint32_t ts, char* buf, size_t n) {
  if (screen < 0 || screen >= kScreens || !buf || !n) return 0;
  // Alerts first, and with no gap.
  static const int kOrder[kItems] = {kAlert, 0, 1, 2, kBat};
  for (int i : kOrder) {
    Sent& s = sent_[screen][i];
    if (!rev_[i] || s.rev == rev_[i]) continue;
    if (i != kAlert && s.any && now - s.at < kMinGapMs) continue;
    size_t len = 0;
    if (i == kAlert) {
      if (alertLen_ < n) {
        memcpy(buf, alert_, alertLen_);
        buf[alertLen_] = 0;
        len = alertLen_;
      }
    } else if (i == kBat) {
      len = batteryFrame(mv_, pct_, ts, buf, n);
    } else {
      len = summaryFrame(kMods[i], sum_[i], ts, buf, n);
    }
    if (!len) continue;
    s.rev = rev_[i];
    s.at = now;
    s.any = true;
    return len;
  }
  return 0;
}

}  // namespace dash
