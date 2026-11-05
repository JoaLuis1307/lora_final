#include "ina219_driver.h"
#include <Arduino.h>

// El Gateway opera con alimentación fija USB/5V y no dispone de sensor INA219.
// Se evita invocar Adafruit_INA219::begin() o Wire.begin() con pines por defecto (GPIO 8/9),
// lo cual colisionaba con LORA_RST (GPIO 9) y provocaba congelamiento en transacciones I2C.
static const bool s_ina_ok = false;

bool ina219_init() {
  return false;
}

bool ina219_is_available() {
  return false;
}

bool ina219_read(float& voltage, float& current_ma, float& power_mw) {
  voltage = 0.0f;
  current_ma = 0.0f;
  power_mw = 0.0f;
  return false;
}
