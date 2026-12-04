// Settings from /dash.cfg on the SD card, falling back to secrets.h.
#pragma once

namespace devcfg {
// Reads /dash.cfg once, before the Files link mounts the card. Safe without a card.
void load();
const char* wifiSsid();
const char* wifiPass();
const char* truckSsid();
const char* truckPass();
const char* tz();
bool fromCard();  // true when /dash.cfg was read
}  // namespace devcfg
