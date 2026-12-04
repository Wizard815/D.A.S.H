// The other Atlas mods on DASH: Power, Lights, Cams and Mesh. Each is a
// DASH mod with its own screen and Home card; their frames come on the
// Atlas link and the Atlas mod hands them over (AtlasSub). Commands and
// pictures go over truckd's HTTP API with the owner token, never as frames.
// Frames: docs/mods/atlas-protocol.md, "More mods". Setup: docs/mods/atlas-more.md.
#pragma once
#include <Arduino.h>

#include "atlas_mod.h"
#include "atlas_more.h"
#include "mod.h"
#include "view.h"

// Shared by the four: "Up" while Atlas is live and this mod has heard its
// frame, never a problem when the truck is asleep.
class AtlasSubMod : public dash::Mod, public dash::ModView, public AtlasSub {
 public:
  void begin() override { AtlasMod::addSub(this); }
  void loop(uint32_t nowMs, bool netUp) override;
  dash::LinkState state() const override;
  const char* detail() const override { return detail_; }
  bool problem() const override { return false; }
  bool hasScreen() const override { return true; }
  dash::ModView* view() override { return this; }

 protected:
  virtual bool heard() const = 0;
  void heardNow(uint32_t now) { heardAt_ = now ? now : 1; }
  bool open_ = false;
  uint32_t heardAt_ = 0;
  char detail_[56] = "";
};

class PowerMod : public AtlasSubMod {
 public:
  const char* id() const override { return "power"; }
  const char* name() const override { return "Power"; }
  bool homeCard(dash::HomeCard& c, uint32_t nowMs) const override;
  bool atlasFrame(const char* t, const char* json, size_t len, uint32_t nowMs) override;
  void opened() override;
  bool dirty(uint32_t nowMs) override;
  void draw(uint32_t nowMs, bool full) override;
  void tap(int, int, uint32_t) override {}
  void closed() override { open_ = false; }

 private:
  bool heard() const override { return p_.have; }
  dash::AtlasPowerSys p_;
  uint32_t rev_ = 0, drawnRev_ = UINT32_MAX, lastBle_ = 0;
};

class WaterMod : public AtlasSubMod {
 public:
  const char* id() const override { return "water"; }
  const char* name() const override { return "Water"; }
  bool homeCard(dash::HomeCard& c, uint32_t nowMs) const override;
  bool atlasFrame(const char* t, const char* json, size_t len, uint32_t nowMs) override;
  void opened() override;
  bool dirty(uint32_t nowMs) override { return w_.rev != drawnRev_; }
  void draw(uint32_t nowMs, bool full) override;
  void tap(int, int, uint32_t) override {}
  void closed() override { open_ = false; }

 private:
  bool heard() const override { return w_.have; }
  dash::AtlasWater w_;
  uint32_t drawnRev_ = UINT32_MAX, lastBle_ = 0;
};

class LightsMod : public AtlasSubMod {
 public:
  const char* id() const override { return "lights"; }
  const char* name() const override { return "Lights"; }
  bool homeCard(dash::HomeCard& c, uint32_t nowMs) const override;
  bool atlasFrame(const char* t, const char* json, size_t len, uint32_t nowMs) override;
  void opened() override;
  bool dirty(uint32_t nowMs) override;
  void draw(uint32_t nowMs, bool full) override;
  void tap(int x, int y, uint32_t nowMs) override;
  void closed() override { open_ = false; }

 private:
  bool heard() const override { return l_.have; }
  void send(int ch, bool on, int lvl);
  dash::AtlasLights l_;
  int dimCh_ = -1;  // the dimmable light the Dim row works on
  uint32_t drawnRev_ = UINT32_MAX, msgRev_ = 0, drawnMsgRev_ = UINT32_MAX;
  char msg_[64] = "";
};

class CamsMod : public AtlasSubMod {
 public:
  const char* id() const override { return "cams"; }
  const char* name() const override { return "Cams"; }
  void loop(uint32_t nowMs, bool netUp) override;
  bool homeCard(dash::HomeCard& c, uint32_t nowMs) const override;
  bool atlasFrame(const char* t, const char* json, size_t len, uint32_t nowMs) override;
  void opened() override;
  bool dirty(uint32_t nowMs) override;
  void draw(uint32_t nowMs, bool full) override;
  void tap(int x, int y, uint32_t nowMs) override;
  void closed() override;

 private:
  bool heard() const override { return c_.have; }
  bool fetch();
  dash::AtlasCams c_;
  uint8_t cam_ = 0;
  bool paused_ = false;
  uint8_t* buf_ = nullptr;  // the latest JPEG, only while the screen is open
  size_t len_ = 0;
  uint32_t frameRev_ = 0, drawnFrameRev_ = UINT32_MAX, camsRev_ = 0, drawnCamsRev_ = UINT32_MAX;
  uint32_t nextFetch_ = 0, gotAt_ = 0, frames_ = 0, fpsAt_ = 0;
  float fps_ = 0;
  char msg_[64] = "";
};

class MeshMod : public AtlasSubMod {
 public:
  const char* id() const override { return "mesh"; }
  const char* name() const override { return "Mesh"; }
  void loop(uint32_t nowMs, bool netUp) override;
  bool homeCard(dash::HomeCard& c, uint32_t nowMs) const override;
  bool atlasFrame(const char* t, const char* json, size_t len, uint32_t nowMs) override;
  void opened() override;
  bool dirty(uint32_t nowMs) override;
  void draw(uint32_t nowMs, bool full) override;
  void tap(int x, int y, uint32_t nowMs) override;
  void closed() override { open_ = false; }

 private:
  bool heard() const override { return nodes_.count > 0; }
  bool center(double* lat, double* lon) const;
  void drawList(uint32_t now);
  void drawMap(uint32_t now);
  void getPack();
  dash::MeshNodes nodes_;
  uint8_t page_ = 0, listPage_ = 0;
  int8_t zoom_ = 13;
  int picked_ = -1;  // node tapped on the map
  bool wantPack_ = false;
  uint32_t drawnRev_ = UINT32_MAX, tick_ = 0;
  char msg_[64] = "";
};
