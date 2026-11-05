#include "node_repository.h"
#include <Preferences.h>
#include <stddef.h>
namespace gateway {
namespace {
constexpr uint32_t kMagic = 0x45434F32;
constexpr uint16_t kSchema = 1;
struct Snapshot {
  uint32_t magic;
  uint16_t schema;
  uint16_t count;
  Registration nodes[kMaxNodes];
  uint32_t checksum;
};
uint32_t checksum(const Snapshot& snapshot) {
  uint32_t crc = UINT32_MAX;
  const uint8_t* data = reinterpret_cast<const uint8_t*>(&snapshot);
  for (size_t i = 0; i < offsetof(Snapshot, checksum); ++i) {
    crc ^= data[i];
    for (uint8_t bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1) ? 0xEDB88320UL : 0);
  }
  return ~crc;
}
bool valid_records(const Registration* records, size_t count) {
  if (count > kMaxNodes) return false;
  for (size_t i = 0; i < count; ++i) {
    if (!memchr(records[i].id, '\0', sizeof(records[i].id)) || !eco::valid_node_id(records[i].id) ||
        records[i].interval_ms < eco::kMinIntervalMs || records[i].interval_ms > eco::kMaxIntervalMs) return false;
    for (size_t j = 0; j < i; ++j) if (strcmp(records[i].id, records[j].id) == 0) return false;
  }
  return true;
}
}
bool save_registrations(const Registration* records, size_t count) {
  if (!valid_records(records, count)) return false;
  Snapshot snapshot = {};
  snapshot.magic = kMagic; snapshot.schema = kSchema; snapshot.count = static_cast<uint16_t>(count);
  for (size_t i = 0; i < count; ++i) snapshot.nodes[i] = records[i];
  snapshot.checksum = checksum(snapshot);
  Preferences prefs;
  if (!prefs.begin("nodes", false)) return false;
  // Una sola clave/commit evita mezclar el contador nuevo con IDs anteriores.
  const bool ok = prefs.putBytes("registry_v1", &snapshot, sizeof(snapshot)) == sizeof(snapshot);
  prefs.end();
  return ok;
}
RepositoryResult load_registrations(Registration* records, size_t& count) {
  count = 0;
  Preferences prefs;
  if (!prefs.begin("nodes", false)) return RepositoryResult::Unavailable;
  const size_t length = prefs.getBytesLength("registry_v1");
  if (length) {
    Snapshot snapshot = {};
    const size_t read = prefs.getBytes("registry_v1", &snapshot, sizeof(snapshot));
    prefs.end();
    if (length != sizeof(snapshot) || read != sizeof(snapshot) || snapshot.magic != kMagic ||
        snapshot.schema != kSchema || snapshot.checksum != checksum(snapshot) ||
        !valid_records(snapshot.nodes, snapshot.count)) return RepositoryResult::Corrupt;
    count = snapshot.count;
    for (size_t i = 0; i < count; ++i) records[i] = snapshot.nodes[i];
    return RepositoryResult::Loaded;
  }
  const int legacy_count = prefs.getInt("count", 0);
  if (legacy_count < 0 || legacy_count > static_cast<int>(kMaxNodes)) { prefs.end(); return RepositoryResult::Corrupt; }
  for (int i = 0; i < legacy_count; ++i) {
    const String key = "n" + String(i);
    const String id = prefs.getString(key.c_str(), "");
    if (!eco::valid_node_id(id.c_str())) continue;
    bool duplicate = false;
    for (size_t j = 0; j < count; ++j) duplicate |= strcmp(records[j].id, id.c_str()) == 0;
    if (duplicate) continue;
    records[count] = Registration{};
    memcpy(records[count].id, id.c_str(), id.length() + 1);
    records[count++].interval_ms = kDefaultIntervalMs;
  }
  prefs.end();
  if (!legacy_count) return RepositoryResult::Empty;
  if (!save_registrations(records, count)) { count = 0; return RepositoryResult::Unavailable; }
  return RepositoryResult::Migrated;
}
}
