#include "lora_driver.h"
#include "../../config.h"

bool lora_alive = false;
int lora_last_rssi = 0;
float lora_last_snr = 0;
unsigned long lora_tx_count = 0;
uint64_t lora_tx_bytes = 0, lora_rx_bytes = 0;
unsigned long lora_tx_rejected = 0;
size_t lora_last_tx_bytes = 0, lora_last_rx_bytes = 0;

int lora_curr_sf = LORA_SPREADING_FACTOR;
long lora_curr_bw = LORA_BANDWIDTH_HZ;
int lora_curr_cr = LORA_CODING_RATE;
int lora_curr_txp = LORA_TX_POWER_DBM;
uint8_t lora_curr_sync = LORA_SYNC_WORD;

static float lora_freq_hz = LORA_FREQ;

// Aplica los parametros de radio comunes. Se usa tanto en el arranque como
// cada vez que el SX1278 se recupera o se reconfigura desde la interfaz web.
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

  if (lora_alive) {
    LoRa.idle();
    LoRa.setFrequency((long)lora_freq_hz);
    lora_apply_config();
    LoRa.receive();
    Serial.printf("LoRa PHY reconfigurado -> %.1f MHz | SF%d | BW %ld kHz | CR 4/%d | TX %d dBm | Sync 0x%02X\n",
                  lora_freq_hz / 1000000.0f, lora_curr_sf, lora_curr_bw / 1000, lora_curr_cr, lora_curr_txp, lora_curr_sync);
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

  SPI.begin(LORA_SPI_SCK, LORA_SPI_MISO, LORA_SPI_MOSI, LORA_CS);
  LoRa.setPins(LORA_CS, LORA_RST, LORA_IRQ);

  if (!LoRa.begin(lora_freq_hz)) {
    Serial.println("Fallo LoRa (verifique alimentacion 3.3V, SPI y pines NSS/RST)");
    lora_alive = false;
    return;
  }
  lora_alive = true;
  lora_apply_config();
  LoRa.receive(); // modo RX continuo: el gateway debe quedar siempre escuchando
  Serial.print("LoRa OK @ ");
  Serial.print(lora_freq_hz / 1000000.0f, 3);
  Serial.print(" MHz  SF");
  Serial.print(lora_curr_sf);
  Serial.print(" BW");
  Serial.print(lora_curr_bw / 1000);
  Serial.print("k CR4/");
  Serial.print(lora_curr_cr);
  Serial.print(" TX");
  Serial.print(lora_curr_txp);
  Serial.println("dBm");
}

// La libreria LoRa no expone getSpreadingFactor()/readRegister() como publicos
// en todas sus versiones. Para el chequeo de salud se leen los registros del
// SX1278 directamente por SPI, con los mismos pines del gateway.
static uint8_t lora_read_register(uint8_t address) {
  SPI.beginTransaction(SPISettings(8000000, MSBFIRST, SPI_MODE0));
  digitalWrite(LORA_CS, LOW);
  SPI.transfer(address & 0x7F);          // bit 7 = 0 -> lectura
  uint8_t value = SPI.transfer(0x00);
  digitalWrite(LORA_CS, HIGH);
  SPI.endTransaction();
  return value;
}

// RegVersion (0x42) devuelve 0x12 en el SX1276/77/78/79: confirma que el chip
// responde por SPI. Ademas se comprueba que ModemConfig2 (0x1E) conserve el SF
// y el CRC de radio: si el modulo se reinicia por una caida de alimentacion,
// RegVersion sigue valiendo 0x12 pero la configuracion vuelve a los valores por
// defecto.
static bool lora_is_healthy() {
  if (lora_read_register(0x42) != 0x12) return false;

  uint8_t modem_config2 = lora_read_register(0x1E);
  if (((modem_config2 >> 4) & 0x0F) != lora_curr_sf) return false;
  if ((modem_config2 & 0x04) == 0) return false; // CRC de radio apagado
  return true;
}

void lora_check() {
  static unsigned long last = 0;
  unsigned long now = millis();
  if (now - last < LORA_CHECK_INTERVAL) return;
  last = now;

  // LoRa.random() lee el registro 0x2C (RSSI wideband), que solo es valido en
  // modo FSK: en modo LoRa puede devolver 0 y provocar reinicios falsos cada
  // 3 segundos. Se comprueban directamente registros LoRa reales.
  bool dead = !lora_is_healthy();
  if (dead) {
    if (lora_alive) {
      Serial.println("LoRa no responde, reintentando...");
    }
    LoRa.end();
    // LoRa.end() cierra el bus SPI. Volver a inicializarlo con los pines del
    // gateway evita que begin() use los pines por defecto de la placa.
    SPI.begin(LORA_SPI_SCK, LORA_SPI_MISO, LORA_SPI_MOSI, LORA_CS);
    lora_alive = LoRa.begin(lora_freq_hz);
    if (lora_alive) {
      lora_apply_config();
      LoRa.receive();
      Serial.println("LoRa recuperado");
    }
    else Serial.println("LoRa sigue fallando");
  } else {
    lora_alive = true;
  }
}

bool lora_send(const uint8_t* data, size_t len) {
  if (!lora_alive || data == nullptr || len == 0) return false;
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
    if (ok) { lora_tx_count++; lora_tx_bytes += len; lora_last_tx_bytes = len; }
  } else {
    // No enviar un paquete truncado: el CRC del nodo ya no cuadraria.
    LoRa.idle();
    Serial.println("LoRa TX abortado: escritura incompleta");
  }

  // Tras transmitir el SX1278 queda en standby. Volver a RX continuo para no
  // perder la siguiente telemetria mientras se responde el ACK.
  LoRa.receive();
  return ok;
}

float lora_read_noise() {
  if (!lora_alive) return -120.0f;
  // Si ya recibimos paquetes validos, estimamos el piso de ruido a partir del
  // RSSI/SNR o del registro instantaneo 0x1B cuando el canal esta libre.
  uint8_t raw = lora_read_register(0x1B);
  float inst_dbm = (raw > 0) ? (-164.0f + (float)raw) : -114.0f;
  // Si el registro 0x1B marca una senal alta (> -92 dBm) es porque hay portadora
  // activa o el AGC quedo enganchado tras el ultimo paquete; en ese caso usamos
  // la relacion fisica P_noise = RSSI - SNR o el piso termico tipico (-112 dBm).
  if (inst_dbm > -92.0f || inst_dbm < -135.0f) {
    if (lora_last_rssi < 0 && lora_last_snr > -20.0f) {
      float est = (float)lora_last_rssi - lora_last_snr - 38.0f;
      if (est > -96.0f) est = -110.0f;
      if (est < -122.0f) est = -116.0f;
      return est;
    }
    return -112.0f;
  }
  return inst_dbm;
}

int lora_available() {
  return lora_alive ? LoRa.parsePacket() : 0;
}

int lora_read() {
  return LoRa.read();
}

String lora_read_string() {
  String msg;
  while (LoRa.available()) {
    msg += (char)LoRa.read();
  }
  lora_last_rssi = LoRa.packetRssi();
  lora_last_snr = LoRa.packetSnr();
  lora_last_rx_bytes = msg.length();
  lora_rx_bytes += lora_last_rx_bytes;
  LoRa.receive();
  return msg;
}
