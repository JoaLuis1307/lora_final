#pragma once
#include "Arduino.h"
#include "SPI.h"
struct TestLoRa {
  long frequency = 0;
  int begins = 0, writes = 0;
  bool receiving = false, packet_ok = true;
  void setPins(int, int, int) {}
  bool begin(long freq) { frequency=freq; ++begins; test_registers[0x42]=0x12; return true; }
  void end() {}
  void setSpreadingFactor(int sf) { test_registers[0x1E] = (sf << 4) | (test_registers[0x1E] & 0xF); }
  void setSignalBandwidth(long) {}
  void setCodingRate4(int) {}
  void setTxPower(int) {}
  void setSyncWord(uint8_t) {}
  void setPreambleLength(int) {}
  void enableCrc() { test_registers[0x1E] |= 4; }
  void idle() { receiving=false; }
  void receive() { receiving=true; }
  void setFrequency(long freq) { frequency=freq; }
  int beginPacket() { receiving=false; return packet_ok; }
  size_t write(const uint8_t*, size_t len) { ++writes; return len; }
  int endPacket() { return 1; }
  int parsePacket() { return 0; }
  int available() { return 0; }
  int read() { return -1; }
  int packetRssi() { return -80; }
  float packetSnr() { return 7.5f; }
};
inline TestLoRa LoRa;
