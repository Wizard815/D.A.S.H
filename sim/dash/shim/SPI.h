// The display and touch bus: sim/dash/host.cpp decodes what is written to it.
#pragma once
#include "Arduino.h"

#define MSBFIRST 1
#define SPI_MODE0 0
#define SPI_MODE3 3
#define VSPI 3
#define HSPI 2
#define SPI_HAS_TRANSACTION 1
struct SPISettings {
  SPISettings() {}
  SPISettings(uint32_t, int, int) {}
};
class SPIClass {
 public:
  SPIClass(int bus = VSPI) : bus_(bus) {}
  void begin(int = -1, int = -1, int = -1, int = -1) {}
  void end() {}
  void beginTransaction(SPISettings) {}
  void endTransaction() {}
  void setFrequency(uint32_t) {}
  void setBitOrder(int) {}
  void setDataMode(int) {}
  uint8_t transfer(uint8_t v);
  uint16_t transfer16(uint16_t v) {
    uint16_t hi = transfer((uint8_t)(v >> 8));
    return (uint16_t)(hi << 8 | transfer((uint8_t)v));
  }

 private:
  int bus_;
};
extern SPIClass SPI;
