#include "lora_driver.h"
#include "../../config.h"

bool lora_ready = false;
float lora_last_rssi = 0;
float lora_last_snr = 0;
float lora_noise_floor = 0;
unsigned long lora_tx_count = 0;
unsigned long lora_rx_count = 0;

int lora_curr_sf = LORA_SPREADING_FACTOR;
long lora_curr_bw = LORA_BANDWIDTH_HZ;
int lora_curr_cr = LORA_CODING_RATE;
int lora_curr_txp = LORA_TX_POWER_DBM;
uint8_t lora_curr_sync = LORA_SYNC_WORD;

static void lora_apply_config() {
  LoRa.setSpreadingFactor(constrain(lora_curr_sf, 7, 12));
  LoRa.setSignalBandwidth(lora_curr_bw);
  LoRa.setCodingRate4(constrain(lora_curr_cr, 5, 8));
  LoRa.setTxPower(constrain(lora_curr_txp, 2, 20)); // SX1278 PA_BOOST
  LoRa.setSyncWord(lora_curr_sync);
  LoRa.setPreambleLength(LORA_PREAMBLE_LENGTH);
  LoRa.enableCrc(); // CRC de radio ademas del CRC-8 de aplicacion
}

void lora_reconfigure(float freq_hz, int sf, long bw_hz, int cr, int txp, uint8_t sync) {
  if (sf >= 7 && sf <= 12) lora_curr_sf = sf;
  if (bw_hz == 62500 || bw_hz == 125000 || bw_hz == 250000 || bw_hz == 500000) lora_curr_bw = bw_hz;
  if (cr >= 5 && cr <= 8) lora_curr_cr = cr;
  if (txp >= 2 && txp <= 20) lora_curr_txp = txp;
  if (sync > 0) lora_curr_sync = sync;

  if (lora_ready) {
    LoRa.idle();
    if (freq_hz >= (float)LORA_FREQ_MIN_MHZ * 1000000.0f &&
        freq_hz <= (float)LORA_FREQ_MAX_MHZ * 1000000.0f) {
      LoRa.setFrequency((long)freq_hz);
    }
    lora_apply_config();
    LoRa.receive();
    Serial.printf("Nodo LoRa PHY reconfigurado -> %.1f MHz | SF%d | BW %ld kHz | CR 4/%d | TX %d dBm | Sync 0x%02X\n",
                  freq_hz / 1000000.0f, lora_curr_sf, lora_curr_bw / 1000, lora_curr_cr, lora_curr_txp, lora_curr_sync);
  }
}

void lora_init(float freq_hz) {
  // El SX1278 cubre 137-525 MHz; el modulo de 433 MHz se usa en 410-525 MHz.
  if (freq_hz < (float)LORA_FREQ_MIN_MHZ * 1000000.0f ||
      freq_hz > (float)LORA_FREQ_MAX_MHZ * 1000000.0f) {
    Serial.println("LoRa: frecuencia fuera de rango, usando 433 MHz");
    freq_hz = LORA_FREQ;
  }

  SPI.begin(LORA_SCK, LORA_MISO, LORA_MOSI, LORA_CS);
  LoRa.setPins(LORA_CS, LORA_RST, LORA_IRQ);

  lora_ready = LoRa.begin(freq_hz);
  if (lora_ready) {
    lora_apply_config();
    LoRa.receive(); // quedar a la escucha de comandos/ACK del gateway
    Serial.print("LoRa OK @ ");
    Serial.print(freq_hz / 1000000.0f, 3);
    Serial.println(" MHz");
  } else {
    Serial.println("LoRa fallo");
  }
}

float lora_read_noise() {
  if (!lora_ready) return -120.0f;
  // RegRssiValue (0x1B en modo LoRa): RSSI instantaneo de canal LF (433 MHz)
  SPI.beginTransaction(SPISettings(8000000, MSBFIRST, SPI_MODE0));
  digitalWrite(LORA_CS, LOW);
  SPI.transfer(0x1B & 0x7F);
  uint8_t raw = SPI.transfer(0x00);
  digitalWrite(LORA_CS, HIGH);
  SPI.endTransaction();
  if (raw == 0) return -118.0f;
  float dbm = -164.0f + (float)raw;
  if (dbm < -140.0f || dbm > -30.0f) return -115.0f;
  return dbm;
}

bool lora_send(const String& data) {
  if (!lora_ready) return false;
  if (data.length() == 0) return false;
  if (data.length() > LORA_MAX_PAYLOAD) {
    Serial.print("LoRa TX abortado: payload ");
    Serial.print(data.length());
    Serial.print(" bytes > limite SX1278 (");
    Serial.print(LORA_MAX_PAYLOAD);
    Serial.println(")");
    return false;
  }

  LoRa.beginPacket();
  size_t written = LoRa.write((const uint8_t*)data.c_str(), data.length());
  bool ok = false;
  if (written == data.length()) {
    ok = LoRa.endPacket();
  } else {
    LoRa.idle();
    Serial.println("LoRa TX abortado: escritura incompleta");
  }
  if (ok) lora_tx_count++;
  LoRa.receive();
  return ok;
}

bool lora_send_with_retries(const String& data, int max_retries) {
  // No se sondea el canal con parsePacket(): eso podria consumir un comando
  // pendiente del gateway. Solo se reintenta con espera aleatoria.
  for (int attempt = 0; attempt <= max_retries; attempt++) {
    if (lora_send(data)) return true;

    if (attempt < max_retries) {
      int backoff = random(100, 500) * (attempt + 1);
      Serial.print("  -> LoRa reenvio #");
      Serial.print(attempt + 1);
      Serial.print(" en ");
      Serial.print(backoff);
      Serial.println("ms");
      delay(backoff);
    }
  }
  return false;
}

int lora_available() {
  return LoRa.parsePacket();
}

String lora_read_string() {
  String msg;
  while (LoRa.available()) {
    msg += (char)LoRa.read();
  }
  lora_last_rssi = LoRa.packetRssi();
  lora_last_snr = LoRa.packetSnr();
  lora_rx_count++;
  return msg;
}
