#include "atlas_more.h"

#include <ArduinoJson.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace dash {

namespace {
float num(JsonVariantConst v) { return v.is<float>() || v.is<int>() ? v.as<float>() : NAN; }
void copy(char* dst, size_t n, JsonVariantConst v) {
  const char* s = v | "";
  size_t i = 0;
  for (; s[i] && i + 1 < n; i++) dst[i] = (s[i] >= 32 && s[i] < 127) ? s[i] : '?';
  dst[i] = 0;
}
bool isFrame(JsonDocument& doc, const char* json, size_t len, const char* t) {
  if (!json || deserializeJson(doc, json, len) || !doc.is<JsonObjectConst>()) return false;
  return !strcmp(doc["t"] | "", t);
}
constexpr double kPi = 3.14159265358979323846;
double rad(double d) { return d * kPi / 180.0; }
}  // namespace

AtlasPowerSys::AtlasPowerSys() : tv(NAN), hv(NAN), hsoc(NAN), hin(NAN), hout(NAN), hh(NAN), rv(NAN), rsoc(NAN), eh(NAN) {}
MeshNode::MeshNode() : snr(NAN) {}

// ---------- power ----------
bool parsePowerSys(const char* json, size_t len, uint32_t now, AtlasPowerSys& p) {
  JsonDocument doc;
  if (!isFrame(doc, json, len, "power")) return false;
  AtlasPowerSys o;
  copy(o.src, sizeof o.src, doc["src"]);
  o.run = (doc["run"] | 0) != 0;
  o.tv = num(doc["tv"]);
  o.hv = num(doc["hv"]);
  o.hsoc = num(doc["hsoc"]);
  o.hin = num(doc["hin"]);
  o.hout = num(doc["hout"]);
  o.hh = num(doc["hh"]);
  copy(o.hn, sizeof o.hn, doc["hn"]);
  o.rv = num(doc["rv"]);
  o.rsoc = num(doc["rsoc"]);
  int w = doc["w"] | 0;
  o.warn = w >= 3 ? 3 : w >= 2 ? 2 : 0;
  o.em = (doc["em"] | 0) != 0;
  o.eh = num(doc["eh"]);
  o.atMs = now;
  o.have = true;
  p = o;
  return true;
}

// truckd always sends "hv" (0 with nothing plugged in) and may send the
// house name from its config, so neither alone means connected.
bool houseConnected(const AtlasPowerSys& p) { return (!isnan(p.hv) && p.hv > 1) || !isnan(p.hsoc); }

const char* powerSourceWords(const char* src) {
  if (!strcmp(src, "house")) return "On the house battery";
  if (!strcmp(src, "truck")) return "On the truck battery (engine running)";
  if (!strcmp(src, "reserve")) return "On the reserve pack: shutting down soon";
  return "Source not known";
}

void powerSummary(const AtlasPowerSys& p, char* buf, size_t n, bool* att) {
  bool a = p.warn >= 2 || !strcmp(p.src, "reserve") || p.em;
  if (!p.have) {
    snprintf(buf, n, "Not heard yet");
  } else if (p.em) {
    char soc[12] = "", left[20] = "";
    if (!isnan(p.rsoc)) snprintf(soc, sizeof soc, " %d%%", (int)lroundf(p.rsoc));
    if (!isnan(p.eh) && p.eh > 0) snprintf(left, sizeof left, ", about %d h left", (int)lroundf(p.eh));
    snprintf(buf, n, "EMERGENCY: reserve%s%s", soc, left);
  } else if (!strcmp(p.src, "reserve")) {
    if (isnan(p.rsoc)) snprintf(buf, n, "Reserve pack: shutting down soon");
    else snprintf(buf, n, "Reserve pack %d%%: shutting down soon", (int)lroundf(p.rsoc));
  } else if (houseConnected(p)) {
    char soc[12] = "", in[24] = "", left[20] = "";
    if (!isnan(p.hsoc)) snprintf(soc, sizeof soc, " %d%%", (int)lroundf(p.hsoc));
    if (!isnan(p.hin) && p.hin >= 1) snprintf(in, sizeof in, ", solar %d W", (int)lroundf(p.hin));
    if (!isnan(p.hh) && p.hh > 0) snprintf(left, sizeof left, ", %d h left", (int)lroundf(p.hh));
    snprintf(buf, n, "%s%s%s%s%s", *p.hn ? p.hn : "House", soc, in, left, !strcmp(p.src, "truck") ? " (on truck now)" : "");
  } else {
    snprintf(buf, n, "%s", powerSourceWords(p.src));
  }
  if (att) *att = a;
}

// ---------- lights ----------
bool parseLights(const char* json, size_t len, AtlasLights& l) {
  JsonDocument doc;
  if (!isFrame(doc, json, len, "lights")) return false;
  JsonArrayConst names = doc["n"].as<JsonArrayConst>(), on = doc["on"].as<JsonArrayConst>(), lvl = doc["lvl"].as<JsonArrayConst>();
  if (names.isNull()) return false;
  AtlasLights o;
  o.rev = l.rev + 1;
  for (JsonVariantConst v : names) {
    if (o.n == kMaxLights) break;
    copy(o.name[o.n], sizeof o.name[0], v);
    o.on[o.n] = (on[o.n] | 0) != 0;
    JsonVariantConst lv = lvl[o.n];
    int x = lv.is<int>() ? lv.as<int>() : -1;
    o.lvl[o.n] = x < 0 ? -1 : x > 100 ? 100 : x;
    o.n++;
  }
  copy(o.lock, sizeof o.lock, doc["lock"]);
  o.have = true;
  l = o;
  return true;
}

int lightBody(char* buf, size_t n, int ch, bool on, int lvl) {
  if (lvl >= 0) return snprintf(buf, n, "{\"ch\":%d,\"on\":%d,\"lvl\":%d}", ch, on ? 1 : 0, lvl > 100 ? 100 : lvl);
  return snprintf(buf, n, "{\"ch\":%d,\"on\":%d}", ch, on ? 1 : 0);
}

void lightsSummary(const AtlasLights& l, char* buf, size_t n) {
  if (!l.have) {
    snprintf(buf, n, "Not heard yet");
    return;
  }
  int k = 0;
  for (int i = 0; i < l.n; i++) k += l.on[i];
  if (!k) {
    snprintf(buf, n, "All off");
    return;
  }
  int w = snprintf(buf, n, "%d on: ", k);
  bool first = true;
  for (int i = 0; i < l.n && w > 0 && (size_t)w < n; i++)
    if (l.on[i]) {
      w += snprintf(buf + w, n - w, "%s%s", first ? "" : ", ", l.name[i]);
      first = false;
    }
}

// ---------- cams ----------
bool parseCams(const char* json, size_t len, AtlasCams& c) {
  JsonDocument doc;
  if (!isFrame(doc, json, len, "cams")) return false;
  JsonArrayConst list = doc["c"].as<JsonArrayConst>();
  if (list.isNull()) return false;
  AtlasCams o;
  for (JsonArrayConst e : list) {
    if (o.n == kMaxCams) break;
    char tmp[48];
    copy(o.id[o.n], sizeof o.id[0], e[0]);
    if (!camPath(o.id[o.n], tmp, sizeof tmp)) continue;  // odd ids are skipped
    copy(o.name[o.n], sizeof o.name[0], e[1]);
    if (!*o.name[o.n]) snprintf(o.name[o.n], sizeof o.name[0], "%s", o.id[o.n]);
    o.n++;
  }
  o.have = true;
  c = o;
  return true;
}

bool camPath(const char* id, char* buf, size_t n) {
  if (!id || !*id || strlen(id) > 11) return false;
  for (const char* p = id; *p; p++)
    if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_' || *p == '-')) return false;
  return snprintf(buf, n, "/api/cam/%s.jpg?w=320", id) < (int)n;
}

// ---------- mesh ----------
bool parseNode(const char* json, size_t len, MeshNode& m) {
  JsonDocument doc;
  if (!isFrame(doc, json, len, "node")) return false;
  JsonVariantConst la = doc["lat"], lo = doc["lon"];
  if (!la.is<double>() || !lo.is<double>()) return false;
  double lat = la.as<double>(), lon = lo.as<double>();
  if (lat < -90 || lat > 90 || lon < -180 || lon > 180 || (lat == 0 && lon == 0)) return false;
  MeshNode o;
  copy(o.id, sizeof o.id, doc["id"]);
  if (!*o.id) return false;
  copy(o.name, sizeof o.name, doc["n"]);
  if (!*o.name) snprintf(o.name, sizeof o.name, "%s", o.id);
  o.lat = lat;
  o.lon = lon;
  o.at = doc["at"] | 0u;
  o.snr = num(doc["snr"]);
  JsonVariantConst b = doc["bat"], h = doc["hops"];
  o.bat = b.is<int>() ? (int8_t)(b.as<int>() > 100 ? 100 : b.as<int>() < 0 ? 0 : b.as<int>()) : -1;
  o.hops = h.is<int>() ? (int8_t)(h.as<int>() > 7 ? 7 : h.as<int>()) : -1;
  m = o;
  return true;
}

void MeshNodes::put(const MeshNode& m) {
  rev++;
  for (int i = 0; i < count; i++)
    if (!strcmp(n[i].id, m.id)) {
      if (m.at >= n[i].at || !m.at) n[i] = m;  // an older position never replaces a newer one
      return;
    }
  if (count < kMaxNodes) {
    n[count++] = m;
    return;
  }
  int old = 0;
  for (int i = 1; i < count; i++)
    if (n[i].at < n[old].at) old = i;
  n[old] = m;
}

void MeshNodes::sorted(int* idx, int* k) const {
  *k = count;
  for (int i = 0; i < count; i++) idx[i] = i;
  for (int i = 1; i < count; i++)
    for (int j = i; j > 0 && n[idx[j]].at > n[idx[j - 1]].at; j--) {
      int t = idx[j];
      idx[j] = idx[j - 1];
      idx[j - 1] = t;
    }
}

double distanceM(double lat1, double lon1, double lat2, double lon2) {
  double dlat = rad(lat2 - lat1), dlon = rad(lon2 - lon1);
  double a = sin(dlat / 2) * sin(dlat / 2) + cos(rad(lat1)) * cos(rad(lat2)) * sin(dlon / 2) * sin(dlon / 2);
  return 6371000.0 * 2 * atan2(sqrt(a), sqrt(1 - a));
}

double bearingDeg(double lat1, double lon1, double lat2, double lon2) {
  double y = sin(rad(lon2 - lon1)) * cos(rad(lat2));
  double x = cos(rad(lat1)) * sin(rad(lat2)) - sin(rad(lat1)) * cos(rad(lat2)) * cos(rad(lon2 - lon1));
  double b = atan2(y, x) * 180.0 / kPi;
  return b < 0 ? b + 360 : b;
}

const char* compass8(double d) {
  static const char* const k[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
  int i = (int)floor(fmod(d + 22.5, 360.0) / 45.0);
  return k[i < 0 ? 0 : i > 7 ? 7 : i];
}

void meshWhere(const MeshNode& m, double rlat, double rlon, Units u, char* buf, size_t n) {
  double d = distanceM(rlat, rlon, m.lat, m.lon);
  const char* dir = compass8(bearingDeg(rlat, rlon, m.lat, m.lon));
  if (u == Units::US) {
    double mi = d / 1609.344;
    if (mi < 0.1) snprintf(buf, n, "%d ft %s", (int)lround(d * 3.28084), dir);
    else snprintf(buf, n, mi < 10 ? "%.1f mi %s" : "%.0f mi %s", mi, dir);
  } else {
    if (d < 1000) snprintf(buf, n, "%d m %s", (int)lround(d), dir);
    else snprintf(buf, n, d < 10000 ? "%.1f km %s" : "%.0f km %s", d / 1000, dir);
  }
}

void tileXY(double lat, double lon, int z, double* x, double* y) {
  double nT = (double)(1 << z);
  if (lat > 85.0511) lat = 85.0511;
  if (lat < -85.0511) lat = -85.0511;
  *x = (lon + 180.0) / 360.0 * nT;
  double r = rad(lat);
  *y = (1.0 - log(tan(r) + 1.0 / cos(r)) / kPi) / 2.0 * nT;
}

void tileLatLon(double x, double y, int z, double* lat, double* lon) {
  double nT = (double)(1 << z);
  *lon = x / nT * 360.0 - 180.0;
  *lat = atan(sinh(kPi * (1 - 2 * y / nT))) * 180.0 / kPi;
}

// ---------- water tanks ----------
AtlasWater::AtlasWater() {
  for (int i = 0; i < kMaxTanks; i++) l[i] = cap[i] = c[i] = dl[i] = NAN;
}

float AtlasWater::pct(int i) const {
  if (i < 0 || i >= n || isnan(l[i]) || isnan(cap[i]) || cap[i] <= 0) return NAN;
  float p = l[i] / cap[i] * 100;
  return p < 0 ? 0 : p > 100 ? 100 : p;
}

bool AtlasWater::freezing(int i) const { return i >= 0 && i < n && !isnan(c[i]) && c[i] <= 1.0f; }

bool AtlasWater::low(int i) const {
  float p = pct(i);
  return !isnan(p) && p <= 20;
}

bool parseWater(const char* json, size_t len, AtlasWater& w) {
  JsonDocument doc;
  if (!isFrame(doc, json, len, "water")) return false;
  JsonArrayConst names = doc["n"].as<JsonArrayConst>();
  if (names.isNull()) return false;
  AtlasWater o;
  o.rev = w.rev + 1;
  for (JsonVariantConst v : names) {
    if (o.n == kMaxTanks) break;
    copy(o.name[o.n], sizeof o.name[0], v);
    o.l[o.n] = num(doc["l"][o.n]);
    o.cap[o.n] = num(doc["cap"][o.n]);
    o.c[o.n] = num(doc["c"][o.n]);
    o.dl[o.n] = num(doc["dl"][o.n]);
    o.n++;
  }
  int wv = doc["w"] | 0;
  o.warn = wv >= 3 ? 3 : wv >= 2 ? 2 : 0;
  o.have = true;
  w = o;
  return true;
}

void tankAmount(const AtlasWater& w, int i, Units u, char* buf, size_t n) {
  if (i < 0 || i >= w.n || isnan(w.l[i])) {
    snprintf(buf, n, "no reading");
    return;
  }
  float p = w.pct(i);
  char pc[10] = "";
  if (!isnan(p)) snprintf(pc, sizeof pc, " (%d%%)", (int)lroundf(p));
  if (u == Units::US) snprintf(buf, n, "%.1f gal%s", w.l[i] / 3.78541f, pc);
  else snprintf(buf, n, "%.1f L%s", w.l[i], pc);
}

void waterSummary(const AtlasWater& w, Units u, char* buf, size_t n, bool* att) {
  bool a = w.warn >= 2;
  if (!w.have || !w.n) {
    snprintf(buf, n, "Not heard yet");
  } else {
    // The tank that needs a look first: freezing, then low, else the first.
    int k = 0;
    for (int i = 0; i < w.n; i++)
      if (w.freezing(i)) { k = i; break; }
    if (!w.freezing(k))
      for (int i = 0; i < w.n; i++)
        if (w.low(i)) { k = i; break; }
    char amt[24];
    tankAmount(w, k, u, amt, sizeof amt);
    if (w.freezing(k)) {
      a = true;
      if (u == Units::US) snprintf(buf, n, "%s may freeze: %d F", w.name[k], (int)lroundf(w.c[k] * 9 / 5 + 32));
      else snprintf(buf, n, "%s may freeze: %d C", w.name[k], (int)lroundf(w.c[k]));
    } else if (w.low(k)) {
      a = true;
      snprintf(buf, n, "%s low: %s", w.name[k], amt);
    } else if (!isnan(w.dl[k]) && w.dl[k] > 0) {
      snprintf(buf, n, "%s %s, about %d day%s", w.name[k], amt, (int)lroundf(w.dl[k]), lroundf(w.dl[k]) == 1 ? "" : "s");
    } else {
      snprintf(buf, n, "%s %s", w.name[k], amt);
    }
  }
  if (att) *att = a;
}

}  // namespace dash
