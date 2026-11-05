#pragma once
#include <Arduino.h>
enum class CommandSubmit : uint8_t { Queued, Invalid, Unregistered, Busy, Full };
struct LinkLatencyStats { uint32_t last_ms = 0, min_ms = 0, max_ms = 0, average_ms = 0, samples = 0, timeouts = 0; };
void command_dispatcher_init(uint32_t seed);
CommandSubmit command_dispatcher_submit(const String& node_id, const String& command, uint32_t& cid);
void command_dispatcher_loop();
bool command_dispatcher_ack(const String& node_id, uint8_t code, uint32_t cid, uint32_t value = 0);
bool command_dispatcher_pending(const char* node_id);
String command_dispatcher_json();
LinkLatencyStats command_dispatcher_ping_stats();
const char* command_submit_name(CommandSubmit result);
const char* command_submit_reason(CommandSubmit result);
