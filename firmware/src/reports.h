// What mods tell the outside: the phone (Bluetooth) and the companion
// screens (ESP-NOW) get the same words.
#pragma once
#include <stddef.h>

namespace dash {
struct AtlasState;
}

namespace reports {

// A mod's latest summary line (its Home card words).
void summary(const char* mod, const char* text);
// An Atlas alert, as it came.
void atlasAlert(const char* json, size_t len, const dash::AtlasState& s);

}  // namespace reports
