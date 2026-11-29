#include "command_dispatcher.h"
#include "node_store.h"
#include "router_service.h"
#include "../drivers/lora_driver.h"
#include "../drivers/led_driver.h"
#include <ArduinoJson.h>
#include <EcoLoRaProtocol.h>

namespace {
constexpr size_t kCapacity = gateway::kMaxNodes;
constexpr uint32_t kAckTimeoutMs = 15000, kReceiveWindowMs = 8000;
enum class State : uint8_t { Empty, Queued, AwaitingAck, Completed, LegacyAck, Failed, Expired, Cancelled };
struct Command {
  char node[eco::kNodeIdSize] = {};
  char name[12] = {};
  uint32_t cid = 0, value = 0, created_ms = 0, sent_ms = 0, ready_ms = 0, latency_ms = 0, ttl_ms = 60000;
  uint8_t attempts = 0, max_attempts = 1, ack_code = 9;
  bool correlated = false;
  State state = State::Empty;
};
Command commands[kCapacity];
uint32_t next_id = 1;
LinkLatencyStats ping_stats;
uint64_t ping_total_ms = 0;
bool pending(State state) { return state == State::Queued || state == State::AwaitingAck; }
const char* state_name(State state) {
  switch (state) {
    case State::Queued: return "queued"; case State::AwaitingAck: return "awaiting_ack";
    case State::Completed: return "completed"; case State::Failed: return "failed";
    case State::LegacyAck: return "legacy_ack";
    case State::Expired: return "expired"; case State::Cancelled: return "cancelled";
    default: return "empty";
  }
}
void transition(Command& command, State state, const char* reason = nullptr) {
  command.state = state;
  JsonDocument doc;
  doc["cid"] = command.cid; doc["command"] = command.name;
  doc["command_status"] = state_name(state); doc["attempts"] = command.attempts;
  if (state == State::Completed || state == State::LegacyAck) doc["ack"] = command.ack_code;
  if (reason) doc["error"] = reason;
  else if (state == State::Failed) doc["error"] = "ack_timeout";
  else if (state == State::Expired) doc["error"] = "ttl_expired";
  else if (state == State::Cancelled) doc["error"] = "node_revoked";
  String json; serializeJson(doc, json);
  router_handle_ack(command.node, json);
}
}
void command_dispatcher_init(uint32_t seed) {
  for (auto& command : commands) command = Command{};
  next_id = seed ? seed : 1;
  ping_stats = LinkLatencyStats{}; ping_total_ms = 0;
}
const char* command_submit_name(CommandSubmit result) {
  switch (result) {
    case CommandSubmit::Queued: return "queued"; case CommandSubmit::Invalid: return "invalid_command";
    case CommandSubmit::Unregistered: return "unregistered_node"; case CommandSubmit::Busy: return "node_busy";
    case CommandSubmit::Full: return "command_queue_full";
  }
  return "invalid_command";
}
const char* command_submit_reason(CommandSubmit result) {
  switch (result) {
    case CommandSubmit::Queued: return "Comando encolado correctamente";
    case CommandSubmit::Invalid: return "Comando no valido o parametro fuera de rango (5000 a 3600000 ms)";
    case CommandSubmit::Unregistered: return "El nodo no esta autorizado en la lista de acceso (ACL)";
    case CommandSubmit::Busy: return "El nodo ya tiene un comando pendiente de confirmacion (ACK)";
    case CommandSubmit::Full: return "La cola de comandos del concentrador esta llena";
  }
  return "Error desconocido al procesar comando";
}
bool command_dispatcher_pending(const char* id) {
  for (const auto& command : commands) if (pending(command.state) && strcmp(command.node, id) == 0) return true;
  return false;
}
CommandSubmit command_dispatcher_submit(const String& id, const String& input, uint32_t& cid) {
  cid = 0;
  if (!eco::valid_node_id(id.c_str())) return CommandSubmit::Invalid;
  const auto* node = node_store_find(id.c_str());
  if (!node || !node->registered) return CommandSubmit::Unregistered;
  JsonDocument doc;
  String name;
  if (input.startsWith("{")) {
    if (deserializeJson(doc, input) || !doc["cmd"].is<const char*>()) return CommandSubmit::Invalid;
    name = doc["cmd"].as<const char*>();
  } else name = input;
  uint8_t code = 9;
  if (name == "ping") code = 0;
  else if (name == "interval") code = 1;
  else if (name == "reboot") code = 2;
  else if (name == "request") code = 3;
  else return CommandSubmit::Invalid;
  if (code == 1 && (!doc["value"].is<uint32_t>() || doc["value"].as<uint32_t>() < eco::kMinIntervalMs ||
                    doc["value"].as<uint32_t>() > eco::kMaxIntervalMs)) return CommandSubmit::Invalid;
  if (command_dispatcher_pending(id.c_str())) return CommandSubmit::Busy;
  Command* slot = nullptr;
  for (auto& command : commands) {
    if (pending(command.state)) continue;
    if (command.state == State::Empty) { slot = &command; break; }
    if (!slot || eco::elapsed(millis(), command.created_ms) > eco::elapsed(millis(), slot->created_ms)) slot = &command;
  }
  if (!slot) return CommandSubmit::Full;
  *slot = Command{};
  memcpy(slot->node, id.c_str(), id.length() + 1); memcpy(slot->name, name.c_str(), name.length() + 1);
  if (!next_id) ++next_id;
  slot->cid = next_id++; cid = slot->cid;
  slot->value = code == 1 ? doc["value"].as<uint32_t>() : 0;
  slot->created_ms = millis(); slot->ready_ms = slot->created_ms; slot->ack_code = code; slot->correlated = node->protocol_version >= 2;
  // Reboot nunca se reintenta automaticamente: un ACK perdido no debe reiniciar repetidamente la placa.
  slot->max_attempts = slot->correlated && code != 2 ? 3 : 1;
  slot->ttl_ms = node->sleeping ? node->expected_interval_ms * 3 + 60000 : 60000;
  transition(*slot, State::Queued);
  return CommandSubmit::Queued;
}
void command_dispatcher_loop() {
  const uint32_t now = millis();
  bool inflight = false;
  for (auto& command : commands) {
    if (!pending(command.state)) continue;
    if (!node_whitelist_is_allowed(command.node)) { transition(command, State::Cancelled, "node_revoked"); continue; }
    if (eco::elapsed(now, command.created_ms) >= command.ttl_ms) { transition(command, State::Expired, "ttl_expired"); continue; }
    if (command.state != State::AwaitingAck) continue;
    if (eco::elapsed(now, command.sent_ms) < kAckTimeoutMs) inflight = true;
    else if (command.attempts >= command.max_attempts) {
      if (strcmp(command.name, "ping") == 0) ++ping_stats.timeouts;
      transition(command, State::Failed, "ack_timeout");
    }
    else {
      command.state = State::Queued;
      const uint32_t shift = command.attempts > 3 ? 3 : command.attempts - 1;
      command.ready_ms = now + (500UL << shift);
    }
  }
  if (inflight || !lora_alive) return;
  Command* next = nullptr;
  for (auto& command : commands) {
    if (command.state != State::Queued) continue;
    if (static_cast<int32_t>(now - command.ready_ms) < 0) continue;
    const auto* node = node_store_find(command.node);
    if (!node) continue;
    if (node->sleeping && (!node->seen || eco::elapsed(now, node->last_seen_ms) >= kReceiveWindowMs)) continue;
    if (!next || eco::elapsed(now, command.created_ms) > eco::elapsed(now, next->created_ms)) next = &command;
  }
  if (!next) return;
  JsonDocument doc;
  doc["cmd"] = next->name; doc["cid"] = next->cid;
  if (next->ack_code == 1) doc["value"] = next->value;
  String payload; serializeJson(doc, payload);
  String frame = String(next->node) + "|command|" + payload;
  if (next->correlated && !eco::append_crc(frame)) { transition(*next, State::Failed, "crc_error"); return; }
  ++next->attempts;
  led_lora_activity();
  const bool sent = lora_send(reinterpret_cast<const uint8_t*>(frame.c_str()), frame.length());
  next->sent_ms = millis();
  if (!sent && next->attempts >= next->max_attempts) transition(*next, State::Failed, "lora_tx_failed");
  else transition(*next, State::AwaitingAck);
}
bool command_dispatcher_ack(const String& id, uint8_t code, uint32_t cid, uint32_t value) {
  for (auto& command : commands) {
    if (command.state != State::AwaitingAck || id != command.node) continue;
    if ((command.correlated && (!cid || command.cid != cid)) || (!command.correlated && cid && command.cid != cid)) continue;
    if (code != command.ack_code && code != 9) continue;
    if (code == 1 && value != command.value) continue;
    if (code == 1) node_store_set_interval(command.node, value);
    if (code != 9 && strcmp(command.name, "ping") == 0) {
      const uint32_t latency = eco::elapsed(millis(), command.sent_ms);
      command.latency_ms = latency;
      ping_stats.last_ms = latency;
      if (!ping_stats.samples || latency < ping_stats.min_ms) ping_stats.min_ms = latency;
      if (latency > ping_stats.max_ms) ping_stats.max_ms = latency;
      ++ping_stats.samples; ping_total_ms += latency;
      ping_stats.average_ms = static_cast<uint32_t>(ping_total_ms / ping_stats.samples);
    }
    transition(command, code == 9 ? State::Failed : cid ? State::Completed : State::LegacyAck, code == 9 ? "node_nack" : nullptr);
    return true;
  }
  return false;
}
String command_dispatcher_json() {
  JsonDocument doc;
  JsonArray list = doc.to<JsonArray>();
  for (const auto& command : commands) {
    if (command.state == State::Empty) continue;
    JsonObject out = list.add<JsonObject>();
    out["cid"] = command.cid; out["node_id"] = command.node; out["cmd"] = command.name;
    out["state"] = state_name(command.state); out["attempts"] = command.attempts;
    out["age_ms"] = eco::elapsed(millis(), command.created_ms); out["correlated"] = command.correlated;
    if (strcmp(command.name, "ping") == 0 && (command.state == State::Completed || command.state == State::LegacyAck))
      out["latency_ms"] = command.latency_ms;
  }
  String result; serializeJson(doc, result); return result;
}
LinkLatencyStats command_dispatcher_ping_stats() { return ping_stats; }
