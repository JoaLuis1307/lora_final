#pragma once
#include <Arduino.h>
struct OutboxStats { uint32_t buffered = 0, dropped = 0, published = 0; size_t pending = 0; };
void mqtt_outbox_init();
bool mqtt_outbox_publish(const char* topic, const char* payload, bool high_priority = false);
void mqtt_outbox_flush();
OutboxStats mqtt_outbox_stats();
void mqtt_outbox_reset_counters();
