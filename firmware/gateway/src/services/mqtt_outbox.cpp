#include "mqtt_outbox.h"
#include "mqtt_service.h"
#include "../../config.h"

namespace {
constexpr size_t kCapacity = 64, kTopicSize = 96;
constexpr uint8_t kMaxAttempts = 3;
constexpr uint32_t kRetryBackoffMs = 500;
struct Packet {
  char topic[kTopicSize];
  char payload[MQTT_BUFFER_SIZE];
  uint8_t attempts = 0;
  bool high_priority = false;
  uint32_t sequence = 0;
};
Packet queue[kCapacity];
size_t count = 0;
uint32_t next_sequence = 1;
uint32_t last_fail_ms = 0;
uint32_t retry_delay_ms = 0;
bool backoff_active = false;
OutboxStats stats;

size_t oldest(bool high_only) {
  size_t selected = kCapacity;
  for (size_t i = 0; i < count; ++i) {
    if (high_only && !queue[i].high_priority) continue;
    if (selected == kCapacity || static_cast<int32_t>(queue[i].sequence - queue[selected].sequence) < 0) selected = i;
  }
  return selected;
}
void remove_at(size_t index) { if (index < count) { queue[index] = queue[count - 1]; --count; } }
}
void mqtt_outbox_init() { count = 0; next_sequence = 1; last_fail_ms = retry_delay_ms = 0; backoff_active = false; stats = OutboxStats{}; }
OutboxStats mqtt_outbox_stats() { OutboxStats result = stats; result.pending = count; return result; }
void mqtt_outbox_reset_counters() { stats = OutboxStats{}; }
bool mqtt_outbox_publish(const char* topic, const char* payload, bool high_priority) {
  if (!topic || !payload || strlen(topic) >= kTopicSize || strlen(payload) > MQTT_APP_MAX_PAYLOAD || strlen(payload) >= MQTT_BUFFER_SIZE ||
      strlen(topic) + strlen(payload) + 8 > MQTT_BUFFER_SIZE) { ++stats.dropped; return false; }
  // Mantener orden FIFO incluso si la conexion reaparece con datos pendientes.
  if (!count && mqtt_is_connected() && mqtt_publish(topic, payload)) { ++stats.published; return true; }
  if (count == kCapacity) {
    if (!high_priority) { ++stats.dropped; return false; }
    size_t victim = kCapacity;
    for (size_t i = 0; i < count; ++i) {
      if (queue[i].high_priority) continue;
      if (victim == kCapacity || static_cast<int32_t>(queue[i].sequence - queue[victim].sequence) < 0) victim = i;
    }
    if (victim == kCapacity) { ++stats.dropped; return false; }
    remove_at(victim); ++stats.dropped;
  }
  Packet& packet = queue[count];
  memcpy(packet.topic, topic, strlen(topic) + 1);
  memcpy(packet.payload, payload, strlen(payload) + 1);
  packet.attempts = 0;
  packet.high_priority = high_priority;
  packet.sequence = next_sequence++;
  if (!next_sequence) next_sequence = 1;
  ++count; ++stats.buffered;
  return true;
}
void mqtt_outbox_flush() {
  if (!count || !mqtt_is_connected()) return;
  if (backoff_active && (millis() - last_fail_ms) < retry_delay_ms) return;
  size_t batch = 0;
  while (count && batch < 4 && mqtt_is_connected()) {
    size_t index = oldest(true);
    if (index == kCapacity) index = oldest(false);
    Packet& packet = queue[index];
    if (!mqtt_publish(packet.topic, packet.payload)) {
      ++packet.attempts;
      last_fail_ms = millis();
      backoff_active = true;
      retry_delay_ms = kRetryBackoffMs << (packet.attempts - 1);
      if (retry_delay_ms > 5000) retry_delay_ms = 5000;
      if (packet.attempts >= kMaxAttempts) {
        remove_at(index);
        ++stats.dropped;
        backoff_active = false; retry_delay_ms = 0;
      }
      break;
    }
    last_fail_ms = retry_delay_ms = 0; backoff_active = false;
    remove_at(index); ++batch; ++stats.published;
  }
}
