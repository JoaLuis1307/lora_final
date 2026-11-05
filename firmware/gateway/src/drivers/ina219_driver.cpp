#include "ina219_driver.h"
#include <Wire.h>
#include <Adafruit_INA219.h>

static Adafruit_INA219 ina219;
static bool s_ina_ok = false;

bool ina219_init() {
  s_ina_ok = ina219.begin();
  if (!s_ina_ok) {
    Serial.println("INA219: no detectado en gateway");
    return false;
  }
  ina219.setCalibration_32V_2A();
  Serial.println("INA219 OK en gateway (32V 2A)");
  return true;
}

bool ina219_is_available() {
  return s_ina_ok;
}

bool ina219_read(float& voltage, float& current_ma, float& power_mw) {
  if (!s_ina_ok) {
    voltage = 0.0f;
    current_ma = 0.0f;
    power_mw = 0.0f;
    return false;
  }
  voltage = ina219.getBusVoltage_V();
  current_ma = ina219.getCurrent_mA();
  power_mw = ina219.getPower_mW();
  return true;
}
