// The sim decides which network is "in the air" (host.cpp, the wifi command).
#pragma once
#include "Arduino.h"
#include "WiFiClient.h"

enum wl_status_t { WL_IDLE_STATUS = 0, WL_CONNECTED = 3, WL_DISCONNECTED = 6 };
enum wifi_mode_t { WIFI_OFF = 0, WIFI_STA = 1, WIFI_AP = 2, WIFI_AP_STA = 3 };
#define WIFI_MODE_NULL WIFI_OFF

struct WiFiClass {
  wifi_mode_t mode_ = WIFI_OFF;
  std::string ssid_, ap_;
  bool mode(wifi_mode_t m) { mode_ = m; return true; }
  wifi_mode_t getMode() { return mode_; }
  void setAutoReconnect(bool) {}
  void setHostname(const char*) {}
  void begin(const char* ssid, const char* = nullptr) { ssid_ = ssid ? ssid : ""; }
  void disconnect(bool = false) { ssid_.clear(); }
  wl_status_t status();
  IPAddress localIP() { return IPAddress(192, 0, 2, 10); }
  IPAddress gatewayIP() { return IPAddress(192, 0, 2, 1); }
  int RSSI() { return -55; }
  int channel() { return 6; }
  uint8_t* macAddress(uint8_t* m) {
    const uint8_t v[6] = {0x02, 0x00, 0x00, 0xda, 0x5b, 0x01};
    memcpy(m, v, 6);
    return m;
  }
  String macAddress() { return "02:00:00:DA:5B:01"; }
  bool softAP(const char* s, const char* = nullptr, int = 1, int = 0, int = 4) { ap_ = s; return true; }
  bool softAPdisconnect(bool = false) { ap_.clear(); return true; }
  IPAddress softAPIP() { return IPAddress(192, 168, 4, 1); }
  int softAPgetStationNum() { return 0; }
};
extern WiFiClass WiFi;
