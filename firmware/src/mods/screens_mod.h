// The Screens mod: the watch and the truck screen, over ESP-NOW. DASH sends
// them Atlas alerts, the Atlas, T.I.T.A.N and FAITH summary lines and its
// battery. View only: nothing a screen sends can do anything but ask again.
// docs/mods/screens.md. Build flag: DASH_MOD_SCREENS.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "mod.h"
#include "screens.h"
#include "view.h"

#ifndef DASH_MOD_SCREENS
#define DASH_MOD_SCREENS 1
#endif

namespace dash {
struct AtlasState;
}

namespace screens {
#if DASH_MOD_SCREENS
void summary(const char* mod, const char* text);
void atlasAlert(const char* json, size_t len, const dash::AtlasState& s);
// An ESP-NOW frame. True when it came from a screen: it goes to no other mod.
bool take(const uint8_t from[6], const char* json, size_t len, uint32_t nowMs);
#else
inline void summary(const char*, const char*) {}
inline void atlasAlert(const char*, size_t, const dash::AtlasState&) {}
inline bool take(const uint8_t*, const char*, size_t, uint32_t) { return false; }
#endif
}  // namespace screens

#if DASH_MOD_SCREENS
class ScreensMod : public dash::Mod, public dash::ModView {
 public:
  ScreensMod();
  const char* id() const override { return "screens"; }
  const char* name() const override { return "Screens"; }
  void begin() override;
  void loop(uint32_t nowMs, bool netUp) override;
  dash::LinkState state() const override;
  const char* detail() const override { return detail_; }
  bool problem() const override { return configError_; }

  int settingCount() const override { return 1; }
  dash::ModSetting* setting(int i) override { return i == 0 ? &faith_ : nullptr; }
  void settingChanged(int) override;

  bool hasScreen() const override { return true; }
  dash::ModView* view() override { return this; }
  bool homeCard(dash::HomeCard& c, uint32_t nowMs) const override;

  bool dirty(uint32_t nowMs) override;
  void draw(uint32_t nowMs, bool full) override;
  void tap(int, int, uint32_t) override {}

 private:
  bool live(int i, uint32_t nowMs) const;
  void words(int i, uint32_t nowMs, char* out, size_t n) const;
  dash::ModSetting faith_;
  bool configError_ = false;
  uint32_t lastBat_ = 0, drawnAt_ = 0;
  char detail_[56] = "";
};
#endif
