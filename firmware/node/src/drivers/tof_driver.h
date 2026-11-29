#ifndef TOF_DRIVER_H
#define TOF_DRIVER_H

#include <Arduino.h>
#include <Wire.h>
#include <VL53L0X.h>

bool tof_init();
bool tof_read(uint16_t& distance_mm);
// Objeto dentro del minimo medible (< TOF_MIN_MM): el VL53L0X lo rechaza,
// pero para el LED debe contarse como "muy cerca" = rojo.
bool tof_is_too_close();
uint16_t tof_last_raw_mm();
// Imprime el detalle de la ultima lectura (crudo, estado y timeout).
void tof_debug_print();

#endif
