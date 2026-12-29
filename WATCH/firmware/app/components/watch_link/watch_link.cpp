#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <sys/time.h>
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "face_config.h"
#include "link_ble.h"
#include "link_frame.h"
#include "system_status.hpp"
#include "watch_face.h"
#include "watch_link.h"

namespace {

constexpr char TAG[] = "link";
lv_display_t *display_ = nullptr;
lv_obj_t *panel = nullptr;   // one overlay at a time: pairing code, call or message
enum class Shown { NOTHING, CODE, CALL, MSG } shown = Shown::NOTHING;

void close_panel() {
    if (panel != nullptr) lv_obj_delete_async(panel);
    panel = nullptr;
    shown = Shown::NOTHING;
}

lv_obj_t *open_panel(Shown what) {
    close_panel();
    shown = what;
    panel = lv_obj_create(lv_display_get_layer_sys(display_));
    lv_obj_remove_style_all(panel);
    lv_obj_set_size(panel, 410, 502);
    lv_obj_set_style_bg_color(panel, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_add_flag(panel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(panel, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE));
    lv_display_trigger_activity(display_);
    return panel;
}

void text(const char *value, const lv_font_t *font, int y) {
    lv_obj_t *label = lv_label_create(panel);
    lv_obj_set_width(label, 360);
    lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_set_style_text_font(label, font, LV_PART_MAIN);
    lv_obj_set_style_text_color(label, lv_color_white(), LV_PART_MAIN);
    lv_obj_align(label, LV_ALIGN_TOP_MID, 0, y);
    lv_label_set_text(label, value);
}

void button(const char *name, uint32_t color, int x, int y, int width, const char *frame) {
    lv_obj_t *obj = lv_button_create(panel);
    lv_obj_set_size(obj, width, 76);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_style_radius(obj, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), LV_PART_MAIN);
    lv_obj_t *label = lv_label_create(obj);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_24, LV_PART_MAIN);
    lv_label_set_text(label, name);
    lv_obj_center(label);
    lv_obj_add_event_cb(obj, [](lv_event_t *event) {
        const char *send = static_cast<const char *>(lv_event_get_user_data(event));
        if (send != nullptr) link_ble_send(send);
        else close_panel();
    }, LV_EVENT_CLICKED, const_cast<char *>(frame));
}

void set_clock(int64_t ts, int offset_min) {
    // POSIX TZ counts hours west of UTC, so the sign is flipped
    char tz[20];
    const int west = -offset_min;
    std::snprintf(tz, sizeof(tz), "PHN%s%d:%02d", west < 0 ? "-" : "+", abs(west) / 60, abs(west) % 60);
    setenv("TZ", tz, 1);
    tzset();
    const timeval now = {static_cast<time_t>(ts), 0};
    settimeofday(&now, nullptr);
}

void show(const link_frame_t &f, const char *raw) {
    switch (f.type) {
    case LINK_TIME:
        set_clock(f.ts, f.offset_min);
        break;
    case LINK_FACE:
        if (!watch_face_set_config(raw)) ESP_LOGW(TAG, "face settings rejected");
        break;
    case LINK_CALL:
        if (f.call == CALL_END) {
            if (shown == Shown::CALL) close_panel();
            break;
        }
        open_panel(Shown::CALL);
        text(f.call == CALL_RING ? "Incoming call" : "On a call", &lv_font_montserrat_22, 56);
        text(f.who[0] ? f.who : "Unknown caller", &lv_font_montserrat_40, 130);
        if (f.call == CALL_RING) {
            button("Decline", 0xC8373C, 24, 300, 172, "{\"m\":\"watch\",\"t\":\"call\",\"do\":\"decline\"}");
            button("Answer", 0x28A055, 214, 300, 172, "{\"m\":\"watch\",\"t\":\"call\",\"do\":\"answer\"}");
            button("Answer on speaker", 0x373E56, 50, 396, 310, "{\"m\":\"watch\",\"t\":\"call\",\"do\":\"loud\"}");
        } else {
            button("Hang up", 0xC8373C, 24, 370, 172, "{\"m\":\"watch\",\"t\":\"call\",\"do\":\"decline\"}");
            button("Speaker", 0x373E56, 214, 370, 172, "{\"m\":\"watch\",\"t\":\"call\",\"do\":\"speaker\"}");
        }
        break;
    case LINK_MSG:
        if (shown == Shown::CALL) break;   // a call stays on top
        open_panel(Shown::MSG);
        text(f.who, &lv_font_montserrat_28, 44);
        text(f.text, &lv_font_montserrat_22, 104);
        button("Close", 0x373E56, 105, 404, 200, nullptr);
        break;
    default:
        break;
    }
}

// The three callbacks run on the Bluetooth task, so each takes the LVGL lock.
void on_frame(const char *raw) {
    link_frame_t f;
    if (!link_parse(raw, &f)) {
        ESP_LOGW(TAG, "frame ignored");   // never log the text: it can be a private message
        return;
    }
    if (!lvgl_port_lock(1000)) return;
    show(f, raw);
    lvgl_port_unlock();
}

void on_passkey(uint32_t code) {
    if (!lvgl_port_lock(1000)) return;
    if (code == 0) {
        if (shown == Shown::CODE) close_panel();
    } else {
        char digits[8];
        std::snprintf(digits, sizeof(digits), "%06lu", static_cast<unsigned long>(code % 1000000));
        open_panel(Shown::CODE);
        text("Pair a phone", &lv_font_montserrat_28, 90);
        text(digits, &lv_font_montserrat_48, 200);
        text("Type this on the phone", &lv_font_montserrat_20, 300);
    }
    lvgl_port_unlock();
}

void on_subscribed() {
    char frame[64];
    brookesia::system_status::Snapshot status;
    if (brookesia::system_status::get_snapshot(status) && status.battery_valid && status.battery_present) {
        std::snprintf(frame, sizeof(frame), "{\"m\":\"watch\",\"t\":\"bat\",\"pct\":%d}", status.battery_percent);
        link_ble_send(frame);
    }
    link_ble_send("{\"m\":\"watch\",\"t\":\"hello\"}");
}

}  // namespace

void watch_link_start(lv_display_t *display) {
    display_ = display;
    static const link_ble_callbacks_t callbacks = {on_frame, on_passkey, on_subscribed};
    if (!link_ble_start(&callbacks)) ESP_LOGW(TAG, "Bluetooth did not start");
}
