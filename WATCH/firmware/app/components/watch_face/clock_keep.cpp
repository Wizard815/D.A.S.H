// Keeps the time on the watch's clock chip (PCF85063A), so a restart doesn't lose it.
// The chip holds local time, as the RTC app does. It needs power: with no battery,
// unplugging the watch clears it, and the time comes back from the phone or Wi-Fi.
#include <ctime>
#include <sys/time.h>
#include "amoled_display.h"
#include "esp_log.h"
#include "lvgl.h"
#include "pcf85063a.h"
#include "clock_keep.h"

namespace {

constexpr char TAG[] = "clock";
constexpr int FIRST_YEAR = 2026, LAST_YEAR = 2069;
pcf85063a_dev_t chip = {};

bool system_time(struct tm &local) {
    const time_t now = time(nullptr);
    return localtime_r(&now, &local) != nullptr && local.tm_year + 1900 >= FIRST_YEAR && local.tm_year + 1900 <= LAST_YEAR;
}

void restore() {
    struct tm local = {};
    if (system_time(local)) return;
    pcf85063a_datetime_t t = {};
    if (pcf85063a_get_time_date(&chip, &t) != ESP_OK || t.year < FIRST_YEAR || t.year > LAST_YEAR) {
        ESP_LOGI(TAG, "the clock chip has no time yet");
        return;
    }
    local.tm_year = t.year - 1900;
    local.tm_mon = t.month - 1;
    local.tm_mday = t.day;
    local.tm_hour = t.hour;
    local.tm_min = t.min;
    local.tm_sec = t.sec;
    local.tm_isdst = -1;
    const timeval now = {mktime(&local), 0};
    settimeofday(&now, nullptr);
    ESP_LOGI(TAG, "time read from the clock chip");
}

void save(lv_timer_t *) {
    struct tm local = {};
    if (!system_time(local)) return;
    pcf85063a_datetime_t t = {};
    t.year = local.tm_year + 1900;
    t.month = local.tm_mon + 1;
    t.day = local.tm_mday;
    t.dotw = local.tm_wday;
    t.hour = local.tm_hour;
    t.min = local.tm_min;
    t.sec = local.tm_sec;
    if (pcf85063a_set_time_date(&chip, t) != ESP_OK) ESP_LOGW(TAG, "could not set the clock chip");
}

}  // namespace

void clock_keep_start() {
    if (pcf85063a_init(&chip, amoled_i2c_bus(), PCF85063A_ADDRESS) != ESP_OK) {
        ESP_LOGW(TAG, "clock chip not found");
        return;
    }
    restore();
    lv_timer_create(save, 60000, nullptr);
}
