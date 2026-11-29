# ESP32 + SX1278 + MQTT -- Sistema de Monitoreo de Contenedores

> **Arquitectura actual:** ver [ARQUITECTURA_FIRMWARE.md](ARQUITECTURA_FIRMWARE.md).
> Incluye registro persistente de 16 nodos, estados por intervalo, comandos con
> CID/ACK y protocolo V2 compatible con las tramas anteriores. Las secciones
> históricas de este README describen la base del protocolo.

Firmware del sistema de telemetria para contenedores de basura. Los nodos ESP32
leen sensores y envian un paquete compacto por **LoRa P2P** (punto a punto, sin
LoRaWAN) a un gateway. El gateway valida el paquete, lo convierte a JSON y lo
publica en el broker **MQTT**.

```
[Sensores] --> [Nodo ESP32] --LoRa P2P 433 MHz--> [Gateway ESP32] --MQTT/TCP--> [Broker Mosquitto]
                                                          |
                                                     [OLED SSD1306]
```

> **Alcance:** este proyecto usa exclusivamente LoRa P2P con la libreria
> `LoRa` de Sandeep Mistry. No se configura ni se requiere LoRaWAN.

---

## 1. Componentes

### Nodo (`firmware/node`)

| Sensor | Variable | Interfaz / GPIO |
|--------|----------|-----------------|
| INA219 | Voltaje, corriente, potencia y bateria restante | I2C (SDA 21, SCL 22, 0x40) |
| MQ135 | Calidad del aire (ADC raw) | GPIO 34 |
| HC-SR04 | Distancia por ultrasonido (cm) | TRIG 32 / ECHO 33 |
| HW-201 IR | Obstaculo (0/1) | GPIO 26 |
| VL53L0X | Distancia Time-of-Flight (cm) | I2C + XSHUT 13 |
| NEO-6M GPS | Latitud, longitud, altitud y satelites | Serial2 RX 16 / TX 17 |
| SX1278 | Radio LoRa 433 MHz | SPI |

> Los sensores de temperatura/humedad (DHT) estan **retirados**. La telemetria
> actual es calidad de aire, distancia de llenado, GPS y bateria.

LEDs del nodo: rojo 25 (tanque lleno), verde 2 (tanque disponible), azul 15
(estado LoRa).

### Gateway (`firmware/gateway`)

| Componente | Funcion | Interfaz |
|------------|---------|----------|
| SX1278 | LoRa 433 MHz RX/TX | SPI |
| SSD1306 | OLED 128x64 | I2C (SDA 18, SCL 17) |
| WiFi | Conexion a la red local | Interno |
| PubSubClient | Cliente MQTT | Software |

### Simulador (`firmware/simulator`)

Aplicacion Python con interfaz Tkinter que emula nodos y publica directamente a
MQTT (sin LoRa). Sirve para probar backend, web y reglas de negocio.

---

## 2. Pinout

### Nodo

| GPIO | Periferico |
|------|------------|
| 5 | LoRa CS |
| 14 | LoRa RST |
| 27 | LoRa IRQ |
| 18 | LoRa SCK |
| 19 | LoRa MISO |
| 23 | LoRa MOSI |
| 13 | VL53L0X XSHUT |
| 21 | I2C SDA (VL53L0X + INA219) |
| 22 | I2C SCL (VL53L0X + INA219) |
| 25 | LED rojo (tanque lleno) |
| 2 | LED verde (tanque disponible) |
| 15 | LED azul (LoRa) |
| 34 | MQ135 (ADC) |
| 32 | HC-SR04 TRIG |
| 33 | HC-SR04 ECHO |
| 26 | HW-201 IR |
| 16 | GPS RX (Serial2) |
| 17 | GPS TX (Serial2) |

### Gateway

| GPIO | Periferico |
|------|------------|
| 10 | LoRa CS |
| 9 | LoRa RST |
| 14 | LoRa IRQ |
| 12 | LoRa SCK |
| 13 | LoRa MISO |
| 11 | LoRa MOSI |
| 18 | OLED SDA |
| 17 | OLED SCL |
| 4 | Boton (doble pulsacion = modo AP) |
| 2 | LED rojo (error de red) |
| 3 | LED azul 1 (estado) |
| 5 | LED azul 2 (actividad LoRa) |

---

## 3. Parametros de radio (SX1278)

Nodo y gateway **deben usar exactamente los mismos valores**:

| Parametro | Valor |
|-----------|-------|
| Banda | 433 MHz (modulo de 433 MHz, rango util 410-525 MHz) |
| Modulacion | LoRa P2P (CSS) |
| Spreading Factor | SF7 |
| Ancho de banda | 125 kHz |
| Coding Rate | 4/5 |
| Sync word | `0x12` (red privada) |
| Preambulo | 8 simbolos |
| CRC de radio | Habilitado (ademas del CRC-8 de aplicacion) |
| Potencia TX | 17 dBm (PA_BOOST sin PA_DAC; rango seguro 2-17 dBm) |
| Payload maximo | **255 bytes** (FIFO del SX1278 = 256; la libreria limita a 255) |

Notas de hardware:

- Alimentar el SX1278 con **3.3 V** y suficiente corriente. Los picos de TX a
  17 dBm pueden reiniciar el modulo si la fuente es debil.
- La antena debe estar conectada antes de transmitir.
- La frecuencia configurada en la web (nodo y gateway) se valida entre 410 y
  525 MHz y se aplica al arrancar. Si esta fuera de rango se usa 433 MHz.
- A 30 s de intervalo y SF7/BW125, cada paquete ocupa pocos cientos de ms de
  aire (~1 % de ciclo de trabajo, mas el ACK). Verificar la normativa local de
  la banda de 433 MHz antes de aumentar potencia o frecuencia de envio.

---

## 4. Protocolo LoRa P2P

### 4.1 Telemetria (nodo -> gateway)

El nodo envia un unico paquete de texto separado por comas:

```
{node_id},P{seq},TS{ms},SF{sf},BD{bw},CR{cr},TXP{dbm},
AQ{raw},U{cm},TOF{cm},IR{0|1},
LA{lat},LO{lon},B{alt},S{sats},
BAT{volt},BATP{pct},BI{mA},BW{mW},BR{mAh},BE{mAh},
BT{min},BEC{mWh},BET{mWh},BL{0|1},BK{0|1},CRC{crc8}
```

Ejemplo real (una linea, aqui dividida por legibilidad):

```
N1,P1,TS123456,SF7,BD125000,CR5,TXP17,AQ123,U45,TOF45,IR0,
LA-16.398800,LO-71.536800,B2335,S12,
BAT3.72,BATP85,BI120.5,BW448,BR1360,BE240.0,BT680,BEC892.8,BET5952,BL0,BK0,CRC207
```

| Campo | Significado | Ejemplo |
|-------|-------------|---------|
| `{node_id}` | ID del nodo (max. 15 caracteres, sin comas ni barras) | `N1` |
| `P` | Numero de secuencia | `P1` |
| `TS` | `millis()` del nodo al construir el paquete | `TS123456` |
| `SF` | Spreading Factor usado | `SF7` |
| `BD` | Ancho de banda en Hz | `BD125000` |
| `CR` | Coding Rate (4/5 = 5) | `CR5` |
| `TXP` | Potencia TX en dBm | `TXP17` |
| `AQ` | Calidad de aire (ADC raw MQ135) | `AQ123` |
| `U` | Distancia ultrasonido (cm) | `U45` |
| `TOF` | Distancia Time-of-Flight (cm); `-1` si no hay lectura | `TOF45` |
| `IR` | Obstaculo detectado (0/1) | `IR0` |
| `LA` / `LO` | Latitud / longitud GPS (6 decimales) | `LA-16.398800` |
| `B` | Altitud GPS (m) | `B2335` |
| `S` | Satelites GPS | `S12` |
| `BAT` | Voltaje de bateria (V) | `BAT3.72` |
| `BATP` | Estado de carga (%) | `BATP85` |
| `BI` / `BW` | Corriente (mA) / potencia (mW) | `BI120.5` |
| `BR` / `BE` | Capacidad restante / consumida (mAh) | `BR1360` |
| `BT` | Autonomia estimada (min) | `BT680` |
| `BEC` / `BET` | Energia consumida / total (mWh) | `BEC892.8` |
| `BL` / `BK` | Bateria baja / critica (0/1) | `BL0` |
| `CRC` | CRC-8 calculado sobre todo lo anterior | `CRC207` |

El campo `CRC` se calcula sobre el mensaje completo **antes** de agregar
`,CRC...` (es decir, incluyendo `{node_id},`). El gateway descarta por defecto
los paquetes con CRC invalido (`LORA_PUBLISH_CRC_ERRORS 0`). Para diagnostico se
puede poner en `1` y el gateway los publicara con `"crc_ok":0`.

El payload maximo del SX1278 es 255 bytes. El firmware del nodo y del gateway
rechaza cualquier envio que lo supere en lugar de transmitir un paquete
truncado (que romperia el CRC).

### 4.2 ACK del nodo (nodo -> gateway)

```
{node_id},ACK{tipo},{CRC}
```

Tipos: `0` ping, `1` intervalo cambiado, `2` reboot, `3` envio solicitado,
`9` comando desconocido. El gateway lo publica en
`lora/{gateway_id}/{node_id}/ack` como `{"ack":tipo}`.

### 4.3 Comandos (gateway -> nodo)

```
{node_id}|command|{json}
```

Ejemplo:

```
N1|command|{"cmd":"ping"}
```

| Comando | Descripcion | Respuesta |
|---------|-------------|-----------|
| `{"cmd":"ping"}` | Verifica conectividad | `ACK0` |
| `{"cmd":"reboot"}` | Reinicia el nodo | `ACK2` |
| `{"cmd":"request"}` | Envia telemetria inmediata | `ACK3` |
| `{"cmd":"interval","value":30000}` | Cambia el intervalo (5000-3600000 ms) | `ACK1` |
| Cualquier otro | Comando no reconocido | `ACK9` |

### 4.4 Comandos del gateway (MQTT -> gateway)

Topic: `lora/{gateway_id}/command`

| Comando | Descripcion |
|---------|-------------|
| `{"display":0}` | OLED: estado (0), telemetria (1), senal (2) |
| `{"info":1}` | Publica `info` del gateway |
| `{"stats":1}` | Publica `stats` |
| `{"status":1}` | Publica `status` |

### 4.5 CRC-8

Mismo algoritmo en nodo, gateway y simulador:

```
Polinomio: 0x07
Valor inicial: 0x00
Por cada byte: CRC ^= byte; 8 veces: si bit7=1 -> (CRC << 1) ^ 0x07,
               si no -> CRC << 1
```

---

## 5. MQTT

### 5.1 Topics

| Topic | Direccion | Descripcion |
|-------|-----------|-------------|
| `lora/{gateway_id}/status` | Gateway -> Broker | Estado online/offline (retained, LWT) |
| `lora/{gateway_id}/info` | Gateway -> Broker | Uptime, heap, RSSI WiFi, version |
| `lora/{gateway_id}/stats` | Gateway -> Broker | Paquetes, errores CRC, nodos |
| `lora/{gateway_id}/{node_id}/telemetry` | Gateway -> Broker | Telemetria JSON |
| `lora/{gateway_id}/{node_id}/ack` | Gateway -> Broker | ACK del nodo |
| `lora/{gateway_id}/command` | Broker -> Gateway | Comandos al gateway |
| `lora/{gateway_id}/{node_id}/command` | Broker -> Gateway | Comandos a un nodo |

El backend (`backend/src/plugins/mqtt.ts`) se suscribe a
`lora/+/+/telemetry`, por lo que el formato de topic debe respetarse
exactamente. `gateway_id` y `node_id` no pueden contener `/`, `+`, `#`,
espacios, `|` ni comas.

### 5.2 Ejemplo de telemetria publicada

```json
{
  "sequence": 1,
  "source_timestamp_ms": 123456,
  "spreading_factor": 7,
  "bandwidth_hz": 125000,
  "coding_rate": 5,
  "tx_power_dbm": 17,
  "air_quality": 123,
  "ultrasonic_cm": 45,
  "tof_cm": 45,
  "obstacle": 0,
  "latitude": -16.398800,
  "longitude": -71.536800,
  "altitude": 2335,
  "satellites": 12,
  "battery": 3.72,
  "battery_pct": 85,
  "batt_current_ma": 120.5,
  "batt_power_mw": 448,
  "batt_remaining_mah": 1360,
  "batt_consumed_mah": 240.0,
  "batt_runtime_min": 680,
  "batt_energy_consumed_mwh": 892.8,
  "batt_energy_total_mwh": 5952,
  "batt_low": 0,
  "batt_critical": 0,
  "timestamp": 1234,
  "rssi": -75,
  "snr": 8.5,
  "pkts": 150,
  "crc_ok": 1,
  "crc_err": 0
}
```

`timestamp` es el uptime del gateway en segundos; la hora real la asigna el
backend al recibir el mensaje.

### 5.3 Tamano del buffer MQTT

La telemetria JSON completa (GPS + todos los campos de bateria) ronda los
**600 bytes**. `PubSubClient` reserva ademas el topic y la cabecera MQTT, por lo
que un buffer de 512 bytes hace que `publish()` falle en silencio.

En `gateway/config.h`:

```c
#define MQTT_BUFFER_SIZE 1024
```

Si se agregan mas campos al JSON, aumentar este valor. El firmware ahora
reporta por serial cualquier `publish()` fallido, incluyendo topic, longitud y
estado del cliente MQTT.

### 5.4 Configuracion del broker

En `gateway/config.h` (o desde la web del gateway, que se guarda en NVS):

```c
#define MQTT_SERVER     "179.197.88.129"
#define MQTT_PORT       1883
#define MQTT_USER       "iotuser"
#define MQTT_PASS       "130798"
#define MQTT_GATEWAY_ID "gateway_01"
```

El servidor, puerto, usuario, clave y `gateway_id` configurados desde la web se
aplican al reiniciar. El gateway usa `MQTT_CLIENT_ID` como identificador de
sesion.

---

## 6. Instalacion y uso

Antes de provisionar equipos nuevos, copie `gateway/secrets.example.h` y
`node/secrets.example.h` como `secrets.local.h` en cada directorio y asigne
credenciales unicas. Los archivos locales estan excluidos de Git; los valores
por defecto solo permiten realizar la configuracion inicial.

### 6.1 Hardware

- 2x ESP32-S3 (o ESP32 clasico)
- 2x modulo LoRa SX1278/RFM95W de **433 MHz**
- 1x INA219, 1x MQ135, 1x HC-SR04, 1x HW-201 IR, 1x VL53L0X, 1x NEO-6M GPS
- 1x SSD1306 OLED 128x64
- Fuente 3.3 V/5 V adecuada; pull-ups I2C de 4.7k

### 6.2 Librerias (Arduino IDE)

**Nodo:**
- `LoRa` by Sandeep Mistry
- `EcoLoRaCore` (biblioteca local en `firmware/libraries`; instalada en este equipo)
- `ArduinoJson` by Benoit Blanchon (**7.x**)
- `VL53L0X` by Pololu
- `TinyGPSPlus` by Mikal Hart
- `Adafruit INA219` (segun el driver incluido)

**Gateway:**
- `LoRa` by Sandeep Mistry
- `EcoLoRaCore` (biblioteca local en `firmware/libraries`; instalada en este equipo)
- `ArduinoJson` by Benoit Blanchon (**7.x**)
- `PubSubClient` by Nick O'Leary
- `Adafruit SSD1306`
- `Adafruit GFX`

### 6.3 Compilar y subir

Compilacion y pruebas desde la raiz del repositorio:

```powershell
./firmware/scripts/build.ps1 -RunTests
```

En otros equipos, Arduino IDE puede instalar la biblioteca compartida desde
`firmware/build/EcoLoRaCore.zip`, generado por ese script.

**Nodo:**

1. Abrir `firmware/node/node.ino` en Arduino IDE.
2. Seleccionar placa `ESP32 Dev Module`: el pinout actual del nodo es para
   **ESP32 clasico** (incluye GPIO 22, 23 y 25, que no existen en el ESP32-S3).
3. Verificar y subir.
4. Abrir monitor serial a 115200 baud.

**Gateway:**

1. Abrir `firmware/gateway/gateway.ino`.
   Seleccionar **ESP32S3 Dev Module**, con USB CDC On Boot habilitado.
2. Editar `firmware/gateway/config.h` con WiFi y broker, o configurar por la
   web del gateway.
3. Verificar y subir.
4. Abrir monitor serial a 115200 baud.

### 6.4 Simulador Python

```
cd firmware/simulator
pip install -r requirements.txt
python simulator.py
```

En Windows tambien se puede usar `run.bat`.

### 6.5 Test individual de sensores

```
firmware/tests/sensors/tof_vl53l1x/tof_test.ino   # VL53L0X standalone
```

---

## 7. Menu serial

### Nodo

```
[0] Normal   - Envio LoRa periodico
[1] Debug    - Leer todos los sensores
[2] Sensor   - Monitorear un sensor individual
```

Sensores seleccionables en modo Sensor: INA219, MQ135, HC-SR04, HW-201 IR,
VL53L0X, NEO-6M GPS.

### Gateway

```
[0] OLED estado   [1] OLED telemetria   [2] OLED senal
[s] Estadisticas  [t] Guia MQTT Explorer  [i] Info del sistema
```

---

## 8. Estructura del proyecto

```
firmware/
  gateway/
    gateway.ino                    # Entry point gateway
    config.h                       # WiFi, MQTT, pines y limites LoRa
    src/
      app/gateway_app.cpp          # Logica principal
      drivers/
        wifi_driver.cpp            # Conexion WiFi
        lora_driver.cpp            # LoRa SX1278
        led_driver.cpp             # LEDs
      services/
        mqtt_service.cpp           # Cliente MQTT y publicacion
        router_service.cpp         # LoRa -> MQTT, CRC y comandos
        parser_service.cpp         # Protocolo compacto <-> JSON
        web_service.cpp            # Configuracion web + NVS
        node_store.cpp             # Nodos descubiertos / whitelist
        display_service.cpp        # Pantalla OLED
  node/
    node.ino                       # Entry point nodo
    config.h                       # Pines, tiempos e ID por defecto (N1)
    src/
      app/node_app.cpp             # Logica principal + menu serial
      drivers/
        lora_driver.cpp            # LoRa SX1278
        mq135_driver.cpp           # Calidad de aire
        ultrasonic_driver.cpp      # HC-SR04
        ir_driver.cpp              # HW-201 IR
        tof_driver.cpp             # VL53L0X
        gps_driver.cpp             # NEO-6M GPS
        ina219_driver.cpp          # Bateria
      services/
        sensor_service.cpp         # Inicializacion y lectura de sensores
        report_service.cpp         # Payload compacto + CRC
        command_service.cpp        # Comandos/ACK por LoRa
        node_config_service.cpp    # Web AP + NVS
  simulator/                       # Emulador Python
  tests/sensors/                   # Tests standalone
  README.md
```

---

## 9. Arquitectura y Funcionamiento del Nodo (`firmware/node`)

El firmware del nodo implementa una arquitectura modular de tres capas: **Capa de Aplicación**, **Capa de Servicios** y **Capa de Drivers de Periféricos**, optimizada para lectura de sensores de contenedor, eficiencia energética y transmisión por LoRa P2P 433 MHz.

### 9.1 Secuencia de Arranque (`setup()` -> `app_init()`)

El arranque se divide en **5 etapas consecutivas**:

#### Etapa 1: Diagnóstico de UART y Semilla de Jitter
* Inicia la consola `Serial` a **115200 baud**.
* Calcula un retardo aleatorio de dispersión (**jitter** de 0 a 3000 ms) utilizando `esp_random()`.  
  > *Propósito:* Evita colisiones por sincronismo en el medio inalámbrico si varios contenedores se energizan al mismo tiempo tras un corte de luz o mantenimiento masivo.

#### Etapa 2: Indicadores Luminosos LED
Configuración de pines y estado inicial:
* **LED Rojo (GPIO 25):** Indicador de *Contenedor Lleno* (inicia en `LOW`).
* **LED Verde (GPIO 2):** Indicador de *Contenedor Disponible* (inicia en `HIGH`).
* **LED Azul (GPIO 15):** Indicador de *Radio LoRa / Actividad* (inicia en `LOW`).

#### Etapa 3: Recuperación de Parámetros desde Memoria NVS
Carga las variables guardadas en la partición Flash `"node"`:
| Parámetro | Clave NVS | Rango / Formato | Valor por Defecto |
|---|---|---|---|
| **Node ID** | `n_id` | Cadena alfanumérica (1-15 car.) | `"N4"` |
| **Intervalo TX** | `s_int` | 5000 a 3600000 ms | `30000 ms` |
| **Frecuencia LoRa** | `l_freq` | 410 a 525 MHz | `433 MHz` |
| **Deep Sleep** | `d_sleep` | Booleano (0 o 1) | `0` (Desactivado) |
| **Máscara Sensores** | `s_mask` | 6 bits (`0b00111111`) | `0x3F` (Todos activos) |

#### Etapa 4: Inicialización de la Radio LoRa SX1278 (Bus VSPI)
* **Pines de Interfaz:** `SCK=18`, `MISO=19`, `MOSI=23`, `CS=5`, `RST=14`, `IRQ=27`.
* **Parámetros Físicos:** SF7, Ancho de Banda 125 kHz, Coding Rate 4/5, SyncWord `0x12`, Potencia TX 17 dBm con `PA_BOOST`.
* **Modo de Escucha:** Activa el CRC físico del chip y entra inmediatamente en `LoRa.receive()`. Si el transceiver responde positivamente, enciende el LED Azul.

#### Etapa 5: Inicialización y Calibración de Sensores
| Sensor | Interfaz / Pin | Calibración y Modo de Operación |
|---|---|---|
| **INA219** | I2C (`0x40`) | Rango `32V / 2A`. Inicia el servicio de Coulomb Counting. |
| **MQ135** | GPIO 34 | ADC del ESP32 a 12 bits de resolución (`0..4095`). |
| **HC-SR04** | GPIO 32 / 33 | Ultrasonido de pulso (disparo $10\ \mu\text{s}$, timeout $30\text{ ms}$). |
| **HW-201** | GPIO 26 | Entrada digital (`LOW` = obstáculo detectado). |
| **VL53L0X** | I2C (`0x29`, XSHUT 13) | **Perfil de largo alcance:** $0.1\text{ MCPS}$, budget de $200\text{ ms}$ y modo continuo `startContinuous()`. |
| **NEO-6M GPS** | Serial2 (RX 16, TX 17) | UART a 9600 baud. Se marca saludable tras recibir tramas NMEA válidas. |

#### Etapa 6: Bifurcación de Modo (Normal vs. Portal AP)
Verifica el flag `ap_request` en la memoria NVS:
* **Si `ap_request == true`:** Levanta red WiFi `IoT-Node-Config` con IP `192.168.4.1`, activa portal cautivo DNS y servidor HTTP en puerto 80.
* **Si `ap_request == false`:** Apaga por completo la radio WiFi (`WiFi.mode(WIFI_OFF)`), ejecuta 5 lecturas de calentamiento de sensores y arranca el ciclo normal LoRa.

---

### 9.2 Bucle de Operación (`loop()` -> `app_loop()`)

El bucle ejecuta de forma secuencial y no bloqueante las siguientes tareas:

```mermaid
flowchart TD
    A[Inicio loop] --> B{¿Está en Modo AP?}
    B -- Sí --> C[Atender servidor web & DNS cautivo]
    C --> D[Evaluar botón largo 3s para salir]
    B -- No --> E[Chequear botón GPIO 4 para entrar a AP]
    
    E --> F[sensor_update: Watchdog GPS & Reintento I2C]
    D --> F
    F --> G[command_check: Escucha de paquetes LoRa]
    G --> H[node_led_update: Semáforo de llenado con TOF/Ultra]
    H --> I{¿Cumplió send_interval + jitter?}
    
    I -- Sí --> J[report_send: Enviar paquete por LoRa]
    J --> K[Blink LED Azul 200 ms]
    K --> L{¿Deep Sleep activo?}
    L -- Sí --> M[enter_deep_sleep]
    L -- No --> N[Fin ciclo]
    I -- No --> N
```

#### Tareas Críticas del Bucle:
1. **Watchdogs de Sensores (`sensor_update()`):**
   * *GPS:* Si no recibe nuevos caracteres NMEA en 60 segundos, reinicia la interfaz `Serial2`.
   * *I2C:* Si el INA219 o VL53L0X pierden comunicación, reintenta re-inicializarlos cada 30 segundos.
2. **Caché y Filtrado de Lecturas (`sensor_read_all()`):**
   * Mantiene un caché de **1000 ms** para no frenar el procesador con el eco del HC-SR04.
   * Filtra distancias fuera del rango útil de contenedor ($30\text{ mm}$ a $2000\text{ mm}$) y descarta códigos de error del láser ($0$ y $\ge 8000$).
   * Valida la antigüedad de la coordenada GPS ($< 15\text{ s}$) para evitar reportar posiciones congeladas si el camión se desplaza bajo techo.
3. **Control Automático de LEDs de Estado:**
   * Evalúa la distancia al residuo: si es $< 150\text{ mm}$ (alrededor del 85% de capacidad de $1\text{ m}^3$), activa el **LED Rojo** (*Lleno*); si no, mantiene el **LED Verde** (*Disponible*).
4. **Recepción de Comandos LoRa Downlink:**
   * Atiende solicitudes con formato `{node_id}|command|{json}`: responde con `ACK` y ejecuta reinicios, lecturas forzadas o cambios de frecuencia en caliente.

---

### 9.3 Construcción y Envío del Paquete (`report_send()`)

Cada transmisión sigue un estricto protocolo de encapsulación:

1. **Ensamblado:** Reúne las métricas en formato clave-valor separado por comas (`P`, `TS`, `AQ`, `U`, `TOF`, `LA`, `LO`, `BAT`, etc.) anteponiendo el identificador (`N4,P...`).
2. **Integridad:** Calcula el **CRC-8** (polinomio $0\text{x}07$, inicial $0\text{x}00$) sobre toda la trama y anexa el sufijo `,CRC{valor}`.
3. **Control de Longitud:** Comprueba que no supere los **255 bytes** del buffer FIFO del SX1278 para evitar truncamientos accidentales.
4. **Transmisión y Backoff:** Si el medio falla o está ocupado, realiza hasta **3 reintentos** con tiempos de espera aleatorios exponenciales (`random(100, 500) * (intento + 1)` ms).

---

## 10. Arquitectura y Funcionamiento del Gateway (`firmware/gateway`)

El Gateway actúa como nodo concentrador que desmodula los paquetes LoRa 433 MHz, valida su integridad física y matemática, los traduce a formato JSON y los distribuye vía WiFi hacia el broker **MQTT**.

### 10.1 Secuencia de Arranque (`setup()` -> `app_init()`)

Se estructura en **5 etapas clave**:

#### Etapa 1: Interfaz Visual y Periféricos
* Inicia `Serial` a **115200 baud**.
* Configura los LEDs: **LED Rojo** (Error/AP en GPIO 2), **LED Azul 1** (Tráfico MQTT en GPIO 3), **LED Azul 2** (Tráfico LoRa en GPIO 5).
* Inicia la pantalla **OLED SSD1306 (128x64)** en el bus I2C secundario (`SDA=18`, `SCL=17`) y muestra la pantalla de inicio.

#### Etapa 2: Red y Conexión WiFi
* Lee `ap_request`: si es verdadero arranca el punto de acceso `IoT-Gateway` (`192.168.4.1`).
* Si es falso, conecta a la red configurada en modo cliente (**STA**) hasta por 15 segundos. Si falla, enciende el LED Rojo.

#### Etapa 3: Almacén de Nodos y Whitelist (NVS)
* Inicia la tabla de almacenamiento en memoria RAM (hasta 16 nodos concurrentes).
* Recupera de NVS (`"nodes"`) la lista blanca de nodos autorizados para publicar hacia la nube.

#### Etapa 4: Radio LoRa SX1278 (Bus HSPI)
* **Pines de Interfaz:** `SCK=12`, `MISO=13`, `MOSI=11`, `CS=10`, `RST=9`, `IRQ=14`.
* Se calibra a los mismos parámetros que los nodos (433 MHz, SF7, BW 125 kHz, CR 4/5, Sync `0x12`). Queda permanentemente en modo de escucha `LoRa.receive()`.

#### Etapa 5: Enlace MQTT con LWT (PubSubClient)
* Asigna un buffer ampliado de **1024 bytes** (`MQTT_BUFFER_SIZE`) para evitar descartes de paquetes largos con GPS.
* Registra el **LWT (Last Will and Testament)** en `lora/{gateway_id}/status` con payload `{"status":"offline"}` retenido.
* Al conectar, se suscribe a `lora/{gateway_id}/+/command` y publica el estado `online` junto con estadísticas iniciales.

---

### 10.2 Bucle de Operación (`loop()` -> `app_loop()`)

```mermaid
flowchart TD
    A[Inicio loop Gateway] --> B[Supervisar Botón GPIO 4 & Menú Serial]
    B --> C[Atender servidor web & DNS cautivo]
    C --> D{¿WiFi conectado?}
    
    D -- No --> E[Intentar reconexión WiFi & LED Rojo ON]
    D -- Sí --> F{¿MQTT conectado?}
    
    F -- No --> G[Reconectar MQTT cada 5s]
    F -- Sí --> H[mqtt_loop & Publicar Status/Stats/Info periódicos]
    
    E --> I[lora_check: Watchdog SPI de radio LoRa]
    G --> I
    H --> I
    
    I --> J{¿Paquete recibido en LoRa?}
    J -- Sí --> K[router_loop: Procesar, validar CRC & Publicar MQTT]
    J -- No --> L[Fin ciclo]
    K --> L
```

#### Tareas Críticas del Bucle:
1. **Watchdog de Hardware LoRa (`lora_check()`):**
   * Cada 3 segundos lee directamente por SPI los registros `0x42` (ID del chip) y `0x20` (Configuración de SF y CRC).
   * Si detecta que el módulo se desconfiguró o colgó por una caída de tensión, reinicia el bus SPI y reconfigura los registros sin interrumpir la conexión WiFi ni el servicio MQTT.
2. **Filtrado por Whitelist y Validación CRC:**
   * Recalcula el CRC-8 del mensaje entrante: si no coincide, incrementa el contador de errores y descarta el paquete para no inyectar ruido corrupto al broker.
   * Si la whitelist contiene nodos, verifica que el `node_id` esté en la lista; si no lo está, almacena la telemetría para verla en la web local pero **no la sube a MQTT**.
3. **Parseo y Enriquecimiento de Datos:**
   * Traduce la sintaxis comprimida (`AQ`, `U`, `BAT`, etc.) a un documento JSON canónico.
   * Añade automáticamente variables de enlace medidas en la antena receptora: `"rssi"`, `"snr"`, `"crc_ok"` y `"timestamp"` (uptime del gateway en segundos).
4. **Respuesta Automática LoRa ACK:**
   * Al recibir telemetría válida de un nodo, emite de inmediato un paquete de confirmación `{node_id}|ack|1` para que el nodo confirme la entrega.

---

## 11. Manual de Configuración Web Local (Localhost / Portal Cautivo)

Tanto el **Gateway** como el **Nodo** incorporan un servidor web HTTP embebido (`WebServer` en puerto `80`), portal cautivo DNS y memoria no volátil (**NVS / Preferences**). Esto permite calibrar y reconfigurar ambos equipos en campo desde cualquier teléfono o laptop sin necesidad de conectarlos a un ordenador ni recompilar código.

---

### 11.1 Portal de Configuración del Gateway ESP32-S3

El Gateway puede gestionarse de dos formas:
1. **Modo Estación (STA):** Si está conectado a la red WiFi local, se ingresa con su IP asignada (ejemplo: `http://192.168.1.X`).
2. **Modo Punto de Acceso (AP):** Si no hay red o se requiere configurar desde cero en campo.

#### A. Activación y Conexión al Modo AP
* **Entrada por Botón Físico (GPIO 4):**
  1. Realizar una **doble pulsación rápida** (dos pulsos en menos de `800 ms`).
  2. La pantalla OLED mostrará: `=== MODO CONFIG === Pulse para entrar (5s restantes)`.
  3. Dentro de esos 5 segundos, dar **1 pulsación simple** para confirmar.
  4. El ESP32 guarda `ap_request = true` en NVS y se reinicia automáticamente en modo AP.
* **Credenciales de Conexión WiFi:**
  - **SSID:** `IoT-Gateway`
  - **Contraseña:** `12345678`
  - **IP de acceso:** `http://192.168.4.1` (o mediante portal cautivo: `http://gateway.lora`)
* **Comportamiento de LEDs y Pantalla:**
  - **LED Rojo (GPIO 2):** Se mantiene encendido fijo mientras no haya clientes; al conectar un teléfono o laptop parpadea cada `500 ms`.
  - **OLED SSD1306:** Muestra `=== MODO AP ===`, el SSID y la dirección IP.

#### B. Secciones del Panel Web del Gateway
* **Panel de Control (`/`):**
  - Muestra el estado en tiempo real (*Online/Offline*) de **Red**, **Broker MQTT** y **Radio LoRa**.
  - Tarjetas de estadísticas: Uptime, memoria libre (Heap), paquetes recibidos, errores CRC, RSSI WiFi y nodos activos.
* **Red (`Red`):**
  - Configura la red a la que se conectará el gateway como cliente STA (**SSID** y **Contraseña**).
* **LoRa / Nodos (`LoRa`):**
  - Muestra la frecuencia actual y el listado de nodos descubiertos en el aire.
  - Para cada nodo presenta: nivel de batería ($V$ y $\%$), calidad de aire, distancias (ultrasonido y TOF), obstáculo IR, $RSSI$, $SNR$ y número de secuencia. Incluye botón directo para autorizarlo o quitarlo de la whitelist.
* **Gestión de Nodos / Whitelist (`Nodos`):**
  - Permite agregar o remover IDs de nodos (máximo 16).
  - *Regla operativa:* Si la lista está vacía, se aceptan y publican todos los nodos. Si contiene IDs, sólo los autorizados publican en MQTT (los demás se leen solo localmente).
* **Configuración MQTT y Radio (`Configuración`):**
  - **Broker MQTT:** IP o dominio del servidor, puerto (1883), credenciales de autenticación y el identificador `gateway_id` (ej. `gateway_01`).
  - **Radio LoRa:** Frecuencia de operación en MHz (`410` a `525 MHz`).
* **Herramientas (`Herramientas`):**
  - Opciones de reinicio del dispositivo, restauración a valores de fábrica y botón para salir del modo AP.

#### C. Endpoints de la API REST del Gateway
| Método | Endpoint | Descripción |
|---|---|---|
| `GET` | `/api/status` | Métricas de sistema, uptime, conexiones y contadores de paquetes. |
| `GET` | `/api/nodes` | Arreglo JSON de nodos detectados y sus variables en tiempo real. |
| `GET` | `/api/config` | Configuración persistente actual (WiFi, MQTT, LoRa). |
| `POST` | `/api/config` | Guarda nuevos parámetros en memoria NVS. |
| `GET` | `/api/whitelist` | Lista de IDs de nodos autorizados. |
| `POST` | `/api/whitelist/add` | Agrega un `node_id` a la lista blanca. |
| `POST` | `/api/whitelist/remove` | Elimina un `node_id` de la lista blanca. |
| `POST` | `/api/reboot` | Reinicia el gateway en 1 segundo. |
| `POST` | `/api/reset` | Limpia la NVS a valores por defecto. |
| `POST` | `/api/ap_exit` | Desactiva el punto de acceso y vuelve a modo estación. |
| `POST` | `/api/ota` | Recibe un binario compilado (`.bin`) multipart y flashea el ESP32-S3 por WiFi. |

---

### 11.2 Portal de Configuración y Calibración del Nodo ESP32

En condiciones normales de funcionamiento el nodo mantiene su interfaz WiFi completamente apagada (`WIFI_OFF`) para optimizar la batería Li-ion 18650. Al solicitar el modo de configuración, levanta un punto de acceso sin interrumpir las mediciones ni los envíos LoRa.

#### A. Activación y Conexión al Modo AP
* **Entrada por Botón Físico (GPIO 4):**
  1. Realizar una **doble pulsación rápida** en el pulsador del nodo.
  2. Entra en ventana de confirmación de 5 segundos.
  3. Dar **1 pulsación simple** para confirmar la entrada a configuración.
  4. El nodo guarda `ap_request = true` en NVS y se reinicia en modo AP.
* **Credenciales de Conexión WiFi:**
  - **SSID:** `IoT-Node-Config`
  - **Contraseña:** `12345678`
  - **IP de acceso:** `http://192.168.4.1` (o mediante portal cautivo: `http://nodo.lora`)
* **Salida del Modo AP del Nodo:**
  - **Por botón físico:** Mantener presionado el botón (GPIO 4) durante **3 segundos** (pulsación larga).
  - **Por interfaz web:** Pulsar el botón **"Salir del Modo AP"** en la pestaña de Herramientas.

#### B. Secciones del Panel Web del Nodo
* **Panel de Control (`Panel`):**
  - Diagnóstico visual de **Radio LoRa**, **Sensores** (ej. 6/6 operativos) y estado del **Deep Sleep**.
  - Tarjetas rápidas con Uptime, Memoria Heap, Voltaje y porcentaje de carga (SOC).
* **Lectura de Sensores en Tiempo Real (`Sensores`):**
  - **Monitor de Batería INA219:** Gráfica de porcentaje con código de colores según el estado (verde, amarillo, naranja, rojo crítico), voltaje ($V$), corriente ($mA$), potencia ($mW$), capacidad restante/consumida ($mAh$), autonomía proyectada en minutos y energía en $mWh$.
  - **Variables Ambientales y Nivel:** Calidad de aire (MQ135 raw), ultrasonido HC-SR04 ($cm$), obstáculo IR (HW-201), láser TOF VL53L0X ($cm$) y satélites/coordenadas GPS (NEO-6M).
  - **Tabla de Salud:** Diagnóstico de respuesta por bus/GPIO de cada sensor (`OK` / `Error`) y si se encuentra activo.
* **Monitor de Radio LoRa (`LoRa`):**
  - Métricas en tiempo real: $RSSI$ ($dBm$), $SNR$ ($dB$), piso de ruido ambiental, paquetes transmitidos ($TX$) y recibidos ($RX$).
  - Barra de calidad de enlace (*Excelente*, *Buena*, *Regular*, *Débil*).
  - Configuración y ajuste de la frecuencia en MHz (`410` a `525 MHz`).
* **Configuración del Dispositivo (`Configuración`):**
  - **Identificación:** Modificación del `Node ID` (ej. `N1`, `N4`, hasta 15 caracteres).
  - **Envío de Datos:** Intervalo entre paquetes LoRa (`5000` a `3600000 ms`).
  - **Habilitación Selectiva de Sensores (Máscara de bits):** Interruptores individuales para activar o desactivar cualquiera de los 6 sensores en caliente.
  - **Deep Sleep:** Activar o desactivar el modo de reposo profundo entre transmisiones.
* **Herramientas (`Herramientas`):**
  - Botones de reinicio, restauración de parámetros de fábrica y salida del modo AP.

#### C. Endpoints de la API REST del Nodo
| Método | Endpoint | Descripción |
|---|---|---|
| `GET` | `/api/status` | Estado del nodo, uptime, ID, batería y sensores activos. |
| `GET` | `/api/sensors` | Lectura instantánea de los 6 sensores y arreglos de salud. |
| `GET` | `/api/lora_radio` | Parámetros de señal de radio ($RSSI$, $SNR$, ruido, conteos $TX/RX$). |
| `GET` | `/api/config` | Configuración guardada (ID, intervalo, frecuencia, deep sleep, máscara). |
| `POST` | `/api/config` | Aplica y persiste nueva configuración en la NVS. |
| `POST` | `/api/reboot` | Reinicia el microcontrolador ESP32. |
| `POST` | `/api/reset` | Restaura valores predeterminados de fábrica. |
| `POST` | `/api/exit_ap` | Apaga WiFi y regresa al ciclo LoRa de bajo consumo. |
| `POST` | `/api/ota` | Recibe un binario compilado (`.bin`) multipart y actualiza el firmware del nodo por WiFi. |

---

### 11.3 Guía Rápida de Operación en Campo

| Función | Gateway ESP32-S3 | Nodo ESP32 |
|---|---|---|
| **Entrar al modo web** | Doble clic en botón (GPIO 4) + 1 clic confirmación | Doble clic en botón (GPIO 4) + 1 clic confirmación |
| **Red WiFi generada** | `IoT-Gateway` | `IoT-Node-Config` |
| **Contraseña WiFi** | `12345678` | `12345678` |
| **Dirección URL / IP** | `http://192.168.4.1` (o IP local en modo STA) | `http://192.168.4.1` |
| **Salir del modo web** | Mantener pulsado botón (GPIO 4) por 3 segundos | Mantener pulsado botón (GPIO 4) por 3 segundos |
| **Ajustes principales** | WiFi local, Broker MQTT, ID Gateway, Whitelist de nodos | Node ID, Intervalo de envío, Máscara de sensores, Deep Sleep |
| **Frecuencia LoRa** | `433 MHz` (Rango: 410 - 525 MHz) | `433 MHz` (Rango: 410 - 525 MHz) |

---

### 11.4 Actualización Inalámbrica de Firmware (Web OTA y ArduinoOTA)

Una vez cargado este firmware por primera vez mediante cable USB, tanto el **Gateway ESP32-S3** como el **Nodo ESP32** pueden actualizarse de forma 100% inalámbrica por WiFi mediante dos métodos:

#### Método A: Desde el Navegador Web (`Herramientas -> Actualización OTA`)
1. En **Arduino IDE**, abre `gateway.ino` o `node.ino` y ve al menú **Programa -> Exportar binarios compilados** (*Sketch -> Export Compiled Binary*, o `Ctrl+Alt+S`).
2. Esto generará una carpeta `build/` junto al sketch con el archivo **`gateway.ino.bin`** (o **`node.ino.bin`**). *(Nota: sube únicamente el archivo `.ino.bin`, no el `.bootloader.bin` ni `.merged.bin`)*.
3. Abre en el navegador la IP del dispositivo (ej. `http://192.168.100.47` en modo STA o `http://192.168.4.1` en modo AP) y entra a la pestaña **Herramientas**.
4. En la tarjeta **"Actualización de Firmware Inalámbrica (OTA)"**, selecciona el archivo `.bin` y haz clic en **"Subir y Actualizar Firmware"**.
5. La barra de progreso mostrará el avance de `0%` a `100%`, escribirá la nueva imagen en la partición OTA de la memoria Flash (`<Update.h>`) y reiniciará el ESP32 automáticamente con el nuevo firmware.

#### Método B: Directo desde Arduino IDE por Puerto de Red (`ArduinoOTA`)
1. Asegúrate de que tu PC esté en la misma red WiFi que el Gateway (ej. `192.168.100.47`) o conectada al AP del Nodo (`IoT-Node-Config`).
2. En **Arduino IDE**, ve a **Herramientas -> Puerto**: aparecerá bajo *Puertos de red* el dispositivo **`gateway_01 at 192.168.100.47`** (o **`N4 at 192.168.4.1`**).
3. Selecciónalo y pulsa el botón normal **Subir (Upload)** sin conectar ningún cable USB.

---

## 12. Flujo de datos completo

```
1. El nodo lee INA219, MQ135, HC-SR04, HW-201, VL53L0X y GPS.
2. report_service construye el payload compacto (P, TS, SF, AQ, U, TOF, GPS...).
3. Se calcula CRC-8 sobre el mensaje y se agrega ,CRC.
4. lora_send_with_retries transmite por LoRa P2P 433 MHz (max. 255 bytes).
5. El gateway recibe, lee RSSI/SNR y valida el CRC.
6. Si el CRC es valido, parser_service convierte a JSON y agrega metadatos.
7. mqtt_service publica en lora/{gateway_id}/{node_id}/telemetry.
8. El gateway responde al nodo por LoRa con un ACK.
9. El backend Fastify recibe el mensaje, calcula el llenado y guarda historial.
10. La web/mobile recibe la actualizacion por WebSocket.
```

---

## 13. Diagramas de Secuencia y Máquinas de Estados

### 13.1 Secuencia de Comunicación Bidireccional (Nodo - Gateway - Broker)

```mermaid
sequenceDiagram
    autonumber
    participant S as Sensores (I2C/ADC/UART)
    participant N as Nodo ESP32
    participant G as Gateway ESP32-S3
    participant M as Broker Mosquitto (MQTT)
    participant B as Backend / Web App

    Note over N,S: Muestreo periódico (30s + Jitter 0..3s)
    N->>S: sensor_read_all()
    S-->>N: Distancias, Calidad Aire, GPS, Batería
    N->>N: Ensamblar Payload compacto + Calcular CRC-8
    
    rect rgb(235, 245, 255)
    Note over N,G: Enlace LoRa P2P (433 MHz, SF7, BW125kHz)
    N->>G: LoRa TX: {node_id},{payload},CRC{crc8}
    G->>G: Validar CRC-8 & Filtrar por Whitelist
    G-->>N: LoRa TX (ACK): {node_id}|ack|1
    end

    alt CRC OK y Nodo Autorizado
        G->>G: parser_compact_to_json() + Inyectar RSSI/SNR/Timestamp
        G->>M: MQTT Publish: lora/{gw_id}/{node_id}/telemetry
        M->>B: Reenvío a suscriptores Fastify / WebSocket
        B-->>B: Cálculo de % llenado, alertas y guardado DB
    else CRC Inválido
        G->>G: Descartar paquete & Incrementar router_crc_errors
    end

    opt Comando Downlink desde la Plataforma
        B->>M: Publish: lora/{gw_id}/{node_id}/command {"cmd":"ping"}
        M->>G: MQTT RX Callback
        G->>N: LoRa TX: {node_id}|command|{"cmd":"ping"}
        N->>G: LoRa TX: {node_id},ACK0,CRC{crc8}
        G->>M: MQTT Publish: lora/{gw_id}/{node_id}/ack {"ack":0}
    end
```

### 13.2 Máquina de Estados del Botón de Configuración (GPIO 4)

Tanto el Nodo como el Gateway implementan esta máquina de estados con filtro debounce de 30 ms para conmutar al portal web:

```mermaid
stateDiagram-v2
    [*] --> MODO_NORMAL: Arranque (ap_request == false)
    
    MODO_NORMAL --> PULSO_1: 1ra pulsación (flanco de bajada)
    PULSO_1 --> ESPERANDO_2: Soltar botón antes de 800 ms
    PULSO_1 --> MODO_NORMAL: Timeout > 800 ms sin soltar
    
    ESPERANDO_2 --> DOBLE_PULSACION: 2da pulsación dentro de 1500 ms
    ESPERANDO_2 --> MODO_NORMAL: Timeout > 1500 ms
    
    DOBLE_PULSACION --> MODO_CONFIRMACION: Ventana de 5 segundos
    
    MODO_CONFIRMACION --> REINICIO_AP: 1 pulsación corta (< 3s)
    MODO_CONFIRMACION --> MODO_NORMAL: Timeout 5s o Pulsación Larga (3s)
    
    REINICIO_AP --> MODO_AP: Guardar ap_request=true en NVS & ESP.restart()
    
    MODO_AP --> MODO_NORMAL: Pulsación larga (3s) o Web /api/exit_ap
```

### 13.3 Máquina de Estados de Conectividad del Gateway

```mermaid
stateDiagram-v2
    [*] --> INICIO_RED
    INICIO_RED --> MODO_AP: ap_request == true
    INICIO_RED --> CONECTANDO_WIFI: ap_request == false (STA)
    
    CONECTANDO_WIFI --> WIFI_OK: Conexión exitosa (< 15s)
    CONECTANDO_WIFI --> ERROR_RED: Timeout / Falla (LED Rojo ON)
    ERROR_RED --> CONECTANDO_WIFI: Reintento cada 5s
    
    WIFI_OK --> CONECTANDO_MQTT: LED Rojo OFF
    CONECTANDO_MQTT --> MQTT_ONLINE: Conectado con LWT (QoS 1)
    CONECTANDO_MQTT --> CONECTANDO_SIN_LWT: Falla LWT
    CONECTANDO_SIN_LWT --> MQTT_ONLINE: Conectado
    CONECTANDO_SIN_LWT --> REINTENTO_MQTT: Error rc != 0
    REINTENTO_MQTT --> CONECTANDO_MQTT: Reintento cada 5s
    
    MQTT_ONLINE --> MQTT_ONLINE: mqtt_loop() + Publicación de Telemetría
    MQTT_ONLINE --> CONECTANDO_MQTT: Desconexión de socket
    
    state WATCHDOG_LORA {
        [*] --> CHEQUEO_SPI: Cada 3000 ms
        CHEQUEO_SPI --> LORA_SALUDABLE: RegVersion=0x12 y SF/CRC OK
        CHEQUEO_SPI --> LORA_FALLO: Modulo no responde o reseteado
        LORA_FALLO --> LORA_RECUPERADO: Reiniciar bus SPI + LoRa.begin() + receive()
    }
```

---

## 14. Fundamentos Matemáticos, Telecomunicaciones y Fusión Sensorial

### 14.1 Estimación Avanzada de Batería: Fusión OCV + Coulomb Counting

La autonomía de una celda de Li-ion 18650 ($1600\text{ mAh}$, nominal $3.7\text{ V}$, corte $3.0\text{ V}$, carga plena $4.2\text{ V}$) no puede estimarse con precisión solo por voltaje debido a la zona plana de descarga ($3.6\text{ V} - 3.85\text{ V}$) y a la caída por resistencia interna ($I \cdot R_{\text{int}}$) durante transmisiones de radio.

El firmware aplica una fusión sensorial adaptativa:

1. **Voltaje de Circuito Abierto ($SOC_{\text{volt}}$)**:  
   Interpolación lineal a trozos (*piecewise linear interpolation*) entre 20 pares empíricos de tensión-capacidad medidos a $0.1\text{C}$:
   $$SOC_{\text{volt}}(V) = SOC_{i} + \frac{V_i - V}{V_i - V_{i+1}} \cdot (SOC_{i+1} - SOC_{i})$$

2. **Conteo de Culombios ($SOC_{\text{cl}}$)**:  
   Integración discreta de corriente mediante el convertidor sigma-delta del INA219:
   $$\Delta Q = \int_{t_0}^{t_1} |I(t)|\,dt \approx \sum |I_k| \cdot \Delta t_k \quad (\text{en mAh})$$
   $$SOC_{\text{cl}} = \frac{C_{\text{nominal}} - Q_{\text{consumido}}}{C_{\text{nominal}}} \cdot 100\%$$

3. **Ponderación Adaptativa ($SOC_{\text{blend}}$)**:  
   El factor de ponderación $\alpha$ varía según el régimen de corriente medido ($I_{\text{mA}}$):
   $$SOC = \alpha \cdot SOC_{\text{volt}} + (1 - \alpha) \cdot SOC_{\text{cl}}$$
   
   $$\alpha = \begin{cases} 
   0.85 & \text{si } I < 5\text{ mA (Reposo: OCV muy preciso)} \\
   0.50 & \text{si } 5\text{ mA} \le I \le 500\text{ mA (Operación normal)} \\
   0.20 & \text{si } I > 500\text{ mA (Transmisión RF: la caída óhmica falsea el OCV)}
   \end{cases}$$

### 14.2 Perfil Óptico de Largo Alcance del Láser VL53L0X

El sensor Time-of-Flight emite pulsos de fotones VCSEL a $940\text{ nm}$. El agua, los residuos húmedos y las superficies orgánicas absorben la mayor parte del espectro infrarrojo cercano. Con los valores de fábrica ($0.25\text{ MCPS}$, budget de $33\text{ ms}$), el sensor reporta código `8190` (sin objetivo) a más de $80\text{ cm}$.

Para resolverlo, el firmware del nodo configura:
* `setSignalRateLimit(0.1f)`: Reduce el umbral de retorno de señal al mínimo aceptable ($0.1\text{ MCPS}$ - Mega Conteos Por Segundo).
* `setMeasurementTimingBudget(200000)`: Aumenta la ventana de integración a $200\text{ ms}$, permitiendo recolectar fotones débiles reflejados por líquidos.
* `startContinuous()`: Modo continuo *back-to-back* evitando bloqueos entre disparos periódicos.

### 14.3 Presupuesto de Enlace y Parámetros de Radio LoRa

* **Sensibilidad del Receptor ($S$)**:
  $$S = -174 + 10\log_{10}(BW) + NF + SNR_{\text{límite}}$$
  Para $BW = 125\text{ kHz}$ ($10\log_{10}(125000) \approx 51\text{ dB}$), Factor de Ruido típico $NF \approx 6\text{ dB}$, y límite de desmodulación de $SF7$ ($SNR_{\text{mín}} = -7.5\text{ dB}$):
  $$S = -174 + 51 + 6 - 7.5 = \mathbf{-124.5\text{ dBm}}$$

* **Tiempo en el Aire (Time on Air - ToA)**:  
  Con un preámbulo de 8 símbolos, payload de 145 bytes, $SF7$, $BW = 125\text{ kHz}$ y $CR = 4/5$:
  - Duración de un símbolo: $T_s = \frac{2^{SF}}{BW} = \frac{128}{125000} = 1.024\text{ ms}$.
  - Duración total en el aire: **~$280\text{ ms}$**.

* **Ciclo de Trabajo (Duty Cycle)**:  
  A un intervalo de transmisión de $30\text{ s}$ ($30000\text{ ms}$):
  $$\text{Duty Cycle} = \frac{280\text{ ms}}{30000\text{ ms}} \times 100\% \approx \mathbf{0.93\%}$$
  Cumple estrictamente con el límite del $1\%$ establecido por las regulaciones internacionales para bandas ISM libres.

* **Cálculo de Ruido de Fondo (Noise Floor)**:  
  El firmware obtiene la potencia de ruido del canal leyendo el registro interno del receptor SX1278 (`0x1A`):
  $$P_{\text{ruido}} = -164 + \text{registro\_SPI}\quad [\text{dBm}]$$

---

## 15. Mapa de Almacenamiento Persistente en Memoria Flash (NVS)

El sistema utiliza la biblioteca `Preferences` de ESP-IDF mapeada sobre la partición NVS:

### Espacio `"node"` (Nodo Sensor)
| Clave NVS | Tipo | Por defecto | Descripción |
|---|---|---|---|
| `n_id` | String (15 car.) | `"N4"` | Identificador único del nodo en la red LoRa. |
| `s_int` | `int` (32 bits) | `30000` | Intervalo de transmisión en milisegundos ($5000 - 3600000$). |
| `l_freq` | `int` (32 bits) | `433` | Frecuencia central LoRa en MHz ($410 - 525$). |
| `d_sleep` | `int` (32 bits) | `0` | Modo Deep Sleep habilitado (`1`) o deshabilitado (`0`). |
| `s_mask` | `uint8` (byte) | `0x3F` (63) | Máscara binaria de sensores (bit 0: INA, 1: MQ, 2: Ultra, 3: IR, 4: TOF, 5: GPS). |
| `ap_request` | `bool` | `false` | Bandera de activación del portal web AP tras reiniciar. |

### Espacio `"gw"` (Gateway Concentrador)
| Clave NVS | Tipo | Por defecto | Descripción |
|---|---|---|---|
| `w_ssid` | String (64 car.) | `"LIZBETH_CASA 2.4"` | SSID de la red WiFi cliente (STA). |
| `w_pass` | String (64 car.) | Contraseña | Clave WPA/WPA2 de la red WiFi. |
| `m_srv` | String (64 car.) | `"179.197.88.129"` | Dirección IP o dominio del broker MQTT. |
| `m_port` | `int` (32 bits) | `1883` | Puerto del servicio MQTT. |
| `m_usr` | String (32 car.) | `"iotuser"` | Usuario de autenticación MQTT. |
| `m_psw` | String (32 car.) | `"130798"` | Contraseña de autenticación MQTT. |
| `g_id` | String (32 car.) | `"gateway_01"` | ID único del gateway (segmento raíz del topic). |
| `l_freq` | `int` (32 bits) | `433` | Frecuencia de escucha LoRa en MHz. |
| `ap_request` | `bool` | `false` | Bandera de inicio en modo punto de acceso. |

### Espacio `"nodes"` (Whitelist del Gateway)
| Clave NVS | Tipo | Por defecto | Descripción |
|---|---|---|---|
| `count` | `int` (32 bits) | `0` | Cantidad de nodos registrados en la whitelist (máx. 16). |
| `n0` .. `n15` | String (15 car.) | `""` | ID de cada nodo autorizado para publicar en MQTT. |

---

## 16. Guía de Configuración del Entorno Arduino IDE

Para compilar y cargar el firmware sin advertencias ni fallos de enlace, se deben respetar los siguientes parámetros del compilador de Espressif:

### 16.1 Parámetros de Placa en Arduino IDE
* **Gestor de Tarjetas:** `esp32` by Espressif Systems (versión recomendada: `2.0.14` o superior `3.x`).
* **Placa seleccionada:** `ESP32S3 Dev Module` para el gateway y `ESP32 Dev Module` para el nodo clasico con el pinout actual.
* **Ajustes de Herramientas:**
  - **USB CDC On Boot:** `Enabled` *(Crucial en ESP32-S3 para no perder la salida por Serial)*.
  - **Flash Size:** `4MB` (o el tamaño de la placa utilizada: `8MB` / `16MB`).
  - **Partition Scheme:** `Default 4MB with spiffs (1.2MB APP/1.5MB SPIFFS)` o `Minimal SPIFFS (1.9MB APP with OTA/190KB SPIFFS)` *(Importante: debe ser un esquema **con OTA** para que funcione la actualización inalámbrica)*.
  - **PSRAM:** `OPI PSRAM` (si el módulo dispone de memoria externa) o `Disabled`.
  - **Upload Speed:** `921600` (o `115200` en cables de baja calidad).

### 16.2 Librerías Obligatorias y Versiones Probadas
Instalar desde el Gestor de Bibliotecas de Arduino IDE:
1. **`LoRa` by Sandeep Mistry** (`v0.8.0`): Capa física SX1278 CSS P2P.
2. **`PubSubClient` by Nick O'Leary** (`v2.8.0`): Cliente MQTT (*Nota: el buffer se reconfigura en código a 1024 bytes mediante `setBufferSize()`*).
3. **`Adafruit SSD1306`** (`v2.5.7`) y **`Adafruit GFX Library`**: Controlador de pantalla OLED.
4. **`Adafruit INA219`** (`v1.2.1`): Monitor I2C de corriente/voltaje.
5. **`VL53L0X` by Pololu** (`v1.3.1`): Driver del telémetro láser Time-of-Flight.
6. **`TinyGPSPlus` by Mikal Hart** (`v1.0.3`): Parser de tramas NMEA del receptor GPS NEO-6M.

---

## 17. Solucion de problemas

| Sintoma | Causa probable | Solucion |
|---------|----------------|----------|
| El gateway recibe pero no hay datos en MQTT | Buffer MQTT de 512 bytes | Usar `MQTT_BUFFER_SIZE 1024` y revisar el serial para `MQTT publish FALLO` |
| `rc=-2` al conectar MQTT | Broker inaccesible o credenciales | Verificar IP/puerto/usuario/clave; el broker debe permitir el cliente |
| No llega nada al gateway | Nodo y gateway con frecuencia/sync distintos | Igualar 433 MHz, SF7, BW125, CR4/5 y sync `0x12` |
| Paquetes descartados con `CRC ERROR` | Ruido, payload truncado o CRC mal calculado | Revisar alimentacion/antena; el gateway descarta CRC invalido por defecto |
| RSSI/SNR en 0 | Se leyo antes de consumir el payload | Leer `packetRssi()`/`packetSnr()` despues de `read()` (ya implementado) |
| El nodo no recibe comandos | Radio quedo en standby/idle | El driver vuelve a `LoRa.receive()` tras TX y tras medir ruido |
| Payload mayor a 255 bytes | Demasiados campos/Campos muy largos | Reducir precision o campos; el firmware rechaza el envio |
| Dos dispositivos con el mismo `gateway_id` | Topics y LWT en conflicto | Usar IDs unicos |

---

## 18. Notas importantes

- **GPIO 15 es pin strapping**: no usar para XSHUT del VL53L0X. Se usa GPIO 13.
- **Pull-ups I2C**: 4.7k entre SDA/SCL y 3.3 V.
- **Lecturas de sensores**: se cachean 1 s para no bloquear el `loop()` con el
  HC-SR04. El LED rojo de tanque lleno usa el ultrasonido y, si no hay lectura,
  cae al VL53L0X.
- **GPS**: solo se reporta un fix con menos de 15 s de antiguedad; si no llegan
  bytes NMEA durante 60 s, el nodo reinicia `Serial2` automaticamente.
- **Prioridad del nivel**: el **ultrasonido (HC-SR04) es la fuente principal** y
  el VL53L0X queda como respaldo. El laser de 940 nm se refleja mal en el agua,
  por eso el driver usa perfil de largo alcance (limite de senal 0.1 MCPS y
  presupuesto de 200 ms). Aun asi, el alcance real sobre agua ronda 1-1.5 m.
  Si el sensor queda mas lejos, o si hay tapa/vidrio frente al lente, la lectura
  puede ser 8190 (sin objetivo) o una distancia fija equivocada.
- **Niveles 5 V**: el ECHO del HC-SR04 y el AOUT del MQ135 pueden superar 3.3 V.
  Usar divisor de tension o level shifter antes de entrar al ESP32.
- **Buses SPI separados**: el nodo usa VSPI (18/19/23/5) y el gateway HSPI
  (12/13/11/10). No comparten bus.
- **IDs unicos**: `gateway_01` para hardware y `gateway_02` para el simulador
  pueden coexistir en el mismo broker.
- **Frecuencia**: 433 MHz por defecto. Verificar la normativa local.
- **Intervalo de envio**: configurable por web, comando MQTT o
  `SEND_INTERVAL` (5000-3600000 ms).
- **Sin cifrado**: LoRa P2P aqui no cifra el contenido; el CRC-8 solo detecta
  errores. No enviar datos sensibles por este enlace.

## 19. Revision del firmware y pruebas de regresion

Ver [REVISION_FIRMWARE.md](REVISION_FIRMWARE.md) para el detalle técnico de todos los errores corregidos y mejoras de robustez introducidas.
La arquitectura modular actual y el modelo de control de órdenes se encuentran documentados en [ARQUITECTURA_FIRMWARE.md](ARQUITECTURA_FIRMWARE.md).

Las pruebas de logica se ejecutan desde la raiz del repositorio con PowerShell:

```powershell
./firmware/tests/host/run.ps1
```

Requieren `g++` con C++17 y ArduinoJson 7.x instalado en la carpeta de librerias
de Arduino. Se puede indicar otra ubicacion con `-ArduinoJsonPath <ruta>/src`.
Estas pruebas compilan los servicios y drivers reales usando adaptadores de
hardware; los ejecutables se guardan en `firmware/build/host-tests`.

## 20. Mejoras de Confiabilidad y Operación Continua (Noviembre 2026)

Se incorporaron mejoras esenciales para operación desatendida y monitoreo industrial:

1. **Filtro de Tramas Atrasadas (`node_registry.cpp`)**:
   - *Problema previo*: Tramas LoRa desfasadas, duplicadas o de sesiones anteriores actualizaban `last_seen_ms`, manteniendo a un nodo desconectado artificialmente marcado como `online`.
   - *Funcionamiento*: El tiempo de conexión y las métricas solo se renuevan cuando la trama es secuencialmente aceptada (`eco::newer_sequence`) o corresponde a un reinicio legítimo. Tramas fuera de orden se descartan sin renovar el estado de actividad del nodo.

2. **Protección y Backoff en Cola MQTT (`mqtt_outbox.cpp`)**:
   - *Problema previo*: Si un paquete fallaba en `mqtt_publish()`, se reintentaba agresivamente en cada ciclo sin pausa y sin límite, bloqueando indefinidamente el resto de la cola FIFO.
   - *Funcionamiento*: Se incorporó un límite de 3 intentos (`kMaxAttempts = 3`) y un tiempo de espera (*backoff*) de 500 ms tras fallo (`kRetryBackoffMs`). Paquetes corruptos o rechazados reiteradamente se descartan automáticamente para mantener el flujo de mensajes.

3. **Validación Estricta de Cookies de Sesión (`web_service.cpp`)**:
   - *Problema previo*: La sesión web aceptaba coincidencias parciales de subcadenas en la cabecera `Cookie`.
   - *Funcionamiento*: La función `cookie_matches_gw_token()` aísla de forma exacta la clave `gw_token=`, verificando delimitadores `;` y comparando el token completo de forma segura.

4. **Causas Explícitas en Errores de Comandos (`command_dispatcher.cpp`, `router_service.cpp`, `web_service.cpp`)**:
   - *Problema previo*: Fallos en órdenes downlink devolvían mensajes genéricos sin indicar la causa.
   - *Funcionamiento*: Respuestas HTTP (400, 403, 409) y publicaciones MQTT (`lora/<gw>/<nodo>/ack`) incluyen ahora el campo `"error"` y `"reason"` con la causa exacta (`"unregistered_node"`, `"node_busy"`, `"command_queue_full"`, `"ack_timeout"`, `"ttl_expired"`, `"node_revoked"`).

5. **Supervisión de Hardware y Analítica en Consola Web**:
   - *Hardware WDT*: Watchdog Timer por hardware de 30 segundos en Gateway y Nodo (`esp_task_wdt`) para recuperación automática ante bloqueos de buses SPI/I2C.
   - *Reloj NTP en Vivo*: Sincronización horaria UTC visualizada en la barra superior de la consola web.
   - *Telemetría de Potencia Concentrador*: Lectura no bloqueante del consumo eléctrico DC del Gateway vía I2C con sensor INA219.
   - *Exportación CSV*: Botón de descarga directa en el navegador de telemetría consolidada de todos los nodos en formato `.csv` sin consumir memoria heap en el ESP32.
