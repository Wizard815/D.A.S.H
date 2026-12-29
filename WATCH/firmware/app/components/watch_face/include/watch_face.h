// The watch face: a full-screen layer over the launcher.
// Swipe up to reach the apps, hold to change the style. It comes back when the watch is idle.
#pragma once
#include "lvgl.h"

// Call once, with the LVGL lock held, after the launcher has started.
void watch_face_start(lv_display_t *display);
// Change the face from JSON and save it. Call with the LVGL lock held.
bool watch_face_set_config(const char *json);
