#pragma once
#include "WiFi.h"
#define ESP_MAC_BT 2
#define ESP_MAC_WIFI_STA 0
inline esp_err_t esp_read_mac(uint8_t* m, int) { WiFi.macAddress(m); return ESP_OK; }
