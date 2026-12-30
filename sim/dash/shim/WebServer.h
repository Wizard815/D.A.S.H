// The Files share's web server. The sim serves nothing: sharing shows its
// screens and QR codes, but no phone can connect.
#pragma once
#include <functional>

#include "FS.h"
#include "WiFi.h"
enum HTTPMethod { HTTP_ANY, HTTP_GET, HTTP_POST, HTTP_PUT, HTTP_DELETE, HTTP_HEAD };
enum HTTPUploadStatus { UPLOAD_FILE_START, UPLOAD_FILE_WRITE, UPLOAD_FILE_END, UPLOAD_FILE_ABORTED };
#define CONTENT_LENGTH_UNKNOWN ((size_t)-1)
struct HTTPUpload {
  HTTPUploadStatus status = UPLOAD_FILE_START;
  String filename, name, type;
  size_t totalSize = 0, currentSize = 0;
  uint8_t buf[1436] = {};
};
class WebServer {
 public:
  WebServer(int = 80) {}
  template <class... A>
  void on(A&&...) {}
  template <class F>
  void onNotFound(F) {}
  void begin() {}
  void stop() {}
  void handleClient() {}
  void collectHeaders(const char**, size_t) {}
  String arg(const String&) { return ""; }
  String uri() { return "/"; }
  bool hasArg(const String&) { return false; }
  String header(const String&) { return ""; }
  String hostHeader() { return ""; }
  HTTPMethod method() { return HTTP_GET; }
  void send(int, const char* = "", const String& = "") {}
  void send_P(int, const char*, const char*) {}
  void send_P(int, const char*, const char*, size_t) {}
  void sendHeader(const String&, const String&, bool = false) {}
  void setContentLength(size_t) {}
  void sendContent(const String&) {}
  void sendContent(const char*, size_t) {}
  template <class F>
  size_t streamFile(F&, const String&, int = 200) { return 0; }
  HTTPUpload& upload() { return up_; }
  WiFiClient client() { return WiFiClient(); }

 private:
  HTTPUpload up_;
};
