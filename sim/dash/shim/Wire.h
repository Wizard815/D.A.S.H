#pragma once
#include "Arduino.h"
struct TwoWire {
  void begin(int = -1, int = -1) {}
  void beginTransmission(uint8_t) {}
  size_t write(uint8_t) { return 1; }
  uint8_t endTransmission() { return 2; }  // nothing on the bus
};
extern TwoWire Wire;
