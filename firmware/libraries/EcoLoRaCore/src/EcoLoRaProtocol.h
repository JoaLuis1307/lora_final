#pragma once
#include <Arduino.h>
#include <stdint.h>

namespace eco {
constexpr size_t kNodeIdSize = 16;
constexpr uint32_t kMinIntervalMs = 5000;
constexpr uint32_t kMaxIntervalMs = 3600000;
constexpr uint8_t kProtocolVersion = 2;

inline bool valid_node_id(const char* id) {
  if (!id) return false;
  const size_t len = strlen(id);
  if (!len || len >= kNodeIdSize) return false;
  for (size_t i = 0; i < len; ++i) {
    const char c = id[i];
    if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
          (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
  }
  return true;
}

// Resta sin signo: funciona tambien cuando millis() desborda a los ~49 dias.
inline uint32_t elapsed(uint32_t now, uint32_t then) { return now - then; }
inline bool newer_sequence(uint32_t value, uint32_t previous) {
  const uint32_t delta = value - previous;
  return delta != 0 && delta < 0x80000000UL;
}
inline uint8_t crc8(const uint8_t* data, size_t length) {
  uint8_t crc = 0;
  for (size_t i = 0; i < length; ++i) {
    crc ^= data[i];
    for (uint8_t bit = 0; bit < 8; ++bit) crc = (crc & 0x80) ? (crc << 1) ^ 0x07 : crc << 1;
  }
  return crc;
}
inline bool parse_u32(const String& value, uint32_t& out) {
  if (!value.length() || value.length() > 10) return false;
  uint32_t result = 0;
  for (size_t i = 0; i < value.length(); ++i) {
    const char c = value[i];
    if (c < '0' || c > '9') return false;
    const uint32_t digit = static_cast<uint32_t>(c - '0');
    if (result > (UINT32_MAX - digit) / 10) return false;
    result = result * 10 + digit;
  }
  out = result;
  return true;
}
inline String token(const String& text, unsigned index, char separator = ',') {
  unsigned start = 0;
  while (index--) {
    const int end = text.indexOf(separator, start);
    if (end < 0) return "";
    start = static_cast<unsigned>(end + 1);
  }
  const int end = text.indexOf(separator, start);
  return text.substring(start, end < 0 ? text.length() : static_cast<unsigned>(end));
}
inline bool validate_crc(const String& raw, String& clean) {
  const int comma = raw.lastIndexOf(',');
  if (comma < 0) return false;
  const String tail = raw.substring(comma + 1);
  if (!tail.startsWith("CRC")) return false;
  uint32_t received = 0;
  if (!parse_u32(tail.substring(3), received) || received > 255) return false;
  clean = raw.substring(0, comma);
  return received == crc8(reinterpret_cast<const uint8_t*>(clean.c_str()), clean.length());
}
inline bool append_crc(String& frame, size_t max_size = 255) {
  const uint8_t crc = crc8(reinterpret_cast<const uint8_t*>(frame.c_str()), frame.length());
  const String trailer = ",CRC" + String(crc);
  if (frame.length() + trailer.length() > max_size) return false;
  frame += trailer;
  return true;
}
} // namespace eco
