#include <fob_core.h>
#include <unity.h>

using namespace fob;

void setUp() {}
void tearDown() {}

static tm at(int year, int mon, int day, int wday, int h, int m, int s = 0) {
  tm t = {};
  t.tm_year = year - 1900;
  t.tm_mon = mon - 1;
  t.tm_mday = day;
  t.tm_wday = wday;
  t.tm_hour = h;
  t.tm_min = m;
  t.tm_sec = s;
  return t;
}

static Schedule weekdays7am() {
  Schedule s;
  s.n = 1;
  s.e[0] = {0b0111110, 7 * 60, kStart};  // Mon-Fri 07:00
  return s;
}

void test_fob_due_on_time_and_a_little_late() {
  Schedule s = weekdays7am();
  uint32_t ran[kMaxEntries] = {};
  TEST_ASSERT_EQUAL(0, dueEntry(s, at(2026, 12, 1, 2, 7, 0), ran));
  TEST_ASSERT_EQUAL(0, dueEntry(s, at(2026, 12, 1, 2, 7, 5), ran));
  TEST_ASSERT_EQUAL(-1, dueEntry(s, at(2026, 12, 1, 2, 7, 6), ran));
  TEST_ASSERT_EQUAL(-1, dueEntry(s, at(2026, 12, 1, 2, 6, 59), ran));
}

void test_fob_not_due_on_weekend_or_twice() {
  Schedule s = weekdays7am();
  uint32_t ran[kMaxEntries] = {};
  TEST_ASSERT_EQUAL(-1, dueEntry(s, at(2026, 12, 6, 0, 7, 0), ran));  // Sunday
  ran[0] = 20261201;
  TEST_ASSERT_EQUAL(-1, dueEntry(s, at(2026, 12, 1, 2, 7, 1), ran));
  TEST_ASSERT_EQUAL(0, dueEntry(s, at(2026, 12, 2, 3, 7, 1), ran));  // next day
}

void test_fob_seconds_to_next() {
  Schedule s = weekdays7am();
  TEST_ASSERT_EQUAL_UINT32(3600, secondsToNext(s, at(2026, 12, 1, 2, 6, 0)));
  // Friday 08:00 -> Monday 07:00 = 2 days 23 h
  TEST_ASSERT_EQUAL_UINT32(2 * 86400 + 23 * 3600, secondsToNext(s, at(2026, 12, 4, 5, 8, 0)));
  Schedule empty;
  TEST_ASSERT_EQUAL_UINT32(0, secondsToNext(empty, at(2026, 12, 1, 2, 6, 0)));
}

void test_fob_day_off() {
  Schedule s = weekdays7am();
  tm t = at(2026, 12, 24, 4, 7, 0);
  TEST_ASSERT_FALSE(dayOff(s, t, 1000));
  s.skipDays[1] = 20261224;
  TEST_ASSERT_TRUE(dayOff(s, t, 1000));
  s.skipDays[1] = 0;
  s.pauseUntil = 2000;
  TEST_ASSERT_TRUE(dayOff(s, t, 1000));
  TEST_ASSERT_FALSE(dayOff(s, t, 2000));
}

void test_fob_refuse_start_rules() {
  Guard g;
  TEST_ASSERT_NULL(refuseStart(g, 100000));
  g.ignitionOn = true;
  TEST_ASSERT_NOT_NULL(refuseStart(g, 100000));
  g = Guard();
  g.lastStart = 100000 - 599;
  TEST_ASSERT_NOT_NULL(refuseStart(g, 100000));
  g.lastStart = 100000 - 600;
  TEST_ASSERT_NULL(refuseStart(g, 100000));
}

void test_fob_scheduled_start_never_at_home_in_garage() {
  Guard g;
  g.scheduled = true;
  g.atHome = true;
  TEST_ASSERT_NOT_NULL(refuseStart(g, 100000));
  g.homeOutside = true;
  TEST_ASSERT_NULL(refuseStart(g, 100000));
  // A person pressing start on the phone isn't stopped by the home rule.
  g.homeOutside = false;
  g.scheduled = false;
  TEST_ASSERT_NULL(refuseStart(g, 100000));
}

void test_fob_three_scheduled_starts_a_day() {
  Guard g;
  g.scheduled = true;
  g.startsToday = 3;
  TEST_ASSERT_NOT_NULL(refuseStart(g, 100000));
  g.scheduled = false;
  TEST_ASSERT_NULL(refuseStart(g, 100000));
}

void test_fob_presses_and_names() {
  Press p[3];
  TEST_ASSERT_EQUAL(2, presses(kStart, p));
  TEST_ASSERT_EQUAL(2, p[1].button);
  TEST_ASSERT_EQUAL(4000, p[1].holdMs);
  TEST_ASSERT_EQUAL(2, presses(kUnlockAll, p));
  TEST_ASSERT_EQUAL(0, presses(kNone, p));
  TEST_ASSERT_EQUAL(kUnlockDriver, actionFrom("unlock_driver"));
  TEST_ASSERT_EQUAL(kNone, actionFrom("open_sesame"));
  TEST_ASSERT_FALSE(validEntry({0, 60, kStart}));
  TEST_ASSERT_FALSE(validEntry({1, 1440, kStart}));
  TEST_ASSERT_FALSE(validEntry({1, 60, 9}));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_fob_due_on_time_and_a_little_late);
  RUN_TEST(test_fob_not_due_on_weekend_or_twice);
  RUN_TEST(test_fob_seconds_to_next);
  RUN_TEST(test_fob_day_off);
  RUN_TEST(test_fob_refuse_start_rules);
  RUN_TEST(test_fob_scheduled_start_never_at_home_in_garage);
  RUN_TEST(test_fob_three_scheduled_starts_a_day);
  RUN_TEST(test_fob_presses_and_names);
  return UNITY_END();
}
