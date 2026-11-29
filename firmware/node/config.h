#ifndef ECO_NODE_CONFIG_H
#define ECO_NODE_CONFIG_H

#if __has_include("secrets.local.h")
#include "secrets.local.h"
#endif
#ifndef ECO_NODE_AP_PASS
#define ECO_NODE_AP_PASS "EcoSetup!"
#endif
#ifndef ECO_NODE_ADMIN_USER
#define ECO_NODE_ADMIN_USER "admin"
#endif
#ifndef ECO_NODE_ADMIN_PASS
#define ECO_NODE_ADMIN_PASS "ChangeMe-Now!"
#endif

// Identificacion del nodo
#define NODE_ID         "N4"
#define NODE_NUM        4
#define NODE_ID_MAX_LEN 15   // Debe coincidir con la validacion del gateway

// LoRa (SPI - VSPI)
#define LORA_CS         5
#define LORA_RST        14
#define LORA_IRQ        27
#define LORA_SCK        18
#define LORA_MISO       19
#define LORA_MOSI       23
// El SX1278 tiene un FIFO de 256 bytes: la libreria LoRa permite 255 como maximo.
#define LORA_MAX_PAYLOAD       255
#define LORA_APP_MAX_PAYLOAD   220  // Limite QoS de aplicacion
#define LORA_FREQ       433E6
#define LORA_SPREADING_FACTOR  7
#define LORA_BANDWIDTH_HZ      125000
#define LORA_CODING_RATE       5
// PA_BOOST del SX1278 sin PA_DAC: 2..17 dBm. No subir de 17.
#define LORA_TX_POWER_DBM      17
// Red privada LoRa (valor por defecto de la libreria). Debe coincidir con el gateway.
#define LORA_SYNC_WORD         0x12
#define LORA_PREAMBLE_LENGTH   8
// Rango del SX1278; el modulo de 433 MHz esta sintonizado para 410-525 MHz.
#define LORA_FREQ_MIN_MHZ      410
#define LORA_FREQ_MAX_MHZ      525

// I2C (VL53L0X + INA219)
#define I2C_SDA         21
#define I2C_SCL         22
#define TOF_XSHUT_PIN   13

// Rango util aceptado del VL53L0X (mm). Fuera de estos limites la lectura se
// descarta: por debajo del minimo del sensor (~30 mm) o mas alla del alcance
// practico sobre agua (~2 m).
#define TOF_MIN_MM      30
#define TOF_MAX_MM      2000

// Calibracion del VL53L0X: dist_corregida = dist_cruda - tof_offset_mm.
// El offset se guarda en NVS y se ajusta desde el portal (Sensores).
#define TOF_OFFSET_MIN_MM   (-2000)
#define TOF_OFFSET_MAX_MM   2000

// Sensores digitales
#define MQ135_PIN       34
#define TRIG_PIN        32
#define ECHO_PIN        33
#define IR_PIN          26

// GPS (Serial2)
#define GPS_RX          16
#define GPS_TX          17

// LEDs indicadores.
// 1 = HIGH enciende (montaje actual: asi cumple la logica rojo/verde).
// 0 = LOW enciende (logica invertida, por si cambias el cableado).
#define LED_ACTIVE_HIGH 1
#define LED_ROJO        25  // Tanque lleno
#define LED_VERDE       2   // Tanque disponible
#define LED_AZUL        15  // LoRa conectado/funcionando

// Nivel del contenedor: sensor en la tapa, 1000 mm hasta el fondo cuando esta
// vacio y 100 mm cuando esta lleno.
//   fill% = (ALTURA - distancia) / (ALTURA - LLENO) * 100
// Criterio SIMPLE e inmediato del LED (sin histéresis ni debounce):
//   distancia <= 100 mm -> rojo fijo (lleno / obstaculo cerca)
//   distancia >  100 mm -> verde fijo (vacio)
//   0 (sin lectura)     -> rojo intermitente, nunca verde
#define NIVEL_ALTURA_MM       1000
#define NIVEL_LLENO_MM         100
#define FULL_THRESHOLD_MM      100  // 10 cm: umbral unico
static_assert(FULL_THRESHOLD_MM == NIVEL_LLENO_MM,
  "El umbral del LED debe coincidir con la distancia 'llena' del contenedor");

// Un timeout aislado no cambia el LED; solo se declara "sin lectura" si falla
// de forma persistente.
#define TOF_INVALID_TIMEOUT_MS 1500UL

// Tiempos
#define SEND_INTERVAL   30000
#define MIN_SEND_INTERVAL 5000
#define MAX_SEND_INTERVAL 3600000   // 1 hora
#define NODE_ALLOW_LEGACY_COMMANDS 0  // Produccion: exigir CRC y CID en comandos
#define NODE_COMMAND_LISTEN_MS 8000UL

// Deep sleep
#define DEEP_SLEEP_ENABLE   0
#define SLEEP_AFTER_SEND    0
#define WAKEUP_GPIO         NODE_BUTTON_PIN
#define DEBOUNCE_MS         100

// Sensores - mascara de habilitacion por defecto (todos activos = 0x3F = 63)
// HC-SR04 e IR desactivados: el TOF manda y los otros no deben interferir ni
// llenar el serial con timeouts. Cambiar a 1 para volver a usarlos.
#define ULTRASONIC_ENABLE    0
#define IR_ENABLE            0
#define DEFAULT_SENSOR_MASK  ((ULTRASONIC_ENABLE ? 0x3F : 0x3B) & (IR_ENABLE ? 0xFF : 0xF7))

// Bateria Li-ion 18650
#define BATT_CAPACITY_MAH   1600.0f
#define BATT_FULL_VOLTAGE   4.2f

// WiFi Mode: 0=Off, 1=AP, 2=STA+AP
#define DEFAULT_WIFI_MODE    1

// Boton para modo AP (GPIO 4, mismo que gateway)
// Pin 1/3 a GPIO 4, Pin 2/4 a GND (normalmente abierto)
#define NODE_BUTTON_PIN     4
#define NODE_BTN_DOUBLE_MS  500
#define NODE_BTN_WAIT_MS    2000

// WiFi AP para configuracion del nodo
#define NODE_AP_SSID        "IoT-Node-Config"
#define NODE_AP_PASS        ECO_NODE_AP_PASS
#define NODE_AP_CHANNEL     1
#define NODE_AP_MAX_CONN    2
#define NODE_WEB_PORT       80

// Credenciales web del nodo (se guardan en NVS) y Seguridad AAA
#define NODE_ADMIN_USER        ECO_NODE_ADMIN_USER
#define NODE_ADMIN_PASS        ECO_NODE_ADMIN_PASS
#define NODE_DEFAULT_USER      NODE_ADMIN_USER
#define NODE_DEFAULT_PASS      NODE_ADMIN_PASS
#define NODE_SESSION_TIMEOUT_MS 1800000UL  // 30 minutos de sesion activa
#define NODE_MAX_LOGIN_ATTEMPTS 5          // Bloqueo temporal tras 5 intentos fallidos
#define NODE_LOCKOUT_MS        30000UL    // 30 segundos de bloqueo anti fuerza bruta

#endif
