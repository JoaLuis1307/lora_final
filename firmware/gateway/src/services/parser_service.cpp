#include "parser_service.h"
#include "../../config.h"
#include "web_service.h"
#include <ArduinoJson.h>
#include <cmath>

bool parser_is_json(const char* raw) {
  if (!raw) return false;
  JsonDocument doc;
  return !deserializeJson(doc, raw) && doc.is<JsonObject>();
}

String parser_extract_value(const char* json, const char* key) {
  if (!json || !key) return "";
  JsonDocument doc;
  if (deserializeJson(doc, json) || !doc.is<JsonObject>()) return "";
  JsonVariant value = doc[key];
  if (value.isNull()) return "";
  if (value.is<const char*>()) return String(value.as<const char*>());
  String result;
  serializeJson(value, result);
  return result;
}

String parser_build_json(const char* key, const char* value) {
  JsonDocument doc;
  doc[key] = value;
  String result;
  serializeJson(doc, result);
  return result;
}

String parser_compact_to_json(const String& payload) {
  String json = "{";
  int start = 0;
  bool first = true;

  while (start < (int)payload.length()) {
    int comma = payload.indexOf(',', start);
    if (comma < 0) comma = payload.length();
    String field = payload.substring(start, comma);
    start = comma + 1;
    if (field.length() == 0) continue;

    int i = 0;
    while (i < (int)field.length() && isAlpha(field[i])) i++;
    String key = field.substring(0, i);
    String val = field.substring(i);

    if (key.length() == 0 || val.length() == 0) return "";
    JsonDocument number;
    if (deserializeJson(number, val) || !number.is<double>() || !std::isfinite(number.as<double>())) return "";

    if (!first) json += ",";
    first = false;

    String json_key;
    if (key == "P")         json_key = "sequence";
    else if (key == "PV")   json_key = "protocol_version";
    else if (key == "IV")   json_key = "report_interval_ms";
    else if (key == "SID")  json_key = "session";
    else if (key == "SL")   json_key = "sleeping";
    else if (key == "UH")   json_key = "device_uid_high";
    else if (key == "UL")   json_key = "device_uid_low";
    else if (key == "TS")   json_key = "source_timestamp_ms";
    else if (key == "SF")   json_key = "spreading_factor";
    else if (key == "BD")   json_key = "bandwidth_hz";
    else if (key == "CR")   json_key = "coding_rate";
    else if (key == "TXP")  json_key = "tx_power_dbm";
    else if (key == "T")    json_key = "temperature";
    else if (key == "H")    json_key = "humidity";
    else if (key == "AQ")   json_key = "air_quality";
    else if (key == "U")    json_key = "ultrasonic_cm";
    else if (key == "TOF")  json_key = "tof_cm";
    else if (key == "FL")   json_key = "fill_pct";
    else if (key == "IR")   json_key = "obstacle";
    else if (key == "B")    json_key = "altitude";
    else if (key == "S")    json_key = "satellites";
    else if (key == "BAT")  json_key = "battery";
    else if (key == "BATP") json_key = "battery_pct";
    else if (key == "BI")   json_key = "batt_current_ma";
    else if (key == "BW")   json_key = "batt_power_mw";
    else if (key == "BR")   json_key = "batt_remaining_mah";
    else if (key == "BE")   json_key = "batt_consumed_mah";
    else if (key == "BT")   json_key = "batt_runtime_min";
    else if (key == "BEC")  json_key = "batt_energy_consumed_mwh";
    else if (key == "BET")  json_key = "batt_energy_total_mwh";
    else if (key == "BL")   json_key = "batt_low";
    else if (key == "BK")   json_key = "batt_critical";
    else if (key == "RSSI") json_key = "rssi";
    else if (key == "SNR")  json_key = "snr";
    else if (key == "LA")   json_key = "latitude";
    else if (key == "LO")   json_key = "longitude";
    else if (key == "CRC")  json_key = "crc";
    else                    json_key = key;

    String numeric_value;
    serializeJson(number, numeric_value);
    json += "\"" + json_key + "\":" + numeric_value;
  }

  json += "}";
  return json;
}

String parser_get_token(const String& msg, int index, char sep) {
  int start = 0;
  for (int i = 0; i < index; i++) {
    int pos = msg.indexOf(sep, start);
    if (pos < 0) return "";
    start = pos + 1;
  }
  int end = msg.indexOf(sep, start);
  if (end < 0) end = msg.length();
  return msg.substring(start, end);
}

String parser_get_topic_segment(const String& topic, int index) {
  return parser_get_token(topic, index, '/');
}

String parser_get_node_id(const String& lora_msg) {
  return parser_get_token(lora_msg, 0, '|');
}

String parser_get_data_type(const String& lora_msg) {
  return parser_get_token(lora_msg, 1, '|');
}

String parser_get_payload(const String& lora_msg) {
  int first = lora_msg.indexOf('|');
  if (first < 0) return "";
  int second = lora_msg.indexOf('|', first + 1);
  return second < 0 ? String("") : lora_msg.substring(second + 1);
}

String parser_build_node_topic(const String& node_id, const String& data_type) {
  String topic = "lora/";
  topic += web_service_get_gateway_id();
  topic += "/";
  topic += node_id;
  topic += "/";
  topic += data_type;
  return topic;
}
