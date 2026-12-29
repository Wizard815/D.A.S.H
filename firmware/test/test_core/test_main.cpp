// Host tests for lib/dash_core. Run: pio test -e native
#include <unity.h>

#include "screens.h"
#include "backoff.h"
#include "battery.h"
#include "button.h"
#include "connector.h"
#include "glance.h"
#include "atlas.h"
#include "atlas_more.h"
#include "share.h"
#include "titan.h"
#include "ha.h"
#include "fob.h"
#include "mod.h"
#include "report.h"
#include "cfgline.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

using namespace dash;

void setUp() {}
void tearDown() {}

// ---------- battery ----------
void test_battery_ends() {
  TEST_ASSERT_EQUAL_UINT8(100, batteryPercent(4200));
  TEST_ASSERT_EQUAL_UINT8(100, batteryPercent(4500));
  TEST_ASSERT_EQUAL_UINT8(0, batteryPercent(3600));
  TEST_ASSERT_EQUAL_UINT8(0, batteryPercent(0));
}
void test_battery_interpolates() {
  TEST_ASSERT_EQUAL_UINT8(50, batteryPercent(3910));
  TEST_ASSERT_EQUAL_UINT8(55, batteryPercent(3930));  // halfway 3910..3950
  TEST_ASSERT_EQUAL_UINT8(80, batteryPercent(4020));
}
void test_battery_never_rises_as_voltage_falls() {
  uint8_t last = 100;
  for (uint32_t mv = 4250; mv >= 3500; mv -= 5) {
    uint8_t p = batteryPercent(mv);
    TEST_ASSERT_TRUE(p <= last);
    last = p;
  }
}
void test_battery_filter_smooths() {
  BatteryFilter f(0.5f);
  TEST_ASSERT_FALSE(f.ready());
  TEST_ASSERT_EQUAL_UINT32(4000, f.add(4000));
  TEST_ASSERT_EQUAL_UINT32(3900, f.add(3800));  // halfway
  TEST_ASSERT_TRUE(f.ready());
}

// ---------- button ----------
void test_button_ignores_bounce() {
  Button b(25, 450);
  TEST_ASSERT_EQUAL(ButtonEvent::None, b.update(true, 0));
  TEST_ASSERT_EQUAL(ButtonEvent::None, b.update(false, 5));
  TEST_ASSERT_EQUAL(ButtonEvent::None, b.update(true, 10));
  TEST_ASSERT_EQUAL(ButtonEvent::None, b.update(true, 30));  // only 20 ms stable
  TEST_ASSERT_EQUAL(ButtonEvent::Down, b.update(true, 36));
}
void test_button_click() {
  Button b(25, 450);
  b.update(true, 0);
  TEST_ASSERT_EQUAL(ButtonEvent::Down, b.update(true, 30));
  b.update(false, 100);
  TEST_ASSERT_EQUAL(ButtonEvent::Click, b.update(false, 130));
  TEST_ASSERT_EQUAL(ButtonEvent::None, b.update(false, 200));
}
void test_button_long_press() {
  Button b(25, 450);
  b.update(true, 0);
  TEST_ASSERT_EQUAL(ButtonEvent::Down, b.update(true, 30));
  TEST_ASSERT_EQUAL(ButtonEvent::None, b.update(true, 400));
  TEST_ASSERT_EQUAL(ButtonEvent::LongStart, b.update(true, 480));
  TEST_ASSERT_EQUAL(ButtonEvent::None, b.update(true, 2000));  // fires once
  b.update(false, 2100);
  TEST_ASSERT_EQUAL(ButtonEvent::LongEnd, b.update(false, 2130));
}
void test_button_survives_millis_wrap() {
  Button b(25, 450);
  uint32_t t = 0xFFFFFFF0u;
  b.update(true, t);
  TEST_ASSERT_EQUAL(ButtonEvent::Down, b.update(true, t + 30));  // wraps past 0
  TEST_ASSERT_EQUAL(ButtonEvent::LongStart, b.update(true, t + 500));
}

// ---------- backoff ----------
void test_backoff_doubles_and_caps() {
  Backoff b(1000, 8000);
  TEST_ASSERT_EQUAL_UINT32(1000, b.fail(500));  // r=500 -> exactly 100%
  TEST_ASSERT_EQUAL_UINT32(2000, b.fail(500));
  TEST_ASSERT_EQUAL_UINT32(4000, b.fail(500));
  TEST_ASSERT_EQUAL_UINT32(8000, b.fail(500));
  TEST_ASSERT_EQUAL_UINT32(8000, b.fail(500));
  for (int i = 0; i < 100; i++) b.fail(500);  // no overflow
  TEST_ASSERT_EQUAL_UINT32(8000, b.fail(500));
  b.reset();
  TEST_ASSERT_EQUAL_UINT32(1000, b.fail(500));
}
void test_backoff_jitter_range() {
  Backoff lo(1000, 1000), hi(1000, 1000);
  TEST_ASSERT_EQUAL_UINT32(750, lo.fail(0));
  TEST_ASSERT_EQUAL_UINT32(1249, hi.fail(999));
}

// ---------- registry ----------
struct FakeLink : Connector {
  LinkState s = LinkState::Waiting;
  int begun = 0, loops = 0;
  const char* name() const override { return "fake"; }
  void begin() override { begun++; }
  void loop(uint32_t, bool netUp) override {
    loops++;
    if (netUp && s == LinkState::Waiting) s = LinkState::Up;
  }
  LinkState state() const override { return s; }
};

void test_registry_skips_disabled() {
  Registry r;
  FakeLink a, b;
  b.enabled = false;
  r.add(&a);
  r.add(&b);
  r.begin();
  r.loop(0, true);
  TEST_ASSERT_EQUAL(1, a.begun);
  TEST_ASSERT_EQUAL(0, b.begun);
  TEST_ASSERT_EQUAL(0, b.loops);
  TEST_ASSERT_EQUAL(0, r.problems());  // disabled links are not problems
}
void test_registry_revision_tracks_changes() {
  Registry r;
  FakeLink a;
  r.add(&a);
  uint32_t rev = r.revision();
  r.loop(0, false);
  TEST_ASSERT_EQUAL_UINT32(rev, r.revision());
  TEST_ASSERT_EQUAL(1, r.problems());
  r.loop(1, true);
  TEST_ASSERT_TRUE(r.revision() > rev);
  TEST_ASSERT_EQUAL(0, r.problems());
}
void test_registry_full() {
  Registry r;
  FakeLink l[Registry::kMax + 1];
  for (int i = 0; i < Registry::kMax; i++) TEST_ASSERT_TRUE(r.add(&l[i]));
  TEST_ASSERT_FALSE(r.add(&l[Registry::kMax]));
  TEST_ASSERT_FALSE(r.add(nullptr));
}
void test_state_text_never_empty() {
  for (int s = 0; s <= (int)LinkState::Error; s++)
    TEST_ASSERT_TRUE(linkStateText((LinkState)s)[0] != '\0');
}

// ---------- projects glance ----------
// The shape FAITH's GET /api/projects/glance sends (server/src/projects/projects.ts).
static const char* kGlance = R"({"projects":[
 {"id":"person-sam","name":"Sam","needs_you":0,"working":1,"threads":[
  {"id":"t1","title":"Gift for Robin","status":"working","last":""},
  {"id":"t2","title":"Dinner ideas","status":"done","last":"Tonight is fish tacos — Robin’s pick…"}]},
 {"id":"family","name":"Family","needs_you":1,"working":0,"threads":[
  {"id":"t3","title":"Saturday 🎉","status":"waiting","last":"Waiting for approval"}]},
 {"id":"parents","name":"Parents","needs_you":0,"working":0,"threads":[]}]})";

static Glance g;  // big: keep it off the stack
void test_glance_parses() {
  TEST_ASSERT_TRUE(parseGlance(kGlance, strlen(kGlance), g));
  TEST_ASSERT_EQUAL(3, g.nProjects);
  TEST_ASSERT_EQUAL(3, g.nThreads);
  TEST_ASSERT_EQUAL_STRING("Family", g.projects[1].name);
  TEST_ASSERT_EQUAL(2, g.projects[1].first);
  TEST_ASSERT_EQUAL(1, g.projects[1].count);
  TEST_ASSERT_EQUAL(0, g.projects[2].count);
  TEST_ASSERT_EQUAL(1, g.threads[2].project);
  TEST_ASSERT_EQUAL(1, g.needsYou);
  TEST_ASSERT_EQUAL(1, g.working);
  // Folded to ASCII for the screen's fonts; the emoji is dropped.
  TEST_ASSERT_EQUAL_STRING("Tonight is fish tacos - Robin's pick...", g.threads[1].last);
  TEST_ASSERT_EQUAL_STRING("Saturday ", g.threads[2].title);
}
void test_glance_rejects_junk() {
  const char* bad[] = {"", "nope", "{\"error\":\"Sign in again\"}", "[1,2]"};
  for (const char* b : bad) {
    g.nProjects = 9;
    TEST_ASSERT_FALSE(parseGlance(b, strlen(b), g));
    TEST_ASSERT_EQUAL(0, g.nProjects);
  }
}
void test_glance_caps_and_clips() {
  // 10 projects of 5 long threads: keeps 8 projects and 40 threads, clips text.
  static char big[16000];
  int o = snprintf(big, sizeof big, "{\"projects\":[");
  for (int p = 0; p < 10; p++) {
    o += snprintf(big + o, sizeof big - o, "%s{\"id\":\"p%d\",\"name\":\"P\",\"needs_you\":0,\"working\":5,\"threads\":[", p ? "," : "", p);
    for (int t = 0; t < 5; t++)
      o += snprintf(big + o, sizeof big - o, "%s{\"id\":\"t\",\"title\":\"%s\",\"status\":\"working\",\"last\":\"x\"}", t ? "," : "",
                    "A very long thread title that goes on and on and on");
    o += snprintf(big + o, sizeof big - o, "]}");
  }
  snprintf(big + o, sizeof big - o, "]}");
  TEST_ASSERT_TRUE(parseGlance(big, strlen(big), g));
  TEST_ASSERT_EQUAL(Glance::kProjects, g.nProjects);
  TEST_ASSERT_EQUAL(Glance::kThreads, g.nThreads);
  TEST_ASSERT_EQUAL(sizeof g.threads[0].title - 1, strlen(g.threads[0].title));
}
void test_glance_words() {
  TEST_ASSERT_EQUAL_STRING("Waiting for approval", threadStatusText("waiting"));
  TEST_ASSERT_EQUAL_STRING("Didn't work", threadStatusText("failed"));
  TEST_ASSERT_EQUAL_STRING("Unknown", threadStatusText("odd"));
  TEST_ASSERT_TRUE(threadNeedsYou("failed"));
  TEST_ASSERT_FALSE(threadNeedsYou("done"));
  char line[40];
  TEST_ASSERT_TRUE(parseGlance(kGlance, strlen(kGlance), g));
  glanceSummary(g, line, sizeof line);
  TEST_ASSERT_EQUAL_STRING("1 needs you, 1 working", line);
  g.needsYou = 0; g.working = 0;
  glanceSummary(g, line, sizeof line);
  TEST_ASSERT_EQUAL_STRING("Nothing going on", line);
}
void test_glance_stage_and_throwaway() {
  const char* j = "{\"projects\":[{\"id\":\"p\",\"name\":\"Sam\",\"needs_you\":0,\"working\":1,\"review\":2,\"threads\":["
                  "{\"id\":\"a\",\"title\":\"Plan trip\",\"status\":\"done\",\"stage\":\"review\",\"last\":\"Here it is\"},"
                  "{\"id\":\"b\",\"title\":\"Throwaway thread\",\"status\":\"working\",\"last\":\"\",\"throwaway\":true}]}]}";
  Glance g;
  TEST_ASSERT_TRUE(parseGlance(j, strlen(j), g));
  TEST_ASSERT_EQUAL_STRING("Ready for review", threadWords(g.threads[0]));
  TEST_ASSERT_EQUAL_STRING("Working", threadWords(g.threads[1]));  // no stage: status words
  TEST_ASSERT_TRUE(g.threads[1].throwaway);
  char line[48];
  glanceSummary(g, line, sizeof line);
  TEST_ASSERT_EQUAL_STRING("1 working, 2 to review", line);
}
void test_glance_rows() {
  TEST_ASSERT_TRUE(parseGlance(kGlance, strlen(kGlance), g));
  GlanceRow rows[16];
  int n = glanceRows(g, rows, 16);
  TEST_ASSERT_EQUAL(6, n);  // Sam, t1, t2, Family, t3, Parents
  TEST_ASSERT_TRUE(rows[0].heading);
  TEST_ASSERT_FALSE(rows[2].heading);
  TEST_ASSERT_EQUAL(1, rows[2].index);
  TEST_ASSERT_TRUE(rows[5].heading);
  TEST_ASSERT_EQUAL(2, rows[5].index);
  TEST_ASSERT_EQUAL(3, glanceRows(g, rows, 3));  // never past the buffer
}
void test_ascii_copy_bounds() {
  char s[5];
  asciiCopy(s, sizeof s, "\xE2\x80\xA6\xE2\x80\xA6");  // two ellipses, room for 4
  TEST_ASSERT_EQUAL_STRING("....", s);
  asciiCopy(s, sizeof s, "\xC3");  // a cut-off character
  TEST_ASSERT_EQUAL_STRING("", s);
  asciiCopy(s, sizeof s, nullptr);
  TEST_ASSERT_EQUAL_STRING("", s);
}

// ---------- mods ----------
struct FakeMod : Mod {
  const char* id_;
  int frames = 0;
  char lastType[12] = "";
  explicit FakeMod(const char* id) : id_(id) {}
  const char* id() const override { return id_; }
  const char* name() const override { return id_; }
  void loop(uint32_t, bool) override {}
  LinkState state() const override { return LinkState::Up; }
  bool hasScreen() const override { return true; }
  void onFrame(const char* json, size_t len, Via, uint32_t) override {
    char m[16];
    peekFrame(json, len, m, sizeof m, lastType, sizeof lastType);
    frames++;
  }
};

void test_mods_route_by_id() {
  ModList l;
  FakeMod a("atlas"), b("ha");
  TEST_ASSERT_TRUE(l.add(&a));
  TEST_ASSERT_TRUE(l.add(&b));
  TEST_ASSERT_FALSE(l.add(&a));  // ids are unique
  const char* f = "{\"m\":\"atlas\",\"t\":\"obd\",\"s\":1}";
  TEST_ASSERT_TRUE(l.route(f, strlen(f), Via::EspNow, 0));
  TEST_ASSERT_EQUAL(1, a.frames);
  TEST_ASSERT_EQUAL(0, b.frames);
  TEST_ASSERT_EQUAL_STRING("obd", a.lastType);
  const char* other = "{\"m\":\"argos\",\"t\":\"hi\"}";
  TEST_ASSERT_FALSE(l.route(other, strlen(other), Via::Mqtt, 0));  // nobody by that id
  a.enabled = false;
  TEST_ASSERT_FALSE(l.route(f, strlen(f), Via::EspNow, 0));  // switched off: ignored
  TEST_ASSERT_EQUAL(1, a.frames);
}
void test_mods_screens_skip_disabled() {
  ModList l;
  FakeMod a("atlas"), b("ha");
  l.add(&a);
  l.add(&b);
  Mod* out[4];
  TEST_ASSERT_EQUAL(2, l.screens(out, 4));
  a.enabled = false;
  TEST_ASSERT_EQUAL(1, l.screens(out, 4));
  TEST_ASSERT_EQUAL_PTR(&b, out[0]);
}
void test_peek_frame_rejects() {
  char m[16], t[12];
  TEST_ASSERT_FALSE(peekFrame("nope", 4, m, sizeof m, t, sizeof t));
  TEST_ASSERT_FALSE(peekFrame("[1,2]", 5, m, sizeof m, t, sizeof t));
  TEST_ASSERT_FALSE(peekFrame("{\"t\":\"hi\"}", 10, m, sizeof m, t, sizeof t));  // no mod id
  char big[300];
  memset(big, ' ', sizeof big);
  memcpy(big, "{\"m\":\"atlas\",\"t\":\"hi\"}", 22);
  TEST_ASSERT_FALSE(peekFrame(big, sizeof big, m, sizeof m, t, sizeof t));  // over 240 bytes
  TEST_ASSERT_TRUE(peekFrame(big, 200, m, sizeof m, t, sizeof t));
}
void test_mod_setting_cycles() {
  static const char* const opts[] = {"US", "Metric"};
  ModSetting s{"units", "Units", opts, 2, 0};
  TEST_ASSERT_EQUAL_STRING("US", s.current());
  s.next();
  TEST_ASSERT_EQUAL_STRING("Metric", s.current());
  s.next();
  TEST_ASSERT_EQUAL_STRING("US", s.current());
  s.set(9);  // a saved value from an older build
  TEST_ASSERT_EQUAL_STRING("US", s.current());
}
void test_registry_problem_override() {
  struct Sleepy : FakeLink {
    bool problem() const override { return false; }
  };
  Registry r;
  Sleepy a;
  r.add(&a);
  r.loop(0, false);
  TEST_ASSERT_EQUAL(0, r.problems());
}

// ---------- Atlas ----------
AtlasFrame feed(AtlasState& s, const char* json, uint32_t now) { return s.apply(json, strlen(json), now); }

void test_atlas_obd_and_units() {
  AtlasState s;
  TEST_ASSERT_EQUAL((int)AtlasFrame::Obd, (int)feed(s, "{\"m\":\"atlas\",\"t\":\"obd\",\"ect\":92,\"v\":14.1,\"l100\":13.2,\"rng\":402,\"kph\":96}", 1000));
  TEST_ASSERT_TRUE(s.obd.have);
  TEST_ASSERT_TRUE(isnan(s.obd.oil));  // not sent: unknown
  char b[24];
  fmtTemp(b, sizeof b, s.obd.ect, Units::US);
  TEST_ASSERT_EQUAL_STRING("198 F", b);
  fmtTemp(b, sizeof b, s.obd.ect, Units::Metric);
  TEST_ASSERT_EQUAL_STRING("92 C", b);
  fmtEconomy(b, sizeof b, s.obd.l100, Units::US);
  TEST_ASSERT_EQUAL_STRING("17.8 mpg", b);
  fmtDistance(b, sizeof b, s.obd.rangeKm, Units::US);
  TEST_ASSERT_EQUAL_STRING("250 mi", b);
  fmtSpeed(b, sizeof b, s.obd.kph, Units::US);
  TEST_ASSERT_EQUAL_STRING("60 mph", b);
  fmtTemp(b, sizeof b, s.obd.oil, Units::US);
  TEST_ASSERT_EQUAL_STRING("--", b);
  fmtEconomy(b, sizeof b, 0, Units::US);  // stopped: no divide by zero
  TEST_ASSERT_EQUAL_STRING("--", b);
}
void test_atlas_live_stale_asleep() {
  AtlasState s;
  char b[40];
  atlasLinkWords(s, 0, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("Not heard yet", b);
  feed(s, "{\"t\":\"hi\",\"from\":\"truckd\",\"mode\":\"driving\",\"ign\":1}", 1000);
  TEST_ASSERT_TRUE(atlasLive(s, 5000));
  TEST_ASSERT_TRUE(s.ign);
  TEST_ASSERT_EQUAL_STRING("driving", s.mode);
  atlasLinkWords(s, 5000, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("Live", b);
  atlasLinkWords(s, 1000 + 125000, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("No word since 2 min ago", b);
  feed(s, "{\"t\":\"bye\",\"why\":\"ign_off\"}", 200000);
  TEST_ASSERT_TRUE(s.asleep);
  TEST_ASSERT_FALSE(atlasLive(s, 200000));
  atlasLinkWords(s, 200000 + 3 * 3600000u, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("Asleep, since 3 h ago", b);
  feed(s, "{\"t\":\"hi\",\"ts\":1764200000}", 300000);  // woke up, with the time
  TEST_ASSERT_FALSE(s.asleep);
  TEST_ASSERT_EQUAL_UINT32(1764200010, atlasUnixNow(s, 310000));
  TEST_ASSERT_EQUAL_UINT32(0, atlasUnixNow(AtlasState(), 310000));
}
void test_atlas_codes_words() {
  AtlasState s;
  feed(s, "{\"t\":\"dtc\",\"mil\":1,\"codes\":[\"P0420\",\"P0304\",\"bad\",\"P1ABC\",\"U0100\"]}", 0);
  TEST_ASSERT_TRUE(s.dtc.mil);
  TEST_ASSERT_EQUAL(4, s.dtc.n);  // "bad" dropped
  char b[104];
  dtcDescribe(s.dtc, 0, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("Catalytic converter not cleaning well enough (bank 1)", b);
  dtcDescribe(s.dtc, 1, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("Misfire in cylinder 4", b);
  TEST_ASSERT_TRUE(dtcUrgent("P0304"));
  TEST_ASSERT_FALSE(dtcUrgent("P0420"));
  dtcDescribe(s.dtc, 2, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("Engine/transmission, maker-specific", b);
  // The truck's own words win, and survive a repeat of the same list.
  feed(s, "{\"t\":\"dtx\",\"c\":\"P1ABC\",\"d\":\"Fuel pump driver module\"}", 0);
  feed(s, "{\"t\":\"dtc\",\"mil\":1,\"codes\":[\"P1ABC\"]}", 0);
  TEST_ASSERT_EQUAL(1, s.dtc.n);
  dtcDescribe(s.dtc, 0, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("Fuel pump driver module", b);
  dtcArea("P0301", b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("Engine/transmission: ignition or misfire", b);
  feed(s, "{\"t\":\"dtc\",\"mil\":0,\"codes\":[]}", 0);  // cleared
  TEST_ASSERT_EQUAL(0, s.dtc.n);
  TEST_ASSERT_FALSE(s.dtc.mil);
}
void test_atlas_codes_cap() {
  AtlasState s;
  feed(s, "{\"t\":\"dtc\",\"codes\":[\"P0101\",\"P0102\",\"P0113\",\"P0117\",\"P0118\",\"P0121\",\"P0128\",\"P0133\",\"P0135\",\"P0141\"]}", 0);
  TEST_ASSERT_EQUAL(AtlasCodes::kMax, s.dtc.n);
}
void test_atlas_sync_weather_power_gps() {
  AtlasState s;
  feed(s, "{\"t\":\"sync\",\"st\":\"waiting\",\"q\":37,\"last\":1764200000,\"via\":\"home wifi\"}", 0);
  TEST_ASSERT_EQUAL_UINT32(37, s.sync.queued);
  TEST_ASSERT_EQUAL_STRING("Waiting to sync", syncWords(s.sync.st));
  TEST_ASSERT_EQUAL_STRING("Sync not known", syncWords("weird"));
  feed(s, "{\"t\":\"wx\",\"c\":21.5,\"rh\":40,\"txt\":\"Clear\"}", 0);
  TEST_ASSERT_EQUAL_FLOAT(21.5f, s.wx.c);
  TEST_ASSERT_TRUE(isnan(s.wx.hpa));
  feed(s, "{\"t\":\"pwr\",\"v\":12.9,\"soc\":80}", 0);
  TEST_ASSERT_EQUAL_FLOAT(80.0f, s.pwr.soc);
  feed(s, "{\"t\":\"gps\",\"lat\":44.97,\"lon\":-93.26,\"kph\":10,\"hdg\":270}", 0);
  TEST_ASSERT_TRUE(s.gps.have);
  TEST_ASSERT_TRUE(fabs(s.gps.lon + 93.26) < 1e-4);
  TEST_ASSERT_EQUAL((int)AtlasFrame::Cmd, (int)feed(s, "{\"t\":\"cmd\",\"id\":\"n1\",\"what\":\"start\",\"ok\":1,\"msg\":\"Engine started\"}", 5));
  TEST_ASSERT_TRUE(s.cmdOk);
  TEST_ASSERT_EQUAL_STRING("Engine started", s.cmdMsg);
  AtlasState t;
  feed(t, "{\"t\":\"gps\"}", 0);  // no position: nothing kept
  TEST_ASSERT_FALSE(t.gps.have);
  TEST_ASSERT_EQUAL((int)AtlasFrame::Bad, (int)feed(t, "{oops", 0));
  TEST_ASSERT_EQUAL((int)AtlasFrame::Bad, (int)feed(t, "{\"x\":1}", 0));
}
void test_atlas_warnings() {
  TEST_ASSERT_EQUAL_STRING("HOT", coolantWarning(115));
  TEST_ASSERT_EQUAL_STRING("", coolantWarning(95));
  TEST_ASSERT_EQUAL_STRING("LOW", voltsWarning(12.4f, true));   // running and not charging
  TEST_ASSERT_EQUAL_STRING("", voltsWarning(12.4f, false));     // parked: fine
  TEST_ASSERT_EQUAL_STRING("LOW", voltsWarning(11.8f, false));
  TEST_ASSERT_EQUAL_STRING("HIGH", voltsWarning(15.8f, true));
  TEST_ASSERT_EQUAL_STRING("", voltsWarning(NAN, true));
}
void test_atlas_summary() {
  AtlasState s;
  char b[56];
  bool att = true;
  atlasSummary(s, 0, 0, Units::US, b, sizeof b, &att);
  TEST_ASSERT_EQUAL_STRING("Not heard yet", b);
  TEST_ASSERT_FALSE(att);
  feed(s, "{\"t\":\"obd\",\"ect\":92,\"v\":14.1,\"rng\":402}", 1000);
  atlasSummary(s, 2000, 0, Units::US, b, sizeof b, &att);
  TEST_ASSERT_EQUAL_STRING("198 F, 14.1 V, 250 mi range", b);
  feed(s, "{\"t\":\"dtc\",\"mil\":1,\"codes\":[\"P0217\"]}", 1000);
  atlasSummary(s, 2000, 0, Units::US, b, sizeof b, &att);
  TEST_ASSERT_EQUAL_STRING("Stop soon: P0217", b);
  TEST_ASSERT_TRUE(att);
  AtlasState z;
  feed(z, "{\"t\":\"sync\",\"st\":\"synced\",\"last\":1000}", 0);
  feed(z, "{\"t\":\"bye\",\"why\":\"ign_off\"}", 0);
  atlasSummary(z, 0, 1000 + 7200, Units::US, b, sizeof b, &att);
  TEST_ASSERT_EQUAL_STRING("Asleep, since just now. Synced 2 h ago", b);
}
void test_age_text() {
  char b[20];
  ageText(3, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("just now", b);
  ageText(45, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("45 s ago", b);
  ageText(720, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("12 min ago", b);
  ageText(3 * 86400, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("3 days ago", b);
}

// ---------- files ----------
void test_safe_file_name() {
  char b[32];
  TEST_ASSERT_TRUE(safeFileName("C:\\Users\\me\\photo 1.jpg", b, sizeof b));
  TEST_ASSERT_EQUAL_STRING("photo 1.jpg", b);
  TEST_ASSERT_TRUE(safeFileName("../../etc/passwd", b, sizeof b));
  TEST_ASSERT_EQUAL_STRING("passwd", b);
  TEST_ASSERT_FALSE(safeFileName("..", b, sizeof b));
  TEST_ASSERT_FALSE(safeFileName("/", b, sizeof b));
  TEST_ASSERT_FALSE(safeFileName("", b, sizeof b));
  TEST_ASSERT_TRUE(safeFileName(".hidden", b, sizeof b));
  TEST_ASSERT_EQUAL_STRING("hidden", b);
  TEST_ASSERT_TRUE(safeFileName("caf\xC3\xA9<b>.txt", b, sizeof b));
  TEST_ASSERT_EQUAL_STRING("caf___b_.txt", b);
  char s[12];
  TEST_ASSERT_TRUE(safeFileName("a-very-long-file-name.pdf", s, sizeof s));
  TEST_ASSERT_EQUAL_STRING("a-very-.pdf", s);  // extension kept
}
void test_numbered_name() {
  char b[32];
  numberedName("photo.jpg", 1, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("photo.jpg", b);
  numberedName("photo.jpg", 2, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("photo (2).jpg", b);
  numberedName("notes", 3, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("notes (3)", b);
  char s[14];
  numberedName("longername.jpg", 12, s, sizeof s);
  TEST_ASSERT_TRUE(strlen(s) < sizeof s);
  TEST_ASSERT_NOT_NULL(strstr(s, " (12).jpg"));
}
void test_fmt_bytes() {
  char b[16];
  fmtBytes(512, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("512 B", b);
  fmtBytes(3482, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("3.4 KB", b);
  fmtBytes(1610612736ULL, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("1.5 GB", b);
}
void test_wifi_join_code() {
  char b[80];
  wifiJoinCode("DASH-Share", "abc;def", b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("WIFI:T:WPA;S:DASH-Share;P:abc\\;def;;", b);
  wifiJoinCode("Open", "", b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("WIFI:T:nopass;S:Open;;", b);
  char tiny[12];
  wifiJoinCode("DASH-Share", "abcdefghij", tiny, sizeof tiny);
  TEST_ASSERT_TRUE(strlen(tiny) < sizeof tiny);
}
void test_atlas_sync_helpers() {
  char b[64];
  TEST_ASSERT_TRUE(urlPathPart("trip notes (2).txt", b, sizeof b));
  TEST_ASSERT_EQUAL_STRING("trip%20notes%20%282%29.txt", b);
  TEST_ASSERT_TRUE(urlPathPart("IMG_2041.jpg", b, sizeof b));
  TEST_ASSERT_EQUAL_STRING("IMG_2041.jpg", b);
  char tiny[6];
  TEST_ASSERT_FALSE(urlPathPart("a b c", tiny, sizeof tiny));
  TEST_ASSERT_EQUAL_STRING("", tiny);
  TEST_ASSERT_NOT_EQUAL(syncKey("a.jpg", 10), syncKey("a.jpg", 11));
  TEST_ASSERT_NOT_EQUAL(syncKey("a.jpg", 10), syncKey("b.jpg", 10));
  TEST_ASSERT_EQUAL_UINT32(syncKey("a.jpg", 10), syncKey("a.jpg", 10));
  TEST_ASSERT_EQUAL(201, httpStatus("HTTP/1.1 201 Created"));
  TEST_ASSERT_EQUAL(403, httpStatus("HTTP/1.0 403 Forbidden\r"));
  TEST_ASSERT_EQUAL(0, httpStatus("hello"));
  TEST_ASSERT_EQUAL(0, httpStatus("HTTP/1.1 2x"));
}

void test_titan_glance() {
  const char* j = "{\"up\":11,\"down\":2,\"pending\":1,\"notes\":3,\"every\":60,"
                  "\"down_list\":[{\"name\":\"Plex\",\"detail\":\"no answer\",\"cause\":\"Outside access\"},"
                  "{\"name\":\"Minecraft\",\"detail\":\"container stopped\"}],"
                  "\"services\":[{\"name\":\"Plex\",\"status\":\"down\"},{\"name\":\"FAITH\",\"status\":\"up\"},"
                  "{\"name\":\"DnD sync\",\"status\":\"pending\"}]}";
  TitanGlance g;
  TEST_ASSERT_TRUE(parseTitan(j, strlen(j), g));
  TEST_ASSERT_EQUAL(11, g.up);
  TEST_ASSERT_EQUAL(3, g.notes);
  TEST_ASSERT_EQUAL(2, g.nDown);
  TEST_ASSERT_EQUAL(3, g.nServices);
  TEST_ASSERT_EQUAL('d', g.services[0].status);
  TEST_ASSERT_EQUAL('p', g.services[2].status);
  char b[64];
  titanSummary(g, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("2 down: Plex, Minecraft", b);
  titanDownWords(g.downs[0], b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("down because Outside access is down", b);
  titanDownWords(g.downs[1], b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("container stopped", b);
  g.down = 0;
  titanSummary(g, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("All 11 up", b);
  g.down = 1;
  g.nDown = 1;
  titanSummary(g, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("Plex is down", b);
  TEST_ASSERT_FALSE(parseTitan("{\"events\":[]}", 13, g));
  TEST_ASSERT_FALSE(parseTitan("nope", 4, g));
}

void test_atlas_power_source() {
  AtlasState st;
  const char* j = "{\"m\":\"atlas\",\"t\":\"pwr\",\"s\":1,\"v\":13.1,\"soc\":96,\"src\":\"overland\"}";
  st.apply(j, strlen(j), 1000);
  TEST_ASSERT_TRUE(st.pwr.have);
  TEST_ASSERT_EQUAL_STRING("overland", st.pwr.src);
  TEST_ASSERT_EQUAL_STRING("on the overland battery", atlasPowerSource(st.pwr.src));
  TEST_ASSERT_EQUAL_STRING("", atlasPowerSource(""));
  TEST_ASSERT_EQUAL_STRING("Light sync done; photos wait for home", syncWords("partial"));
  const char* k = "{\"m\":\"atlas\",\"t\":\"pwr\",\"s\":2,\"v\":12.4}";
  st.apply(k, strlen(k), 2000);
  TEST_ASSERT_EQUAL_STRING("", st.pwr.src);
}

void test_fob_status() {
  const char* j = "{\"battery\":87,\"last\":{\"c\":\"start\",\"at\":1764300000,\"ok\":1},"
                  "\"schedule\":[{\"days\":\"mon-fri\",\"at\":\"07:40\",\"c\":\"start\"},{\"days\":\"sat,sun\",\"at\":\"09:00\",\"c\":\"unlock_all\"}],"
                  "\"pauses\":{\"skip_next\":false,\"skip\":[\"2026-12-04\"],\"until\":\"\"},\"clock_age_s\":120}";
  FobStatus f;
  TEST_ASSERT_TRUE(parseFob(j, strlen(j), f));
  TEST_ASSERT_EQUAL(87, f.battery);
  TEST_ASSERT_TRUE(f.lastOk);
  TEST_ASSERT_EQUAL(2, f.n);
  char b[48];
  fobEntryWords(f.entries[0], b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("Mon-Fri 07:40 Start", b);
  fobEntryWords(f.entries[1], b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("Sat,Sun 09:00 Unlock all", b);
  fobPauseWords(f, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("Skips 2026-12-04", b);
  f.skipNext = true;
  fobPauseWords(f, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("Skips the next one", b);
  snprintf(f.until, sizeof f.until, "2026-12-28");
  fobPauseWords(f, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("Paused until 2026-12-28", b);
  TEST_ASSERT_FALSE(parseFob("{\"battery\":1}", 13, f));
  TEST_ASSERT_EQUAL(87, f.battery);
}

void test_atlas_alerts() {
  AtlasState st;
  const char* a = "{\"m\":\"atlas\",\"t\":\"alert\",\"s\":1,\"id\":\"a_1\",\"k\":\"theft\",\"lvl\":3,\"msg\":\"Ignition on, no owner nearby\",\"snap\":1}";
  TEST_ASSERT_EQUAL((int)AtlasFrame::Alert, (int)st.apply(a, strlen(a), 1000));
  TEST_ASSERT_EQUAL(3, st.alertLvl);
  TEST_ASSERT_FALSE(st.alertSeen);
  TEST_ASSERT_TRUE(st.alertSnap);
  char b[96];
  bool att = false;
  atlasSummary(st, 1000, 0, Units::US, b, sizeof b, &att);
  TEST_ASSERT_TRUE(att);
  TEST_ASSERT_EQUAL_STRING("Theft: Ignition on, no owner nearby", b);
  st.alertSeen = true;
  st.apply(a, strlen(a), 2000);  // the same alert again: no new buzz
  TEST_ASSERT_TRUE(st.alertSeen);
  const char* c = "{\"m\":\"atlas\",\"t\":\"alert\",\"s\":2,\"id\":\"a_2\",\"lvl\":0}";
  st.apply(c, strlen(c), 3000);  // clearing another id leaves this one
  TEST_ASSERT_EQUAL(3, st.alertLvl);
  const char* d = "{\"m\":\"atlas\",\"t\":\"alert\",\"s\":3,\"id\":\"a_1\",\"lvl\":0}";
  st.apply(d, strlen(d), 4000);
  TEST_ASSERT_EQUAL(0, st.alertLvl);
  AlertSignal s3 = alertSignal(3), s1 = alertSignal(1);
  TEST_ASSERT_TRUE(s3.r && !s3.g && !s3.b);
  TEST_ASSERT_EQUAL_UINT32(30000, s3.repeatMs);
  TEST_ASSERT_TRUE(s1.b && !s1.r);
  TEST_ASSERT_EQUAL_UINT32(0, s1.repeatMs);
  TEST_ASSERT_EQUAL_STRING("Cooler", alertKindWords("cooler"));
}

void test_atlas_attitude() {
  AtlasState st;
  const char* a = "{\"m\":\"atlas\",\"t\":\"att\",\"s\":1,\"p\":-3.2,\"r\":12.5,\"g\":0.12,\"w\":2}";
  uint32_t rev = st.rev;
  TEST_ASSERT_EQUAL((int)AtlasFrame::Att, (int)st.apply(a, strlen(a), 1000));
  TEST_ASSERT_TRUE(st.att.have);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, -3.2f, st.att.pitch);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 12.5f, st.att.roll);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.12f, st.att.latG);
  TEST_ASSERT_EQUAL(2, st.att.warn);
  TEST_ASSERT_EQUAL_UINT32(1, st.att.rev);
  TEST_ASSERT_EQUAL_UINT32(rev, st.rev);  // 10 Hz: the other pages don't redraw
  TEST_ASSERT_TRUE(atlasLive(st, 1000));
  TEST_ASSERT_TRUE(attLive(st.att, 2900));
  TEST_ASSERT_FALSE(attLive(st.att, 3100));
  const char* bad = "{\"m\":\"atlas\",\"t\":\"att\",\"s\":2,\"p\":\"x\"}";
  st.apply(bad, strlen(bad), 1100);
  TEST_ASSERT_EQUAL_UINT32(1, st.att.rev);  // no numbers: kept the last
  char b[24];
  pitchWords(-3.2f, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("Nose down 3", b);
  pitchWords(0.4f, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("Level", b);
  rollWords(12.5f, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("Leaning right 13", b);
  rollWords(-4, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("Leaning left 4", b);
  TEST_ASSERT_EQUAL_STRING("Tilt", alertKindWords("tilt"));
  TEST_ASSERT_EQUAL_STRING("Atlas power", alertKindWords("power"));
  TEST_ASSERT_EQUAL(0, slipOffset(0, 60));
  TEST_ASSERT_EQUAL(20, slipOffset(0.1f, 60));
  TEST_ASSERT_EQUAL(-60, slipOffset(-0.9f, 60));
}

void test_attitude_ground_span() {
  int x0, x1;
  // Level: the bottom half is ground, the top half sky.
  attGroundSpan(10, 80, 0, 0, 2.5f, &x0, &x1);
  TEST_ASSERT_EQUAL(-80, x0);
  TEST_ASSERT_EQUAL(80, x1);
  attGroundSpan(-10, 80, 0, 0, 2.5f, &x0, &x1);
  TEST_ASSERT_TRUE(x0 > x1);
  // Nose up 10: the horizon drops 25 px, so 20 px below the centre is sky.
  attGroundSpan(20, 80, 10, 0, 2.5f, &x0, &x1);
  TEST_ASSERT_TRUE(x0 > x1);
  attGroundSpan(30, 80, 10, 0, 2.5f, &x0, &x1);
  TEST_ASSERT_EQUAL(-80, x0);
  // Leaning right: the horizon's right end lifts, so on the centre row the
  // right side is ground and the left side sky.
  attGroundSpan(0, 80, 0, 30, 2.5f, &x0, &x1);
  TEST_ASSERT_EQUAL(1, x0);
  TEST_ASSERT_EQUAL(80, x1);
  attGroundSpan(0, 80, 0, -30, 2.5f, &x0, &x1);
  TEST_ASSERT_EQUAL(-80, x0);
  TEST_ASSERT_EQUAL(-1, x1);
  // A row above the tilted horizon's reach is all sky.
  attGroundSpan(-79, 80, 0, 30, 2.5f, &x0, &x1);
  TEST_ASSERT_TRUE(x0 > x1);
}

void test_atlas_power_sys() {
  AtlasPowerSys p;
  const char* f = "{\"m\":\"atlas\",\"t\":\"power\",\"s\":1,\"src\":\"house\",\"run\":0,\"tv\":12.4,\"hv\":12.9,\"hsoc\":82,\"hin\":45,\"hout\":18,\"hh\":31,\"hn\":\"Jackery\",\"rv\":13.2,\"rsoc\":96,\"w\":0}";
  TEST_ASSERT_TRUE(parsePowerSys(f, strlen(f), 10, p));
  TEST_ASSERT_TRUE(houseConnected(p));
  char b[80];
  bool att = true;
  powerSummary(p, b, sizeof b, &att);
  TEST_ASSERT_EQUAL_STRING("Jackery 82%, solar 45 W, 31 h left", b);
  TEST_ASSERT_FALSE(att);
  const char* r = "{\"m\":\"atlas\",\"t\":\"power\",\"src\":\"reserve\",\"rsoc\":40}";
  TEST_ASSERT_TRUE(parsePowerSys(r, strlen(r), 20, p));
  powerSummary(p, b, sizeof b, &att);
  TEST_ASSERT_EQUAL_STRING("Reserve pack 40%: shutting down soon", b);
  TEST_ASSERT_TRUE(att);
  TEST_ASSERT_FALSE(houseConnected(p));
  // As truckd sends it with nothing plugged in: hv 0, name from its config.
  const char* none = "{\"m\":\"atlas\",\"t\":\"power\",\"src\":\"reserve\",\"tv\":12.1,\"hv\":0,\"hin\":0,\"hout\":0,\"hn\":\"Jackery\",\"rv\":13,\"rsoc\":90,\"w\":0}";
  TEST_ASSERT_TRUE(parsePowerSys(none, strlen(none), 25, p));
  TEST_ASSERT_FALSE(houseConnected(p));
  TEST_ASSERT_EQUAL_STRING("On the truck battery (engine running)", powerSourceWords("truck"));
  const char* em = "{\"m\":\"atlas\",\"t\":\"power\",\"src\":\"reserve\",\"rsoc\":9,\"em\":1,\"eh\":14,\"w\":3}";
  TEST_ASSERT_TRUE(parsePowerSys(em, strlen(em), 26, p));
  powerSummary(p, b, sizeof b, &att);
  TEST_ASSERT_EQUAL_STRING("EMERGENCY: reserve 9%, about 14 h left", b);
  TEST_ASSERT_TRUE(att);
  const char* other = "{\"m\":\"atlas\",\"t\":\"pwr\",\"v\":12}";
  TEST_ASSERT_FALSE(parsePowerSys(other, strlen(other), 30, p));
}

void test_atlas_lights() {
  AtlasLights l;
  const char* f = "{\"m\":\"atlas\",\"t\":\"lights\",\"n\":[\"Bar\",\"Ditch\",\"Rock\",\"Amber\"],\"on\":[1,0,1,0],\"lvl\":[100,null,40,null],\"lock\":\"Bar off above 25 mph\"}";
  TEST_ASSERT_TRUE(parseLights(f, strlen(f), l));
  TEST_ASSERT_EQUAL(4, l.n);
  TEST_ASSERT_TRUE(l.on[0] && !l.on[1] && l.on[2]);
  TEST_ASSERT_EQUAL(100, l.lvl[0]);
  TEST_ASSERT_EQUAL(-1, l.lvl[1]);
  TEST_ASSERT_EQUAL(40, l.lvl[2]);
  TEST_ASSERT_EQUAL_STRING("Bar off above 25 mph", l.lock);
  char b[64];
  lightsSummary(l, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("2 on: Bar, Rock", b);
  lightBody(b, sizeof b, 2, true, 60);
  TEST_ASSERT_EQUAL_STRING("{\"ch\":2,\"on\":1,\"lvl\":60}", b);
  lightBody(b, sizeof b, 1, false, -1);
  TEST_ASSERT_EQUAL_STRING("{\"ch\":1,\"on\":0}", b);
}

void test_atlas_cams() {
  AtlasCams c;
  const char* f = "{\"m\":\"atlas\",\"t\":\"cams\",\"c\":[[\"front\",\"Front\"],[\"../etc\",\"Bad\"],[\"under\",\"\"]]}";
  TEST_ASSERT_TRUE(parseCams(f, strlen(f), c));
  TEST_ASSERT_EQUAL(2, c.n);  // the odd id is skipped
  TEST_ASSERT_EQUAL_STRING("front", c.id[0]);
  TEST_ASSERT_EQUAL_STRING("under", c.name[1]);  // no name: the id
  char p[48];
  TEST_ASSERT_TRUE(camPath("front", p, sizeof p));
  TEST_ASSERT_EQUAL_STRING("/api/cam/front.jpg?w=320", p);
  TEST_ASSERT_FALSE(camPath("Front", p, sizeof p));
}

void test_atlas_water() {
  AtlasWater w;
  const char* f = "{\"m\":\"atlas\",\"t\":\"water\",\"n\":[\"Camp\",\"Grey\"],\"l\":[13.6,4],\"cap\":[18.9,20],\"c\":[3.1,null],\"dl\":[2.4,null],\"w\":0}";
  TEST_ASSERT_TRUE(parseWater(f, strlen(f), w));
  TEST_ASSERT_EQUAL(2, w.n);
  TEST_ASSERT_EQUAL(72, (int)lroundf(w.pct(0)));
  TEST_ASSERT_TRUE(isnan(w.c[1]));
  char b[64];
  bool att = true;
  tankAmount(w, 0, Units::US, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("3.6 gal (72%)", b);
  tankAmount(w, 0, Units::Metric, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("13.6 L (72%)", b);
  // Grey is at 20 %: low comes first.
  waterSummary(w, Units::US, b, sizeof b, &att);
  TEST_ASSERT_EQUAL_STRING("Grey low: 1.1 gal (20%)", b);
  TEST_ASSERT_TRUE(att);
  const char* one = "{\"m\":\"atlas\",\"t\":\"water\",\"n\":[\"Camp\"],\"l\":[13.6],\"cap\":[18.9],\"c\":[3.1],\"dl\":[2.4]}";
  TEST_ASSERT_TRUE(parseWater(one, strlen(one), w));
  waterSummary(w, Units::US, b, sizeof b, &att);
  TEST_ASSERT_EQUAL_STRING("Camp 3.6 gal (72%), about 2 days", b);
  TEST_ASSERT_FALSE(att);
  const char* cold = "{\"m\":\"atlas\",\"t\":\"water\",\"n\":[\"Camp\"],\"l\":[8],\"cap\":[18.9],\"c\":[-0.6]}";
  TEST_ASSERT_TRUE(parseWater(cold, strlen(cold), w));
  waterSummary(w, Units::US, b, sizeof b, &att);
  TEST_ASSERT_EQUAL_STRING("Camp may freeze: 31 F", b);
  TEST_ASSERT_TRUE(att);
  const char* other = "{\"m\":\"atlas\",\"t\":\"power\"}";
  TEST_ASSERT_FALSE(parseWater(other, strlen(other), w));
}

void test_mesh_nodes() {
  MeshNode m;
  const char* f = "{\"m\":\"atlas\",\"t\":\"node\",\"id\":\"!a1b2c3d4\",\"n\":\"Dad\",\"lat\":43.0,\"lon\":-85.0,\"at\":1795000000,\"snr\":6.5,\"bat\":80,\"hops\":1}";
  TEST_ASSERT_TRUE(parseNode(f, strlen(f), m));
  TEST_ASSERT_EQUAL_STRING("Dad", m.name);
  TEST_ASSERT_EQUAL(80, m.bat);
  const char* zero = "{\"m\":\"atlas\",\"t\":\"node\",\"id\":\"!x\",\"lat\":0,\"lon\":0}";
  TEST_ASSERT_FALSE(parseNode(zero, strlen(zero), m));  // no fix
  MeshNodes all;
  MeshNode a, b, older;
  snprintf(a.id, sizeof a.id, "!a");
  a.at = 100;
  snprintf(b.id, sizeof b.id, "!b");
  b.at = 200;
  all.put(a);
  all.put(b);
  older = a;
  older.at = 50;
  older.lat = 1;
  all.put(older);  // an older position doesn't replace a newer one
  TEST_ASSERT_EQUAL(2, all.count);
  TEST_ASSERT_EQUAL_FLOAT(0, (float)all.n[0].lat);
  int idx[kMaxNodes], k;
  all.sorted(idx, &k);
  TEST_ASSERT_EQUAL_STRING("!b", all.n[idx[0]].id);
  // 1 degree of latitude north is about 111.2 km.
  TEST_ASSERT_FLOAT_WITHIN(200, 111195, (float)distanceM(43, -85, 44, -85));
  TEST_ASSERT_EQUAL_STRING("N", compass8(bearingDeg(43, -85, 44, -85)));
  TEST_ASSERT_EQUAL_STRING("E", compass8(bearingDeg(43, -85, 43, -84)));
  MeshNode n2;
  n2.lat = 43.02;
  n2.lon = -85.02;
  char w[24];
  meshWhere(n2, 43, -85, Units::Metric, w, sizeof w);
  TEST_ASSERT_EQUAL_STRING("2.8 km NW", w);
  meshWhere(n2, 43, -85, Units::US, w, sizeof w);
  TEST_ASSERT_EQUAL_STRING("1.7 mi NW", w);
  double x, y, la, lo;
  tileXY(43.0, -85.0, 10, &x, &y);
  TEST_ASSERT_EQUAL(270, (int)x);
  tileLatLon(x, y, 10, &la, &lo);
  TEST_ASSERT_FLOAT_WITHIN(1e-6, 43.0, (float)la);
  TEST_ASSERT_FLOAT_WITHIN(1e-6, -85.0, (float)lo);
}

void test_share_password() {
  uint8_t r[10] = {0, 1, 2, 3, 4, 250, 251, 252, 253, 254};
  char p[11];
  sharePassword(r, p, sizeof p);
  TEST_ASSERT_EQUAL(10, (int)strlen(p));
  for (int i = 0; i < 10; i++) TEST_ASSERT_NULL(strchr("0O1lIio", p[i]));
}

void test_media_kind() {
  TEST_ASSERT_EQUAL((int)Media::Photo, (int)mediaKind("IMG_2041.JPG"));
  TEST_ASSERT_EQUAL((int)Media::Photo, (int)mediaKind("a.jpeg"));
  TEST_ASSERT_EQUAL((int)Media::Video, (int)mediaKind("trip.mjpeg"));
  TEST_ASSERT_EQUAL((int)Media::OtherVideo, (int)mediaKind("clip.MP4"));
  TEST_ASSERT_EQUAL((int)Media::None, (int)mediaKind("notes.txt"));
  TEST_ASSERT_EQUAL((int)Media::None, (int)mediaKind("noext"));
  TEST_ASSERT_EQUAL((int)Media::None, (int)mediaKind(nullptr));
}
void test_jpeg_scale() {
  TEST_ASSERT_EQUAL(1, jpegScale(320, 240, 320, 392));
  TEST_ASSERT_EQUAL(2, jpegScale(640, 480, 320, 392));
  TEST_ASSERT_EQUAL(8, jpegScale(4032, 3024, 320, 392));   // phone photo
  TEST_ASSERT_EQUAL(8, jpegScale(12000, 9000, 320, 392));  // too big: smallest we have
}
void test_mjpeg_frames() {
  const uint8_t s[] = {0x00, 0xFF, 0xD8, 1, 2, 0xFF, 0x00, 0xFF, 0xD9, 0xFF, 0xD8, 3, 0xFF};
  size_t a, b;
  TEST_ASSERT_TRUE(mjpegFrame(s, sizeof s, &a, &b));
  TEST_ASSERT_EQUAL(1, (int)a);
  TEST_ASSERT_EQUAL(9, (int)b);
  // The second frame isn't finished: read more, keeping it from its start.
  TEST_ASSERT_FALSE(mjpegFrame(s + b, sizeof s - b, &a, &b));
  TEST_ASSERT_EQUAL(0, (int)a);
  const uint8_t junk[] = {1, 2, 3};
  TEST_ASSERT_FALSE(mjpegFrame(junk, sizeof junk, &a, &b));
}
// ---------- Home Assistant ----------
void test_ha_configure() {
  HaBoard b;
  // Spaces trimmed, a duplicate shown once (and marked as an alert), bad ids skipped.
  TEST_ASSERT_EQUAL(4, haConfigure(b, " sensor.living_temp, light.kitchen,,Bad.Id,nodot",
                                   "binary_sensor.front_door,light.kitchen , lock.back_door"));
  char id[40];
  haEntityId(b.e[0], id, sizeof id);
  TEST_ASSERT_EQUAL_STRING("sensor.living_temp", id);
  TEST_ASSERT_FALSE(b.e[0].alertable);
  TEST_ASSERT_TRUE(b.e[1].alertable);  // light.kitchen is in both lists
  haEntityId(b.e[2], id, sizeof id);
  TEST_ASSERT_EQUAL_STRING("binary_sensor.front_door", id);
  haDomain(b.e[3], id, sizeof id);
  TEST_ASSERT_EQUAL_STRING("lock", id);
  // Never more than kMax.
  TEST_ASSERT_EQUAL(HaBoard::kMax, haConfigure(b, "a.a1,a.a2,a.a3,a.a4,a.a5,a.a6,a.a7,a.a8,a.a9", "b.b1"));
  TEST_ASSERT_EQUAL(0, haConfigure(b, "", ""));
}

void test_ha_parse_state() {
  const char* j = "{\"entity_id\":\"sensor.living_temp\",\"state\":\"21.5\",\"attributes\":{"
                  "\"unit_of_measurement\":\"\xC2\xB0" "C\",\"device_class\":\"temperature\","
                  "\"friendly_name\":\"Living room \xE2\x80\x93 temp\",\"forecast\":[1,2,3]},"
                  "\"last_changed\":\"2026-11-28T10:15:03.123456+00:00\","
                  "\"last_updated\":\"2026-11-28T10:15:03.123456+00:00\",\"context\":{\"id\":\"x\"}}";
  HaReading r;
  TEST_ASSERT_TRUE(parseHaState(j, strlen(j), r));
  TEST_ASSERT_EQUAL(HaStatus::Ok, r.status);
  TEST_ASSERT_EQUAL_STRING("21.5", r.state);
  TEST_ASSERT_EQUAL_STRING("C", r.unit);
  TEST_ASSERT_EQUAL_STRING("Living room - temp", r.name);
  TEST_ASSERT_EQUAL_STRING("temperature", r.dc);
  TEST_ASSERT_EQUAL_UINT32(1795860903u, r.changed);
  // A long state is cut, not overflowed.
  const char* lng = "{\"state\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"attributes\":{}}";
  TEST_ASSERT_TRUE(parseHaState(lng, strlen(lng), r));
  TEST_ASSERT_EQUAL(sizeof r.state - 1, strlen(r.state));
  const char* un = "{\"state\":\"unavailable\",\"attributes\":{\"friendly_name\":\"Garage\"}}";
  TEST_ASSERT_TRUE(parseHaState(un, strlen(un), r));
  TEST_ASSERT_EQUAL(HaStatus::Unavailable, r.status);
  // Not a state reply: left as it was.
  TEST_ASSERT_FALSE(parseHaState("{\"message\":\"Entity not found.\"}", 31, r));
  TEST_ASSERT_EQUAL_STRING("Garage", r.name);
  TEST_ASSERT_FALSE(parseHaState("nope", 4, r));
}

void test_ha_parse_time() {
  TEST_ASSERT_EQUAL_UINT32(0, haParseTime("1970-01-01T00:00:00+00:00"));  // 0 is "unknown" anyway
  TEST_ASSERT_EQUAL_UINT32(86400, haParseTime("1970-01-02T00:00:00Z"));
  TEST_ASSERT_EQUAL_UINT32(1795860903u, haParseTime("2026-11-28T10:15:03+00:00"));
  TEST_ASSERT_EQUAL_UINT32(1795860903u, haParseTime("2026-11-28T12:15:03.5+02:00"));
  TEST_ASSERT_EQUAL_UINT32(1795860903u, haParseTime("2026-11-28T05:15:03-05:00"));
  TEST_ASSERT_EQUAL_UINT32(1709208000u, haParseTime("2024-02-29T12:00:00"));
  TEST_ASSERT_EQUAL_UINT32(0, haParseTime("yesterday"));
  TEST_ASSERT_EQUAL_UINT32(0, haParseTime("2026-13-01T00:00:00"));
  TEST_ASSERT_EQUAL_UINT32(0, haParseTime(""));
}

static void haSet(HaEntity& e, const char* state, const char* dc = "", const char* name = "") {
  e.r = HaReading();
  e.r.status = HaStatus::Ok;
  snprintf(e.r.state, sizeof e.r.state, "%s", state);
  snprintf(e.r.dc, sizeof e.r.dc, "%s", dc);
  snprintf(e.r.name, sizeof e.r.name, "%s", name);
}

void test_ha_words_and_summary() {
  HaBoard b;
  haConfigure(b, "sensor.living_temp,light.kitchen", "binary_sensor.front_door,lock.back_door,binary_sensor.leak");
  char s[56];
  haSummary(b, s, sizeof s);
  TEST_ASSERT_EQUAL_STRING("Asking Home Assistant...", s);
  TEST_ASSERT_EQUAL_STRING("...", haStateWords(b.e[0]));
  haSet(b.e[0], "21.5", "temperature", "Living room");
  snprintf(b.e[0].r.unit, sizeof b.e[0].r.unit, "C");
  haSet(b.e[1], "on", "", "Kitchen");
  haSet(b.e[2], "off", "door", "Front door");
  haSet(b.e[3], "locked", "", "Back door");
  haSet(b.e[4], "off", "moisture", "");
  haValueText(b.e[0], s, sizeof s);
  TEST_ASSERT_EQUAL_STRING("21.5 C", s);
  TEST_ASSERT_EQUAL_STRING("closed", haStateWords(b.e[2]));
  TEST_ASSERT_EQUAL_STRING("dry", haStateWords(b.e[4]));
  haName(b.e[4], s, sizeof s);
  TEST_ASSERT_EQUAL_STRING("leak", s);  // no friendly_name: the id after the dot
  TEST_ASSERT_FALSE(haAlerting(b.e[1]));  // on, but not an alert entity
  haSummary(b, s, sizeof s);
  TEST_ASSERT_EQUAL_STRING("All quiet", s);
  haSet(b.e[2], "on", "door", "Front door");
  TEST_ASSERT_TRUE(haAlerting(b.e[2]));
  haSummary(b, s, sizeof s);
  TEST_ASSERT_EQUAL_STRING("Front door open", s);
  haSet(b.e[3], "unlocked", "", "Back door");
  haSummary(b, s, sizeof s);
  TEST_ASSERT_EQUAL_STRING("2 alerts: Front door, Back door", s);
  uint8_t order[HaBoard::kMax];
  TEST_ASSERT_EQUAL(5, haOrder(b, order));
  TEST_ASSERT_EQUAL(2, order[0]);
  TEST_ASSERT_EQUAL(3, order[1]);
  TEST_ASSERT_EQUAL(0, order[2]);
  haSet(b.e[2], "off", "door", "Front door");
  haSet(b.e[3], "locked", "", "Back door");
  b.e[4].r.status = HaStatus::Unavailable;
  b.e[1].r.status = HaStatus::Missing;
  TEST_ASSERT_EQUAL_STRING("not found", haStateWords(b.e[1]));
  haSummary(b, s, sizeof s);
  TEST_ASSERT_EQUAL_STRING("All quiet, 2 unavailable", s);
  HaBoard none;
  haSummary(none, s, sizeof s);
  TEST_ASSERT_EQUAL_STRING("No entities set", s);
}

void test_ha_alert_seen() {
  HaBoard b;
  haConfigure(b, "", "binary_sensor.front_door,lock.back_door");
  haSet(b.e[0], "off", "door");
  haSet(b.e[1], "locked");
  TEST_ASSERT_EQUAL(HaAlertChange::None, haCheckAlerts(b));
  haSet(b.e[0], "on", "door");
  TEST_ASSERT_EQUAL(HaAlertChange::Start, haCheckAlerts(b));
  TEST_ASSERT_EQUAL(HaAlertChange::None, haCheckAlerts(b));  // still open: no second buzz
  TEST_ASSERT_TRUE(haMarkSeen(b));
  TEST_ASSERT_FALSE(haMarkSeen(b));
  haSet(b.e[1], "unlocked");
  TEST_ASSERT_EQUAL(HaAlertChange::Start, haCheckAlerts(b));  // a second one does buzz
  haSet(b.e[0], "off", "door");
  haSet(b.e[1], "locked");
  TEST_ASSERT_EQUAL(HaAlertChange::Stop, haCheckAlerts(b));  // cleared before anyone looked
  TEST_ASSERT_EQUAL(HaAlertChange::None, haCheckAlerts(b));
  // Unavailable isn't an alert.
  b.e[0].r.status = HaStatus::Unavailable;
  snprintf(b.e[0].r.state, sizeof b.e[0].r.state, "on");
  TEST_ASSERT_EQUAL(HaAlertChange::None, haCheckAlerts(b));
}

void test_ha_toggle() {
  HaBoard b;
  haConfigure(b, "light.kitchen,switch.fan,sensor.temp,lock.back_door,light.porch", "");
  haSet(b.e[0], "on");
  haSet(b.e[1], "off");
  haSet(b.e[2], "on");
  haSet(b.e[3], "locked");
  b.e[4].r.status = HaStatus::Unavailable;
  TEST_ASSERT_TRUE(haCanToggle(b.e[0]));
  TEST_ASSERT_TRUE(haCanToggle(b.e[1]));
  TEST_ASSERT_FALSE(haCanToggle(b.e[2]));  // a sensor
  TEST_ASSERT_FALSE(haCanToggle(b.e[3]));  // never a lock
  TEST_ASSERT_FALSE(haCanToggle(b.e[4]));
  char body[64];
  haToggleBody(b.e[0], body, sizeof body);
  TEST_ASSERT_EQUAL_STRING("{\"entity_id\":\"light.kitchen\"}", body);
}

void test_wifi_join_code_escapes_all() {
  char b[128];
  // Every special character in the Wi-Fi QR format, in both the name and the password.
  wifiJoinCode("Atlas;1,2:3\\4\"", "p;a,s:s\\w\"d", b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("WIFI:T:WPA;S:Atlas\\;1\\,2\\:3\\\\4\\\";P:p\\;a\\,s\\:s\\\\w\\\"d;;", b);
  // Plain names are left alone.
  wifiJoinCode("Atlas", "truck-pass 1", b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("WIFI:T:WPA;S:Atlas;P:truck-pass 1;;", b);
  // Never ends on a lone backslash when cut short.
  char small[20];
  wifiJoinCode("Atlas", ";;;;;;;;;;", small, sizeof small);
  size_t l = strlen(small);
  TEST_ASSERT_TRUE(l < sizeof small);
  size_t bs = 0;
  for (size_t i = l; i > 0 && small[i - 1] == '\\'; i--) bs++;
  TEST_ASSERT_EQUAL(0, bs % 2);
}

// ---------- BLE reports ----------
void test_report_summary_frame() {
  char b[256];
  size_t n = summaryFrame("atlas", "Asleep, 3 h ago", 1764300000, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("{\"m\":\"atlas\",\"t\":\"sum\",\"s\":\"Asleep, 3 h ago\",\"ts\":1764300000}", b);
  TEST_ASSERT_EQUAL(strlen(b), n);
  summaryFrame("titan", "Say \"hi\" \\ now\n", 0, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("{\"m\":\"titan\",\"t\":\"sum\",\"s\":\"Say \\\"hi\\\" \\\\ now \"}", b);
  char m[8], t[8];
  TEST_ASSERT_TRUE(peekFrame(b, strlen(b), m, sizeof m, t, sizeof t));
  TEST_ASSERT_EQUAL_STRING("titan", m);
  TEST_ASSERT_EQUAL_STRING("sum", t);
  // Bad mod ids and no room.
  TEST_ASSERT_EQUAL(0, summaryFrame("a\"b", "x", 0, b, sizeof b));
  TEST_ASSERT_EQUAL(0, summaryFrame("", "x", 0, b, sizeof b));
  char tiny[10];
  TEST_ASSERT_EQUAL(0, summaryFrame("atlas", "x", 0, tiny, sizeof tiny));
}

void test_report_summary_truncates() {
  char text[600], b[512];
  for (int i = 0; i < 599; i++) text[i] = i % 3 == 0 ? '"' : 'a';
  text[599] = 0;
  size_t n = summaryFrame("atlas", text, 1764300000, b, sizeof b);
  TEST_ASSERT_TRUE(n <= kFrameMax);
  TEST_ASSERT_EQUAL(strlen(b), n);
  TEST_ASSERT_NOT_NULL(strstr(b, "...\",\"ts\":1764300000}"));
  char m[8], t[8];
  TEST_ASSERT_TRUE(peekFrame(b, n, m, sizeof m, t, sizeof t));  // still valid JSON
  // UTF-8 is never cut in the middle: "°" is 2 bytes.
  char deg[400] = "";
  for (int i = 0; i < 150; i++) strcat(deg, "\xC2\xB0");
  n = summaryFrame("atlas", deg, 0, b, sizeof b);
  TEST_ASSERT_TRUE(n <= kFrameMax);
  const char* s = strstr(b, "\"s\":\"") + 5;
  const char* dots = strstr(b, "...");
  TEST_ASSERT_NOT_NULL(dots);
  TEST_ASSERT_EQUAL(0, (dots - s) % 2);
  // A small buffer caps it too.
  char sm[64];
  n = summaryFrame("atlas", text, 0, sm, sizeof sm);
  TEST_ASSERT_TRUE(n > 0 && n < sizeof sm);
  TEST_ASSERT_TRUE(peekFrame(sm, n, m, sizeof m, t, sizeof t));
}

void test_report_battery_frame() {
  char b[80];
  batteryFrame(3921, 71, 0, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("{\"m\":\"dash\",\"t\":\"bat\",\"v\":3.92,\"pct\":71}", b);
  batteryFrame(3996, 99, 1764300000, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("{\"m\":\"dash\",\"t\":\"bat\",\"v\":4.00,\"pct\":99,\"ts\":1764300000}", b);
  char tiny[16];
  TEST_ASSERT_EQUAL(0, batteryFrame(3921, 71, 0, tiny, sizeof tiny));
}

void test_report_alert_frame() {
  AtlasState s;
  char b[256];
  TEST_ASSERT_EQUAL(0, atlasAlertFrame(s, 0, b, sizeof b));  // no alert yet
  const char* f = "{\"m\":\"atlas\",\"t\":\"alert\",\"s\":88,\"id\":\"a_17\",\"k\":\"cooler\",\"lvl\":2,\"msg\":\"Cooler at 6 C\",\"snap\":1}";
  s.apply(f, strlen(f), 1000);
  size_t n = atlasAlertFrame(s, 1764300000, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING(
      "{\"m\":\"atlas\",\"t\":\"alert\",\"id\":\"a_17\",\"k\":\"cooler\",\"lvl\":2,\"msg\":\"Cooler at 6 C\",\"snap\":1,\"ts\":1764300000}", b);
  TEST_ASSERT_EQUAL(strlen(b), n);
}

void test_report_ble_name() {
  const uint8_t mac[6] = {0x24, 0x6f, 0x28, 0x01, 0xa1, 0x0b};
  char b[16];
  bleName(mac, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("DASH-A10B", b);
}

void test_report_summary_gate() {
  SummaryGate g;
  TEST_ASSERT_TRUE(g.offer("All 12 up", 1000));    // first: at once
  TEST_ASSERT_FALSE(g.offer("All 12 up", 20000));  // same text: never again
  TEST_ASSERT_TRUE(g.offer("Plex is down", 20001)); // changed, gap over
  TEST_ASSERT_FALSE(g.offer("All 12 up", 25000));  // changed, inside 10 s
  TEST_ASSERT_FALSE(g.offer("All 12 up", 30000));
  TEST_ASSERT_TRUE(g.offer("All 12 up", 30001));   // goes out once the gap is over
  g.reset();
  TEST_ASSERT_TRUE(g.offer("All 12 up", 30002));   // a new phone gets it at once
  // millis() wrap
  SummaryGate w;
  TEST_ASSERT_TRUE(w.offer("a", 0xFFFFF000u));
  TEST_ASSERT_FALSE(w.offer("b", 0x00000100u));
  TEST_ASSERT_TRUE(w.offer("b", 0x00002000u + 10000));
}

void test_cfg_line() {
  char k[16], v[24];
  TEST_ASSERT_TRUE(dash::parseCfgLine("  wifi_ssid = My Home \r\n", k, sizeof k, v, sizeof v));
  TEST_ASSERT_EQUAL_STRING("wifi_ssid", k);
  TEST_ASSERT_EQUAL_STRING("My Home", v);
  TEST_ASSERT_TRUE(dash::parseCfgLine("wifi_pass=a#b=c", k, sizeof k, v, sizeof v));
  TEST_ASSERT_EQUAL_STRING("a#b=c", v);
  TEST_ASSERT_TRUE(dash::parseCfgLine("truck_pass=", k, sizeof k, v, sizeof v));
  TEST_ASSERT_EQUAL_STRING("", v);
  TEST_ASSERT_FALSE(dash::parseCfgLine("# wifi_ssid=x", k, sizeof k, v, sizeof v));
  TEST_ASSERT_FALSE(dash::parseCfgLine("   ", k, sizeof k, v, sizeof v));
  TEST_ASSERT_FALSE(dash::parseCfgLine("no equals", k, sizeof k, v, sizeof v));
  TEST_ASSERT_FALSE(dash::parseCfgLine("=x", k, sizeof k, v, sizeof v));
  TEST_ASSERT_FALSE(dash::parseCfgLine("k=this value is far too long for it", k, sizeof k, v, sizeof v));
}

static void test_screen_frames() {
  uint8_t pct = 0;
  auto p = [&](const char* j) { return dash::parseScreenFrame(j, strlen(j), pct); };
  TEST_ASSERT_TRUE(p("{\"m\":\"watch\",\"t\":\"req\"}") == dash::ScreenMsg::Req);
  TEST_ASSERT_TRUE(p("{\"m\":\"screen\",\"t\":\"bat\",\"pct\":80}") == dash::ScreenMsg::Bat);
  TEST_ASSERT_EQUAL_UINT8(80, pct);
  TEST_ASSERT_TRUE(p("{\"m\":\"watch\",\"t\":\"bat\",\"pct\":101}") == dash::ScreenMsg::None);
  // A screen can't speak for another mod.
  TEST_ASSERT_TRUE(p("{\"m\":\"atlas\",\"t\":\"req\"}") == dash::ScreenMsg::None);
}

static void test_screen_feed() {
  dash::ScreenFeed feed;
  char f[dash::kFrameMax + 1];
  TEST_ASSERT_EQUAL(0, feed.next(0, 0, 0, f, sizeof f));
  feed.summary("titan", "All 12 up");
  feed.summary("mesh", "ignored");
  TEST_ASSERT_TRUE(feed.next(0, 1000, 0, f, sizeof f) > 0);
  TEST_ASSERT_EQUAL_STRING("{\"m\":\"titan\",\"t\":\"sum\",\"s\":\"All 12 up\"}", f);
  TEST_ASSERT_EQUAL(0, feed.next(0, 1001, 0, f, sizeof f));
  // A change inside the gap waits; an alert doesn't.
  feed.summary("titan", "Plex is down");
  const char* a = "{\"m\":\"atlas\",\"t\":\"alert\",\"id\":\"a_1\",\"lvl\":2}";
  feed.alert(a, strlen(a), true);
  TEST_ASSERT_TRUE(feed.next(0, 2000, 0, f, sizeof f) > 0);
  TEST_ASSERT_EQUAL_STRING(a, f);
  TEST_ASSERT_EQUAL(0, feed.next(0, 2001, 0, f, sizeof f));
  TEST_ASSERT_TRUE(feed.next(0, 1000 + dash::ScreenFeed::kMinGapMs, 0, f, sizeof f) > 0);
  // Asking gets everything current again, the open alert first.
  feed.refresh(0);
  TEST_ASSERT_TRUE(feed.next(0, 30000, 0, f, sizeof f) > 0);
  TEST_ASSERT_EQUAL_STRING(a, f);
  TEST_ASSERT_TRUE(feed.next(0, 30000, 0, f, sizeof f) > 0);
  // A cleared alert goes out once, and not to a screen that asks later.
  const char* c = "{\"m\":\"atlas\",\"t\":\"alert\",\"id\":\"a_1\",\"lvl\":0}";
  feed.alert(c, strlen(c), false);
  TEST_ASSERT_TRUE(feed.next(0, 40000, 0, f, sizeof f) > 0);
  TEST_ASSERT_EQUAL_STRING(c, f);
  feed.refresh(1);
  TEST_ASSERT_TRUE(feed.next(1, 40000, 0, f, sizeof f) > 0);
  TEST_ASSERT_NOT_NULL(strstr(f, "titan"));
  // Forgetting a line stops it.
  feed.summary("titan", "");
  feed.refresh(1);
  TEST_ASSERT_EQUAL(0, feed.next(1, 60000, 0, f, sizeof f));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_cfg_line);
  RUN_TEST(test_battery_ends);
  RUN_TEST(test_battery_interpolates);
  RUN_TEST(test_battery_never_rises_as_voltage_falls);
  RUN_TEST(test_battery_filter_smooths);
  RUN_TEST(test_button_ignores_bounce);
  RUN_TEST(test_button_click);
  RUN_TEST(test_button_long_press);
  RUN_TEST(test_button_survives_millis_wrap);
  RUN_TEST(test_backoff_doubles_and_caps);
  RUN_TEST(test_backoff_jitter_range);
  RUN_TEST(test_registry_skips_disabled);
  RUN_TEST(test_registry_revision_tracks_changes);
  RUN_TEST(test_registry_full);
  RUN_TEST(test_state_text_never_empty);
  RUN_TEST(test_glance_parses);
  RUN_TEST(test_glance_rejects_junk);
  RUN_TEST(test_glance_caps_and_clips);
  RUN_TEST(test_glance_words);
  RUN_TEST(test_glance_rows);
  RUN_TEST(test_glance_stage_and_throwaway);
  RUN_TEST(test_ascii_copy_bounds);
  RUN_TEST(test_mods_route_by_id);
  RUN_TEST(test_mods_screens_skip_disabled);
  RUN_TEST(test_peek_frame_rejects);
  RUN_TEST(test_mod_setting_cycles);
  RUN_TEST(test_registry_problem_override);
  RUN_TEST(test_atlas_obd_and_units);
  RUN_TEST(test_atlas_live_stale_asleep);
  RUN_TEST(test_atlas_codes_words);
  RUN_TEST(test_atlas_codes_cap);
  RUN_TEST(test_atlas_sync_weather_power_gps);
  RUN_TEST(test_atlas_warnings);
  RUN_TEST(test_atlas_summary);
  RUN_TEST(test_age_text);
  RUN_TEST(test_safe_file_name);
  RUN_TEST(test_numbered_name);
  RUN_TEST(test_fmt_bytes);
  RUN_TEST(test_wifi_join_code);
  RUN_TEST(test_share_password);
  RUN_TEST(test_media_kind);
  RUN_TEST(test_jpeg_scale);
  RUN_TEST(test_mjpeg_frames);
  RUN_TEST(test_atlas_sync_helpers);
  RUN_TEST(test_titan_glance);
  RUN_TEST(test_atlas_power_source);
  RUN_TEST(test_fob_status);
  RUN_TEST(test_atlas_alerts);
  RUN_TEST(test_atlas_attitude);
  RUN_TEST(test_atlas_power_sys);
  RUN_TEST(test_atlas_lights);
  RUN_TEST(test_atlas_cams);
  RUN_TEST(test_mesh_nodes);
  RUN_TEST(test_atlas_water);
  RUN_TEST(test_attitude_ground_span);
  RUN_TEST(test_ha_configure);
  RUN_TEST(test_ha_parse_state);
  RUN_TEST(test_ha_parse_time);
  RUN_TEST(test_ha_words_and_summary);
  RUN_TEST(test_ha_alert_seen);
  RUN_TEST(test_ha_toggle);
  RUN_TEST(test_wifi_join_code_escapes_all);
  RUN_TEST(test_report_summary_frame);
  RUN_TEST(test_report_summary_truncates);
  RUN_TEST(test_report_battery_frame);
  RUN_TEST(test_report_alert_frame);
  RUN_TEST(test_report_ble_name);
  RUN_TEST(test_report_summary_gate);
  RUN_TEST(test_screen_frames);
  RUN_TEST(test_screen_feed);
  return UNITY_END();
}
