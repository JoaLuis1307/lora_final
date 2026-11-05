#ifndef LORA_DRIVER_H
#define LORA_DRIVER_H

#include <LoRa.h>

extern bool lora_alive;
extern int lora_last_rssi;
extern float lora_last_snr;
extern unsigned long lora_tx_count;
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
void lora_check();
bool lora_send(const uint8_t* data, size_t len);
int lora_available();
int lora_read();
String lora_read_string();
float lora_read_noise();

#endif
