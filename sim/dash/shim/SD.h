#pragma once
#include "FS.h"
#include "SPI.h"
#define CARD_NONE 0
#define CARD_SDHC 3
class SDFS : public fs::FS {
 public:
  bool begin(int = 5, SPIClass& = SPI, uint32_t = 4000000, const char* = "/sd", uint8_t = 5) {
    struct stat st;
    return !stat(host("/").c_str(), &st);
  }
  void end() {}
  uint8_t cardType() { return CARD_SDHC; }
  uint64_t totalBytes() { return 32ULL << 30; }
  uint64_t usedBytes() { return 48ULL << 20; }
};
extern SDFS SD;
extern fs::FS SPIFFS;  // TJpg_Decoder's default, unused
