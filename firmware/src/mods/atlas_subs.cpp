#include "atlas_subs.h"

#include <math.h>

#include "ble_reports.h"
#include "config.h"
#include "gfx.h"

using namespace gfx;

// ---------- shared ----------
void AtlasSubMod::loop(uint32_t now, bool) {
  AtlasMod* a = AtlasMod::get();
  bool live = a && a->live(now);
  if (!heard()) snprintf(detail_, sizeof detail_, "%s", live ? "Atlas hasn't sent this yet" : "waiting for Atlas");
  else snprintf(detail_, sizeof detail_, "%s", live ? "live from Atlas" : "last known (Atlas asleep)");
}

dash::LinkState AtlasSubMod::state() const {
  AtlasMod* a = AtlasMod::get();
  return heard() && a && a->live(millis()) ? dash::LinkState::Up : dash::LinkState::Waiting;
}

namespace {
constexpr int kY0 = kTop + 52;

// A card with a title, a tag in words on the right ("In use"), two lines and
// an optional bar (pct 0-100, NAN for none).
void infoCard(int y, int h, const char* title, const char* tag, uint16_t tagFg, const char* l1, const char* l2, float pct, bool outline) {
  tft.fillRoundRect(12, y, W - 24, h, 10, CARD);
  if (outline) tft.drawRoundRect(12, y, W - 24, h, 10, GOLD);
  textOn(title, 24, y + 8, 4, TEXT, CARD);
  if (*tag) textOn(tag, W - 24, y + 12, 2, tagFg, CARD, TR_DATUM);
  char cut[72];
  fit(cut, sizeof cut, l1, 2, W - 48);
  textOn(cut, 24, y + 38, 2, TEXT, CARD);
  if (*l2) {
    fit(cut, sizeof cut, l2, 2, W - 48);
    textOn(cut, 24, y + 58, 2, MUTED, CARD);
  }
  if (!isnan(pct)) {
    int bw = W - 48, by = y + h - 14;
    int fw = (int)(bw * (pct < 0 ? 0 : pct > 100 ? 100 : pct) / 100);
    tft.fillRoundRect(24, by, bw, 6, 3, BG);
    tft.fillRoundRect(24, by, fw, 6, 3, pct <= 15 ? BAD : pct <= 30 ? GOLD : GOOD);
  }
}

void fmtV(char* b, size_t n, float v) {
  if (isnan(v)) snprintf(b, n, "-- V");
  else snprintf(b, n, "%.1f V", v);
}
}  // namespace

// ---------- Power ----------
bool PowerMod::atlasFrame(const char* t, const char* json, size_t len, uint32_t now) {
  if (strcmp(t, "power")) return false;
  if (dash::parsePowerSys(json, len, now, p_)) {
    rev_++;
    heardNow(now);
    if (len <= dash::kFrameMax && now - lastBle_ >= 10000) {
      lastBle_ = now;
      ble_reports::frame(json, len);  // to the phone at most every 10 s
    }
  }
  return true;
}

bool PowerMod::homeCard(dash::HomeCard& c, uint32_t) const {
  if (!p_.have) return false;
  snprintf(c.title, sizeof c.title, "Power");
  dash::powerSummary(p_, c.line, sizeof c.line, &c.attention);
  return true;
}

void PowerMod::opened() {
  open_ = true;
  drawnRev_ = UINT32_MAX;
  if (AtlasMod::get()) AtlasMod::get()->askAgain();
}

bool PowerMod::dirty(uint32_t) { return rev_ != drawnRev_; }

void PowerMod::draw(uint32_t, bool full) {
  drawnRev_ = rev_;
  clearContent();
  heading("Power");
  if (!p_.have) {
    wrap("Atlas hasn't said what it runs on yet. It sends this every 10 s while it's on.", 16, kY0 + 8, W - 32, 2, MUTED, BG, 4);
    return;
  }
  const char* src = p_.src;
  uint16_t fg = !strcmp(src, "reserve") || p_.warn >= 3 || p_.em ? BAD : p_.warn >= 2 ? GOLD : GOOD;
  char cut[64];
  if (p_.em) {
    // Emergency mode: Atlas wakes briefly on the reserve below the usual shutdown.
    char line[64];
    dash::powerSummary(p_, line, sizeof line, nullptr);
    fit(cut, sizeof cut, line, 2, W - 32);
  } else {
    fit(cut, sizeof cut, dash::powerSourceWords(src), 2, W - 32);
  }
  text(cut, 16, kY0, 2, fg);
  int y = kY0 + 24, h = 92;
  char a[72], b[72], v[12];
  // House: the external battery or power station.
  if (dash::houseConnected(p_)) {
    fmtV(v, sizeof v, p_.hv);
    if (!isnan(p_.hsoc)) snprintf(a, sizeof a, "%d%%, %s", (int)lroundf(p_.hsoc), v);
    else snprintf(a, sizeof a, "%s", v);
    int w = 0;
    b[0] = 0;
    if (!isnan(p_.hin)) w += snprintf(b + w, sizeof b - w, "In %d W", (int)lroundf(p_.hin));
    if (!isnan(p_.hout)) w += snprintf(b + w, sizeof b - w, "%sout %d W", w ? ", " : "Out ", (int)lroundf(p_.hout));
    if (!isnan(p_.hh) && p_.hh > 0) snprintf(b + w, sizeof b - w, "%s%d h left", w ? ", " : "", (int)lroundf(p_.hh));
  } else {
    snprintf(a, sizeof a, "Not connected");
    snprintf(b, sizeof b, "Plug in a 12 V battery or a power station");
  }
  char title[24];
  snprintf(title, sizeof title, "%s", *p_.hn ? p_.hn : "House");
  bool use = !strcmp(src, "house");
  infoCard(y, h, title, use ? "In use" : "", GOOD, a, b, p_.hsoc, use);
  y += h + 6;
  // Truck battery: only while the engine runs.
  fmtV(v, sizeof v, p_.tv);
  snprintf(a, sizeof a, "%s, engine %s", v, p_.run ? "running" : "off");
  use = !strcmp(src, "truck");
  infoCard(y, 70, "Truck", use ? "In use" : p_.run ? "" : "Not used", use ? GOOD : MUTED, a, "", NAN, use);
  y += 76;
  // Reserve: the small pack for shutting down and the last sync.
  fmtV(v, sizeof v, p_.rv);
  if (!isnan(p_.rsoc)) snprintf(a, sizeof a, "%d%%, %s", (int)lroundf(p_.rsoc), v);
  else snprintf(a, sizeof a, "%s", v);
  use = !strcmp(src, "reserve");
  infoCard(y, 76, "Reserve", use ? "In use" : "", BAD, a, "For shutting down and the last sync", p_.rsoc, use);
  (void)full;
}

// ---------- Water ----------
bool WaterMod::atlasFrame(const char* t, const char* json, size_t len, uint32_t now) {
  if (strcmp(t, "water")) return false;
  if (dash::parseWater(json, len, w_)) {
    heardNow(now);
    if (len <= dash::kFrameMax && now - lastBle_ >= 10000) {
      lastBle_ = now;
      ble_reports::frame(json, len);
    }
  }
  return true;
}

bool WaterMod::homeCard(dash::HomeCard& c, uint32_t) const {
  if (!w_.have) return false;
  AtlasMod* a = AtlasMod::get();
  snprintf(c.title, sizeof c.title, "Water");
  dash::waterSummary(w_, a ? a->unitsNow() : dash::Units::US, c.line, sizeof c.line, &c.attention);
  return true;
}

void WaterMod::opened() {
  open_ = true;
  drawnRev_ = UINT32_MAX;
  if (AtlasMod::get()) AtlasMod::get()->askAgain();
}

void WaterMod::draw(uint32_t, bool) {
  drawnRev_ = w_.rev;
  clearContent();
  heading("Water");
  if (!w_.have || !w_.n) {
    wrap("No tank heard yet. The water kit sends its level to Atlas every minute; see docs/mods/atlas-more.md, Water.", 16, kY0 + 8, W - 32, 2, MUTED, BG, 5);
    return;
  }
  AtlasMod* a = AtlasMod::get();
  dash::Units u = a ? a->unitsNow() : dash::Units::US;
  int h = w_.n <= 2 ? 120 : w_.n == 3 ? 92 : 70, y = kY0;
  for (int i = 0; i < w_.n; i++) {
    char amt[32], l2[48] = "";
    dash::tankAmount(w_, i, u, amt, sizeof amt);
    int k = 0;
    if (!isnan(w_.c[i])) {
      int t = u == dash::Units::US ? (int)lroundf(w_.c[i] * 9 / 5 + 32) : (int)lroundf(w_.c[i]);
      k += snprintf(l2 + k, sizeof l2 - k, "%d %s", t, u == dash::Units::US ? "F" : "C");
    }
    if (!isnan(w_.dl[i]) && w_.dl[i] > 0)
      snprintf(l2 + k, sizeof l2 - k, "%sabout %.0f day%s left", k ? ", " : "", w_.dl[i], lroundf(w_.dl[i]) == 1 ? "" : "s");
    const char* tag = w_.freezing(i) ? "May freeze" : w_.low(i) ? "Low" : "";
    infoCard(y, h - 6, w_.name[i], tag, BAD, amt, l2, w_.pct(i), *tag != 0);
    y += h;
  }
}

// ---------- Lights ----------
namespace {
constexpr int kLightCols = 2, kLightRows = 4, kLightH = 48, kLightGap = 6;
constexpr int kLightW = (W - 24 - kLightGap) / kLightCols;
constexpr int kLightY0 = kY0 + 4;
constexpr int kDimY = kLightY0 + kLightRows * (kLightH + kLightGap) + 2;
const int kDimSteps[] = {25, 50, 75, 100};

// truckd's {"error": "..."} in words, or a fallback.
void errWords(const String& body, int code, char* buf, size_t n) {
  int i = body.indexOf("\"error\":\"");
  if (code > 0 && i >= 0) {
    int j = body.indexOf('"', i + 9);
    snprintf(buf, n, "%.60s", body.substring(i + 9, j < 0 ? body.length() : j).c_str());
  } else if (code == 401 || code == 403) {
    snprintf(buf, n, "truckd refused the owner token");
  } else if (code < 0) {
    snprintf(buf, n, "truckd isn't answering");
  } else {
    snprintf(buf, n, "truckd answered %d", code);
  }
}
}  // namespace

bool LightsMod::atlasFrame(const char* t, const char* json, size_t len, uint32_t now) {
  if (strcmp(t, "lights")) return false;
  if (dash::parseLights(json, len, l_)) {
    heardNow(now);
    if (len <= dash::kFrameMax) ble_reports::frame(json, len);
  }
  return true;
}

bool LightsMod::homeCard(dash::HomeCard& c, uint32_t) const {
  if (!l_.have) return false;
  snprintf(c.title, sizeof c.title, "Lights");
  dash::lightsSummary(l_, c.line, sizeof c.line);
  return true;
}

void LightsMod::opened() {
  open_ = true;
  drawnRev_ = UINT32_MAX;
  msg_[0] = 0;
  if (AtlasMod::get()) AtlasMod::get()->askAgain();
}

bool LightsMod::dirty(uint32_t) { return l_.rev != drawnRev_ || msgRev_ != drawnMsgRev_; }

void LightsMod::draw(uint32_t, bool) {
  drawnRev_ = l_.rev;
  drawnMsgRev_ = msgRev_;
  clearContent();
  heading("Lights");
  AtlasMod* a = AtlasMod::get();
  if (!l_.have) {
    wrap("Atlas hasn't listed its lights yet. They show here once the truck is on.", 16, kY0 + 8, W - 32, 2, MUTED, BG, 4);
    return;
  }
  for (int i = 0; i < l_.n; i++) {
    int x = 12 + (i % kLightCols) * (kLightW + kLightGap), y = kLightY0 + (i / kLightCols) * (kLightH + kLightGap);
    bool on = l_.on[i];
    tft.fillRoundRect(x, y, kLightW, kLightH, 8, on ? GOLD : CARD);
    if (i == dimCh_) tft.drawRoundRect(x, y, kLightW, kLightH, 8, TEXT);
    char nm[16];
    fit(nm, sizeof nm, l_.name[i], 2, kLightW - 16);
    textOn(nm, x + 10, y + 6, 2, on ? BG : TEXT, on ? GOLD : CARD);
    char st[16];
    if (on && l_.lvl[i] >= 0) snprintf(st, sizeof st, "On %d%%", l_.lvl[i]);
    else snprintf(st, sizeof st, "%s", on ? "On" : "Off");
    textOn(st, x + 10, y + 26, 2, on ? BG : MUTED, on ? GOLD : CARD);
  }
  int y = kDimY;
  if (dimCh_ >= 0 && dimCh_ < l_.n && l_.lvl[dimCh_] >= 0) {
    char nm[24];
    snprintf(nm, sizeof nm, "%s:", l_.name[dimCh_]);
    text(nm, 16, y + 14, 2, MUTED);
    int bw = 50;
    for (int k = 0; k < 4; k++) {
      char lb[8];
      snprintf(lb, sizeof lb, "%d%%", kDimSteps[k]);
      button(lb, W - 12 - (4 - k) * (bw + 4), y, bw, 44, l_.on[dimCh_] && l_.lvl[dimCh_] == kDimSteps[k]);
    }
    y += 50;
  }
  const char* note = *msg_ ? msg_ : *l_.lock ? l_.lock : "";
  if (!a || !a->apiReady()) note = *DASH_ATLAS_OWNER_TOKEN ? "Join the truck Wi-Fi to switch lights." : "Switching lights needs the owner token (DASH_ATLAS_OWNER_TOKEN).";
  if (*note) wrap(note, 16, y + 4, W - 32, 2, *msg_ ? TEXT : MUTED, BG, y > kDimY ? 1 : 2);
}

void LightsMod::send(int ch, bool on, int lvl) {
  AtlasMod* a = AtlasMod::get();
  if (!a || !a->apiReady()) return;
  char body[48];
  dash::lightBody(body, sizeof body, ch, on, lvl);
  String reply;
  int code = a->api("POST", "/api/lights", body, &reply);
  if (code == 200) {
    // The answer is the new lights frame.
    if (dash::parseLights(reply.c_str(), reply.length(), l_)) msg_[0] = 0;
    else snprintf(msg_, sizeof msg_, "Sent; waiting for Atlas to say");
  } else {
    errWords(reply, code, msg_, sizeof msg_);
  }
  msgRev_++;
}

void LightsMod::tap(int x, int y, uint32_t) {
  if (!l_.have) return;
  for (int i = 0; i < l_.n; i++) {
    int bx = 12 + (i % kLightCols) * (kLightW + kLightGap), by = kLightY0 + (i / kLightCols) * (kLightH + kLightGap);
    if (!hit(x, y, bx, by, kLightW, kLightH)) continue;
    if (l_.lvl[i] >= 0) dimCh_ = i;  // a dimmable light also gets the Dim row
    send(i, !l_.on[i], l_.lvl[i] >= 0 ? (l_.lvl[i] > 0 ? l_.lvl[i] : 100) : -1);
    return;
  }
  if (dimCh_ >= 0 && dimCh_ < l_.n && y >= kDimY && y < kDimY + 44) {
    int bw = 50;
    for (int k = 0; k < 4; k++)
      if (hit(x, y, W - 12 - (4 - k) * (bw + 4), kDimY, bw, 44)) {
        send(dimCh_, true, kDimSteps[k]);
        return;
      }
  }
}
