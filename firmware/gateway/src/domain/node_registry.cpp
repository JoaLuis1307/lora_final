#include "node_registry.h"

namespace gateway {
void NodeRegistry::reset() { count_ = 0; for (auto& node : nodes_) node = NodeRecord{}; }
const NodeRecord* NodeRegistry::at(size_t index) const { return index < count_ ? &nodes_[index] : nullptr; }
const NodeRecord* NodeRegistry::find(const char* id) const {
  if (!id) return nullptr;
  for (size_t i = 0; i < count_; ++i) if (strcmp(nodes_[i].id, id) == 0) return &nodes_[i];
  return nullptr;
}
NodeRecord* NodeRegistry::get(const char* id) { return const_cast<NodeRecord*>(find(id)); }
NodeRecord* NodeRegistry::allocate(const char* id, uint32_t now, bool administrative) {
  if (!eco::valid_node_id(id)) return nullptr;
  if (NodeRecord* existing = get(id)) return existing;
  NodeRecord* slot = nullptr;
  if (count_ < kMaxNodes) slot = &nodes_[count_++];
  else {
    for (auto& candidate : nodes_) {
      if (candidate.registered || (!administrative && state(candidate, now) != NodeState::Offline)) continue;
      if (!slot || eco::elapsed(now, candidate.last_seen_ms) > eco::elapsed(now, slot->last_seen_ms)) slot = &candidate;
    }
  }
  if (!slot) return nullptr;
  *slot = NodeRecord{};
  memcpy(slot->id, id, strlen(id) + 1);
  return slot;
}
bool NodeRegistry::register_node(const char* id, uint32_t interval_ms) {
  if (interval_ms < eco::kMinIntervalMs || interval_ms > eco::kMaxIntervalMs) return false;
  NodeRecord* node = allocate(id, 0, true);
  if (!node) return false;
  node->registered = true;
  node->expected_interval_ms = interval_ms;
  return true;
}
bool NodeRegistry::unregister_node(const char* id) {
  NodeRecord* node = get(id);
  if (!node || !node->registered) return false;
  node->registered = false;
  return true;
}
bool NodeRegistry::forget(const char* id) {
  for (size_t i = 0; i < count_; ++i) {
    if (strcmp(nodes_[i].id, id) != 0) continue;
    if (nodes_[i].registered) return false;
    nodes_[i] = nodes_[--count_]; nodes_[count_] = NodeRecord{};
    return true;
  }
  return false;
}
bool NodeRegistry::set_interval(const char* id, uint32_t interval_ms) {
  NodeRecord* node = get(id);
  if (!node || interval_ms < eco::kMinIntervalMs || interval_ms > eco::kMaxIntervalMs) return false;
  node->expected_interval_ms = interval_ms;
  return true;
}
Observation NodeRegistry::observe(const char* id, const TelemetryIdentity& identity, uint32_t now, int rssi, float snr) {
  if (!eco::valid_node_id(id)) return Observation::Invalid;
  NodeRecord* node = allocate(id, now, false);
  if (!node) return Observation::Full;
  if (identity.has_sequence && node->has_sequence) {
    if (identity.session && identity.session != node->session && identity.session == node->previous_session) {
      ++node->out_of_order; return Observation::OutOfOrder;
    }
    const bool rebooted = (identity.session && identity.session != node->session) ||
      (!identity.session && identity.source_ms < node->source_ms && identity.sequence < node->sequence);
    if (rebooted) { ++node->restarts; node->previous_session = node->session; }
    else if (identity.sequence == node->sequence) { ++node->duplicates; return Observation::Duplicate; }
    else if (!eco::newer_sequence(identity.sequence, node->sequence)) { ++node->out_of_order; return Observation::OutOfOrder; }
    else node->missed += identity.sequence - node->sequence - 1;
  }
  node->last_seen_ms = now; node->seen = true; node->rssi = rssi; node->snr = snr;
  ++node->received;
  node->has_sequence = identity.has_sequence;
  node->sequence = identity.sequence; node->source_ms = identity.source_ms; node->session = identity.session;
  node->protocol_version = identity.protocol_version; node->sleeping = identity.sleeping;
  if (identity.interval_ms >= eco::kMinIntervalMs && identity.interval_ms <= eco::kMaxIntervalMs) node->expected_interval_ms = identity.interval_ms;
  return Observation::Accepted;
}
void NodeRegistry::touch(const char* id, uint32_t now, int rssi, float snr) {
  if (NodeRecord* node = get(id)) { node->seen = true; node->last_seen_ms = now; node->rssi = rssi; node->snr = snr; }
}
NodeRecord* NodeRegistry::telemetry_target(const char* id) { return get(id); }
NodeState NodeRegistry::state(const NodeRecord& node, uint32_t now) {
  if (!node.seen) return NodeState::Provisioned;
  const uint32_t age = eco::elapsed(now, node.last_seen_ms);
  if (age <= node.expected_interval_ms * 2 + kArrivalGraceMs) return NodeState::Online;
  if (age <= node.expected_interval_ms * 3 + kArrivalGraceMs) return NodeState::Degraded;
  return NodeState::Offline;
}
const char* NodeRegistry::state_name(NodeState value) {
  switch (value) {
    case NodeState::Provisioned: return "provisioned";
    case NodeState::Online: return "online";
    case NodeState::Degraded: return "degraded";
    case NodeState::Offline: return "offline";
  }
  return "offline";
}
} // namespace gateway
