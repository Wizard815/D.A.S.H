#include <cstdio>
#include <ctime>
#include <initializer_list>
#include "esp_log.h"
#include "nvs.h"
#include "face_config.h"
#include "system_status.hpp"
#include "clock_keep.h"
#include "watch_face.h"

namespace {

constexpr char TAG[] = "face";
constexpr uint32_t IDLE_MS = 30000;

lv_display_t *display_ = nullptr;
lv_obj_t *root = nullptr, *date_label, *battery_label, *time_label, *seconds_label;
lv_obj_t *hour_hand, *minute_hand, *second_hand;
lv_point_precise_t hour_points[2], minute_points[2], second_points[2];
face_config_t config;

void load() {
    config = face_config_default();
    nvs_handle_t nvs;
    char json[FACE_CONFIG_MAX + 1];
    size_t len = sizeof(json);
    if (nvs_open("face", NVS_READONLY, &nvs) != ESP_OK) return;
    if (nvs_get_str(nvs, "cfg", json, &len) == ESP_OK && !face_config_apply(&config, json)) {
        ESP_LOGW(TAG, "saved face settings ignored");
    }
    nvs_close(nvs);
}

void save() {
    char json[FACE_CONFIG_MAX + 1];
    nvs_handle_t nvs;
    if (!face_config_write(&config, json, sizeof(json)) || nvs_open("face", NVS_READWRITE, &nvs) != ESP_OK) return;
    if (nvs_set_str(nvs, "cfg", json) != ESP_OK || nvs_commit(nvs) != ESP_OK) ESP_LOGW(TAG, "face settings not saved");
    nvs_close(nvs);
}

lv_obj_t *label(const lv_font_t *font, lv_color_t color, lv_align_t align, int x, int y) {
    lv_obj_t *obj = lv_label_create(root);
    lv_obj_set_style_text_font(obj, font, LV_PART_MAIN);
    lv_obj_set_style_text_color(obj, color, LV_PART_MAIN);
    lv_obj_align(obj, align, x, y);
    lv_label_set_text(obj, "");
    return obj;
}

void line(const lv_point_precise_t *points, int count, int width, lv_color_t color) {
    lv_obj_t *obj = lv_line_create(root);
    lv_line_set_points(obj, points, count);
    lv_obj_set_style_line_width(obj, width, LV_PART_MAIN);
    lv_obj_set_style_line_color(obj, color, LV_PART_MAIN);
}

lv_obj_t *hand(lv_point_precise_t *points, int width, lv_color_t color) {
    lv_obj_t *obj = lv_line_create(root);
    lv_line_set_points_mutable(obj, points, 2);
    lv_obj_set_style_line_width(obj, width, LV_PART_MAIN);
    lv_obj_set_style_line_color(obj, color, LV_PART_MAIN);
    lv_obj_set_style_line_rounded(obj, true, LV_PART_MAIN);
    return obj;
}

// degrees clockwise from twelve
void point_hand(lv_obj_t *obj, lv_point_precise_t *points, int degrees, int length) {
    const int32_t cx = 205, cy = 251;
    points[0] = {cx, cy};
    points[1] = {
        static_cast<lv_value_precise_t>(cx + ((lv_trigo_sin(degrees) * length) >> LV_TRIGO_SHIFT)),
        static_cast<lv_value_precise_t>(cy - ((lv_trigo_cos(degrees) * length) >> LV_TRIGO_SHIFT)),
    };
    lv_obj_invalidate(obj);
}

// our own drawing: a rocket
void draw_art(lv_color_t ink) {
    static const lv_point_precise_t body[] = {{108, 262}, {140, 310}, {140, 390}, {76, 390}, {76, 310}, {108, 262}};
    static const lv_point_precise_t left[] = {{76, 360}, {46, 416}, {76, 400}};
    static const lv_point_precise_t right[] = {{140, 360}, {170, 416}, {140, 400}};
    static const lv_point_precise_t flame[] = {{92, 398}, {108, 442}, {124, 398}};
    line(body, 6, 4, ink);
    line(left, 3, 4, ink);
    line(right, 3, 4, ink);
    line(flame, 3, 4, ink);
    lv_obj_t *window = lv_obj_create(root);
    lv_obj_remove_style_all(window);
    lv_obj_set_size(window, 34, 34);
    lv_obj_set_pos(window, 91, 317);
    lv_obj_set_style_radius(window, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_border_width(window, 4, LV_PART_MAIN);
    lv_obj_set_style_border_color(window, ink, LV_PART_MAIN);
    lv_obj_remove_flag(window, LV_OBJ_FLAG_CLICKABLE);
}

void refresh() {
    if (root == nullptr || lv_obj_has_flag(root, LV_OBJ_FLAG_HIDDEN)) return;
    time_t now = time(nullptr);
    struct tm t = {};
    localtime_r(&now, &t);
    const bool set = t.tm_year + 1900 >= 2026;   // before the first network sync the clock is wrong

    char text[32];
    if (set) strftime(text, sizeof(text), "%a %e %b", &t);
    else snprintf(text, sizeof(text), "Time not set");
    lv_label_set_text(date_label, text);

    brookesia::system_status::Snapshot status;
    if (brookesia::system_status::get_snapshot(status) && status.battery_valid && status.battery_present) {
        lv_label_set_text_fmt(battery_label, "%d%%", status.battery_percent);
    } else {
        lv_label_set_text(battery_label, "");
    }

    if (config.style == FACE_DIAL) {
        for (lv_obj_t *obj : {hour_hand, minute_hand, second_hand}) lv_obj_set_flag(obj, LV_OBJ_FLAG_HIDDEN, !set);
        if (!set) return;
        point_hand(hour_hand, hour_points, (t.tm_hour % 12) * 30 + t.tm_min / 2, 95);
        point_hand(minute_hand, minute_points, t.tm_min * 6, 140);
        point_hand(second_hand, second_points, t.tm_sec * 6, 158);
        if (!config.seconds) lv_obj_add_flag(second_hand, LV_OBJ_FLAG_HIDDEN);
    } else {
        if (set) lv_label_set_text_fmt(time_label, "%02d:%02d", t.tm_hour, t.tm_min);
        else lv_label_set_text(time_label, "--:--");
        if (set && config.seconds) lv_label_set_text_fmt(seconds_label, "%02d", t.tm_sec);
        else lv_label_set_text(seconds_label, "");
    }
}

void build();

void on_event(lv_event_t *event) {
    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_GESTURE && lv_indev_get_gesture_dir(lv_indev_active()) == LV_DIR_TOP) {
        lv_obj_add_flag(root, LV_OBJ_FLAG_HIDDEN);
        lv_indev_wait_release(lv_indev_active());
    } else if (code == LV_EVENT_LONG_PRESSED) {
        config.style = static_cast<face_style_t>((config.style + 1) % FACE_STYLES);
        save();
        lv_indev_wait_release(lv_indev_active());
        build();
    }
}

void build() {
    if (root == nullptr) {
        root = lv_obj_create(lv_display_get_layer_sys(display_));
        lv_obj_add_event_cb(root, on_event, LV_EVENT_GESTURE, nullptr);
        lv_obj_add_event_cb(root, on_event, LV_EVENT_LONG_PRESSED, nullptr);
    }
    lv_obj_clean(root);
    const bool white = config.style == FACE_WHITE;
    const lv_color_t bg = white ? lv_color_white() : lv_color_black();
    const lv_color_t ink = white ? lv_color_black() : lv_color_white();

    lv_obj_remove_style_all(root);
    lv_obj_set_size(root, 410, 502);
    lv_obj_set_style_bg_color(root, bg, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(root, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE));

    if (config.style == FACE_DIAL) {
        static lv_point_precise_t ticks[12][2];
        for (int i = 0; i < 12; i++) {
            const int sin = lv_trigo_sin(i * 30), cos = lv_trigo_cos(i * 30);
            ticks[i][0] = {static_cast<lv_value_precise_t>(205 + ((sin * 160) >> LV_TRIGO_SHIFT)),
                           static_cast<lv_value_precise_t>(251 - ((cos * 160) >> LV_TRIGO_SHIFT))};
            ticks[i][1] = {static_cast<lv_value_precise_t>(205 + ((sin * 182) >> LV_TRIGO_SHIFT)),
                           static_cast<lv_value_precise_t>(251 - ((cos * 182) >> LV_TRIGO_SHIFT))};
            line(ticks[i], 2, i % 3 == 0 ? 6 : 3, ink);
        }
        date_label = label(&lv_font_montserrat_22, ink, LV_ALIGN_CENTER, 0, -90);
        battery_label = label(&lv_font_montserrat_20, ink, LV_ALIGN_CENTER, 0, 100);
        hour_hand = hand(hour_points, 11, ink);
        minute_hand = hand(minute_points, 7, ink);
        second_hand = hand(second_points, 3, lv_color_hex(0xFF5A5A));
    } else {
        static const lv_point_precise_t top[] = {{0, 70}, {410, 70}};
        static const lv_point_precise_t middle[] = {{0, 212}, {410, 212}};
        line(top, 2, 3, ink);
        line(middle, 2, 3, ink);
        date_label = label(&lv_font_montserrat_24, ink, LV_ALIGN_TOP_MID, -40, 28);
        battery_label = label(&lv_font_montserrat_20, ink, LV_ALIGN_TOP_MID, 100, 31);
        // the largest built-in font is 48, so the time is scaled up
        time_label = label(&lv_font_montserrat_48, ink, LV_ALIGN_TOP_MID, -24, 114);
        lv_obj_set_size(time_label, 130, 56);
        lv_obj_set_style_text_align(time_label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
        lv_obj_set_style_transform_pivot_x(time_label, 65, LV_PART_MAIN);
        lv_obj_set_style_transform_pivot_y(time_label, 28, LV_PART_MAIN);
        lv_obj_set_style_transform_scale(time_label, 512, LV_PART_MAIN);
        seconds_label = label(&lv_font_montserrat_32, ink, LV_ALIGN_TOP_RIGHT, -18, 164);
        if (config.art) draw_art(ink);
    }
    refresh();
}

void tick(lv_timer_t *) {
    if (lv_obj_has_flag(root, LV_OBJ_FLAG_HIDDEN) && lv_display_get_inactive_time(display_) > IDLE_MS) {
        lv_obj_remove_flag(root, LV_OBJ_FLAG_HIDDEN);
    }
    refresh();
}

}  // namespace

void watch_face_start(lv_display_t *display) {
    display_ = display;
    clock_keep_start();
    load();
    build();
    lv_timer_create(tick, 500, nullptr);
}

bool watch_face_set_config(const char *json) {
    if (!face_config_apply(&config, json)) return false;
    save();
    if (root != nullptr) build();
    return true;
}
