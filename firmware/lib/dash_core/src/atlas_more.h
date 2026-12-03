// More Atlas mods on DASH: power, lights, cams and the Meshtastic mesh.
// truckd sends their frames on the Atlas link ("m":"atlas"); the Atlas mod
// hands them on. Frames: docs/mods/atlas-protocol.md, "More mods".
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "atlas.h"

namespace dash {

// ---------- power: what Atlas runs on ----------
struct AtlasPowerSys {
  char src[10] = "";  // house, truck or reserve
  bool run = false;   // engine running (only then may Atlas use the truck battery)
  float tv;           // truck battery volts
  float hv, hsoc, hin, hout, hh;  // house source: volts, %, W in (solar/charge), W out, hours left
  char hn[16] = "";   // its name ("Jackery"); "" when none is connected
  float rv, rsoc;     // reserve pack
  uint8_t warn = 0;   // 0, 2 or 3
  bool em = false;    // emergency mode: running the reserve below the usual shutdown
  float eh;           // emergency: hours left at the check-in rate
  uint32_t atMs = 0;
  bool have = false;
  AtlasPowerSys();
};
bool parsePowerSys(const char* json, size_t len, uint32_t nowMs, AtlasPowerSys& out);
bool houseConnected(const AtlasPowerSys& p);
// "On the house battery", "On the truck battery (engine running)", "On the
// reserve pack: shutting down soon".
const char* powerSourceWords(const char* src);
// The Home card line: "House 82%, solar 45 W, 31 h left".
void powerSummary(const AtlasPowerSys& p, char* buf, size_t n, bool* attention);

// ---------- lights ----------
constexpr int kMaxLights = 8;
struct AtlasLights {
  uint8_t n = 0;
  char name[kMaxLights][12] = {};
  bool on[kMaxLights] = {};
  int8_t lvl[kMaxLights] = {};  // 0-100; -1: on/off only
  char lock[48] = "";           // why something can't turn on, from truckd
  uint32_t rev = 0;
  bool have = false;
};
bool parseLights(const char* json, size_t len, AtlasLights& out);
// The body of POST /api/lights: {"ch":0,"on":1} or with "lvl".
int lightBody(char* buf, size_t n, int ch, bool on, int lvl);
// "2 on: Bar, Rock", "All off".
void lightsSummary(const AtlasLights& l, char* buf, size_t n);

// ---------- cams ----------
constexpr int kMaxCams = 6;
struct AtlasCams {
  uint8_t n = 0;
  char id[kMaxCams][12] = {};
  char name[kMaxCams][14] = {};
  bool have = false;
};
bool parseCams(const char* json, size_t len, AtlasCams& out);
// "/api/cam/front.jpg?w=320"; false for an id that isn't plain [a-z0-9_-].
bool camPath(const char* id, char* buf, size_t n);

// ---------- the Meshtastic mesh ----------
constexpr int kMaxNodes = 16;
struct MeshNode {
  char id[12] = "";    // "!a1b2c3d4"
  char name[16] = "";  // the node's short or long name
  double lat = 0, lon = 0;
  uint32_t at = 0;     // unix time of its last position
  float snr;
  int8_t bat = -1;
  int8_t hops = -1;
  MeshNode();
};
struct MeshNodes {
  MeshNode n[kMaxNodes];
  uint8_t count = 0;
  uint32_t rev = 0;
  // Adds or updates a node. When full, the one heard longest ago goes.
  void put(const MeshNode& m);
  // Newest first.
  void sorted(int* idx, int* count) const;
};
bool parseNode(const char* json, size_t len, MeshNode& out);

// Great-circle distance in metres and initial bearing in degrees (0 north).
double distanceM(double lat1, double lon1, double lat2, double lon2);
double bearingDeg(double lat1, double lon1, double lat2, double lon2);
const char* compass8(double deg);  // "N", "NE", ...
// "2.3 km NE" (or miles), from a reference point.
void meshWhere(const MeshNode& m, double refLat, double refLon, Units u, char* buf, size_t n);

// ---------- water tanks ----------
// {"t":"water","n":["Camp"],"l":[13.6],"cap":[18.9],"c":[3.1],"dl":[2.5],"w":0}
// Litres and degrees C on the wire; "c" and "dl" (days left) may be null.
constexpr int kMaxTanks = 4;
struct AtlasWater {
  uint8_t n = 0;
  char name[kMaxTanks][12] = {};
  float l[kMaxTanks], cap[kMaxTanks], c[kMaxTanks], dl[kMaxTanks];
  uint8_t warn = 0;  // 0, 2 or 3, from truckd
  uint32_t rev = 0;
  bool have = false;
  AtlasWater();
  float pct(int i) const;      // NAN without a capacity
  bool freezing(int i) const;  // at or under 1 C
  bool low(int i) const;       // at or under 20 %
};
bool parseWater(const char* json, size_t len, AtlasWater& out);
// "3.6 gal (72%)" or "13.6 L (72%)".
void tankAmount(const AtlasWater& w, int i, Units u, char* buf, size_t n);
// The Home card line: "Camp 3.6 gal (72%), about 2 days" or "Camp may freeze: 31°F".
void waterSummary(const AtlasWater& w, Units u, char* buf, size_t n, bool* attention);

// Slippy-map tiles: fractional tile x/y of a point at zoom z, and back.
void tileXY(double lat, double lon, int z, double* x, double* y);
void tileLatLon(double x, double y, int z, double* lat, double* lon);

}  // namespace dash
