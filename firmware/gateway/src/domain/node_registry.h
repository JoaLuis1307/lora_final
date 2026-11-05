#pragma once
#include <EcoLoRaProtocol.h>

namespace gateway {
constexpr size_t kMaxNodes = 16;
constexpr uint32_t kDefaultIntervalMs = 30000;
constexpr uint32_t kArrivalGraceMs = 10000;
enum class NodeState : uint8_t { Provisioned, Online, Degraded, Offline };
enum class Observation : uint8_t { Accepted, Duplicate, OutOfOrder, Invalid, Full };

struct TelemetryIdentity {
  bool has_sequence = false;
  uint32_t sequence = 0;
  uint32_t source_ms = 0;
  uint32_t session = 0;
  uint32_t interval_ms = 0;
  uint8_t protocol_version = 1;
  bool sleeping = false;
};

struct NodeRecord {
  char id[eco::kNodeIdSize] = {};
  char device_uid[17] = {}; // UID fisico de 64 bits, hexadecimal
  bool registered = false;
  bool seen = false;
  bool has_sequence = false;
  bool sleeping = false;
  uint8_t protocol_version = 1;
  uint32_t expected_interval_ms = kDefaultIntervalMs;
  uint32_t last_seen_ms = 0;
  uint32_t sequence = 0;
  uint32_t source_ms = 0;
  uint32_t session = 0;
  uint32_t received = 0;
  uint32_t previous_session = 0;
  uint32_t duplicates = 0;
  uint32_t out_of_order = 0;
  uint32_t missed = 0;
  uint32_t restarts = 0;
  int rssi = 0;
  float snr = 0;
  // Ultima telemetria aceptada; no se persiste en flash por cada paquete.
  int air_quality = 0;
  float ultrasonic_cm = -1;
  int tof_cm = -1;
  bool obstacle = false;
  double latitude = 0, longitude = 0;
  float altitude = 0, battery = 0, battery_pct = 0;
  int satellites = 0;
  float batt_current_ma = 0, batt_power_mw = 0;
  float batt_remaining_mah = 0, batt_consumed_mah = 0, batt_runtime_min = 0;
  float batt_energy_consumed_mwh = 0, batt_energy_total_mwh = 0;
  bool batt_low = false, batt_critical = false;
};

class NodeRegistry {
public:
  void reset();
  size_t size() const { return count_; }
  const NodeRecord* at(size_t index) const;
  const NodeRecord* find(const char* id) const;
  bool register_node(const char* id, uint32_t interval_ms);
  bool unregister_node(const char* id);
  bool forget(const char* id);
  bool set_interval(const char* id, uint32_t interval_ms);
  Observation observe(const char* id, const TelemetryIdentity& identity, uint32_t now, int rssi, float snr);
  void touch(const char* id, uint32_t now, int rssi, float snr);
  NodeRecord* telemetry_target(const char* id);
  static NodeState state(const NodeRecord& node, uint32_t now);
  static const char* state_name(NodeState value);
private:
  NodeRecord nodes_[kMaxNodes] = {};
  size_t count_ = 0;
  NodeRecord* get(const char* id);
  NodeRecord* allocate(const char* id, uint32_t now, bool administrative);
};
} // namespace gateway
