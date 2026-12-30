// A client that never connects: the sim opens no network connections. (HTTP
// is answered from files, see HTTPClient.h.) It holds a reply's body.
#pragma once
#include "Client.h"
#include "IPAddress.h"
class WiFiClient : public Client {
 public:
  std::string body;
  size_t at = 0;
  int connect(IPAddress, uint16_t) override { return 0; }
  int connect(const char*, uint16_t) override { return 0; }
  void stop() override { body.clear(); at = 0; }
  uint8_t connected() override { return at < body.size(); }
  operator bool() override { return connected(); }
  size_t write(uint8_t) override { return 0; }
  size_t write(const uint8_t*, size_t) override { return 0; }
  int available() override { return body.size() - at; }
  int read() override { return at < body.size() ? (uint8_t)body[at++] : -1; }
  int read(uint8_t* b, size_t n) override {
    size_t c = std::min(n, body.size() - at);
    memcpy(b, body.data() + at, c);
    at += c;
    return c;
  }
  int peek() override { return at < body.size() ? (uint8_t)body[at] : -1; }
  void setNoDelay(bool) {}
  int connect(const char*, uint16_t, int32_t) { return 0; }
  int connect(IPAddress, uint16_t, int32_t) { return 0; }
  IPAddress localIP() { return IPAddress(192, 0, 2, 10); }
};
