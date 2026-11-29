#include "report_service.h"
#include "../../config.h"
#include "sensor_service.h"
#include "node_config_service.h"
#include "../drivers/lora_driver.h"
#include <stdarg.h>
#include <EcoLoRaProtocol.h>

RTC_DATA_ATTR static unsigned long seq = 0;
RTC_DATA_ATTR static uint32_t session = 0;
void report_init() { if (!session) { session = esp_random(); if (!session) session = 1; } }
static uint64_t hardware_uid() {
#ifdef ARDUINO_ARCH_ESP32
  const uint64_t mac = ESP.getEfuseMac() & 0xFFFFFFFFFFFFULL;
#else
  const uint64_t mac = 0x000000000001ULL;
#endif
  const uint8_t first = static_cast<uint8_t>(((mac >> 40) & 0xFFU) ^ 0x02U);
  return (static_cast<uint64_t>(first) << 56) | (((mac >> 24) & 0xFFFFULL) << 40) |
         (0xFFFEULL << 24) | (mac & 0xFFFFFFULL);
}

// snprintf devuelve el tamano requerido, incluso si trunca. Nunca usar ese
// resultado como offset sin comprobarlo antes.
static bool append_message(char* msg, size_t capacity, size_t& used, const char* format, ...) {
  if (used >= capacity) return false;
  va_list args;
  va_start(args, format);
  int count = vsnprintf(msg + used, capacity - used, format, args);
  va_end(args);
  if (count < 0 || (size_t)count >= capacity - used) return false;
  used += (size_t)count;
  return true;
}

bool report_send() {
  if (!lora_check_health()) return false;

  SensorData d = sensor_read_all();
  seq++;

  // El payload viaja en cm enteros. Redondear evita que 9 mm se convierta en
  // TOF0 mientras el LED está en rojo; el campo FL manda el % exacto calculado
  // con la misma señal filtrada.
  const int tof_cm = d.tof_mm > 0 ? (int)((d.tof_mm + 5U) / 10U) : -1;

  // Stack buffer estatico/local para evitar fragmentacion de heap
  char msg[LORA_APP_MAX_PAYLOAD + 1];
  size_t msg_len = 0;
  const char* node_id = node_config_get_id();
  bool fits = append_message(msg, sizeof(msg), msg_len,
    "%s,P%lu,TS%lu,SF%d,BD%ld,CR%d,TXP%d,AQ%d,U%d,TOF%d,IR%d,FL%d",
    node_id, seq, millis(),
    lora_curr_sf, lora_curr_bw, lora_curr_cr, lora_curr_txp,
    d.air_quality_raw, (int)d.distance_cm, tof_cm, (d.obstacle ? 1 : 0),
    (int)sensor_fill_percent(d.tof_mm)
  );

  if (fits && d.gps_valid) {
    fits = append_message(msg, sizeof(msg), msg_len,
      ",LA%.6f,LO%.6f,B%d,S%d", d.lat, d.lng, (int)d.altitude, d.satellites);
  } else if (fits) {
    fits = append_message(msg, sizeof(msg), msg_len, ",LA0,LO0,B0,S0");
  }

  if (fits) fits = append_message(msg, sizeof(msg), msg_len,
    ",BAT%.2f,BATP%.0f,BI%.1f,BW%.0f,BL%d,BK%d,PV2,IV%d,SID%lu,SL%d,UH%lu,UL%lu",
    d.batt_voltage, d.batt_soc_percent, d.batt_current_ma, d.batt_power_mw,
    (d.batt_low ? 1 : 0), (d.batt_critical ? 1 : 0), node_config_get_interval(),
    (unsigned long)session, node_config_get_deep_sleep() && !node_config_is_ap_active() ? 1 : 0,
    (unsigned long)(hardware_uid() >> 32), (unsigned long)(hardware_uid() & 0xFFFFFFFFULL)
  );

  if (fits) {
    const size_t essential_len = msg_len;
    // Campos derivados opcionales: nunca sacrificar identidad, sensores ni CRC
    // cuando un contador grande supera el limite fisico de 255 bytes.
    const bool extended = append_message(msg, sizeof(msg) - 7, msg_len,
      ",BR%.0f,BE%.1f,BT%.0f,BEC%.1f,BET%.0f", d.batt_remaining_mah, d.batt_consumed_mah,
      d.batt_runtime_min, d.batt_energy_consumed_mwh, d.batt_energy_total_mwh);
    if (!extended) { msg_len = essential_len; msg[msg_len] = '\0'; }
    uint8_t crc_val = eco::crc8((const uint8_t*)msg, msg_len);
    fits = append_message(msg, sizeof(msg), msg_len, ",CRC%u", (unsigned int)crc_val);
  }
  if (!fits) {
    Serial.println("  -> LoRa NO enviado: reporte supera el limite SX1278");
    return false;
  }

  Serial.printf("Enviando [%s]: %s\n", node_id, msg);

  // Listen-Before-Talk (CAD): verificar que ningun otro nodo este transmitiendo
  if (!lora_cad_wait_channel_free(350)) return false;

  if (lora_send_with_retries((const uint8_t*)msg, msg_len, 3)) {
    Serial.println("  -> LoRa OK");
    return true;
  } else {
    Serial.println("  -> LoRa fallo (3 reintentos agotados)");
    return false;
  }
}
