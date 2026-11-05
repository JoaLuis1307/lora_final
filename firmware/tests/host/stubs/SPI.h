#pragma once
#include "Arduino.h"
constexpr int MSBFIRST=1, SPI_MODE0=0;
inline uint8_t test_registers[128] = {};
inline bool test_cad_busy=false, test_cad_timeout=false;
struct SPISettings { SPISettings(int, int, int) {} };
struct TestSPI {
  bool first=true;
  uint8_t address=0;
  void begin(int,int,int,int) {}
  void beginTransaction(SPISettings) { first=true; }
  void endTransaction() {}
  uint8_t transfer(uint8_t value) {
    if(first) { address=value; first=false; return 0; }
    if(!(address & 0x80)) return test_registers[address];
    uint8_t reg=address & 0x7F;
    if(reg==0x12) test_registers[reg] &= ~value;
    else test_registers[reg]=value;
    if(reg==0x01 && (value & 7)==7 && !test_cad_timeout) {
      test_registers[0x12]=test_cad_busy ? 5 : 4;
    }
    return 0;
  }
};
inline TestSPI SPI;
