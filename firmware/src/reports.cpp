#include "reports.h"

#include "ble_reports.h"
#include "mods/screens_mod.h"

namespace reports {

void summary(const char* mod, const char* text) {
  ble_reports::summary(mod, text);
  screens::summary(mod, text);
}

void atlasAlert(const char* json, size_t len, const dash::AtlasState& s) {
  ble_reports::atlasAlert(json, len, s);
  screens::atlasAlert(json, len, s);
}

}  // namespace reports
