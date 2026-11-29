#include "command_service.h"
#include "../../config.h"
#include "../drivers/lora_driver.h"
#include "report_service.h"
#include "node_config_service.h"
#include <ArduinoJson.h>
#include <EcoLoRaProtocol.h>

namespace {
struct CommandResult { uint32_t cid, value; uint8_t code; char cmd[12]; };
RTC_DATA_ATTR CommandResult recent[8] = {};
RTC_DATA_ATTR uint8_t recent_index = 0;
bool reboot_pending = false;
uint32_t reboot_since = 0;
void send_ack(uint8_t code, uint32_t cid, uint32_t value = 0) {
  String frame = String(node_config_get_id()) + ",ACK" + String(code);
  if (code == 1) frame += "," + String(value);
  if (cid) frame += ",CID" + String(cid);
  if (eco::append_crc(frame, LORA_MAX_PAYLOAD)) lora_send(frame);
}
void remember(const String& cmd, uint32_t cid, uint8_t code, uint32_t value) {
  if (!cid) return;
  auto& result = recent[recent_index++ % 8];
  result = CommandResult{}; result.cid = cid; result.code = code; result.value = value;
  memcpy(result.cmd, cmd.c_str(), cmd.length() + 1);
}
void handle_command(const String& payload) {
  JsonDocument doc;
  if (deserializeJson(doc, payload) || !doc.is<JsonObject>() || !doc["cmd"].is<const char*>()) {
    send_ack(9, 0); return;
  }
  uint32_t cid = 0;
  if (!doc["cid"].isNull()) {
    if (!doc["cid"].is<uint32_t>() || !(cid = doc["cid"].as<uint32_t>())) { send_ack(9, 0); return; }
  }
  const String cmd = doc["cmd"].as<const char*>();
  if (cmd != "ping" && cmd != "request" && cmd != "reboot" && cmd != "interval") { send_ack(9, cid); return; }
  uint32_t value = 0;
  if (cmd == "interval") {
    if (!doc["value"].is<uint32_t>()) { send_ack(9, cid); return; }
    value = doc["value"].as<uint32_t>();
    if (value < eco::kMinIntervalMs || value > eco::kMaxIntervalMs) { send_ack(9, cid); return; }
  }
  if (cid) {
    for (const auto& result : recent) {
      if (result.cid != cid) continue;
      if (cmd != result.cmd || (cmd == "interval" && value != result.value)) send_ack(9, cid);
      else send_ack(result.code, cid, result.value);
      return; // Reenvio: repetir el ACK, nunca el efecto.
    }
  }
  const uint8_t code = cmd == "ping" ? 0 : cmd == "interval" ? 1 : cmd == "reboot" ? 2 : 3;
  if (code == 1) node_config_set_interval(value);
  remember(cmd, cid, code, value);
  send_ack(code, cid, value);
  if (code == 2) { reboot_pending = true; reboot_since = millis(); }
  if (code == 3) report_send();
}
}
void command_init() { reboot_pending = false; }
bool command_reboot_pending() { return reboot_pending; }
void command_check() {
  if (reboot_pending && eco::elapsed(millis(), reboot_since) >= 1000) {
    reboot_pending = false; ESP.restart(); return;
  }
  if (!lora_available()) return;
  String raw = lora_read_string();
  if (raw.length() > LORA_MAX_PAYLOAD) return;
  const int first = raw.indexOf('|');
  const int second = raw.indexOf('|', first + 1);
  if (first <= 0 || second < 0 || raw.substring(0, first) != node_config_get_id()) return;
  const String type = raw.substring(first + 1, second);
  if (type != "command") return;
  // V2 protege tambien el comando completo. La compatibilidad antigua se
  // limita explicitamente en config.h para permitir actualizacion gradual.
  const String tail = raw.substring(raw.lastIndexOf(',') + 1);
  if (tail.startsWith("CRC")) {
    String clean;
    if (!eco::validate_crc(raw, clean)) return;
    raw = clean;
  } else if (!NODE_ALLOW_LEGACY_COMMANDS) return;
  handle_command(raw.substring(second + 1));
}
unsigned long command_get_interval() { return node_config_get_interval(); }
