// The parts of the Arduino and ESP32 core the D.A.S.H firmware and its
// libraries use, for running them on a computer (sim/README.md). Not a
// general Arduino emulator: add what a new file needs.
#pragma once
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <algorithm>
#include <string>

typedef bool boolean;
typedef uint8_t byte;
typedef uint16_t word;

#define HIGH 1
#define LOW 0
#define INPUT 0
#define OUTPUT 1
#define INPUT_PULLUP 2
#define PROGMEM
#define PGM_P const char*
#define IRAM_ATTR
#define pgm_read_byte(a) (*(const uint8_t*)(a))
#define pgm_read_word(a) (*(const uint16_t*)(a))
// TFT_eSPI reads pointers with pgm_read_dword; they are 8 bytes here.
template <class T>
inline T sim_pgm_dword(const T* p) { return *p; }
inline uintptr_t sim_pgm_dword(const void* p) { return *(const uintptr_t*)p; }
#define pgm_read_dword(a) sim_pgm_dword(a)
#define pgm_read_ptr(a) (*(void* const*)(a))
#define strlen_P strlen
#define strcpy_P strcpy
#define memcpy_P memcpy
class __FlashStringHelper;
#define F(s) (reinterpret_cast<const __FlashStringHelper*>(s))
#define PI 3.1415926535897932
#define DEG_TO_RAD (PI / 180.0)
#define RAD_TO_DEG (180.0 / PI)

using std::max;
using std::min;
using std::abs;
#define constrain(x, lo, hi) ((x) < (lo) ? (lo) : ((x) > (hi) ? (hi) : (x)))
inline long map(long x, long a, long b, long c, long d) { return (x - a) * (d - c) / (b - a) + c; }

#define pgm_read_byte_near(a) pgm_read_byte(a)
#define digitalPinToBitMask(p) (1u << ((p) & 31))
inline long random(long hi) { return hi > 0 ? rand() % hi : 0; }
inline long random(long lo, long hi) { return lo + random(hi - lo); }
inline char* ltoa(long v, char* b, int base) {
  snprintf(b, 24, base == 16 ? "%lx" : "%ld", v);
  return b;
}

uint32_t millis();
uint32_t micros();
void delay(uint32_t ms);
void delayMicroseconds(uint32_t us);
inline void yield() {}

void pinMode(int pin, int mode);
void digitalWrite(int pin, int value);
int digitalRead(int pin);
int analogRead(int pin);
uint32_t analogReadMilliVolts(int pin);
inline void analogReadResolution(int) {}
typedef int adc_attenuation_t;
#define ADC_11db 3
inline void analogSetPinAttenuation(int, adc_attenuation_t) {}
double ledcSetup(uint8_t ch, double freq, uint8_t bits);
void ledcAttachPin(uint8_t pin, uint8_t ch);
void ledcWrite(uint8_t ch, uint32_t duty);

uint32_t esp_random();
void esp_fill_random(void* buf, size_t n);
void configTzTime(const char* tz, const char* s1, const char* s2 = nullptr, const char* s3 = nullptr);

typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1

typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(m) ((void)(m))
#define portEXIT_CRITICAL(m) ((void)(m))

inline size_t strlcpy_sim(char* d, const char* s, size_t n) {
  size_t l = strlen(s);
  if (n) {
    size_t c = l < n - 1 ? l : n - 1;
    memcpy(d, s, c);
    d[c] = 0;
  }
  return l;
}
#define strlcpy strlcpy_sim

class String {
 public:
  std::string s;
  String() {}
  String(const char* c) : s(c ? c : "") {}
  String(const __FlashStringHelper* c) : s(reinterpret_cast<const char*>(c)) {}
  String(const std::string& v) : s(v) {}
  explicit String(char c) : s(1, c) {}
  explicit String(int v) : s(std::to_string(v)) {}
  explicit String(unsigned v) : s(std::to_string(v)) {}
  explicit String(long v) : s(std::to_string(v)) {}
  explicit String(unsigned long v) : s(std::to_string(v)) {}
  explicit String(float v, int dp = 2) { num(v, dp); }
  explicit String(double v, int dp = 2) { num(v, dp); }
  const char* c_str() const { return s.c_str(); }
  unsigned int length() const { return s.size(); }
  bool isEmpty() const { return s.empty(); }
  bool reserve(unsigned n) { s.reserve(n); return true; }
  char charAt(unsigned i) const { return i < s.size() ? s[i] : 0; }
  char operator[](unsigned i) const { return charAt(i); }
  int indexOf(const char* f, unsigned from = 0) const { auto p = s.find(f, from); return p == std::string::npos ? -1 : (int)p; }
  int indexOf(char f, unsigned from = 0) const { auto p = s.find(f, from); return p == std::string::npos ? -1 : (int)p; }
  int lastIndexOf(char f) const { auto p = s.rfind(f); return p == std::string::npos ? -1 : (int)p; }
  String substring(unsigned a, unsigned b = ~0u) const {
    if (a > s.size()) return String();
    if (b > s.size()) b = s.size();
    return String(s.substr(a, b > a ? b - a : 0));
  }
  bool startsWith(const char* p) const { return s.rfind(p, 0) == 0; }
  bool endsWith(const char* p) const { size_t n = strlen(p); return s.size() >= n && s.compare(s.size() - n, n, p) == 0; }
  bool equals(const char* o) const { return s == o; }
  bool equalsIgnoreCase(const String& o) const { return strcasecmp(c_str(), o.c_str()) == 0; }
  long toInt() const { return atol(c_str()); }
  float toFloat() const { return atof(c_str()); }
  void toLowerCase() { for (auto& c : s) c = tolower((unsigned char)c); }
  void trim() {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    s = a == std::string::npos ? "" : s.substr(a, b - a + 1);
  }
  void remove(unsigned i) { if (i < s.size()) s.erase(i); }
  void remove(unsigned i, unsigned n) { if (i < s.size()) s.erase(i, n); }
  void replace(const char* a, const char* b) {
    size_t n = strlen(a), p = 0;
    while (n && (p = s.find(a, p)) != std::string::npos) { s.replace(p, n, b); p += strlen(b); }
  }
  void toCharArray(char* buf, unsigned n) const { strlcpy(buf, c_str(), n); }
  bool concat(const char* c) { s += c; return true; }
  bool concat(const char* c, unsigned n) { s.append(c, n); return true; }
  bool concat(char c) { s += c; return true; }
  String& operator+=(const String& o) { s += o.s; return *this; }
  String& operator+=(const char* o) { s += o; return *this; }
  String& operator+=(char o) { s += o; return *this; }
  String& operator+=(int o) { s += std::to_string(o); return *this; }
  String& operator+=(unsigned o) { s += std::to_string(o); return *this; }
  String& operator+=(unsigned long o) { s += std::to_string(o); return *this; }
  bool operator==(const char* o) const { return s == o; }
  bool operator==(const String& o) const { return s == o.s; }
  bool operator!=(const char* o) const { return s != o; }
  bool operator!=(const String& o) const { return s != o.s; }
  bool operator<(const String& o) const { return s < o.s; }
  explicit operator bool() const { return true; }

 private:
  void num(double v, int dp) { char b[40]; snprintf(b, sizeof b, "%.*f", dp, v); s = b; }
};
inline String operator+(const String& a, const String& b) { return String(a.s + b.s); }
inline String operator+(const String& a, const char* b) { return String(a.s + b); }
inline String operator+(const char* a, const String& b) { return String(a + b.s); }
inline String operator+(const String& a, char b) { return String(a.s + b); }

#include "Print.h"
class Printable {
 public:
  virtual size_t printTo(Print& p) const = 0;
};

class HardwareSerial : public Stream {
 public:
  void begin(unsigned long) {}
  size_t write(uint8_t c) override;
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
  using Print::write;
};
extern HardwareSerial Serial;

#include "IPAddress.h"

struct EspClass {
  uint64_t getEfuseMac() { return 0x0000A1B2C3D4E5F6ULL; }
  uint32_t getFreeHeap() { return 180000; }
  void restart() { exit(3); }
};
extern EspClass ESP;
