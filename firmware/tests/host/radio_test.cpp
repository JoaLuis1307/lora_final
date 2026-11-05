#include <cassert>
#include <iostream>
#ifdef TEST_NODE_RADIO
#include "../../node/src/drivers/lora_driver.h"
static void check() { assert(lora_check_health()); }
#else
#include "../../gateway/src/drivers/lora_driver.h"
static void check() { test_ms+=3100; lora_check(); }
#endif
int main() {
  lora_init(434000000.0f);
  assert(LoRa.frequency==434000000 && LoRa.receiving);
  int count=LoRa.begins;
  check();
  assert(LoRa.begins==count); // SF/CRC se leen en 0x1E; 0x20 no contiene esos bits.
  test_registers[0x1E]=0;
  check();
  assert(LoRa.begins==count+1 && LoRa.frequency==434000000 && LoRa.receiving);
  lora_reconfigure(435000000.0f,9,250000,6,14,0x12);
  test_registers[0x42]=0;
  check();
  assert(LoRa.frequency==435000000 && (test_registers[0x1E] >> 4)==9);
#ifdef TEST_NODE_RADIO
  assert(!lora_is_channel_busy() && LoRa.receiving);
  test_cad_busy=true;
  assert(!lora_cad_wait_channel_free(100) && LoRa.receiving);
  test_cad_busy=false; test_cad_timeout=true;
  assert(lora_is_channel_busy() && LoRa.receiving);
#endif
  uint8_t data[256]={};
  const auto rejected_before=lora_tx_rejected;
  assert(!lora_send(data,sizeof(data)));
  assert(!lora_send(data,221));
  assert(lora_tx_rejected==rejected_before+2);
  LoRa.packet_ok=false;
  int writes=LoRa.writes;
  assert(!lora_send(data,10) && LoRa.writes==writes);
  LoRa.packet_ok=true;
  const auto bytes_before=lora_tx_bytes;
  assert(lora_send(data,10) && LoRa.receiving);
  assert(lora_tx_bytes==bytes_before+10 && lora_last_tx_bytes==10);
  std::cout << "Radio: registro SX1278, recuperacion de frecuencia y limites TX OK\n";
}
