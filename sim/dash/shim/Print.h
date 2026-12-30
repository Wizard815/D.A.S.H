#pragma once
#include "Arduino.h"

class Print {
 public:
  virtual ~Print() {}
  virtual size_t write(uint8_t c) = 0;
  virtual size_t write(const uint8_t* b, size_t n) {
    size_t i = 0;
    while (i < n && write(b[i])) i++;
    return i;
  }
  size_t write(const char* s) { return s ? write((const uint8_t*)s, strlen(s)) : 0; }
  size_t write(const char* s, size_t n) { return write((const uint8_t*)s, n); }
  size_t print(const char* s) { return write(s); }
  size_t print(const __FlashStringHelper* s) { return write(reinterpret_cast<const char*>(s)); }
  size_t print(const String& s) { return write(s.c_str()); }
  size_t print(char c) { return write((uint8_t)c); }
  size_t print(int v, int base = 10) { return num((long long)v, base); }
  size_t print(unsigned v, int base = 10) { return num((long long)v, base); }
  size_t print(long v, int base = 10) { return num((long long)v, base); }
  size_t print(unsigned long v, int base = 10) { return num((long long)v, base); }
  size_t print(double v, int dp = 2) { return print(String(v, dp)); }
  size_t println() { return write("\n"); }
  template <class T>
  size_t println(T v) { size_t n = print(v); return n + println(); }
  size_t printf(const char* f, ...) __attribute__((format(printf, 2, 3))) {
    char b[512];
    va_list a;
    va_start(a, f);
    vsnprintf(b, sizeof b, f, a);
    va_end(a);
    return write(b);
  }
  virtual void flush() {}

 private:
  size_t num(long long v, int base) {
    char b[24];
    snprintf(b, sizeof b, base == 16 ? "%llX" : "%lld", v);
    return write(b);
  }
};

class Stream : public Print {
 public:
  virtual int available() = 0;
  virtual int read() = 0;
  virtual int peek() = 0;
  void setTimeout(unsigned long) {}
  virtual size_t readBytes(char* b, size_t n) {
    size_t i = 0;
    for (; i < n; i++) {
      int c = read();
      if (c < 0) break;
      b[i] = c;
    }
    return i;
  }
  size_t readBytes(uint8_t* b, size_t n) { return readBytes((char*)b, n); }
  size_t readBytesUntil(char end, char* b, size_t n) {
    size_t i = 0;
    for (; i < n; i++) {
      int c = read();
      if (c < 0 || c == end) break;
      b[i] = c;
    }
    return i;
  }
  String readString() {
    String s;
    int c;
    while ((c = read()) >= 0) s += (char)c;
    return s;
  }
  String readStringUntil(char end) {
    String s;
    int c;
    while ((c = read()) >= 0 && c != end) s += (char)c;
    return s;
  }
};
