// Fob logic for the Atlas bridge: the start schedule and the rules a start
// must pass. Pure functions on plain data, so they're tested on the computer
// (pio test -e native). Local time comes in as a struct tm; the caller turns
// the clock into local time with its time zone.
#pragma once
#include <stdint.h>
#include <string.h>
#include <time.h>

namespace fob {

enum Action : uint8_t { kNone = 0, kStart = 1, kLock = 2, kUnlockDriver = 3, kUnlockAll = 4 };

inline const char* actionName(uint8_t a) {
  switch (a) {
    case kStart: return "start";
    case kLock: return "lock";
    case kUnlockDriver: return "unlock_driver";
    case kUnlockAll: return "unlock_all";
    default: return "none";
  }
}

inline uint8_t actionFrom(const char* s) {
  if (!s) return kNone;
  for (uint8_t a = kStart; a <= kUnlockAll; a++)
    if (!strcmp(s, actionName(a))) return a;
  return kNone;
}

constexpr int kMaxEntries = 8;
constexpr int kMaxSkipDays = 4;
constexpr int kLateMin = 5;           // a wake up to 5 min late still runs the entry
constexpr int64_t kStartGapS = 600;   // no start within 10 min of the last one
constexpr uint8_t kMaxScheduledPerDay = 3;

struct Entry {
  uint8_t days;     // bit 0 Sunday ... bit 6 Saturday
  uint16_t minute;  // minutes after local midnight, 0-1439
  uint8_t action;   // Action
};

struct Schedule {
  uint8_t version = 1;
  uint8_t n = 0;
  Entry e[kMaxEntries] = {};
  bool skipNext = false;              // skip the next entry that comes due
  int64_t pauseUntil = 0;             // unix s: nothing runs before this (vacation)
  uint32_t skipDays[kMaxSkipDays] = {};  // local dates as yyyymmdd (days off)
};

inline uint32_t ymd(const tm& t) {
  return (uint32_t)((t.tm_year + 1900) * 10000 + (t.tm_mon + 1) * 100 + t.tm_mday);
}

inline bool validEntry(const Entry& e) {
  return e.days && e.days < 0x80 && e.minute < 1440 && e.action >= kStart && e.action <= kUnlockAll;
}

// Whether today is off: paused until a later time, or a skipped date.
inline bool dayOff(const Schedule& s, const tm& t, int64_t now) {
  if (now < s.pauseUntil) return true;
  uint32_t today = ymd(t);
  for (uint32_t d : s.skipDays)
    if (d && d == today) return true;
  return false;
}

// The entry due now (its minute passed less than kLateMin ago) that hasn't
// run today, or -1. ranDay[i] holds the yyyymmdd entry i last ran (or was
// skipped) on.
inline int dueEntry(const Schedule& s, const tm& t, const uint32_t ranDay[kMaxEntries]) {
  int nowMin = t.tm_hour * 60 + t.tm_min;
  uint32_t today = ymd(t);
  for (int i = 0; i < s.n && i < kMaxEntries; i++) {
    const Entry& e = s.e[i];
    if (!validEntry(e) || !((e.days >> t.tm_wday) & 1)) continue;
    int late = nowMin - e.minute;
    if (late < 0 || late > kLateMin) continue;
    if (ranDay[i] == today) continue;
    return i;
  }
  return -1;
}

// Seconds from now until the next entry's minute, or 0 when there's none.
// Days off aren't taken out: the wake finds them off and sleeps again.
inline uint32_t secondsToNext(const Schedule& s, const tm& t) {
  long nowS = (t.tm_hour * 60L + t.tm_min) * 60L + t.tm_sec;
  uint32_t best = 0;
  for (int i = 0; i < s.n && i < kMaxEntries; i++) {
    const Entry& e = s.e[i];
    if (!validEntry(e)) continue;
    for (int d = 0; d <= 7; d++) {
      int wday = (t.tm_wday + d) % 7;
      if (!((e.days >> wday) & 1)) continue;
      long secs = d * 86400L + e.minute * 60L - nowS;
      if (secs <= 0) continue;
      if (!best || (uint32_t)secs < best) best = (uint32_t)secs;
      break;
    }
  }
  return best;
}

struct Guard {
  bool ignitionOn = false;   // from the ACC sense pin; false when there isn't one
  bool scheduled = false;    // from the schedule (no person asked just now)
  bool atHome = false;       // a home Wi-Fi name is in range
  bool homeOutside = false;  // the home spot is outside, not in a garage
  int64_t lastStart = -100000;
  uint8_t startsToday = 0;   // scheduled starts so far today
};

// Why a start must not happen, or nullptr when it may. Lock and unlock
// aren't checked: they're what the fob already does in your pocket.
inline const char* refuseStart(const Guard& g, int64_t now) {
  if (g.ignitionOn) return "the ignition is on";
  if (now - g.lastStart < kStartGapS) return "the last start was under 10 minutes ago";
  if (g.scheduled && g.atHome && !g.homeOutside)
    return "at home, maybe in the garage: scheduled starts don't run there";
  if (g.scheduled && g.startsToday >= kMaxScheduledPerDay) return "already 3 scheduled starts today";
  return nullptr;
}

// A press sequence for one action: pairs of (button, hold ms) with a gap
// between them. Buttons: 0 lock, 1 unlock, 2 start.
struct Press {
  uint8_t button;
  uint16_t holdMs;
};
constexpr uint16_t kGapMs = 800;

inline int presses(uint8_t action, Press out[3]) {
  switch (action) {
    case kStart:  // GM: lock, then hold remote start about 4 s
      out[0] = {0, 500};
      out[1] = {2, 4000};
      return 2;
    case kLock:
      out[0] = {0, 500};
      return 1;
    case kUnlockDriver:
      out[0] = {1, 500};
      return 1;
    case kUnlockAll:
      out[0] = {1, 500};
      out[1] = {1, 500};
      return 2;
    default:
      return 0;
  }
}

}  // namespace fob
