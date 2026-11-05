#include "lora_driver.h"
#include "../../config.h"

bool lora_ready = false;
float lora_last_rssi = 0;
float lora_last_snr = 0;
float lora_noise_floor = 0;
unsigned long lora_tx_count = 0;
unsigned long lora_rx_count = 0;
uint64_t lora_tx_bytes = 0, lora_rx_bytes = 0;
unsigned long lora_tx_rejected = 0;
size_t lora_last_tx_bytes = 0, lora_last_rx_bytes = 0;

int lora_curr_sf = LORA_SPREADING_FACTOR;
long lora_curr_bw = LORA_BANDWIDTH_HZ;
int lora_curr_cr = LORA_CODING_RATE;
int lora_curr_txp = LORA_TX_POWER_DBM;
uint8_t lora_curr_sync = LORA_SYNC_WORD;
static float lora_freq_hz = LORA_FREQ;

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
  if (freq_hz >= (float)LORA_FREQ_MIN_MHZ * 1000000.0f &&
      freq_hz <= (float)LORA_FREQ_MAX_MHZ * 1000000.0f) {
    lora_freq_hz = freq_hz;
  }
  if (sf >= 7 && sf <= 12) lora_curr_sf = sf;
  if (bw_hz == 62500 || bw_hz == 125000 || bw_hz == 250000 || bw_hz == 500000) lora_curr_bw = bw_hz;
  if (cr >= 5 && cr <= 8) lora_curr_cr = cr;
  if (txp >= 2 && txp <= 20) lora_curr_txp = txp;
  if (sync > 0) lora_curr_sync = sync;

  if (lora_ready) {
    LoRa.idle();
    LoRa.setFrequency((long)lora_freq_hz);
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

  lora_freq_hz = freq_hz;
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

static uint8_t lora_read_reg(uint8_t addr) {
  SPI.beginTransaction(SPISettings(8000000, MSBFIRST, SPI_MODE0));
  digitalWrite(LORA_CS, LOW);
  SPI.transfer(addr & 0x7F);
  uint8_t val = SPI.transfer(0x00);
  digitalWrite(LORA_CS, HIGH);
  SPI.endTransaction();
  return val;
}

static void lora_write_reg(uint8_t addr, uint8_t val) {
  SPI.beginTransaction(SPISettings(8000000, MSBFIRST, SPI_MODE0));
  digitalWrite(LORA_CS, LOW);
  SPI.transfer(addr | 0x80);
  SPI.transfer(val);
  digitalWrite(LORA_CS, HIGH);
  SPI.endTransaction();
}

bool lora_check_health() {
  uint8_t ver = lora_read_reg(0x42);
  uint8_t modem_config2 = lora_read_reg(0x1E);
  if (!lora_ready || ver != 0x12 ||
      ((modem_config2 >> 4) & 0x0F) != lora_curr_sf ||
      (modem_config2 & 0x04) == 0) {
    Serial.printf("LoRa nodo SPI error (RegVersion 0x%02X != 0x12), re-iniciando...\n", ver);
    LoRa.end();
    SPI.begin(LORA_SCK, LORA_MISO, LORA_MOSI, LORA_CS);
    LoRa.setPins(LORA_CS, LORA_RST, LORA_IRQ);
    lora_ready = LoRa.begin(lora_freq_hz);
    if (lora_ready) {
      lora_apply_config();
      LoRa.receive();
      Serial.println("LoRa nodo auto-recuperado con exito");
    } else {
      Serial.println("LoRa nodo fallo al auto-recuperar");
    }
    return lora_ready;
  }
  return true;
}

bool lora_is_channel_busy() {
  if (!lora_ready) return false;
  lora_write_reg(0x12, 0xFF); // limpiar interrupciones previas
  uint8_t opMode = lora_read_reg(0x01);
  lora_write_reg(0x01, (opMode & 0xF8) | 0x01); // Standby
  delayMicroseconds(150);
  lora_write_reg(0x01, (opMode & 0xF8) | 0x07); // CAD mode

  unsigned long start = millis();
  while ((lora_read_reg(0x12) & 0x04) == 0) { // CadDone
    if (millis() - start > 100) break;
    delayMicroseconds(200);
  }
  uint8_t irq = lora_read_reg(0x12);
  lora_write_reg(0x12, 0xFF); // limpiar banderas
  LoRa.receive();

  return (irq & 0x04) == 0 || (irq & 0x01) != 0; // timeout o CadDetected
}

bool lora_cad_wait_channel_free(uint32_t timeout_ms) {
  if (!lora_ready) return true;
  unsigned long start = millis();
  while (lora_is_channel_busy()) {
    if (millis() - start >= timeout_ms) {
      Serial.println("  -> LoRa CAD: Canal ocupado prolongadamente (timeout)");
      return false;
    }
    int backoff = random(60, 200);
    delay(backoff);
  }
  return true;
}

float lora_read_noise() {
  if (!lora_ready) return -120.0f;
  // RegRssiValue (0x1B en modo LoRa): RSSI instantaneo de canal LF (433 MHz)
  uint8_t raw = lora_read_reg(0x1B);
  if (raw == 0) return -118.0f;
  float dbm = -164.0f + (float)raw;
  if (dbm < -140.0f || dbm > -30.0f) return -115.0f;
  return dbm;
}

bool lora_send(const uint8_t* data, size_t len) {
  if (!lora_ready || data == nullptr || len == 0) return false;
  if (len > LORA_APP_MAX_PAYLOAD) {
    ++lora_tx_rejected;
    Serial.print("LoRa TX abortado: payload ");
    Serial.print(len);
    Serial.print(" bytes > limite SX1278 (");
    Serial.print(LORA_APP_MAX_PAYLOAD);
    Serial.println(")");
    return false;
  }

  if (!LoRa.beginPacket()) return false;
  size_t written = LoRa.write(data, len);
  bool ok = false;
  if (written == len) {
    ok = LoRa.endPacket();
  } else {
    LoRa.idle();
    Serial.println("LoRa TX abortado: escritura incompleta");
  }
  if (ok) { lora_tx_count++; lora_tx_bytes += len; lora_last_tx_bytes = len; }
  LoRa.receive();
  return ok;
}

bool lora_send(const String& data) {
  return lora_send((const uint8_t*)data.c_str(), data.length());
}

bool lora_send_with_retries(const uint8_t* data, size_t len, int max_retries) {
  for (int attempt = 0; attempt <= max_retries; attempt++) {
    if (attempt > 0) {
      if (!lora_cad_wait_channel_free(250)) continue;
    }
    if (lora_send(data, len)) return true;

    if (attempt < max_retries) {
      int backoff = random(100, 400) * (attempt + 1);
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

bool lora_send_with_retries(const String& data, int max_retries) {
  return lora_send_with_retries((const uint8_t*)data.c_str(), data.length(), max_retries);
}

int lora_available() {
  return lora_ready ? LoRa.parsePacket() : 0;
}

String lora_read_string() {
  String msg;
  while (LoRa.available()) {
    msg += (char)LoRa.read();
  }
  lora_last_rssi = LoRa.packetRssi();
  lora_last_snr = LoRa.packetSnr();
  lora_rx_count++;
  lora_last_rx_bytes = msg.length();
  lora_rx_bytes += lora_last_rx_bytes;
  LoRa.receive();
  return msg;
}
