#pragma once
#include "../domain/node_registry.h"

// Fachada: JSON y persistencia; dominio independiente de HTTP/MQTT/NVS.
void node_store_init();
size_t node_store_count();
const gateway::NodeRecord* node_store_at(size_t index);
const gateway::NodeRecord* node_store_find(const char* id);
gateway::Observation node_store_update(const char* id, const String& json, int rssi, float snr);
void node_store_touch(const char* id, int rssi = 0, float snr = 0);
String node_store_get_json();
bool node_store_storage_ok();
bool node_store_set_interval(const char* id, uint32_t interval_ms);
bool node_store_forget(const char* id);
bool node_id_is_valid(const char* id);
bool node_whitelist_add(const char* id);
bool node_whitelist_remove(const char* id);
bool node_whitelist_is_allowed(const char* id);
String node_whitelist_get_json();
int node_whitelist_count();
