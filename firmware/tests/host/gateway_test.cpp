#include <cassert>
#include <iostream>
#include <vector>
#include <Arduino.h>
#include <ArduinoJson.h>
#include "../../gateway/src/services/parser_service.h"
#include "../../gateway/src/services/router_service.h"
#include "../../gateway/src/services/node_store.h"
#include "../../gateway/src/services/display_service.h"
#include "../../gateway/src/services/mqtt_outbox.h"

int lora_last_rssi = -80;
bool lora_alive = true;
float lora_last_snr = 7.5f;
static bool connected = false, publish_ok = true;
static String incoming;
static std::vector<String> published;
bool mqtt_is_connected() { return connected; }
bool mqtt_publish(const char*, const char* data) {
  if (!publish_ok) return false;
  JsonDocument doc;
  assert(!deserializeJson(doc, data)); // Ningun publish puede contener JSON truncado.
  published.emplace_back(data);
  return true;
}
const char* web_service_get_gateway_id() { return "gateway_test"; }
int lora_available() { return incoming.length(); }
String lora_read_string() { String raw = incoming; incoming = ""; return raw; }
bool lora_send(const uint8_t*, size_t) { return true; }
void led_lora_activity() {}
void display_update_telemetry(const TelemetryDisplay&) {}
void display_update_signal(const char*, int, float, unsigned long, unsigned long) {}
static uint8_t crc(const String& raw) {
  uint8_t v=0;
  for (size_t i=0;i<raw.length();++i) { v ^= raw[i]; for(int b=0;b<8;++b) v = (v & 0x80) ? (v << 1)^7 : v << 1; }
  return v;
}
static void receive(const String& raw) { incoming=raw; router_loop(); }
static String packet(const String& raw) { return raw + ",CRC" + String(crc(raw)); }
int main() {
  node_store_init();
  router_init();
  assert(!node_whitelist_is_allowed("N1"));
  assert(node_whitelist_add("N1"));
  assert(node_whitelist_is_allowed("N1"));
  assert(!node_id_is_valid("N\"1"));
  assert(parser_extract_value("{\"mqtt_port\" : 1883,\"pass\":\"a\\\"b\\\\c\"}", "mqtt_port") == "1883");
  assert(parser_extract_value("{\"pass\":\"a\\\"b\\\\c\"}", "pass") == "a\"b\\c");
  assert(!parser_is_json("{broken}"));
  assert(parser_is_json(parser_build_json("value", "a\"b\\c\n").c_str()));
  assert(parser_get_payload("N1|event|{\"text\":\"a|b\"}") == "{\"text\":\"a|b\"}");
  assert(parser_compact_to_json("P1,BATnan").length() == 0);
  assert(parser_compact_to_json("P1,U10bad").length() == 0);
  assert(parser_compact_to_json("P1,FL100").indexOf("\"fill_pct\":100") >= 0);
  assert(parser_compact_to_json("P1,FL-1").indexOf("\"fill_pct\":-1") >= 0);

  String body="N1,P1,TS123456,SF7,BD125000,CR5,TXP17,AQ123,U45,TOF45,IR0,LA-16.398800,LO-71.536800,B2335,S12,BAT3.72,BATP85,BI120.5,BW448,BR1360,BE240.0,BT680,BEC892.8,BET5952,BL0,BK0";
  receive(packet(body));
  assert(router_get_offline_queue_count() == 1);
  connected=true;
  router_loop();
  assert(router_get_offline_queue_count() == 0);
  assert(published.size() == 1 && published.back().length() > 384);
  JsonDocument doc; deserializeJson(doc, published.back());
  assert(doc["batt_energy_total_mwh"].as<int>() == 5952 && doc["crc_ok"].as<int>() == 1);
  size_t count=published.size();
  receive(body); // CRC obligatorio.
  receive(body + ",CRC" + String((unsigned int)crc(body) + 256)); // Evitar wrap a uint8_t.
  receive("N1,ACK2,CRC0");
  assert(published.size() == count && router_crc_errors == 3);
  receive(packet("N1,ACK0"));
  deserializeJson(doc, published.back());
  assert(doc["ack"].as<int>() == 0);
  publish_ok=false;
  receive(packet("N1,P2,U45,BAT3.72"));
  assert(router_get_offline_queue_count() == 1); // Fallo de publish aun conectado.
  publish_ok=true;
  test_ms += 500;
  router_loop();
  assert(router_get_offline_queue_count() == 0);
  connected=false;
  for(int i=0;i<65;++i) router_handle_telemetry("N1", "{\"sequence\":1}");
  assert(router_get_offline_queue_count() == 64 && mqtt_outbox_stats().dropped == 1);
  connected=true;
  while(router_get_offline_queue_count()) router_loop();
  assert(mqtt_outbox_stats().dropped == 1);
  // QoS: una confirmacion se publica antes que telemetria ya encolada.
  connected=false;
  mqtt_outbox_publish("t/telemetry", "{\"sequence\":7}");
  mqtt_outbox_publish("t/ack", "{\"ack\":0}", true);
  connected=true; router_loop();
  assert(published[published.size()-2].indexOf("\"ack\"") >= 0);
  std::cout << "Gateway: parser, CRC, ACK, whitelist y cola MQTT OK\n";
}
