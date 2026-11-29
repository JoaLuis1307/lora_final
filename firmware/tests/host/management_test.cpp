#include <Arduino.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <cassert>
#include <iostream>
#include <vector>
#include "../../gateway/src/domain/node_registry.h"
#include "../../gateway/src/storage/node_repository.h"
#include "../../gateway/src/services/node_store.h"
#include "../../gateway/src/services/command_dispatcher.h"

bool lora_alive = true;
static std::vector<String> frames;
bool lora_send(const uint8_t* data, size_t length) { frames.emplace_back(std::string((const char*)data, length)); return true; }
void led_lora_activity() {}
void router_handle_ack(const String&, const String&) {}
static String last_state() {
  JsonDocument doc; assert(!deserializeJson(doc, command_dispatcher_json()));
  return doc[doc.size()-1]["state"].as<const char*>();
}
int main() {
  using namespace gateway;
  assert(eco::crc8(reinterpret_cast<const uint8_t*>("123456789"),9)==0xF4);
  uint32_t integer=0;
  assert(eco::parse_u32("4294967295",integer) && integer==UINT32_MAX);
  assert(!eco::parse_u32("4294967296",integer));
  NodeRegistry wrapped;
  TelemetryIdentity wrapping; wrapping.has_sequence=true; wrapping.sequence=UINT32_MAX; wrapping.session=99;
  assert(wrapped.observe("W1",wrapping,UINT32_MAX-10,-80,7)==Observation::Accepted);
  wrapping.sequence=0;
  assert(wrapped.observe("W1",wrapping,20,-80,7)==Observation::Accepted && wrapped.find("W1")->missed==0);
  NodeRegistry registry;
  assert(registry.register_node("N1", 3600000));
  assert(NodeRegistry::state(*registry.find("N1"),0) == NodeState::Provisioned);
  TelemetryIdentity identity; identity.has_sequence=true; identity.sequence=10; identity.source_ms=100; identity.session=11;
  assert(registry.observe("N1",identity,100,-80,7)==Observation::Accepted);
  assert(NodeRegistry::state(*registry.find("N1"),3600100)==NodeState::Online);
  assert(NodeRegistry::state(*registry.find("N1"),7300101)==NodeState::Degraded);
  assert(NodeRegistry::state(*registry.find("N1"),11000101)==NodeState::Offline);
  assert(registry.observe("N1",identity,200,-80,7)==Observation::Duplicate);
  identity.sequence=9; identity.source_ms=110;
  assert(registry.observe("N1",identity,300,-80,7)==Observation::OutOfOrder);
  identity.sequence=13;
  assert(registry.observe("N1",identity,400,-80,7)==Observation::Accepted);
  assert(registry.find("N1")->missed==2);
  identity.sequence=1; identity.session=12;
  assert(registry.observe("N1",identity,500,-80,7)==Observation::Accepted);
  identity.sequence=14; identity.session=11;
  assert(registry.observe("N1",identity,600,-80,7)==Observation::OutOfOrder);
  assert(registry.find("N1")->restarts==1 && registry.find("N1")->session==12);
  registry.touch("N1",UINT32_MAX-100,-80,7);
  assert(NodeRegistry::state(*registry.find("N1"),500)==NodeState::Online);
  for(int i=2;i<=16;++i) assert(registry.register_node(("N"+String(i)).c_str(),30000));
  assert(!registry.register_node("N17",30000));
  assert(registry.observe("N17",identity,100,-80,7)==Observation::Full);
  assert(!registry.forget("N1"));
  assert(registry.unregister_node("N1") && registry.forget("N1") && registry.size()==15);
  assert(registry.register_node("N17",30000));

  Preferences::reset();
  Preferences legacy; legacy.begin("nodes",false); legacy.putInt("count",3);
  legacy.putString("n0","N1"); legacy.putString("n1","N1"); legacy.putString("n2","bad/id"); legacy.end();
  node_store_init();
  assert(node_store_storage_ok() && node_whitelist_count()==1 && node_whitelist_is_allowed("N1"));
  assert(node_store_set_interval("N1",60000));
  node_store_init();
  assert(node_store_find("N1")->expected_interval_ms==60000 && !node_store_find("N1")->seen);
  Preferences::fail_write=true;
  assert(!node_whitelist_add("N2") && !node_whitelist_is_allowed("N2"));
  assert(!node_whitelist_remove("N1") && node_whitelist_is_allowed("N1"));
  Preferences::fail_write=false;
  node_store_init(); assert(node_whitelist_count()==1);
  legacy.begin("nodes",false); legacy.corrupt("registry_v1"); legacy.end();
  node_store_init(); assert(!node_store_storage_ok() && node_whitelist_count()==0);
  // No reactivar ACL antigua cuando el snapshot nuevo existe y esta corrupto.
  assert(!node_whitelist_is_allowed("N1"));

  Preferences::reset(); node_store_init();
  for(int i=1;i<=16;++i) assert(node_whitelist_add(("N"+String(i)).c_str()));
  node_store_init();
  assert(node_whitelist_count()==16 && node_store_count()==16);
  assert(!node_whitelist_add("N17"));

  Preferences::reset(); node_store_init();
  assert(node_whitelist_add("N1") && node_whitelist_add("N2"));
  test_ms=100;
  assert(node_store_update("N1","{\"sequence\":1,\"protocol_version\":2,\"session\":11}",-80,7)==Observation::Accepted);
  command_dispatcher_init(100);
  uint32_t cid=0, ignored=0;
  assert(command_dispatcher_submit("N3","ping",cid)==CommandSubmit::Unregistered);
  assert(command_dispatcher_submit("N1","unknown",cid)==CommandSubmit::Invalid);
  assert(command_dispatcher_submit("N1","ping",cid)==CommandSubmit::Queued && cid==100);
  assert(command_dispatcher_submit("N1","request",ignored)==CommandSubmit::Busy);
  command_dispatcher_loop();
  assert(frames.size()==1 && last_state()=="awaiting_ack");
  String clean; assert(eco::validate_crc(frames.back(),clean));
  assert(!command_dispatcher_ack("N1",0,cid+1));
  test_ms += 37;
  assert(command_dispatcher_ack("N1",0,cid) && last_state()=="completed");
  assert(command_dispatcher_ping_stats().samples==1 && command_dispatcher_ping_stats().last_ms==37);
  assert(command_dispatcher_submit("N1","{\"cmd\":\"interval\",\"value\":5000}",cid)==CommandSubmit::Queued);
  command_dispatcher_loop();
  assert(!command_dispatcher_ack("N1",1,cid,6000));
  assert(command_dispatcher_ack("N1",1,cid,5000));
  node_store_init(); assert(node_store_find("N1")->expected_interval_ms==5000);
  node_store_update("N1","{\"sequence\":2,\"protocol_version\":2,\"session\":11}",-80,7);
  assert(node_store_update("N1","{\"sequence\":3,\"protocol_version\":999}",-80,7)==Observation::Invalid);
  assert(node_store_update("N1","{\"sequence\":3,\"battery\":\"invalid\"}",-80,7)==Observation::Invalid);
  assert(command_dispatcher_submit("N1","request",cid)==CommandSubmit::Queued);
  command_dispatcher_loop(); const String first=frames.back();
  for(int i=0;i<2;++i) { test_ms+=15001; command_dispatcher_loop(); test_ms+=(500UL<<i); command_dispatcher_loop(); assert(frames.back()==first); }
  const size_t sent=frames.size(); test_ms+=15001; command_dispatcher_loop();
  assert(last_state()=="failed" && frames.size()==sent);
  // Un reboot se transmite una sola vez incluso si se pierde el ACK.
  assert(command_dispatcher_submit("N1","reboot",cid)==CommandSubmit::Queued);
  command_dispatcher_loop(); const size_t reboots=frames.size();
  test_ms+=15001; command_dispatcher_loop(); assert(frames.size()==reboots && last_state()=="failed");
  assert(node_whitelist_add("N3")); // Firmware antiguo: ACK sin CID no equivale a confirmacion correlacionada.
  assert(command_dispatcher_submit("N3","ping",cid)==CommandSubmit::Queued);
  command_dispatcher_loop(); assert(command_dispatcher_ack("N3",0,0) && last_state()=="legacy_ack");
  // Dormidos: esperar siguiente ventana sin impedir comandos de otros nodos.
  node_store_update("N2","{\"sequence\":1,\"protocol_version\":2,\"session\":22,\"sleeping\":1,\"report_interval_ms\":60000}",-80,7);
  test_ms+=9000;
  assert(command_dispatcher_submit("N2","ping",cid)==CommandSubmit::Queued);
  const size_t before=frames.size(); command_dispatcher_loop(); assert(frames.size()==before);
  assert(command_dispatcher_submit("N1","ping",ignored)==CommandSubmit::Queued);
  command_dispatcher_loop(); assert(frames.size()==before+1);
  assert(command_dispatcher_ack("N1",0,ignored));
  node_store_touch("N2"); command_dispatcher_loop(); assert(frames.size()==before+2);
  assert(command_dispatcher_ack("N2",0,cid));
  assert(command_dispatcher_submit("N1","ping",cid)==CommandSubmit::Queued);
  assert(node_whitelist_remove("N1")); command_dispatcher_loop(); assert(last_state()=="cancelled");
  // Timeout al desbordar millis().
  test_ms=UINT32_MAX-500; command_dispatcher_init(900);
  node_store_touch("N2");
  assert(command_dispatcher_submit("N2","ping",cid)==CommandSubmit::Queued);
  command_dispatcher_loop(); test_ms+=15001; node_store_touch("N2"); command_dispatcher_loop(); test_ms+=500; command_dispatcher_loop();
  assert(last_state()=="awaiting_ack");
  assert(command_dispatcher_ack("N2",0,cid));
  lora_alive=false;
  assert(command_dispatcher_submit("N2","ping",cid)==CommandSubmit::Queued);
  test_ms+=240001; command_dispatcher_loop();
  assert(last_state()=="expired");
  lora_alive=true;
  std::cout << "Administracion: estados, 16 nodos, deduplicacion, NVS/migracion/fallos, ACK/reintentos/TTL/rollover OK\n";
}
