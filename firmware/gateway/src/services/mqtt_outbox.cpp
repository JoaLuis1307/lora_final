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
};
Packet queue[kCapacity];
size_t head = 0, count = 0;
uint32_t last_fail_ms = 0;
OutboxStats stats;
}
void mqtt_outbox_init() { head = count = 0; last_fail_ms = 0; stats = OutboxStats{}; }
OutboxStats mqtt_outbox_stats() { OutboxStats result = stats; result.pending = count; return result; }
void mqtt_outbox_reset_counters() { stats = OutboxStats{}; }
bool mqtt_outbox_publish(const char* topic, const char* payload, bool high_priority) {
  if (!topic || !payload || strlen(topic) >= kTopicSize || strlen(payload) >= MQTT_BUFFER_SIZE ||
      strlen(topic) + strlen(payload) + 8 > MQTT_BUFFER_SIZE) { ++stats.dropped; return false; }
  // Mantener orden FIFO incluso si la conexion reaparece con datos pendientes.
  if (!count && mqtt_is_connected() && mqtt_publish(topic, payload)) { ++stats.published; return true; }
  if (count == kCapacity) {
    if (high_priority) --count;
    else { head = (head + 1) % kCapacity; --count; }
    ++stats.dropped;
  }
  size_t slot;
  if (high_priority && count) { head = (head + kCapacity - 1) % kCapacity; slot = head; }
  else slot = (head + count) % kCapacity;
  Packet& packet = queue[slot];
  memcpy(packet.topic, topic, strlen(topic) + 1);
  memcpy(packet.payload, payload, strlen(payload) + 1);
  packet.attempts = 0;
  ++count; ++stats.buffered;
  return true;
}
void mqtt_outbox_flush() {
  if (!count || !mqtt_is_connected()) return;
  if (last_fail_ms && (millis() - last_fail_ms) < kRetryBackoffMs) return;
  size_t batch = 0;
  while (count && batch < 4 && mqtt_is_connected()) {
    Packet& packet = queue[head];
    if (!mqtt_publish(packet.topic, packet.payload)) {
      ++packet.attempts;
      last_fail_ms = millis();
      if (packet.attempts >= kMaxAttempts) {
        head = (head + 1) % kCapacity;
        --count;
        ++stats.dropped;
      }
      break;
    }
    last_fail_ms = 0;
    head = (head + 1) % kCapacity; --count; ++batch; ++stats.published;
  }
}
