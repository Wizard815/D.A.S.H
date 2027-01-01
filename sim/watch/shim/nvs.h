// NVS, kept in memory.
#pragma once
#include <cstring>
#include <map>
#include <string>

#include "esp_log.h"
typedef int nvs_handle_t;
enum { NVS_READONLY, NVS_READWRITE };
inline std::map<std::string, std::string>& sim_nvs() {
  static std::map<std::string, std::string> m;
  return m;
}
inline esp_err_t nvs_open(const char*, int, nvs_handle_t* h) { *h = 1; return ESP_OK; }
inline esp_err_t nvs_get_str(nvs_handle_t, const char* k, char* out, size_t* len) {
  auto it = sim_nvs().find(k);
  if (it == sim_nvs().end() || it->second.size() + 1 > *len) return ESP_FAIL;
  memcpy(out, it->second.c_str(), it->second.size() + 1);
  *len = it->second.size() + 1;
  return ESP_OK;
}
inline esp_err_t nvs_set_str(nvs_handle_t, const char* k, const char* v) { sim_nvs()[k] = v; return ESP_OK; }
inline esp_err_t nvs_commit(nvs_handle_t) { return ESP_OK; }
inline void nvs_close(nvs_handle_t) {}
