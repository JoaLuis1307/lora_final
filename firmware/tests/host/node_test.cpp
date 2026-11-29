#include <cassert>
#include <iostream>
#include <limits>
#include <vector>
#include <Arduino.h>
#include <ArduinoJson.h>
#include "../../node/src/services/battery_service.h"
#include "../../node/src/services/report_service.h"
#include "../../node/src/services/sensor_service.h"
#include "../../node/src/services/command_service.h"
#include "../../node/src/drivers/button_driver.h"
#include <EcoLoRaProtocol.h>

int lora_curr_sf=9, lora_curr_cr=6, lora_curr_txp=14;
long lora_curr_bw=250000;
float lora_last_rssi=-80, lora_last_snr=7;
static SensorData data = {};
static unsigned long interval=30000;
static bool channel_free=true;
static String incoming, sent;
static int transmissions=0;
SensorData sensor_read_all() { return data; }
const char* node_config_get_id() { return "N1"; }
int node_config_get_interval() { return interval; }
int node_config_get_deep_sleep() { return 0; }
bool node_config_is_ap_active() { return false; }
void node_config_set_interval(unsigned long value) { interval=value; }
bool lora_check_health() { return true; }
bool lora_cad_wait_channel_free(uint32_t) { return channel_free; }
bool lora_send(const String& msg) { sent=msg; ++transmissions; return true; }
bool lora_send_with_retries(const uint8_t* msg, size_t len, int) {
  assert(len<=255); sent=String(std::string((const char*)msg,len)); ++transmissions; return true;
}
int lora_available() { return incoming.length(); }
String lora_read_string() { String raw=incoming; incoming=""; return raw; }
static void command(const char* raw) { incoming=raw; command_check(); }
static void command_crc(String raw) { assert(eco::append_crc(raw)); incoming=raw; command_check(); }
static void tick(bool down, unsigned long dt) {
  test_button=down ? LOW : HIGH; test_ms+=dt;
  node_button_check();
  if(node_button_is_confirm_mode()) node_button_handle_confirm();
}
static void edge(bool down) { tick(down, 1); tick(down, 40); }
int main() {
  battery_service_init();
  battery_service_update(3.0f,120,360);
  assert(battery_service_get_status().soc_percent<1 && battery_service_get_status().critical_battery);
  battery_service_init();
  battery_service_update(3.8f,120,456);
  assert(std::fabs(battery_service_get_status().soc_percent-42)<0.1);
  test_ms+=30000;
  battery_service_update(3.8f,120,456);
  float discharged=battery_service_get_status().soc_coulomb_percent;
  assert(discharged<42);
  test_ms+=30000;
  battery_service_update(3.8f,-120,456);
  assert(battery_service_get_status().soc_coulomb_percent>discharged);
  battery_service_update(std::numeric_limits<float>::quiet_NaN(),120,456);
  assert(std::isfinite(battery_service_get_status().soc_percent));

  data.batt_voltage=3.8f;
  report_init();
  assert(report_send());
  assert(sent.indexOf("SF9,BD250000,CR6,TXP14")>=0);
  // Sin lectura: TOF -1 y FL -1 (mismo estado del LED rojo intermitente).
  assert(sent.indexOf(",TOF-1,IR0,FL-1")>=0);
  // 9 mm => TOF redondeado a 1 cm y contenedor lleno (LED rojo).
  data.tof_mm=9; data.obstacle=true;
  assert(report_send() && sent.indexOf(",TOF1,IR1,FL100")>=0);
  data.tof_mm=100; data.obstacle=false;
  assert(report_send() && sent.indexOf(",TOF10,IR0,FL100")>=0);
  data.tof_mm=550;
  assert(report_send() && sent.indexOf(",TOF55,IR0,FL50")>=0);
  data.tof_mm=1000;
  assert(report_send() && sent.indexOf(",TOF100,IR0,FL0")>=0);
  data.tof_mm=0;
  int count=transmissions;
  data.batt_consumed_mah=std::numeric_limits<float>::max();
  data.batt_energy_consumed_mwh=std::numeric_limits<float>::max();
  data.batt_energy_total_mwh=std::numeric_limits<float>::max();
  data.batt_runtime_min=std::numeric_limits<float>::max();
  assert(report_send() && sent.length() <= 255); // Se omiten derivados grandes, se conserva el reporte esencial.
  count=transmissions;
  data.batt_voltage=data.batt_soc_percent=data.batt_current_ma=data.batt_power_mw=std::numeric_limits<float>::max();
  assert(!report_send() && transmissions==count);
  data={}; channel_free=false;
  assert(!report_send() && transmissions==count);
  channel_free=true;
  command_init();
  command_crc("N1|command|{\"cmd\" : \"interval\", \"value\" : 9000}");
  assert(command_get_interval()==9000 && sent.startsWith("N1,ACK1,9000,"));
  interval=12000; // Cambio web visible sin reinicio ni una segunda copia del intervalo.
  assert(command_get_interval()==12000);
  command_crc("N1|command|{\"cmd\":\"ping\",\"note\":\"reboot\"}");
  assert(sent.startsWith("N1,ACK0,") && ESP.restarts==0);
  count=transmissions;
  command("N1|command");
  command("N2|command|{\"cmd\":\"reboot\"}");
  assert(transmissions==count);
  command_crc("N1|command|{\"cmd\":\"interval\",\"value\":1.5}");
  assert(command_get_interval()==12000 && sent.startsWith("N1,ACK9,"));
  command_crc("N1|command|{\"cmd\":\"interval\",\"value\":4999}");
  assert(command_get_interval()==12000 && sent.startsWith("N1,ACK9,"));
  command_crc("N1|command|{\"cmd\":\"interval\",\"value\":3600001}");
  assert(command_get_interval()==12000 && sent.startsWith("N1,ACK9,"));

  node_button_init();
  edge(true); edge(false); edge(true);
  assert(node_button_is_confirm_mode() && ESP.restarts==0);
  tick(true,100); // La segunda pulsacion no confirma por si sola.
  assert(ESP.restarts==0);
  edge(false); edge(true); edge(false);
  assert(ESP.restarts==1);
  node_button_init();
  edge(true); edge(false); edge(true); edge(false); edge(true);
  tick(true,3001); // Tercera pulsacion larga cancela, sin bloquear el loop.
  assert(!node_button_is_confirm_mode() && ESP.restarts==1);
  std::cout << "Nodo: bateria, limites de reporte, comandos y boton AP OK\n";
}
