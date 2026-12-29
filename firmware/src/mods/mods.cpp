#include "mods.h"

#include "espnow_bus.h"
#include "settings.h"

#ifndef DASH_MOD_FAITH
#define DASH_MOD_FAITH 1
#endif
#if DASH_MOD_FAITH
#include "faith_mod.h"
#endif
#ifndef DASH_MOD_ATLAS
#define DASH_MOD_ATLAS 1
#endif
#if DASH_MOD_ATLAS
#include "atlas_mod.h"
#include "atlas_subs.h"
#endif
// Add-ons that ride on Atlas (docs/mods/atlas-more.md).
#ifndef DASH_MOD_POWER
#define DASH_MOD_POWER 1
#endif
#ifndef DASH_MOD_LIGHTS
#define DASH_MOD_LIGHTS 1
#endif
#ifndef DASH_MOD_CAMS
#define DASH_MOD_CAMS 1
#endif
#ifndef DASH_MOD_WATER
#define DASH_MOD_WATER 1
#endif
#ifndef DASH_MOD_MESH
#define DASH_MOD_MESH 1
#endif
#ifndef DASH_MOD_TITAN
#define DASH_MOD_TITAN 1
#endif
#if DASH_MOD_TITAN
#include "titan_mod.h"
#endif
#ifndef DASH_MOD_HA
#define DASH_MOD_HA 1
#endif
#if DASH_MOD_HA
#include "ha_mod.h"
#endif
#include "screens_mod.h"

namespace mods {

namespace {
#if DASH_MOD_FAITH
FaithMod faith;
#endif
#if DASH_MOD_ATLAS
AtlasMod atlas;
#if DASH_MOD_POWER
PowerMod power;
#endif
#if DASH_MOD_LIGHTS
LightsMod lights;
#endif
#if DASH_MOD_CAMS
CamsMod cams;
#endif
#if DASH_MOD_WATER
WaterMod water;
#endif
#if DASH_MOD_MESH
MeshMod mesh;
#endif
#endif
#if DASH_MOD_TITAN
TitanMod titan;
#endif
#if DASH_MOD_HA
HaMod ha;
#endif
#if DASH_MOD_SCREENS
ScreensMod screensMod;
#endif

void add(dash::ModList& list, dash::Registry& links, dash::Mod* m) {
  m->enabled = settings::linkEnabled(m->name(), true);
  for (int i = 0; i < m->settingCount(); i++) {
    dash::ModSetting* s = m->setting(i);
    s->set(settings::modValue(m->id(), s->key, s->value));
  }
  list.add(m);
  links.add(m);
}
}  // namespace

void addAll(dash::ModList& list, dash::Registry& links) {
#if DASH_MOD_FAITH
  add(list, links, &faith);
#endif
#if DASH_MOD_ATLAS
  add(list, links, &atlas);
#if DASH_MOD_POWER
  add(list, links, &power);
#endif
#if DASH_MOD_LIGHTS
  add(list, links, &lights);
#endif
#if DASH_MOD_CAMS
  add(list, links, &cams);
#endif
#if DASH_MOD_WATER
  add(list, links, &water);
#endif
#if DASH_MOD_MESH
  add(list, links, &mesh);
#endif
#endif
#if DASH_MOD_TITAN
  add(list, links, &titan);
#endif
#if DASH_MOD_HA
  add(list, links, &ha);
#endif
#if DASH_MOD_SCREENS
  add(list, links, &screensMod);
#endif
  // Next: Overseer, Argos (docs/mods/README.md).
  // Three or more with a screen share a "Mods" tab.
}

void settingChanged(dash::Mod* m, int i) {
  dash::ModSetting* s = m->setting(i);
  if (!s) return;
  settings::setModValue(m->id(), s->key, s->value);
  m->settingChanged(i);
}

void pump(dash::ModList& list, uint32_t now) {
  if (!espnow::up()) return;
  char buf[dash::kFrameMax + 1];
  size_t len;
  uint8_t from[6];
  // A few per pass, so a chatty sender can't hold up the screen.
  for (int i = 0; i < 4 && espnow::next(buf, sizeof buf, len, from); i++)
    if (!screens::take(from, buf, len, now)) list.route(buf, len, dash::Via::EspNow, now);
}

}  // namespace mods
