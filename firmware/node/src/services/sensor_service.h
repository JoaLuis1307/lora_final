#ifndef SENSOR_SERVICE_H
#define SENSOR_SERVICE_H

#include <Arduino.h>
#include "../../config.h"

// Un fix GPS mas viejo que esto ya no se reporta como valido (ms).
static const uint32_t GPS_FIX_MAX_AGE_MS = 15000;
// Si no llegan bytes NMEA durante este tiempo, se reinicia el puerto (ms).
static const uint32_t GPS_RETRY_INTERVAL_MS = 60000;

enum SensorType {
  SENSOR_INA219,  // index 0 - Bateria (reemplaza DHT11)
  SENSOR_MQ135,   // index 1
  SENSOR_ULTRA,   // index 2
  SENSOR_IR,      // index 3
  SENSOR_TOF,     // index 4
  SENSOR_GPS,     // index 5
  SENSOR_COUNT    // = 6
};

struct SensorData {
  float   temperature;
  float   humidity;
  int     air_quality_raw;
  float   distance_cm;
  bool    obstacle;
  uint16_t tof_mm;
  double  lat;
  double  lng;
  float   altitude;
  int     satellites;
  bool    gps_valid;
  // INA219 raw
  float   batt_voltage;
  float   batt_current_ma;
  float   batt_power_mw;
  // Bateria calculada (via battery_service)
  float   batt_soc_percent;
  float   batt_remaining_mah;
  float   batt_consumed_mah;
  float   batt_runtime_min;
  float   batt_energy_consumed_mwh;
  float   batt_energy_total_mwh;
  bool    batt_low;
  bool    batt_critical;
};

extern bool sensor_healthy[SENSOR_COUNT];
extern bool sensor_enabled[SENSOR_COUNT];

void sensor_init();
void sensor_update();
SensorData sensor_read_all();
void sensor_set_mask(uint8_t mask);
uint8_t sensor_get_mask();

// Distancia para el LED de nivel: lee el TOF directamente (sin cache) para que
// el indicador siga al sensor en el mismo ciclo. 0 = sin lectura valida.
uint16_t sensor_level_distance_mm();

// Contrato de llenado compartido con el dashboard:
//   fill% = (ALTURA - distancia) / (ALTURA - LLENO) * 100
// Devuelve 0..100 (100 solo si distancia <= FULL_THRESHOLD_MM) o -1 si no hay
// lectura. Es inline para que el reporte LoRa no dependa de otra unidad.
inline int16_t sensor_fill_percent(uint16_t distance_mm) {
  if (distance_mm == 0) return -1;
  const long span = (long)NIVEL_ALTURA_MM - (long)NIVEL_LLENO_MM;
  if (span <= 0) return -1;
  const long remaining = (long)NIVEL_ALTURA_MM - (long)distance_mm;
  if (remaining <= 0) return 0;
  if (distance_mm <= FULL_THRESHOLD_MM || remaining >= span) return 100;
  // Truncamiento (no redondeo): 101 mm debe ser 99%, nunca 100%, porque el LED
  // sigue verde por encima de 100 mm.
  return (int16_t)((remaining * 100L) / span);
}

// Version con lectura directa del sensor (util para el portal del nodo).
int16_t sensor_fill_percent();

// Calibracion: promedia varias lecturas crudas y devuelve el offset que hace
// que esa posicion valga FULL_THRESHOLD_MM (10 cm, cambio rojo/verde).
// Devuelve false si el VL53L0X no entrega lectura valida.
bool sensor_calibrate_tof_offset(uint16_t& raw_mm, int& offset_mm);

#endif
