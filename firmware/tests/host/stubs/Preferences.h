#pragma once
#include "Arduino.h"
#include <map>
#include <vector>
class Preferences {
  inline static std::map<std::string, String> values;
  inline static std::map<std::string, std::vector<uint8_t>> blobs;
  std::string space;
public:
  inline static bool fail_write = false, fail_begin = false;
  static void reset() { values.clear(); blobs.clear(); fail_write = fail_begin = false; }
  bool begin(const char* name, bool) { space = name; return !fail_begin; }
  void end() {}
  String getString(const char* key, const char* fallback) { auto it=values.find(space+key); return it==values.end() ? String(fallback) : it->second; }
  int getInt(const char* key, int fallback) { auto it=values.find(space+key); return it==values.end() ? fallback : it->second.toInt(); }
  void putString(const char* key, const char* value) { values[space+key]=value; }
  void putInt(const char* key, int value) { values[space+key]=String(value); }
  void putBool(const char* key, bool value) { putInt(key, value); }
  size_t getBytesLength(const char* key) { return blobs[space+key].size(); }
  size_t getBytes(const char* key, void* out, size_t size) {
    const auto& blob = blobs[space+key];
    if (size < blob.size()) return 0;
    memcpy(out, blob.data(), blob.size()); return blob.size();
  }
  size_t putBytes(const char* key, const void* data, size_t size) {
    if (fail_write) return 0;
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    blobs[space+key] = std::vector<uint8_t>(bytes, bytes+size); return size;
  }
  void corrupt(const char* key) { auto& blob=blobs[space+key]; if (!blob.empty()) blob.back() ^= 1; }
};
