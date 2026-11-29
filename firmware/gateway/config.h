#ifndef ECO_GATEWAY_CONFIG_H
#define ECO_GATEWAY_CONFIG_H

#if __has_include("secrets.local.h")
#include "secrets.local.h"
#endif

#ifndef ECO_WIFI_SSID
#define ECO_WIFI_SSID ""
#endif
#ifndef ECO_WIFI_PASSWORD
#define ECO_WIFI_PASSWORD ""
#endif
#ifndef ECO_MQTT_SERVER
#define ECO_MQTT_SERVER ""
#endif
#ifndef ECO_MQTT_USER
#define ECO_MQTT_USER ""
#endif
#ifndef ECO_MQTT_PASS
#define ECO_MQTT_PASS ""
#endif
#ifndef ECO_WEB_ADMIN_USER
#define ECO_WEB_ADMIN_USER "admin"
#endif
#ifndef ECO_WEB_ADMIN_PASS
#define ECO_WEB_ADMIN_PASS "ChangeMe-Now!"
#endif

// WiFi
#define WIFI_SSID       ECO_WIFI_SSID
#define WIFI_PASSWORD   ECO_WIFI_PASSWORD

// MQTT
#define MQTT_SERVER        ECO_MQTT_SERVER
#define MQTT_PORT          1883
#define MQTT_USER          ECO_MQTT_USER
#define MQTT_PASS          ECO_MQTT_PASS
#define MQTT_CLIENT_ID     "ESP32S3_Gateway_01"
#define MQTT_GATEWAY_ID    "gateway_01"
#define MQTT_TOPIC_STATUS  "lora/gateway_01/status"
#define MQTT_TOPIC_INFO    "lora/gateway_01/info"
#define MQTT_TOPIC_STATS   "lora/gateway_01/stats"
#define MQTT_TOPIC_COMMAND   "lora/gateway_01/+/command"
#define MQTT_TOPIC_GW_CMD    "lora/gateway_01/command"
#define MQTT_TOPIC_ACK       "lora/gateway_01/+/ack"

// OLED (I2C)
#define OLED_SDA        18
#define OLED_SCL        17
#define SCREEN_WIDTH    128
#define SCREEN_HEIGHT   64
#define OLED_ADDR       0x3C

// LoRa (SPI)
#define LORA_CS         10
#define LORA_RST        9
#define LORA_IRQ        14
#define LORA_SPI_MOSI   11
#define LORA_SPI_MISO   13
#define LORA_SPI_SCK    12
// El SX1278 tiene un FIFO de 256 bytes: la libreria LoRa permite 255 como maximo.
#define LORA_MAX_PAYLOAD       255
#define LORA_APP_MAX_PAYLOAD   220  // Limite QoS de aplicacion
#define LORA_FREQ       433E6
#define LORA_SPREADING_FACTOR  7
#define LORA_BANDWIDTH_HZ      125000
#define LORA_CODING_RATE       5
// PA_BOOST del SX1278 sin PA_DAC: 2..17 dBm. No subir de 17 si el modulo no
// tiene PA_DAC habilitado (la mayoria de placas SX1278 declaran 20 dBm max.).
#define LORA_TX_POWER_DBM      17
// Red privada LoRa (valor por defecto de la libreria). Nodo y gateway deben coincidir.
#define LORA_SYNC_WORD         0x12
#define LORA_PREAMBLE_LENGTH   8
// Rango del SX1278. El modulo de 433 MHz esta sintonizado para 410-525 MHz.
#define LORA_FREQ_MIN_MHZ      410
#define LORA_FREQ_MAX_MHZ      525

// 0: descarta la telemetria con CRC invalido (recomendado).
// 1: la publica igualmente con "crc_ok":0 para diagnostico.
#define LORA_PUBLISH_CRC_ERRORS 0

// 0: publica nodos validos para permitir descubrimiento automatico.
// 1: solo publica nodos registrados en la whitelist.
#define LORA_REQUIRE_WHITELIST 1

// Tiempos
#define RECONNECT_INTERVAL    5000
#define LORA_CHECK_INTERVAL   3000
#define STATUS_INTERVAL       30000

// PubSubClient necesita espacio para topic + payload + cabecera MQTT.
// La telemetria JSON (con GPS y todos los campos de bateria) ronda 600 bytes;
// con 512 el publish fallaba en silencio. 1024 deja margen suficiente.
#define MQTT_BUFFER_SIZE      1024
#define MQTT_APP_MAX_PAYLOAD  768

// AP Mode
#define AP_SSID             "IoT-Gateway"
#define AP_PASSWORD         "EcoSetup!"
#define AP_CHANNEL          1
#define AP_MAX_CONN         4

// Boton (doble pulsacion para activar modo AP)
// Pin 1/3 a GPIO 4, Pin 2/4 a GND (normalmente abierto)
#define BUTTON_PIN          4
#define BUTTON_DOUBLE_MS    500   // Ventana para segunda pulsacion (ms)
#define BUTTON_WAIT_MS      2000  // Max espera primera pulsacion (ms)

// LEDs indicadores
#define LED_ROJO            2   // Error de red/conectividad
#define LED_AZUL1           3   // Estado del sistema (ON/OFF)
#define LED_AZUL2           5   // Actividad LoRa Radio

// Web Server & AAA Security
#define WEB_PORT               80
#define WEB_ADMIN_USER         ECO_WEB_ADMIN_USER
#define WEB_ADMIN_PASS         ECO_WEB_ADMIN_PASS
#define WEB_SESSION_TIMEOUT_MS 1800000UL  // 30 minutos de sesion activa
#define WEB_MAX_LOGIN_ATTEMPTS 5          // Bloqueo temporal tras 5 intentos fallidos
#define WEB_LOCKOUT_MS         30000UL    // 30 segundos de bloqueo anti fuerza bruta

// Capacidad unica del registro: src/domain/node_registry.h (kMaxNodes = 16).

#endif
