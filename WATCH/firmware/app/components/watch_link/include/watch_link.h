// The phone link and what it shows: pairing code, incoming call, messages.
#pragma once
#include "lvgl.h"

// Call once, without the LVGL lock, after the launcher has started.
void watch_link_start(lv_display_t *display);
