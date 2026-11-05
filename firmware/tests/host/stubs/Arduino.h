#pragma once
// Adaptador minimo para ejecutar los servicios reales sin un ESP32 conectado.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <string>
#include <type_traits>
#define ARDUINOJSON_ENABLE_ARDUINO_STRING 1
#define ARDUINOJSON_ENABLE_ARDUINO_STREAM 0
#define ARDUINOJSON_ENABLE_ARDUINO_PRINT 0
#define ARDUINOJSON_ENABLE_PROGMEM 0
#define RTC_DATA_ATTR
using byte = uint8_t;
constexpr int LOW = 0, HIGH = 1, INPUT_PULLUP = 2;
inline unsigned long test_ms = 0;
inline int test_button = HIGH;
inline unsigned long millis() { return test_ms; }
inline uint32_t esp_random() { return 123456789; }
inline void delay(unsigned long ms) { test_ms += ms; }
inline void pinMode(int, int) {}
inline void digitalWrite(int, int) {}
inline void delayMicroseconds(unsigned long us) { test_ms += (us + 999) / 1000; }
inline int digitalRead(int) { return test_button; }
inline long random(long a, long) { return a; }
template<class T> T constrain(T value, T lo, T hi) { return std::max(lo, std::min(hi, value)); }
inline bool isDigit(char c) { return std::isdigit(static_cast<unsigned char>(c)); }
inline bool isAlpha(char c) { return std::isalpha(static_cast<unsigned char>(c)); }
inline bool isAlphaNumeric(char c) { return std::isalnum(static_cast<unsigned char>(c)); }
inline bool isSpace(char c) { return std::isspace(static_cast<unsigned char>(c)); }
class String {
  std::string value;
public:
  String() = default;
  String(const char* s) : value(s ? s : "") {}
  String(const std::string& s) : value(s) {}
  template<class T, std::enable_if_t<std::is_integral_v<T>, int> = 0>
  String(T v) : value(std::to_string(v)) {}
  String(double v, int precision = 2) {
    std::ostringstream out; out << std::fixed << std::setprecision(precision) << v; value = out.str();
  }
  size_t length() const { return value.size(); }
  const char* c_str() const { return value.c_str(); }
  char operator[](size_t i) const { return value[i]; }
  int indexOf(char c, unsigned int start = 0) const { auto p = value.find(c, start); return p == std::string::npos ? -1 : int(p); }
  int indexOf(const String& s, unsigned int start = 0) const { auto p = value.find(s.value, start); return p == std::string::npos ? -1 : int(p); }
  int lastIndexOf(char c) const { auto p = value.rfind(c); return p == std::string::npos ? -1 : int(p); }
  bool startsWith(const String& s) const { return value.rfind(s.value, 0) == 0; }
  String substring(unsigned int start, unsigned int end = UINT32_MAX) const {
    if (start > end) std::swap(start, end);
    if (start >= value.size()) return "";
    return value.substr(start, std::min<size_t>(end, value.size()) - start);
  }
  void remove(unsigned int start) { if (start < value.size()) value.erase(start); }
  long toInt() const { return std::strtol(c_str(), nullptr, 10); }
  float toFloat() const { return std::strtof(c_str(), nullptr); }
  void trim() { auto a=value.find_first_not_of(" \r\n\t"); auto b=value.find_last_not_of(" \r\n\t"); value = a==std::string::npos ? "" : value.substr(a,b-a+1); }
  bool concat(const char* s, size_t n) { value.append(s, n); return true; }
  bool concat(const char* s) { value += s; return true; }
  String& operator+=(const String& s) { value += s.value; return *this; }
  String& operator+=(char c) { value += c; return *this; }
  friend String operator+(String a, const String& b) { a += b; return a; }
  friend bool operator==(const String& a, const String& b) { return a.value == b.value; }
  friend bool operator!=(const String& a, const String& b) { return !(a == b); }
};
struct TestSerial {
  template<class... T> void print(T...) {}
  template<class... T> void println(T...) {}
  template<class... T> void printf(T...) {}
};
inline TestSerial Serial;
struct TestESP { int restarts = 0; void restart() { ++restarts; } };
inline TestESP ESP;
