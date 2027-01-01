// Stands in for firmware/src/ble_reports.cpp: no Bluetooth here. The pairing
// screen can still be shown (the pair command).
#include "ble_reports.h"

#include <stdio.h>

uint32_t simPasskey = 0;

namespace ble_reports {
void begin() {}
void loop(uint32_t) {}
void summary(const char*, const char*) {}
void frame(const char* json, size_t len) { fprintf(stderr, "to phone: %.*s\n", (int)len, json); }
void atlasAlert(const char* json, size_t len, const dash::AtlasState&) { frame(json, len); }
bool listening() { return false; }
uint32_t passkey() { return simPasskey; }
void rejectPairing() { simPasskey = 0; }
void forgetPhones() {}
const char* status() { return "not in the simulator"; }
}  // namespace ble_reports
