#pragma once
#include "Arduino.h"
class IPAddress {
 public:
  uint8_t b[4] = {0, 0, 0, 0};
  IPAddress() {}
  IPAddress(uint8_t a, uint8_t c, uint8_t d, uint8_t e) : b{a, c, d, e} {}
  IPAddress(uint32_t v) { memcpy(b, &v, 4); }
  operator uint32_t() const { uint32_t v; memcpy(&v, b, 4); return v; }
  uint8_t operator[](int i) const { return b[i]; }
  uint8_t& operator[](int i) { return b[i]; }
  String toString() const {
    char t[16];
    snprintf(t, sizeof t, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
    return String(t);
  }
};
