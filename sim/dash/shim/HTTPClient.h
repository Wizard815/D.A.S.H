// Requests are answered from files: fixtures/<host>/<path with / as _>.json.
// A missing file is a 404. Nothing leaves the computer.
#pragma once
#include "WiFi.h"
#define HTTPC_ERROR_CONNECTION_REFUSED (-1)
class HTTPClient {
 public:
  bool begin(WiFiClient& c, const String& url) { client_ = &c; url_ = url.s; return true; }
  bool begin(const String& url) { client_ = &own_; url_ = url.s; return true; }
  void end() {}
  void setTimeout(uint32_t) {}
  void setConnectTimeout(int32_t) {}
  void useHTTP10(bool = true) {}
  void setReuse(bool) {}
  void addHeader(const String&, const String&) {}
  int GET() { return request("GET"); }
  int POST(const String& b) { return request("POST", b.s); }
  int POST(uint8_t* b, size_t n) { return request("POST", std::string((char*)b, n)); }
  int sendRequest(const char* m, const String& b) { return request(m, b.s); }
  int sendRequest(const char* m, uint8_t* b = nullptr, size_t n = 0) { return request(m, b ? std::string((char*)b, n) : ""); }
  int sendRequest(const char* m, Stream* s, size_t n = 0) {
    std::string b;
    for (size_t i = 0; s && i < n; i++) b += (char)s->read();
    return request(m, b);
  }
  int getSize() { return client_->body.size(); }
  String getString() { return String(client_->body); }
  WiFiClient& getStream() { return *client_; }
  WiFiClient* getStreamPtr() { return client_; }

 private:
  int request(const char* method, const std::string& body = "");
  WiFiClient own_;
  WiFiClient* client_ = &own_;
  std::string url_;
};
