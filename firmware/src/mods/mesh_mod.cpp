// Mesh: where the Meshtastic nodes Atlas hears were last, and when. A list
// (distance and direction from the truck) and a map drawn from offline tiles
// on the SD card (/maps/<z>/<x>/<y>.jpg, 256 px). Atlas makes tile packs from
// its own offline map; "Get maps" copies one over the truck Wi-Fi.
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <SD.h>
#include <TJpg_Decoder.h>
#include <WiFi.h>
#include <math.h>
#include <time.h>

#include "atlas_subs.h"
#include "config.h"
#include "gfx.h"
#include "ble_reports.h"
#include "net.h"

using namespace gfx;

namespace {
const char* const kPages[] = {"List", "Map"};
constexpr int kSegY = kTop + 50, kBodyY = kTop + 100;
constexpr int kMapY = kBodyY, kMapH = kNavY - 4 - kMapY;
constexpr int kRowH = 46, kRowsPerPage = (kNavY - 4 - kBodyY) / kRowH;
constexpr int kMinZoom = 5, kMaxZoom = 16;
constexpr int kBtnW = (W - 24 - 3 * 6) / 4;

bool mapOut(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t* bmp) {
  tft.pushImage(x, y, w, h, bmp);  // the viewport clips it to the map
  return true;
}

uint32_t unixNow(uint32_t now) {
  if (net::timeValid()) return (uint32_t)time(nullptr);
  AtlasMod* a = AtlasMod::get();
  return a ? dash::atlasUnixNow(a->data(), now) : 0;
}

void ago(uint32_t at, uint32_t nowUnix, char* buf, size_t n) {
  if (!at || !nowUnix) snprintf(buf, n, "time not known");
  else dash::ageText(nowUnix > at ? nowUnix - at : 0, buf, n);
}

uint16_t ageColor(uint32_t at, uint32_t nowUnix) {
  if (!at || !nowUnix) return MUTED;
  uint32_t a = nowUnix > at ? nowUnix - at : 0;
  return a < 15 * 60 ? GOOD : a < 2 * 3600 ? GOLD : MUTED;
}

bool sdReady() { return SD.cardType() != CARD_NONE; }

// Makes each folder of a file's path ("/maps/13/2210/3011.jpg").
void mkdirs(const char* path) {
  char p[96];
  snprintf(p, sizeof p, "%s", path);
  for (char* s = p + 1; *s; s++)
    if (*s == '/') {
      *s = 0;
      if (!SD.exists(p)) SD.mkdir(p);
      *s = '/';
    }
}
}  // namespace

bool MeshMod::atlasFrame(const char* t, const char* json, size_t len, uint32_t now) {
  if (strcmp(t, "node")) return false;
  dash::MeshNode m;
  if (dash::parseNode(json, len, m)) {
    nodes_.put(m);
    heardNow(now);
    if (len <= dash::kFrameMax) ble_reports::frame(json, len);
  }
  return true;
}

bool MeshMod::homeCard(dash::HomeCard& c, uint32_t now) const {
  if (!nodes_.count) return false;
  snprintf(c.title, sizeof c.title, "Mesh");
  int idx[dash::kMaxNodes], k;
  nodes_.sorted(idx, &k);
  const dash::MeshNode& m = nodes_.n[idx[0]];
  char a[24];
  ago(m.at, unixNow(now), a, sizeof a);
  snprintf(c.line, sizeof c.line, "%d node%s; %s %s", nodes_.count, nodes_.count == 1 ? "" : "s", m.name, a);
  return true;
}

void MeshMod::opened() {
  open_ = true;
  drawnRev_ = UINT32_MAX;
  picked_ = -1;
  msg_[0] = 0;
  if (AtlasMod::get()) AtlasMod::get()->askAgain();
}

void MeshMod::loop(uint32_t now, bool netUp) {
  AtlasSubMod::loop(now, netUp);
  if (wantPack_) {
    wantPack_ = false;
    getPack();
    drawnRev_ = UINT32_MAX;
  }
}

bool MeshMod::dirty(uint32_t now) {
  if (nodes_.rev != drawnRev_) return true;
  return now - tick_ >= 30000;  // ages move
}

bool MeshMod::center(double* lat, double* lon) const {
  AtlasMod* a = AtlasMod::get();
  if (a && a->data().gps.have) {
    *lat = a->data().gps.lat;
    *lon = a->data().gps.lon;
    return true;
  }
  if (!nodes_.count) return false;
  int idx[dash::kMaxNodes], k;
  nodes_.sorted(idx, &k);
  *lat = nodes_.n[idx[0]].lat;
  *lon = nodes_.n[idx[0]].lon;
  return true;
}

void MeshMod::draw(uint32_t now, bool full) {
  drawnRev_ = nodes_.rev;
  tick_ = now;
  clearContent();
  heading("Mesh");
  segments(kPages, 2, page_, kSegY);
  if (page_ == 0) drawList(now);
  else drawMap(now);
  (void)full;
}

void MeshMod::drawList(uint32_t now) {
  if (!nodes_.count) {
    wrap("No mesh nodes heard yet. Atlas's Meshtastic radio passes on each node's position as it hears it.", 16, kBodyY + 4, W - 32, 2, MUTED, BG, 5);
    return;
  }
  int idx[dash::kMaxNodes], k;
  nodes_.sorted(idx, &k);
  int pages = (k + kRowsPerPage - 1) / kRowsPerPage;
  if (listPage_ >= pages) listPage_ = 0;
  double rlat = 0, rlon = 0;
  AtlasMod* a = AtlasMod::get();
  bool ref = a && a->data().gps.have;
  if (ref) {
    rlat = a->data().gps.lat;
    rlon = a->data().gps.lon;
  }
  dash::Units u = a ? a->unitsNow() : dash::Units::US;
  uint32_t nowU = unixNow(now);
  for (int r = 0; r < kRowsPerPage && listPage_ * kRowsPerPage + r < k; r++) {
    const dash::MeshNode& m = nodes_.n[idx[listPage_ * kRowsPerPage + r]];
    int y = kBodyY + r * kRowH;
    tft.fillRoundRect(12, y, W - 24, kRowH - 4, 8, CARD);
    tft.fillCircle(24, y + 12, 5, ageColor(m.at, nowU));
    char where[24], age[24], line[80], cut[80];
    if (ref) dash::meshWhere(m, rlat, rlon, u, where, sizeof where);
    else snprintf(where, sizeof where, "%.4f, %.4f", m.lat, m.lon);
    ago(m.at, nowU, age, sizeof age);
    snprintf(line, sizeof line, "%s  %s", m.name, where);
    fit(cut, sizeof cut, line, 2, W - 60);
    textOn(cut, 36, y + 4, 2, TEXT, CARD);
    int w = snprintf(line, sizeof line, "Last %s", age);
    if (m.bat >= 0) w += snprintf(line + w, sizeof line - w, ", battery %d%%", m.bat);
    if (m.hops >= 0) snprintf(line + w, sizeof line - w, ", %d hop%s", m.hops, m.hops == 1 ? "" : "s");
    fit(cut, sizeof cut, line, 2, W - 60);
    textOn(cut, 36, y + 22, 2, MUTED, CARD);
  }
  if (!ref) text("Distances need Atlas's GPS.", 16, kNavY + 14, 2, MUTED);
  else if (pages > 1) {
    char m[16];
    snprintf(m, sizeof m, "More %d/%d", listPage_ + 1, pages);
    navButton(m, 12, W - 24, false);
  }
}

void MeshMod::drawMap(uint32_t now) {
  double clat, clon;
  const char* labels[4] = {"-", "+", "Centre", "Get maps"};
  for (int i = 0; i < 4; i++) button(labels[i], 12 + i * (kBtnW + 6), kNavY, kBtnW, kNavH, false);
  if (!center(&clat, &clon)) {
    wrap("Nothing to put on a map yet: no truck GPS and no mesh nodes.", 16, kBodyY + 4, W - 32, 2, MUTED, BG, 3);
    return;
  }
  double cx, cy;
  dash::tileXY(clat, clon, zoom_, &cx, &cy);
  double px0 = cx * 256 - W / 2.0, py0 = cy * 256 - kMapH / 2.0;  // world pixel at the map's top left
  int tx0 = (int)floor(px0 / 256), tx1 = (int)floor((px0 + W - 1) / 256);
  int ty0 = (int)floor(py0 / 256), ty1 = (int)floor((py0 + kMapH - 1) / 256);
  int maxT = (1 << zoom_) - 1;
  bool sd = sdReady(), any = false;
  tft.setViewport(0, kMapY, W, kMapH, false);
  TJpgDec.setCallback(mapOut);
  TJpgDec.setJpgScale(1);
  for (int ty = ty0; ty <= ty1; ty++)
    for (int tx = tx0; tx <= tx1; tx++) {
      int sx = (int)lround(tx * 256 - px0), sy = kMapY + (int)lround(ty * 256 - py0);
      char path[48];
      snprintf(path, sizeof path, "/maps/%d/%d/%d.jpg", zoom_, tx, ty);
      if (sd && tx >= 0 && ty >= 0 && tx <= maxT && ty <= maxT && SD.exists(path)) {
        TJpgDec.drawFsJpg(sx, sy, path, SD);
        any = true;
      } else {
        tft.fillRect(sx, sy, 256, 256, CARD);
        tft.drawRect(sx, sy, 256, 256, BG);
      }
    }
  // Markers: the truck, then each node, coloured and labelled by age.
  auto toScreen = [&](double lat, double lon, int* x, int* y) {
    double x2, y2;
    dash::tileXY(lat, lon, zoom_, &x2, &y2);
    *x = (int)lround(x2 * 256 - px0);
    *y = kMapY + (int)lround(y2 * 256 - py0);
  };
  uint32_t nowU = unixNow(now);
  AtlasMod* a = AtlasMod::get();
  if (a && a->data().gps.have) {
    int x, y;
    toScreen(a->data().gps.lat, a->data().gps.lon, &x, &y);
    tft.fillRect(x - 6, y - 6, 12, 12, GOLD);
    tft.drawRect(x - 7, y - 7, 14, 14, BG);
    textOn("Truck", x + 10, y - 8, 2, TEXT, BG);
  }
  for (int i = 0; i < nodes_.count; i++) {
    int x, y;
    toScreen(nodes_.n[i].lat, nodes_.n[i].lon, &x, &y);
    tft.fillCircle(x, y, i == picked_ ? 8 : 6, ageColor(nodes_.n[i].at, nowU));
    tft.drawCircle(x, y, i == picked_ ? 9 : 7, BG);
    textOn(nodes_.n[i].name, x + 10, y - 8, 2, TEXT, BG);
  }
  // A strip at the bottom: the tapped node, a hint, or what went wrong.
  char line[80];
  if (*msg_) snprintf(line, sizeof line, "%s", msg_);
  else if (picked_ >= 0 && picked_ < nodes_.count) {
    char age[24];
    ago(nodes_.n[picked_].at, nowU, age, sizeof age);
    snprintf(line, sizeof line, "%s: last here %s", nodes_.n[picked_].name, age);
  } else if (!any) snprintf(line, sizeof line, sd ? "No map tiles here: Get maps, or copy them to /maps" : "No SD card: positions only");
  else snprintf(line, sizeof line, "Zoom %d. Tap a node for when it was there.", zoom_);
  tft.fillRect(0, kMapY + kMapH - 20, W, 20, BG);
  char cut[80];
  fit(cut, sizeof cut, line, 2, W - 16);
  text(cut, 8, kMapY + kMapH - 18, 2, TEXT);
  tft.resetViewport();
}

void MeshMod::tap(int x, int y, uint32_t now) {
  if (y >= kSegY && y < kSegY + 44) {
    page_ = segmentAt(x, 2);
    picked_ = -1;
    msg_[0] = 0;
    draw(now, true);
    return;
  }
  if (page_ == 0) {
    if (y >= kNavY) {
      listPage_++;
      draw(now, true);
    }
    return;
  }
  if (y >= kNavY) {
    int b = (x - 12) / (kBtnW + 6);
    msg_[0] = 0;
    if (b == 0 && zoom_ > kMinZoom) zoom_--;
    else if (b == 1 && zoom_ < kMaxZoom) zoom_++;
    else if (b == 2) picked_ = -1;
    else if (b == 3) {
      AtlasMod* a = AtlasMod::get();
      if (!a || !a->apiReady()) snprintf(msg_, sizeof msg_, "Get maps works on the truck Wi-Fi with the owner token");
      else if (!sdReady()) snprintf(msg_, sizeof msg_, "Put in an SD card first");
      else {
        snprintf(msg_, sizeof msg_, "Asking Atlas for a map pack...");
        wantPack_ = true;
      }
    }
    draw(now, true);
    return;
  }
  // The node nearest the tap, within 24 px.
  double clat, clon;
  if (y < kMapY || !center(&clat, &clon)) return;
  double cx, cy;
  dash::tileXY(clat, clon, zoom_, &cx, &cy);
  double px0 = cx * 256 - W / 2.0, py0 = cy * 256 - kMapH / 2.0;
  int best = -1;
  long bestD = 24 * 24;
  for (int i = 0; i < nodes_.count; i++) {
    double x2, y2;
    dash::tileXY(nodes_.n[i].lat, nodes_.n[i].lon, zoom_, &x2, &y2);
    long dx = lround(x2 * 256 - px0) - x, dy = lround(y2 * 256 - py0) + kMapY - y;
    if (dx * dx + dy * dy < bestD) {
      bestD = dx * dx + dy * dy;
      best = i;
    }
  }
  picked_ = best;
  draw(now, true);
}

// Copies a tile pack from Atlas (GET /api/maps, then /api/maps/<name>.tar)
// onto the SD card. Takes a while for a big pack; the screen says how far.
void MeshMod::getPack() {
  AtlasMod* a = AtlasMod::get();
  if (!a) return;
  String list;
  int code = a->api("GET", "/api/maps", "", &list);
  if (code != 200) {
    snprintf(msg_, sizeof msg_, code < 0 ? "truckd isn't answering" : "truckd answered %d to /api/maps", code);
    return;
  }
  JsonDocument doc;
  if (deserializeJson(doc, list) || !doc.is<JsonArrayConst>() || !doc.size()) {
    snprintf(msg_, sizeof msg_, "Atlas has no map packs yet");
    return;
  }
  // The pack around the truck (or the newest node), else the first.
  double clat = 0, clon = 0;
  bool c = center(&clat, &clon);
  const char* name = doc[0]["name"] | "";
  for (JsonObjectConst p : doc.as<JsonArrayConst>()) {
    JsonArrayConst b = p["bbox"];
    if (c && b.size() == 4 && clon >= (b[0] | 0.0) && clat >= (b[1] | 0.0) && clon <= (b[2] | 0.0) && clat <= (b[3] | 0.0)) {
      name = p["name"] | "";
      break;
    }
  }
  for (const char* s = name; *s; s++)
    if (!isalnum((unsigned char)*s) && *s != '-' && *s != '_') {
      snprintf(msg_, sizeof msg_, "Atlas named a pack oddly; not fetched");
      return;
    }
  WiFiClient cl;
  HTTPClient http;
  http.setTimeout(10000);
  http.useHTTP10(true);
  char path[64];
  snprintf(path, sizeof path, "/api/maps/%s.tar", name);
  if (!http.begin(cl, a->apiUrl(path))) return;
  http.addHeader("Authorization", String("Bearer ") + AtlasMod::ownerToken());
  code = http.GET();
  if (code != 200) {
    snprintf(msg_, sizeof msg_, "truckd answered %d for the pack", code);
    http.end();
    return;
  }
  // A tar stream: 512-byte headers, each file's bytes padded to 512.
  WiFiClient* s = http.getStreamPtr();
  static uint8_t blk[512];
  auto readBlock = [&](uint8_t* b) {
    size_t n = 0;
    uint32_t t0 = millis();
    while (n < 512 && millis() - t0 < 10000) {
      int k = s->available();
      if (k > 0) n += s->read(b + n, min((size_t)k, 512 - n));
      else if (!s->connected()) break;
      else delay(1);
    }
    return n == 512;
  };
  uint32_t files = 0, lastDraw = 0;
  bool ok = true;
  while (readBlock(blk)) {
    if (!blk[0]) break;  // the end: zero blocks
    char nm[101];
    memcpy(nm, blk, 100);
    nm[100] = 0;
    long size = strtol((const char*)blk + 124, nullptr, 8);
    char type = (char)blk[156];
    long blocks = (size + 511) / 512;
    // Only plain files under maps/, no "..".
    const char* rel = !strncmp(nm, "./", 2) ? nm + 2 : nm;
    bool take = (type == '0' || type == 0) && !strncmp(rel, "maps/", 5) && !strstr(rel, "..") && strlen(rel) < 60;
    File f;
    if (take) {
      char full[64];
      snprintf(full, sizeof full, "/%s", rel);
      mkdirs(full);
      f = SD.open(full, FILE_WRITE);
      if (!f) {
        ok = false;
        snprintf(msg_, sizeof msg_, "Couldn't write to the SD card");
        break;
      }
    }
    for (long i = 0; i < blocks; i++) {
      if (!readBlock(blk)) {
        ok = false;
        break;
      }
      if (f) f.write(blk, (size_t)min(512L, size - i * 512));
    }
    if (f) {
      f.close();
      files++;
    }
    if (!ok) break;
    if (millis() - lastDraw > 1000) {  // how far it is, in words
      lastDraw = millis();
      char line[48];
      snprintf(line, sizeof line, "Copying %s: %u tiles...", name, (unsigned)files);
      tft.fillRect(0, kMapY + kMapH - 20, W, 20, BG);
      text(line, 8, kMapY + kMapH - 18, 2, TEXT);
    }
  }
  http.end();
  if (ok && !*msg_) snprintf(msg_, sizeof msg_, "Copied %u tiles from %s", (unsigned)files, name);
  else if (ok) snprintf(msg_, sizeof msg_, "Copied %u tiles from %s", (unsigned)files, name);
  else if (!strstr(msg_, "SD")) snprintf(msg_, sizeof msg_, "The copy stopped after %u tiles; try again", (unsigned)files);
}
