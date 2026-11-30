# Conexiones de hardware: nodo `N4` y gateway

Pinout y cableado de todos los módulos usados en el firmware actual.  
Fuente de verdad: `firmware/node/config.h`, `firmware/gateway/config.h` y los drivers de cada módulo. Si cambias un pin en `config.h`, hay que recompilar y regrabar.

---

## 1. Placas y buses

| Equipo | Placa / FQBN | Bus SPI | Bus I2C | IDs |
|--------|--------------|---------|---------|-----|
| Nodo | **ESP32 Dev Module clásico** (`esp32:esp32:esp32`) | VSPI: SCK 18 / MISO 19 / MOSI 23 / CS 5 | SDA 21 / SCL 22 | `NODE_ID = "N4"` |
| Gateway | **ESP32-S3 Dev Module** (`esp32:esp32:esp32s3`) | SPI: SCK 12 / MISO 13 / MOSI 11 / CS 10 | SDA 18 / SCL 17 (OLED) | `gateway_01` |

> El nodo usa un ESP32 **clásico**: los GPIO 22, 23 y 25 **no existen en el ESP32-S3**. No grabes el firmware del nodo en una placa S3 sin cambiar el pinout.

---

## 2. Nodo `N4`

### 2.1. Tabla maestra de GPIO

| GPIO | Dirección | Módulo / función | Estado por defecto |
|------|-----------|------------------|--------------------|
| 5 | OUT | LoRa CS | Activo |
| 14 | OUT | LoRa RST | Activo |
| 27 | IN | LoRa IRQ (DIO0) | Activo |
| 18 | OUT | LoRa SCK (VSPI) | Activo |
| 19 | IN | LoRa MISO (VSPI) | Activo |
| 23 | OUT | LoRa MOSI (VSPI) | Activo |
| 21 | I2C | SDA (VL53L0X + INA219) | Activo |
| 22 | I2C | SCL (VL53L0X + INA219) | Activo |
| 13 | OUT | VL53L0X XSHUT | Activo |
| 34 | ADC | MQ135 (AOUT) | Activo |
| 32 | OUT | HC-SR04 TRIG | Cableado, **desactivado** |
| 33 | IN | HC-SR04 ECHO | Cableado, **desactivado** |
| 26 | IN | HW-201 IR (LOW = obstáculo) | Cableado, **desactivado** |
| 16 | RX | GPS NEO-6M TX (Serial2) | Activo |
| 17 | TX | GPS NEO-6M RX (Serial2) | Activo |
| 25 | OUT | LED rojo (tanque lleno / sin lectura) | Activo |
| 2 | OUT | LED verde (tanque disponible) | Activo |
| 15 | OUT | LED azul (actividad LoRa) | Activo |
| 4 | IN | Botón de configuración AP (`INPUT_PULLUP`) | Activo |

Máscara de sensores por defecto: `0x33` = INA219 (bit 0) + MQ135 (bit 1) + VL53L0X (bit 4) + GPS (bit 5). HC-SR04 (bit 2) e IR (bit 3) vienen cableados pero apagados (`ULTRASONIC_ENABLE 0`, `IR_ENABLE 0`).

### 2.2. Radio LoRa SX1278 / RFM95W (433 MHz)

| Módulo | ESP32 (nodo) |
|--------|--------------|
| VCC | **3.3 V** (fuente con margen de corriente) |
| GND | GND |
| SCK | GPIO 18 |
| MISO | GPIO 19 |
| MOSI | GPIO 23 |
| CS / NSS | GPIO 5 |
| RST | GPIO 14 |
| IRQ / DIO0 | GPIO 27 |
| Antena | Conector 433 MHz (**conectar antes de transmitir**) |

Parámetros que deben coincidir con el gateway: `433 MHz`, `SF7`, `BW 125 kHz`, `CR 4/5`, `Sync 0x12` (red privada), preámbulo 8, CRC de radio activado, `17 dBm` (PA_BOOST, no subir de 17 sin PA_DAC), payload útil de aplicación **≤ 220 B** (FIFO físico 255 B).

### 2.3. Bus I2C del nodo

- **SDA = GPIO 21**, **SCL = GPIO 22**.
- Resistencias **pull-up de 4.7 kΩ** entre SDA y 3.3 V, y entre SCL y 3.3 V.
- Dispositivos: `0x29` (VL53L0X) y `0x40` (INA219).

#### VL53L0X (TOF, sensor de llenado)

| Módulo | ESP32 (nodo) |
|--------|--------------|
| VIN | 3.3 V |
| GND | GND |
| SDA | GPIO 21 |
| SCL | GPIO 22 |
| XSHUT | GPIO 13 |

- Montar el sensor en la **tapa** del contenedor mirando al fondo.
- Distancia real: **1000 mm vacío**, **100 mm lleno**.
- Umbral del LED: `≤ 100 mm` → rojo fijo; `> 100 mm` → verde fijo; **sin lectura válida** → rojo intermitente (nunca verde).
- El firmware aplica perfil de largo alcance (0.1 MCPS, 200 ms) y descarta lecturas `< 30 mm`, `> 2000 mm`, `0` y `8190/8191` (sin objetivo).
- El offset de calibración se ajusta **solo en el portal del nodo** (no en el navegador del dashboard).
- Si el módulo no trae XSHUT, déjalo a 3.3 V; el driver lo configura como salida y lo pulsa al iniciar.
- Evitar tapa/vidrio delante del lente: el láser de 940 nm se refleja mal en el agua.

#### INA219 (batería)

| Módulo | ESP32 (nodo) |
|--------|--------------|
| VCC | 3.3 V |
| GND | GND (común con la batería y el ESP32) |
| SDA | GPIO 21 |
| SCL | GPIO 22 |
| VIN+ | Lado batería (serie) |
| VIN- | Lado carga (serie) |

- Rango configurado: **32 V / 2 A**, dirección `0x40`.
- Celda prevista: Li-ion 18650 de **1600 mAh** (`BATT_FULL_VOLTAGE 4.2 V`).
- El sensor va **en serie** entre la batería y la carga; todas las masas deben ser comunes.

### 2.4. Sensores digitales y analógicos

| Módulo | Espiras en el nodo | Notas |
|--------|--------------------|-------|
| MQ135 | VCC 5 V, GND, AOUT → GPIO 34 | ADC de 12 bits (0..4095). AOUT puede superar 3.3 V: usar divisor o level shifter. Activo por defecto. |
| HC-SR04 | VCC 5 V, GND, TRIG → GPIO 32, ECHO → GPIO 33 | ECHO da 5 V: **divisor obligatorio** antes del GPIO 33. Cableado pero desactivado por defecto. |
| HW-201 IR | VCC (según módulo), GND, OUT → GPIO 26 | `LOW` = obstáculo. Cableado pero desactivado por defecto. |

> Los valores de resistencias del divisor no los fija el firmware: cualquiera que deje la señal ≤ 3.3 V (por ejemplo 1 kΩ / 2 kΩ) sirve.

### 2.5. GPS NEO-6M (Serial2)

| Módulo | ESP32 (nodo) |
|--------|--------------|
| VCC | 3.3 V (o 5 V si tu módulo lo exige; revisar la placa) |
| GND | GND |
| TX | GPIO 16 (`GPS_RX`) |
| RX | GPIO 17 (`GPS_TX`) |
| Antena | Conectar y dejar vista al cielo |

UART a **9600 baud, 8N1**. El firmware solo reporta un fix con menos de 15 s de antigüedad y reinicia `Serial2` si no llegan bytes NMEA en 60 s.

### 2.6. LEDs del nodo

| LED | GPIO | Significado | Nivel |
|-----|------|-------------|-------|
| Rojo | 25 | Tanque lleno (`≤ 100 mm`) o error de lectura (intermitente 500 ms) | `HIGH` enciende |
| Verde | 2 | Tanque disponible (`> 100 mm`) | `HIGH` enciende |
| Azul | 15 | Actividad LoRa (parpadeo de 200 ms) | `HIGH` enciende |

- `LED_ACTIVE_HIGH 1` en `config.h`: montaje con ánodo al GPIO y cátodo a GND mediante resistencia en serie (220–330 Ω recomendados).
- El **LED azul integrado de la placa comparte GPIO 2** con el LED verde externo: ambos reaccionan juntos.
- GPIO 15 es pin *strapping* del ESP32: por eso **no se usa para XSHUT**; XSHUT está en GPIO 13.
- Si tu cableado es invertido (LOW enciende), cambia `LED_ACTIVE_HIGH` a `0` y recompila.

### 2.7. Botón del nodo

- **GPIO 4** con `INPUT_PULLUP`; el botón va **normalmente abierto** entre GPIO 4 y GND.
- Sin resistencia externa: el pull-up interno mantiene HIGH el pin.
- En pulsadores de 4 patas: pines **1/3 → GPIO 4**, pines **2/4 → GND**.
- Secuencia para entrar al portal: **doble pulsación** (ventana de 500 ms) y luego **una pulsación de confirmación** dentro de 5 s.
- Para salir del modo AP: **pulsación larga de 3 s**.
- AP: SSID `IoT-Node-Config`, contraseña de `secrets.local.h` / `ECO_NODE_AP_PASS` (por defecto `EcoSetup!`).
- El mismo GPIO 4 se usa como `WAKEUP_GPIO` si se activa deep sleep.

---

## 3. Gateway

### 3.1. Tabla maestra de GPIO

| GPIO | Dirección | Módulo / función |
|------|-----------|------------------|
| 10 | OUT | LoRa CS |
| 9 | OUT | LoRa RST |
| 14 | IN | LoRa IRQ (DIO0) |
| 12 | OUT | LoRa SCK |
| 13 | IN | LoRa MISO |
| 11 | OUT | LoRa MOSI |
| 18 | I2C | OLED SDA |
| 17 | I2C | OLED SCL |
| 4 | IN | Botón de configuración AP (`INPUT_PULLUP`) |
| 2 | OUT | LED rojo (error de red) |
| 3 | OUT | LED azul 1 (actividad MQTT) |
| 5 | OUT | LED azul 2 (actividad LoRa) |

### 3.2. Radio LoRa SX1278 / RFM95W (433 MHz)

| Módulo | ESP32-S3 (gateway) |
|--------|--------------------|
| VCC | **3.3 V** |
| GND | GND |
| SCK | GPIO 12 |
| MISO | GPIO 13 |
| MOSI | GPIO 11 |
| CS / NSS | GPIO 10 |
| RST | GPIO 9 |
| IRQ / DIO0 | GPIO 14 |
| Antena | 433 MHz, conectada antes de TX |

Mismos parámetros de radio que el nodo. El gateway publica MQTT solo si el nodo está en la **whitelist** del portal del gateway; si no, almacena el paquete pero no lo publica.

### 3.3. OLED SSD1306 128x64

| Módulo | ESP32-S3 (gateway) |
|--------|--------------------|
| VCC | 3.3 V |
| GND | GND |
| SDA | GPIO 18 |
| SCL | GPIO 17 |

- Dirección I2C `0x3C`, resolución 128x64.
- Pull-ups de 4.7 kΩ a 3.3 V si el módulo no los trae.
- Se usa un bus I2C propio (18/17) porque los pines I2C por defecto del S3 (8/9) chocan con `LORA_RST` (GPIO 9).

### 3.4. LEDs del gateway

| LED | GPIO | Significado | Duración del parpadeo |
|-----|------|-------------|-----------------------|
| Rojo | 2 | Error / sin conectividad de red | Fijo mientras falla |
| Azul 1 | 3 | Actividad MQTT | 150 ms |
| Azul 2 | 5 | Actividad LoRa | 200 ms |

`HIGH` enciende; resistencia en serie recomendada de 220–330 Ω.

### 3.5. Botón del gateway

- Igual que el nodo: **GPIO 4**, pulsador normalmente abierto a GND, `INPUT_PULLUP`, pines 1/3 al GPIO y 2/4 a GND.
- Doble pulsación + confirmación → modo AP (`IoT-Gateway` / `EcoSetup!`).
- Pulsación larga de 3 s → salir del modo AP.

### 3.6. INA219 en el gateway

**No montar / no usar.** El driver `gateway/src/drivers/ina219_driver.cpp` está desactivado a propósito: el gateway se alimenta por USB 5 V y un `Wire.begin()` con los pines por defecto (8/9) colisionaba con `LORA_RST` (GPIO 9) y congelaba el equipo. El único I2C del gateway es el OLED en 18/17.

### 3.7. Conexiones lógicas (sin cable)

| Enlace | Detalle |
|--------|---------|
| Nodo ↔ Gateway | LoRa 433 MHz, SF7/BW125/CR4/5, Sync `0x12`, CRC de radio + CRC-8 de aplicación |
| Gateway ↔ WiFi | Red local configurada desde el portal del gateway |
| Gateway ↔ Broker MQTT | TCP/IP, puerto `1883`, usuario/contraseña de `secrets.local.h` |
| Topics | `lora/gateway_01/status`, `.../info`, `.../stats`, `lora/gateway_01/<NODO>/telemetry`, `.../command`, `.../ack` |

---

## 4. Reglas generales de cableado

1. **Masa común** entre ESP32, sensores, LoRa, INA219 y batería.
2. **3.3 V** para LoRa, VL53L0X, INA219 y OLED. Nunca alimentar el SX1278 con 5 V.
3. Picos de TX a 17 dBm pueden reiniciar el módulo si la fuente es débil: usar un regulador con suficiente corriente y un capacitor cercano (p. ej. 100 µF + 100 nF).
4. **Nivel 5 V** (ECHO del HC-SR04, AOUT del MQ135): divisor o level shifter antes del ESP32.
5. **Pull-ups I2C 4.7 kΩ** a 3.3 V en el bus que corresponda (21/22 en el nodo, 18/17 en el gateway).
6. **LEDs** siempre con resistencia en serie; sin resistencia se quema el GPIO.
7. **Antena LoRa conectada antes de transmitir** e **IDs únicos**: `N4` para este nodo, `gateway_01` para el gateway.
8. No usar GPIO 15 como XSHUT (pin *strapping*); en el nodo XSHUT es GPIO 13.

---

## 5. Verificación rápida tras cablear

| Señal | Esperado |
|-------|----------|
| Serial del nodo | `LEDs init: R=25 V=2 A=15`, `Boton nodo GPIO 4`, `INA219 OK (32V 2A)`, `VL53L0X OK (largo alcance, 200 ms)` |
| LED rojo/verde | Rojo con ≤ 10 cm, verde con > 10 cm, rojo intermitente sin lectura |
| LED azul nodo | Parpadeo al transmitir LoRa |
| Portal del nodo | `Identificador del Nodo = N4` (si NVS guardaba `N3`, confirmarlo o usar *Restablecer*) |
| Portal del gateway | Whitelist con `N4` autorizado |
| MQTT | `lora/gateway_01/N4/telemetry` con `...,TOF1,IR1,FL100,...` |

> Nota: el apartado 18 del `README.md` antiguo todavía describe el ultrasonido como fuente principal del nivel. El firmware actual usa el **VL53L0X** para el LED y para el campo `FL`/`fill_pct`; el HC-SR04 y el IR quedan desactivados por defecto.
