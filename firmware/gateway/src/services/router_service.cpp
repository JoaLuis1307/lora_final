#include "router_service.h"
#include "mqtt_service.h"
#include "parser_service.h"
#include "node_store.h"
#include "../drivers/lora_driver.h"
#include "../drivers/led_driver.h"
#include "display_service.h"
#include "../../config.h"
#include <time.h>

unsigned long router_packets = 0;
unsigned long router_crc_errors = 0;
unsigned long router_offline_buffered = 0;
unsigned long router_offline_dropped = 0;

// === RING BUFFER OFFLINE PARA MQTT ===
#define OFFLINE_QUEUE_SIZE 64
#define OFFLINE_TOPIC_MAX  96
#define OFFLINE_DATA_MAX   384

struct OfflinePacket {
  char topic[OFFLINE_TOPIC_MAX];
  char data[OFFLINE_DATA_MAX];
};

static OfflinePacket s_offline_queue[OFFLINE_QUEUE_SIZE];
static int s_queue_head = 0;
static int s_queue_tail = 0;
static int s_queue_count = 0;

int router_get_offline_queue_count() {
  return s_queue_count;
}

static bool offline_queue_push(const char* topic, const char* data) {
  if (topic == nullptr || data == nullptr) return false;

  if (s_queue_count >= OFFLINE_QUEUE_SIZE) {
    // Buffer lleno: descartar el mas antiguo (FIFO) para dar paso al nuevo
    s_queue_head = (s_queue_head + 1) % OFFLINE_QUEUE_SIZE;
    s_queue_count--;
    router_offline_dropped++;
    Serial.printf("  -> [Queue] Buffer lleno (%d pkts), descartando paquete antiguo!\n", OFFLINE_QUEUE_SIZE);
  }

  strncpy(s_offline_queue[s_queue_tail].topic, topic, OFFLINE_TOPIC_MAX - 1);
  s_offline_queue[s_queue_tail].topic[OFFLINE_TOPIC_MAX - 1] = '\0';
  strncpy(s_offline_queue[s_queue_tail].data, data, OFFLINE_DATA_MAX - 1);
  s_offline_queue[s_queue_tail].data[OFFLINE_DATA_MAX - 1] = '\0';

  s_queue_tail = (s_queue_tail + 1) % OFFLINE_QUEUE_SIZE;
  s_queue_count++;
  router_offline_buffered++;
  Serial.printf("  -> [Queue] Paquete guardado offline (%d/%d en buffer)\n", s_queue_count, OFFLINE_QUEUE_SIZE);
  return true;
}

static void offline_queue_flush() {
  if (s_queue_count == 0 || !mqtt_is_connected()) return;

  // Enviar en rafagas pequenas (hasta 4 por iteracion) para no saturar loop
  int batch = 0;
  while (s_queue_count > 0 && mqtt_is_connected() && batch < 4) {
    const OfflinePacket& pkt = s_offline_queue[s_queue_head];
    if (mqtt_publish(pkt.topic, pkt.data)) {
      s_queue_head = (s_queue_head + 1) % OFFLINE_QUEUE_SIZE;
      s_queue_count--;
      batch++;
    } else {
      break;
    }
  }

  if (batch > 0) {
    Serial.printf("  -> [Queue] Transmitidos %d paquetes offline a MQTT (pendientes: %d)\n", batch, s_queue_count);
  }
}

static uint8_t crc8(const uint8_t* data, size_t len) {
  uint8_t crc = 0x00;
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (int j = 0; j < 8; j++) {
      if (crc & 0x80) crc = (crc << 1) ^ 0x07;
      else crc <<= 1;
    }
  }
  return crc;
}

// Extracts CRC from payload end, validates, returns clean payload.
// crc_present indica si el paquete traia campo CRC (los ACK no lo llevan).
static String validate_crc(const String& raw, bool& crc_ok, bool& crc_present) {
  crc_ok = false;
  crc_present = false;
  int last_comma = raw.lastIndexOf(',');
  if (last_comma < 0) return raw;

  String last_field = raw.substring(last_comma + 1);
  if (!last_field.startsWith("CRC")) return raw;

  crc_present = true;
  uint8_t received_crc = (uint8_t)last_field.substring(3).toInt();
  String clean = raw.substring(0, last_comma);
  uint8_t calc_crc = crc8((const uint8_t*)clean.c_str(), clean.length());
  crc_ok = (received_crc == calc_crc);
  return clean;
}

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
  Serial.println("Router iniciado");
}

void router_loop() {
  offline_queue_flush();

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
    String clean_raw = validate_crc(raw, crc_ok, crc_present);
    String after_id = clean_raw.substring(first_comma + 1);

    // ACK del nodo: no lleva CRC de telemetria, se procesa antes de validarlo.
    if (after_id.startsWith("ACK")) {
      String ack_data = after_id.substring(3);
      int ack_comma = ack_data.indexOf(',');
      if (ack_comma > 0) ack_data = ack_data.substring(0, ack_comma);
      if (ack_data.length() == 0) ack_data = "1";
      String ack_json = "{\"ack\":" + ack_data + "}";
      if (allowed) router_handle_ack(node_id, ack_json);
      node_store_touch(node_id.c_str());
      display_update_signal(node_id.c_str(), lora_last_rssi, lora_last_snr, router_packets, router_crc_errors);
      return;
    }

    if (crc_present && !crc_ok) {
      router_crc_errors++;
      Serial.println("  -> CRC ERROR!");
      if (!LORA_PUBLISH_CRC_ERRORS) {
        Serial.println("  -> Telemetria descartada (CRC invalido)");
        return;
      }
    }

    String payload = after_id;

    TelemetryDisplay td = {};
    strncpy(td.node_id, node_id.c_str(), sizeof(td.node_id) - 1);
    parse_compact_for_display(payload, td);
    display_update_telemetry(td);
    display_update_signal(node_id.c_str(), lora_last_rssi, lora_last_snr, router_packets, router_crc_errors);

    time_t now_utc = time(nullptr);
    String json = parser_compact_to_json(payload);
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

    if (!crc_ok && crc_present) {
      Serial.println("  -> CRC invalido publicado para diagnostico");
    }

    if (allowed) {
      router_handle_telemetry(node_id, json);
    }
    node_store_update(node_id.c_str(), json, lora_last_rssi, lora_last_snr);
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
    if (allowed) router_handle_telemetry(node_id, payload);
    node_store_update(node_id.c_str(), payload, lora_last_rssi, lora_last_snr);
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
    router_handle_telemetry(node_id, raw);
  }
}

void router_handle_telemetry(const String& node_id, const String& payload) {
  String topic = parser_build_node_topic(node_id, "telemetry");
  String data = parser_is_json(payload.c_str()) ? payload : parser_build_json("value", payload.c_str());

  if (mqtt_is_connected()) {
    if (mqtt_publish(topic.c_str(), data.c_str())) {
      Serial.print("  -> MQTT telemetry [");
      Serial.print(topic);
      Serial.print("]: ");
      Serial.println(data);
    }
  } else {
    Serial.print("  -> MQTT desconectado! Encolando telemetry en ring buffer offline [");
    Serial.print(topic);
    Serial.println("]");
    offline_queue_push(topic.c_str(), data.c_str());
  }

  // ACK por LoRa para que el nodo sepa que el gateway recibio el paquete.
  String ack_msg = node_id + "|ack|1";
  if (ack_msg.length() <= LORA_MAX_PAYLOAD) {
    lora_send((const uint8_t*)ack_msg.c_str(), ack_msg.length());
  }
}

void router_handle_system(const String& node_id, const String& payload) {
  String topic = parser_build_node_topic(node_id, "system");
  String data = parser_is_json(payload.c_str()) ? payload : parser_build_json("info", payload.c_str());

  if (mqtt_is_connected()) {
    mqtt_publish(topic.c_str(), data.c_str());
    Serial.print("  -> MQTT system [");
    Serial.print(topic);
    Serial.print("]: ");
    Serial.println(data);
  } else {
    Serial.println("  -> MQTT desconectado! Encolando system offline del nodo " + node_id);
    offline_queue_push(topic.c_str(), data.c_str());
  }
}

void router_handle_event(const String& node_id, const String& payload) {
  String topic = parser_build_node_topic(node_id, "events");
  String data = parser_is_json(payload.c_str()) ? payload : parser_build_json("event", payload.c_str());

  if (mqtt_is_connected()) {
    mqtt_publish(topic.c_str(), data.c_str());
    Serial.print("  -> MQTT events [");
    Serial.print(topic);
    Serial.print("]: ");
    Serial.println(data);
  } else {
    Serial.println("  -> MQTT desconectado! Encolando event offline del nodo " + node_id);
    offline_queue_push(topic.c_str(), data.c_str());
  }
}

void router_handle_ack(const String& node_id, const String& payload) {
  String topic = parser_build_node_topic(node_id, "ack");
  String data = parser_is_json(payload.c_str()) ? payload : parser_build_json("ack", payload.c_str());

  if (mqtt_is_connected()) {
    mqtt_publish(topic.c_str(), data.c_str());
    Serial.print("  -> MQTT ack [");
    Serial.print(topic);
    Serial.print("]: ");
    Serial.println(data);
  } else {
    Serial.println("  -> MQTT desconectado! Encolando ack offline del nodo " + node_id);
    offline_queue_push(topic.c_str(), data.c_str());
  }
}

void router_send_command_to_lora(const String& node_id, const String& command) {
  String msg = node_id + "|command|" + command;
  if (msg.length() > LORA_MAX_PAYLOAD) {
    Serial.print("LoRa TX command abortado: ");
    Serial.print(msg.length());
    Serial.print(" bytes > limite SX1278 (");
    Serial.print(LORA_MAX_PAYLOAD);
    Serial.println(")");
    return;
  }
  led_lora_activity();
  lora_send((const uint8_t*)msg.c_str(), msg.length());
  Serial.print("LoRa TX command to ");
  Serial.print(node_id);
  Serial.print(": ");
  Serial.println(command);
}
