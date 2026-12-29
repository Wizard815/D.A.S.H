// Companion screens (docs/mods/screens.md): the watch and the truck screen.
// The pure parts: what each screen is owed and reading what it sends. The
// frames are the ones the phone gets (report.h), so there is one format.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "mod.h"

namespace dash {

enum class ScreenMsg : uint8_t { None, Req, Bat };

// A frame from a screen: {"m":"watch"|"screen","t":"req"} or
// {"m":..,"t":"bat","pct":0-100}. Anything else is None, whatever it claims.
ScreenMsg parseScreenFrame(const char* json, size_t len, uint8_t& pct);

class ScreenFeed {
 public:
  static constexpr int kScreens = 2;
  static constexpr uint32_t kMinGapMs = 10000;  // per summary and battery, per screen

  // The latest line of "atlas", "titan" or "faith"; other ids are ignored.
  // Empty or null forgets it.
  void summary(const char* mod, const char* text);
  // An Atlas alert frame. open false: it cleared; send that once.
  void alert(const char* json, size_t len, bool open);
  void battery(uint32_t mv, uint8_t pct);
  // The screen asked: everything current goes to it again.
  void refresh(int screen);
  // The next frame due for a screen, one per call. 0 when there is nothing.
  size_t next(int screen, uint32_t nowMs, uint32_t ts, char* buf, size_t n);

 private:
  static constexpr int kSums = 3;
  static constexpr int kAlert = kSums, kBat = kSums + 1, kItems = kSums + 2;
  struct Sent {
    uint32_t rev = 0, at = 0;
    bool any = false;
  };
  char sum_[kSums][96] = {};
  char alert_[kFrameMax + 1] = {};
  size_t alertLen_ = 0;
  bool alertOpen_ = false;
  uint32_t mv_ = 0;
  uint8_t pct_ = 0;
  uint32_t rev_[kItems] = {};  // 0: nothing to send
  uint32_t serial_ = 0;
  Sent sent_[kScreens][kItems] = {};
};

}  // namespace dash
