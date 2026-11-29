#include <Arduino.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <EcoLoRaProtocol.h>
#include <cassert>
#include <iostream>
#include <vector>
#include "../../node/src/services/sensor_service.h"
#include "../../node/src/services/report_service.h"
#include "../../node/src/services/command_service.h"
#include "../../gateway/src/services/node_store.h"
#include "../../gateway/src/services/router_service.h"
#include "../../gateway/src/services/command_dispatcher.h"
#include "../../gateway/src/services/display_service.h"

bool lora_alive=true;
int lora_last_rssi=-80, lora_curr_sf=7, lora_curr_cr=5, lora_curr_txp=17;
long lora_curr_bw=125000;
float lora_last_snr=7;
static String incoming, telemetry;
static std::vector<String> transmissions;
static unsigned long interval=30000;
static unsigned config_writes=0;
bool mqtt_is_connected() { return true; }
bool mqtt_publish(const char*,const char* data) { JsonDocument doc; assert(!deserializeJson(doc,data)); return true; }
const char* web_service_get_gateway_id() { return "test"; }
const char* node_config_get_id() { return "N1"; }
int node_config_get_interval() { return interval; }
void node_config_set_interval(unsigned long value) { interval=value; ++config_writes; }
int node_config_get_deep_sleep() { return 0; }
bool node_config_is_ap_active() { return false; }
static SensorData node_sensor_data = {};
SensorData sensor_read_all() { node_sensor_data.batt_voltage=3.8; node_sensor_data.distance_cm=70; return node_sensor_data; }
bool lora_check_health() { return true; }
bool lora_cad_wait_channel_free(uint32_t) { return true; }
bool lora_send(const uint8_t* data,size_t len) { transmissions.emplace_back(std::string((const char*)data,len)); return true; }
bool lora_send(const String& data) { transmissions.push_back(data); return true; }
bool lora_send_with_retries(const uint8_t* data,size_t len,int) { telemetry=String(std::string((const char*)data,len)); return true; }
int lora_available() { return incoming.length(); }
String lora_read_string() { String frame=incoming; incoming=""; return frame; }
void led_lora_activity() {}
void display_update_telemetry(const TelemetryDisplay&) {}
void display_update_signal(const char*,int,float,unsigned long,unsigned long) {}
static void gateway_receive(const String& frame) { incoming=frame; router_loop(); }
static void node_receive(const String& frame) { incoming=frame; command_check(); }
static String state_for(uint32_t cid) {
  JsonDocument doc; deserializeJson(doc,command_dispatcher_json());
  for(JsonObject command:doc.as<JsonArray>()) if(command["cid"].as<uint32_t>()==cid) return command["state"].as<const char*>();
  return "";
}
int main() {
  Preferences::reset(); node_store_init(); router_init(); report_init(); command_init();
  assert(node_whitelist_add("N1"));
  assert(report_send()); assert(telemetry.length() <= 220);
  assert(telemetry.indexOf(",FL-1") > 0); // sin lectura = parpadeo rojo
  gateway_receive(telemetry);
  assert(node_store_find("N1")->protocol_version==2 && node_store_find("N1")->session!=0);
  assert(std::string(node_store_find("N1")->device_uid)=="020000FFFE000001");
  uint32_t cid=0;
  assert(command_dispatcher_submit("N1","{\"cmd\":\"interval\",\"value\":9000}",cid)==CommandSubmit::Queued);
  command_dispatcher_loop(); const String downlink=transmissions.back();
  String clean; assert(eco::validate_crc(downlink,clean));
  node_receive(downlink); const String acknowledgement=transmissions.back();
  assert(eco::validate_crc(acknowledgement,clean) && clean.indexOf("CID"+String(cid))>0);
  assert(interval==9000 && config_writes==1);
  gateway_receive(acknowledgement);
  assert(state_for(cid)=="completed" && node_store_find("N1")->expected_interval_ms==9000);
  node_receive(downlink); assert(config_writes==1 && transmissions.back()==acknowledgement);
  String corrupt=downlink+"x"; const size_t before=transmissions.size();
  node_receive(corrupt); assert(transmissions.size()==before);
  assert(command_dispatcher_submit("N1","request",cid)==CommandSubmit::Queued);
  command_dispatcher_loop(); const String request=transmissions.back();
  node_receive(request); const String reading=telemetry; const String ack=transmissions.back();
  node_receive(request); assert(telemetry==reading && transmissions.back()==ack);
  gateway_receive(ack); assert(state_for(cid)=="completed");
  gateway_receive(reading); assert(node_store_find("N1")->expected_interval_ms==9000);
  const uint32_t duplicates=node_store_find("N1")->duplicates;
  gateway_receive(reading); assert(node_store_find("N1")->duplicates==duplicates+1);
  // Contrato de llenado extremo a extremo: 9 mm -> TOF1/FL100 y cabe en 220 B.
  node_sensor_data.tof_mm=9;
  assert(report_send()); assert(telemetry.length() <= 220);
  assert(telemetry.indexOf(",TOF1,")>0 && telemetry.indexOf(",FL100,")>0);
  node_sensor_data.tof_mm=0;
  std::cout << "Integracion real gateway/nodo: telemetria V2, llenado FL, comando CRC/CID, ACK correlacionado e idempotencia OK\n";
}
