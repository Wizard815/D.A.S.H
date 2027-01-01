// NVS, kept in memory: a restart of the simulator forgets it.
#pragma once
#include <map>

#include "Arduino.h"
class Preferences {
 public:
  bool begin(const char*, bool = false) { return true; }
  size_t getBytes(const char* k, void* out, size_t n) {
    auto it = m().find(k);
    if (it == m().end() || it->second.size() > n) return 0;
    memcpy(out, it->second.data(), it->second.size());
    return it->second.size();
  }
  size_t putBytes(const char* k, const void* v, size_t n) { m()[k] = std::string((const char*)v, n); return n; }
  bool getBool(const char* k, bool d = false) { return getUChar(k, d); }
  size_t putBool(const char* k, bool v) { return putUChar(k, v); }
  uint8_t getUChar(const char* k, uint8_t d = 0) {
    uint8_t v = d;
    getBytes(k, &v, 1);
    return v;
  }
  size_t putUChar(const char* k, uint8_t v) { return putBytes(k, &v, 1); }
  static std::map<std::string, std::string>& m() {
    static std::map<std::string, std::string> map;
    return map;
  }
};
