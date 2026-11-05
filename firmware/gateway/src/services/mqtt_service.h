#ifndef MQTT_SERVICE_H
#define MQTT_SERVICE_H

#include <PubSubClient.h>

extern PubSubClient mqtt_client;
extern volatile bool mqtt_connected_flag;

void mqtt_service_init();
bool mqtt_reconnect();
void mqtt_loop();
bool mqtt_is_connected();
bool mqtt_publish(const char* topic, const char* payload);
extern uint64_t mqtt_tx_bytes, mqtt_rx_bytes;
extern uint32_t mqtt_tx_messages, mqtt_rx_messages, mqtt_tx_rejected;
extern size_t mqtt_last_tx_bytes, mqtt_last_rx_bytes;
struct MqttLatencyStats { uint32_t last_ms = 0, min_ms = 0, max_ms = 0, average_ms = 0, samples = 0, timeouts = 0; bool pending = false; };
bool mqtt_latency_start();
void mqtt_latency_loop();
MqttLatencyStats mqtt_latency_stats();
void mqtt_publish_status(bool online, const char* ip);
void mqtt_publish_info();
void mqtt_publish_stats(unsigned long packets, unsigned long crc_errs, int nodes);

#endif
