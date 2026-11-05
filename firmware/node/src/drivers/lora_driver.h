#ifndef LORA_DRIVER_H
#define LORA_DRIVER_H

#include <LoRa.h>

extern bool lora_ready;
extern float lora_last_rssi;
extern float lora_last_snr;
extern float lora_noise_floor;
extern unsigned long lora_tx_count;
extern unsigned long lora_rx_count;
extern uint64_t lora_tx_bytes, lora_rx_bytes;
extern unsigned long lora_tx_rejected;
extern size_t lora_last_tx_bytes, lora_last_rx_bytes;
extern int lora_curr_sf;
extern long lora_curr_bw;
extern int lora_curr_cr;
extern int lora_curr_txp;
extern uint8_t lora_curr_sync;

void lora_init(float freq_hz);
void lora_reconfigure(float freq_hz, int sf, long bw_hz, int cr, int txp, uint8_t sync);
bool lora_send(const uint8_t* data, size_t len);
bool lora_send(const String& data);
bool lora_send_with_retries(const uint8_t* data, size_t len, int max_retries = 3);
bool lora_send_with_retries(const String& data, int max_retries = 3);
int lora_available();
String lora_read_string();
float lora_read_noise();
bool lora_is_channel_busy();
bool lora_cad_wait_channel_free(uint32_t timeout_ms = 350);
bool lora_check_health();

#endif
