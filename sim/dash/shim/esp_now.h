// ESP-NOW: frames are typed in (host.cpp, the espnow command) and printed.
#pragma once
#include "Arduino.h"
enum wifi_interface_t { WIFI_IF_STA, WIFI_IF_AP };
struct esp_now_peer_info_t {
  uint8_t peer_addr[6];
  uint8_t lmk[16];
  uint8_t channel;
  wifi_interface_t ifidx;
  bool encrypt;
  void* priv;
};
typedef void (*esp_now_recv_cb_t)(const uint8_t* mac, const uint8_t* data, int len);
esp_err_t esp_now_init();
esp_err_t esp_now_register_recv_cb(esp_now_recv_cb_t cb);
esp_err_t esp_now_set_pmk(const uint8_t*);
esp_err_t esp_now_add_peer(const esp_now_peer_info_t* p);
esp_err_t esp_now_get_peer(const uint8_t* mac, esp_now_peer_info_t* p);
bool esp_now_is_peer_exist(const uint8_t* mac);
esp_err_t esp_now_send(const uint8_t* mac, const uint8_t* data, size_t len);
