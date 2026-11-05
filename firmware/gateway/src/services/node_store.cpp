#include "node_store.h"
#include "../storage/node_repository.h"
#include <ArduinoJson.h>
#include <cmath>

namespace {
gateway::NodeRegistry registry;
bool storage_ok = true;
size_t registrations(gateway::Registration* output, const char* skip = nullptr) {
  size_t count = 0;
  for (size_t i = 0; i < registry.size(); ++i) {
    const auto& node = *registry.at(i);
    if (!node.registered || (skip && strcmp(skip, node.id) == 0)) continue;
    output[count] = gateway::Registration{};
    memcpy(output[count].id, node.id, sizeof(node.id));
    output[count++].interval_ms = node.expected_interval_ms;
  }
  return count;
}
void serialize_node(JsonObject out, const gateway::NodeRecord& n, uint32_t now) {
  const auto state = gateway::NodeRegistry::state(n, now);
  out["id"] = n.id; out["state"] = gateway::NodeRegistry::state_name(state);
  out["device_uid"] = n.device_uid;
  out["active"] = state == gateway::NodeState::Online || state == gateway::NodeState::Degraded;
  out["seen"] = n.seen; out["whitelisted"] = n.registered;
  out["expected_interval_ms"] = n.expected_interval_ms;
  out["protocol_version"] = n.protocol_version; out["sleeping"] = n.sleeping;
  out["last_seen_sec"] = n.seen ? eco::elapsed(now, n.last_seen_ms) / 1000 : 0;
  out["sequence"] = n.sequence; out["session"] = n.session;
  out["received"] = n.received; out["duplicates"] = n.duplicates;
  out["out_of_order"] = n.out_of_order; out["missed"] = n.missed; out["restarts"] = n.restarts;
  out["rssi"] = n.rssi; out["snr"] = n.snr;
  out["air_quality"] = n.air_quality; out["ultrasonic_cm"] = n.ultrasonic_cm; out["tof_cm"] = n.tof_cm;
  out["obstacle"] = n.obstacle; out["latitude"] = n.latitude; out["longitude"] = n.longitude;
  out["altitude"] = n.altitude; out["satellites"] = n.satellites;
  out["battery"] = n.battery; out["battery_pct"] = n.battery_pct;
  out["batt_current_ma"] = n.batt_current_ma; out["batt_power_mw"] = n.batt_power_mw;
  out["batt_remaining_mah"] = n.batt_remaining_mah; out["batt_consumed_mah"] = n.batt_consumed_mah;
  out["batt_runtime_min"] = n.batt_runtime_min;
  out["batt_energy_consumed_mwh"] = n.batt_energy_consumed_mwh; out["batt_energy_total_mwh"] = n.batt_energy_total_mwh;
  out["batt_low"] = n.batt_low; out["batt_critical"] = n.batt_critical;
}
}
void node_store_init() {
  registry.reset();
  gateway::Registration records[gateway::kMaxNodes] = {};
  size_t count = 0;
  const auto result = gateway::load_registrations(records, count);
  storage_ok = result != gateway::RepositoryResult::Corrupt && result != gateway::RepositoryResult::Unavailable;
  for (size_t i = 0; i < count; ++i) registry.register_node(records[i].id, records[i].interval_ms);
  if (!storage_ok) Serial.println("[NODES] Registro NVS no disponible o corrupto");
}
size_t node_store_count() { return registry.size(); }
const gateway::NodeRecord* node_store_at(size_t index) { return registry.at(index); }
const gateway::NodeRecord* node_store_find(const char* id) { return registry.find(id); }
bool node_store_storage_ok() { return storage_ok; }
bool node_id_is_valid(const char* id) { return eco::valid_node_id(id); }
gateway::Observation node_store_update(const char* id, const String& json, int rssi, float snr) {
  JsonDocument doc;
  if (deserializeJson(doc, json) || !doc.is<JsonObject>()) return gateway::Observation::Invalid;
  for (const char* key : {"air_quality", "ultrasonic_cm", "tof_cm", "latitude", "longitude", "altitude", "satellites",
       "battery", "battery_pct", "batt_current_ma", "batt_power_mw", "batt_remaining_mah", "batt_consumed_mah",
       "batt_runtime_min", "batt_energy_consumed_mwh", "batt_energy_total_mwh"}) {
    if (!doc[key].isNull() && (!doc[key].is<double>() || !std::isfinite(doc[key].as<double>()))) return gateway::Observation::Invalid;
  }
  for (const char* key : {"sleeping", "obstacle", "batt_low", "batt_critical"}) {
    if (!doc[key].isNull() && !doc[key].is<bool>() &&
        (!doc[key].is<uint8_t>() || doc[key].as<uint8_t>() > 1)) return gateway::Observation::Invalid;
  }
  for (const char* key : {"sequence", "source_timestamp_ms", "session", "report_interval_ms", "protocol_version", "device_uid_high", "device_uid_low"}) {
    if (!doc[key].isNull() && !doc[key].is<uint32_t>()) return gateway::Observation::Invalid;
  }
  if (!doc["protocol_version"].isNull() && (doc["protocol_version"].as<uint32_t>() < 1 || doc["protocol_version"].as<uint32_t>() > eco::kProtocolVersion)) return gateway::Observation::Invalid;
  if (!doc["report_interval_ms"].isNull() && (doc["report_interval_ms"].as<uint32_t>() < eco::kMinIntervalMs || doc["report_interval_ms"].as<uint32_t>() > eco::kMaxIntervalMs)) return gateway::Observation::Invalid;
  gateway::TelemetryIdentity identity;
  identity.has_sequence = !doc["sequence"].isNull();
  if (identity.has_sequence && !doc["sequence"].is<uint32_t>()) return gateway::Observation::Invalid;
  identity.sequence = doc["sequence"] | 0UL; identity.source_ms = doc["source_timestamp_ms"] | 0UL;
  identity.session = doc["session"] | 0UL; identity.interval_ms = doc["report_interval_ms"] | 0UL;
  identity.protocol_version = doc["protocol_version"] | 1;
  identity.sleeping = doc["sleeping"].is<bool>() ? doc["sleeping"].as<bool>() : (doc["sleeping"] | 0) != 0;
  const auto result = registry.observe(id, identity, millis(), rssi, snr);
  if (result != gateway::Observation::Accepted) return result;
  auto& n = *registry.telemetry_target(id);
  if (!doc["device_uid_high"].isNull() && !doc["device_uid_low"].isNull()) {
    snprintf(n.device_uid, sizeof(n.device_uid), "%08lX%08lX",
      (unsigned long)doc["device_uid_high"].as<uint32_t>(), (unsigned long)doc["device_uid_low"].as<uint32_t>());
  }
  // Una sola deserializacion por paquete.
#define UPDATE_FIELD(member, key) if (!doc[key].isNull()) n.member = doc[key].as<decltype(n.member)>()
  UPDATE_FIELD(air_quality, "air_quality"); UPDATE_FIELD(ultrasonic_cm, "ultrasonic_cm");
  UPDATE_FIELD(tof_cm, "tof_cm"); UPDATE_FIELD(obstacle, "obstacle");
  UPDATE_FIELD(latitude, "latitude"); UPDATE_FIELD(longitude, "longitude");
  UPDATE_FIELD(altitude, "altitude"); UPDATE_FIELD(satellites, "satellites");
  UPDATE_FIELD(battery, "battery"); UPDATE_FIELD(battery_pct, "battery_pct");
  UPDATE_FIELD(batt_current_ma, "batt_current_ma"); UPDATE_FIELD(batt_power_mw, "batt_power_mw");
  UPDATE_FIELD(batt_remaining_mah, "batt_remaining_mah"); UPDATE_FIELD(batt_consumed_mah, "batt_consumed_mah");
  UPDATE_FIELD(batt_runtime_min, "batt_runtime_min");
  UPDATE_FIELD(batt_energy_consumed_mwh, "batt_energy_consumed_mwh"); UPDATE_FIELD(batt_energy_total_mwh, "batt_energy_total_mwh");
  UPDATE_FIELD(batt_low, "batt_low"); UPDATE_FIELD(batt_critical, "batt_critical");
#undef UPDATE_FIELD
  return result;
}
void node_store_touch(const char* id, int rssi, float snr) { registry.touch(id, millis(), rssi, snr); }
String node_store_get_json() {
  JsonDocument doc;
  JsonArray nodes = doc.to<JsonArray>();
  for (size_t i = 0; i < registry.size(); ++i) serialize_node(nodes.add<JsonObject>(), *registry.at(i), millis());
  String json; serializeJson(doc, json); return json;
}
bool node_whitelist_add(const char* id) {
  if (!eco::valid_node_id(id) || node_whitelist_is_allowed(id)) return false;
  gateway::Registration records[gateway::kMaxNodes] = {};
  size_t count = registrations(records);
  if (count == gateway::kMaxNodes) return false;
  const auto* discovered = registry.find(id);
  const uint32_t interval = discovered ? discovered->expected_interval_ms : gateway::kDefaultIntervalMs;
  memcpy(records[count].id, id, strlen(id) + 1); records[count++].interval_ms = interval;
  if (!(storage_ok = gateway::save_registrations(records, count))) return false;
  return registry.register_node(id, interval);
}
bool node_whitelist_remove(const char* id) {
  if (!node_whitelist_is_allowed(id)) return false;
  gateway::Registration records[gateway::kMaxNodes] = {};
  const size_t count = registrations(records, id);
  if (!(storage_ok = gateway::save_registrations(records, count))) return false;
  return registry.unregister_node(id);
}
bool node_store_set_interval(const char* id, uint32_t interval_ms) {
  if (!node_whitelist_is_allowed(id) || interval_ms < eco::kMinIntervalMs || interval_ms > eco::kMaxIntervalMs) return false;
  gateway::Registration records[gateway::kMaxNodes] = {};
  const size_t count = registrations(records);
  for (size_t i = 0; i < count; ++i) if (strcmp(records[i].id, id) == 0) records[i].interval_ms = interval_ms;
  if (!(storage_ok = gateway::save_registrations(records, count))) return false;
  return registry.set_interval(id, interval_ms);
}
bool node_store_forget(const char* id) { return eco::valid_node_id(id) && registry.forget(id); }
bool node_whitelist_is_allowed(const char* id) { const auto* node = registry.find(id); return node && node->registered; }
int node_whitelist_count() { int count = 0; for (size_t i = 0; i < registry.size(); ++i) count += registry.at(i)->registered; return count; }
String node_whitelist_get_json() {
  JsonDocument doc;
  JsonArray nodes = doc["nodes"].to<JsonArray>();
  for (size_t i = 0; i < registry.size(); ++i) if (registry.at(i)->registered) nodes.add(registry.at(i)->id);
  doc["count"] = nodes.size(); doc["max"] = gateway::kMaxNodes; doc["storage_ok"] = storage_ok;
  String json; serializeJson(doc, json); return json;
}
