#include "report_service.h"
#include "../../config.h"
#include "sensor_service.h"
#include "node_config_service.h"
#include "../drivers/lora_driver.h"

static unsigned long seq = 0;

static uint8_t crc8(const uint8_t* data, size_t len) {
  uint8_t crc = 0x00;
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (int j = 0; j < 8; j++) {
      if (crc & 0x80) crc = (crc << 1) ^ 0x07;
      else crc <<= 1;
    }
  }
  return crc;
}

void report_init() {}

void report_send() {
  lora_check_health();

  SensorData d = sensor_read_all();
  seq++;

  // Stack buffer estatico/local para evitar fragmentacion de heap
  char payload[256];
  int p_len = snprintf(payload, sizeof(payload),
    "P%lu,TS%lu,SF%d,BD%ld,CR%d,TXP%d,AQ%d,U%d,TOF%d,IR%d",
    seq, millis(),
    LORA_SPREADING_FACTOR, LORA_BANDWIDTH_HZ, LORA_CODING_RATE, LORA_TX_POWER_DBM,
    d.air_quality_raw, (int)d.distance_cm, (d.tof_mm > 0 ? d.tof_mm / 10 : -1), (d.obstacle ? 1 : 0)
  );

  if (d.gps_valid) {
    p_len += snprintf(payload + p_len, sizeof(payload) - p_len,
      ",LA%.6f,LO%.6f,B%d,S%d", d.lat, d.lng, (int)d.altitude, d.satellites);
  } else {
    p_len += snprintf(payload + p_len, sizeof(payload) - p_len, ",LA0,LO0,B0,S0");
  }

  p_len += snprintf(payload + p_len, sizeof(payload) - p_len,
    ",BAT%.2f,BATP%.0f,BI%.1f,BW%.0f,BR%.0f,BE%.1f,BT%.0f,BEC%.1f,BET%.0f,BL%d,BK%d",
    d.batt_voltage, d.batt_soc_percent, d.batt_current_ma, d.batt_power_mw,
    d.batt_remaining_mah, d.batt_consumed_mah, d.batt_runtime_min,
    d.batt_energy_consumed_mwh, d.batt_energy_total_mwh,
    (d.batt_low ? 1 : 0), (d.batt_critical ? 1 : 0)
  );

  const char* node_id = node_config_get_id();
  char msg[300];
  int msg_len = snprintf(msg, sizeof(msg), "%s,%s", node_id, payload);

  uint8_t crc_val = crc8((const uint8_t*)msg, msg_len);
  msg_len += snprintf(msg + msg_len, sizeof(msg) - msg_len, ",CRC%u", (unsigned int)crc_val);

  Serial.printf("Enviando [%s]: %s\n", node_id, payload);

  // El SX1278 no puede transmitir mas de 255 bytes: nunca enviar un paquete
  // truncado (el CRC ya no cuadraria en el gateway).
  if (msg_len > LORA_MAX_PAYLOAD) {
    Serial.printf("  -> LoRa NO enviado: %d bytes > limite SX1278 (%d)\n", msg_len, LORA_MAX_PAYLOAD);
    return;
  }

  // Listen-Before-Talk (CAD): verificar que ningun otro nodo este transmitiendo
  lora_cad_wait_channel_free(350);

  if (lora_send_with_retries((const uint8_t*)msg, msg_len, 3)) {
    Serial.println("  -> LoRa OK");
  } else {
    Serial.println("  -> LoRa fallo (3 reintentos agotados)");
  }
}
