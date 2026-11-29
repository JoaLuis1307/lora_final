#include "router_service.h"
#include "mqtt_service.h"
#include "parser_service.h"
#include "node_store.h"
#include "../drivers/lora_driver.h"
#include "../drivers/led_driver.h"
#include "display_service.h"
#include "../../config.h"
#include <time.h>
#include <EcoLoRaProtocol.h>
#include <ArduinoJson.h>
#include "mqtt_outbox.h"
#include "command_dispatcher.h"

unsigned long router_packets = 0;
unsigned long router_crc_errors = 0;
unsigned long router_rejected_packets = 0;
int router_get_offline_queue_count() { return mqtt_outbox_stats().pending; }

static void parse_compact_for_display(const String& payload, TelemetryDisplay& td) {
  int start = 0;
  while (start < (int)payload.length()) {
    int comma = payload.indexOf(',', start);
    if (comma < 0) comma = payload.length();
    String field = payload.substring(start, comma);
    start = comma + 1;
    if (field.length() == 0) continue;

    int i = 0;
    while (i < (int)field.length() && isAlpha(field[i])) i++;
    String key = field.substring(0, i);
    String valStr = field.substring(i);

    if (key == "P" || key == "CRC")  { /* skip */ }
    else if (key == "BAT") td.battery_v = valStr.toFloat();
    else if (key == "BATP") td.battery_pct = valStr.toFloat();
    else {
      int val = valStr.toInt();
      if (key == "AQ")   td.aq = val;
      else if (key == "U")    td.dist = val;
      else if (key == "TOF")  td.tof = val;
      else if (key == "IR")   td.ir = val;
      else if (key == "B")    td.alt = val;
      else if (key == "S")    td.sats = val;
    }
  }
}

void router_init() {
  mqtt_outbox_init();
  command_dispatcher_init(esp_random());
  Serial.println("Router iniciado");
}

void router_loop() {
  mqtt_outbox_flush();

  if (!lora_available()) return;

  led_lora_activity();
  String raw = lora_read_string();
  router_packets++;
  Serial.print("LoRa RX: ");
  Serial.println(raw);

  int first_comma = raw.indexOf(',');
  int first_pipe = raw.indexOf('|');
  if (first_comma > 0 && (first_pipe < 0 || first_comma < first_pipe)) {
    String node_id = raw.substring(0, first_comma);
    if (!node_id_is_valid(node_id.c_str())) {
      Serial.println("Router: node_id invalido, ignorando");
      return;
    }

    // Almacenar SIEMPRE el nodo (auto-descubrimiento)
    bool allowed = LORA_REQUIRE_WHITELIST == 0 ||
      node_whitelist_is_allowed(node_id.c_str());
    if (!allowed) {
      Serial.println("  -> Nodo " + node_id + " no esta en whitelist (almacenado, sin publicar MQTT)");
    }

    bool crc_ok = false;
    bool crc_present = false;
    String clean_raw;
    crc_present = raw.substring(raw.lastIndexOf(',') + 1).startsWith("CRC");
    crc_ok = eco::validate_crc(raw, clean_raw);
    if (!crc_ok) clean_raw = raw;
    String after_id = clean_raw.substring(first_comma + 1);

    if (!crc_present || !crc_ok) {
      router_crc_errors++;
      Serial.println("  -> CRC ausente o invalido");
      // Los ACK nunca se ejecutan/publican con una integridad invalida.
      if (!LORA_PUBLISH_CRC_ERRORS || after_id.startsWith("ACK")) return;
    }

    if (after_id.startsWith("ACK")) {
      String ack_data = after_id.substring(3);
      int ack_comma = ack_data.indexOf(',');
      if (ack_comma > 0) ack_data = ack_data.substring(0, ack_comma);
      if (ack_data != "0" && ack_data != "1" && ack_data != "2" &&
          ack_data != "3" && ack_data != "9") return;
      uint32_t cid = 0, value = 0;
      for (unsigned i = 1; ; ++i) {
        const String field = eco::token(after_id, i);
        if (!field.length()) break;
        if (field.startsWith("CID")) {
          if (!eco::parse_u32(field.substring(3), cid) || !cid) return;
        } else if (!eco::parse_u32(field, value)) return;
      }
      const bool matched = allowed && command_dispatcher_ack(node_id, ack_data.toInt(), cid, value);
      JsonDocument ack;
      ack["ack"] = ack_data.toInt(); ack["cid"] = cid; ack["matched"] = matched;
      if (ack_data == "1") ack["value"] = value;
      String ack_json; serializeJson(ack, ack_json);
      if (allowed) router_handle_ack(node_id, ack_json);
      // Un ACK no correlacionado no puede mantener artificialmente vivo al nodo.
      if (matched) node_store_touch(node_id.c_str(), lora_last_rssi, lora_last_snr);
      display_update_signal(node_id.c_str(), lora_last_rssi, lora_last_snr, router_packets, router_crc_errors);
      return;
    }

    String payload = after_id;
    String json = parser_compact_to_json(payload);
    if (json.length() <= 2) {
      Serial.println("  -> Telemetria compacta invalida");
      return;
    }

    time_t now_utc = time(nullptr);
    json.remove(json.length() - 1);
    json += ",\"timestamp\":" + String(millis() / 1000);
    if (now_utc > 1700000000) {
      json += ",\"timestamp_utc\":" + String((unsigned long)now_utc);
    } else {
      json += ",\"timestamp_utc\":null";
    }
    json += ",\"rssi\":" + String(lora_last_rssi);
    json += ",\"snr\":" + String(lora_last_snr);
    json += ",\"pkts\":" + String(router_packets);
    json += ",\"crc_ok\":" + String(crc_ok ? 1 : 0);
    json += ",\"crc_err\":" + String(router_crc_errors);
    json += "}";

    if (!crc_ok) {
      // El diagnostico no modifica el registro ni confirma datos corruptos.
      if (allowed) {
        const String topic = parser_build_node_topic(node_id, "telemetry");
        mqtt_outbox_publish(topic.c_str(), json.c_str());
      }
      return;
    }
    const auto observation = node_store_update(node_id.c_str(), json, lora_last_rssi, lora_last_snr);
    if (observation == gateway::Observation::Duplicate || observation == gateway::Observation::OutOfOrder) {
      const String ack = node_id + "|ack|1";
      if (allowed) lora_send(reinterpret_cast<const uint8_t*>(ack.c_str()), ack.length());
      return;
    }
    if (observation != gateway::Observation::Accepted) { ++router_rejected_packets; return; }
    TelemetryDisplay td = {};
    strncpy(td.node_id, node_id.c_str(), sizeof(td.node_id) - 1);
    parse_compact_for_display(payload, td);
    display_update_telemetry(td);
    display_update_signal(node_id.c_str(), lora_last_rssi, lora_last_snr, router_packets, router_crc_errors);
    if (allowed) {
      router_handle_telemetry(node_id, json);
    }
    return;
  }

  String node_id = parser_get_node_id(raw);
  String type = parser_get_data_type(raw);
  String payload = parser_get_payload(raw);

  if (!node_id_is_valid(node_id.c_str())) {
    Serial.println("Router: node_id invalido, ignorando");
    return;
  }

  // Almacenar SIEMPRE el nodo (auto-descubrimiento)
  bool allowed = LORA_REQUIRE_WHITELIST == 0 ||
    node_whitelist_is_allowed(node_id.c_str());
  if (!allowed) {
    Serial.println("  -> Nodo " + node_id + " no esta en whitelist (almacenado, sin publicar MQTT)");
  }

  if (payload.length() == 0) payload = raw;

  if (type == "telemetry") {
    const auto observation = node_store_update(node_id.c_str(), payload, lora_last_rssi, lora_last_snr);
    if (allowed && observation == gateway::Observation::Accepted) router_handle_telemetry(node_id, payload);
  } else if (type == "system") {
    if (allowed) router_handle_system(node_id, payload);
    node_store_touch(node_id.c_str());
  } else if (type == "event") {
    if (allowed) router_handle_event(node_id, payload);
    node_store_touch(node_id.c_str());
  } else if (type == "ack") {
    if (allowed) router_handle_ack(node_id, payload);
    node_store_touch(node_id.c_str());
  } else {
    Serial.println("Router: tipo de paquete desconocido, ignorando");
  }
}

static void publish_node_message(const String& id, const String& type, const String& payload) {
  const String topic = parser_build_node_topic(id, type);
  const String json = parser_is_json(payload.c_str()) ? payload : parser_build_json("value", payload.c_str());
  mqtt_outbox_publish(topic.c_str(), json.c_str());
}
void router_handle_telemetry(const String& id, const String& payload) {
  publish_node_message(id, "telemetry", payload);
  const String ack = id + "|ack|1";
  lora_send(reinterpret_cast<const uint8_t*>(ack.c_str()), ack.length());
}
void router_handle_system(const String& id, const String& payload) { publish_node_message(id, "system", payload); }
void router_handle_event(const String& id, const String& payload) { publish_node_message(id, "events", payload); }
void router_handle_ack(const String& id, const String& payload) {
  const String topic = parser_build_node_topic(id, "ack");
  const String json = parser_is_json(payload.c_str()) ? payload : parser_build_json("value", payload.c_str());
  mqtt_outbox_publish(topic.c_str(), json.c_str(), true);
}
void router_send_command_to_lora(const String& id, const String& command) {
  uint32_t cid = 0;
  const CommandSubmit result = command_dispatcher_submit(id, command, cid);
  if (result != CommandSubmit::Queued) {
    JsonDocument doc;
    doc["command_status"] = "rejected";
    doc["error"] = command_submit_name(result);
    doc["reason"] = command_submit_reason(result);
    String json; serializeJson(doc, json);
    if (node_id_is_valid(id.c_str())) router_handle_ack(id, json);
  }
}
