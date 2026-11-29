# Lógica de funcionamiento: TOF → LEDs de nivel

Documentación del firmware del nodo. Describe cómo el sensor **VL53L0X (TOF)** controla los LEDs indicadores de llenado del contenedor.

> Contenedor: **1 m de altura**. Sensor montado en la tapa, mirando hacia el fondo.
> Vacío ≈ `1000 mm`; lleno = `≤100 mm` (10 cm).

---

## 1. Resumen de la lógica final

| Distancia medida por el TOF | LED encendido | Significado |
|---|---|---|
| `≤ 10.0 cm` (incluye `0 mm`) | **Rojo** (GPIO 25) | **Lleno / obstáculo cerca** |
| `> 10.0 cm` | **Verde** (GPIO 2) | **Vacío / sin obstáculo** |
| Sin lectura válida persistente | **Rojo intermitente** | Fallo del sensor (nunca verde) |
| LoRa conectado/transmitiendo | **Azul** (GPIO 15) | Indicador de radio, no de nivel |

La respuesta es **inmediata**: no hay histéresis, mediana ni debounce. En cuanto llega una lectura nueva, el LED cambia en ese mismo ciclo.

El dashboard ya **no calcula el llenado por su cuenta**: el nodo calcula el mismo porcentaje con la señal del LED, lo envía como `FL` y el backend lo publica como `fill_pct`. Así `100%` en pantalla equivale a **LED rojo** y `Sin lectura` equivale a **rojo intermitente**.

---

## 2. Hardware y pines

| Elemento | Valor |
|---|---|
| Sensor | **VL53L0X** (no VL53L1X) |
| Librería | `VL53L0X.h` |
| Dirección I2C | `0x29` |
| SDA | GPIO 21 |
| SCL | GPIO 22 |
| XSHUT | GPIO 13 |
| LED rojo | GPIO 25 |
| LED verde | GPIO 2 (comparte LED azul integrado de la placa) |
| LED azul | GPIO 15 |

### Nivel eléctrico de los LEDs

En `firmware/node/config.h`:

```c
#define LED_ACTIVE_HIGH 1   // HIGH enciende (montaje actual)
```

- `LED_ON = HIGH`, `LED_OFF = LOW`.
- Si el cableado se cambiara a lógica invertida, cambiar a `LED_ACTIVE_HIGH 0` y recompilar.

---

## 3. Flujo de la señal

```
VL53L0X (I2C 0x29)
        │  lectura cruda en mm
        ▼
tof_read()            → valida timeout, 8190/8191 y rango 30..2000 mm
        │
        ├─ crudo < 30 mm → tof_is_too_close() → se usa el crudo real (p. ej. 9 mm)
        │
        ▼
tof_corrected_mm()    → aplica offset NVS SOLO si crudo > 100 mm
        │
        ▼
tof_filtered_mm()     → lectura directa; conserva la última válida 1,5 s ante timeout
        │
        ▼
sensor_level_distance_mm()  → ÚNICA fuente de nivel (solo TOF)
        │
        ├─► node_led_update()      → rojo si ≤100 mm, verde si >100 mm, parpadeo si 0 mm
        │
        └─► sensor_fill_percent()  → FL 0..100 (o -1 sin lectura) para LoRa/dashboard
```

### 3.1. Lectura del sensor

`firmware/node/src/drivers/tof_driver.cpp`

- Modo continuo `startContinuous()`, presupuesto de medición de **200 ms**.
- `setSignalRateLimit(0.1)` para detectar el fondo sobre agua.
- Se descartan:
  - `timeout` aislado,
  - `8190/8191` (sin objetivo),
  - crudos fuera de `TOF_MIN_MM=30` … `TOF_MAX_MM=2000`.
- `tof_is_too_close()` acepta crudos de **1..29 mm** aunque haya timeout: un objeto pegado al sensor debe marcar **rojo siempre**, nunca verde.
- El valor reportado se **redondea a cm enteros** (`9 mm` → `TOF1`, `100 mm` → `TOF10`). El `%` exacto viaja en `FL`, así que nunca aparece `TOF0` con el LED rojo.

### 3.2. Offset y calibración

`firmware/node/src/services/sensor_service.cpp`

```
distancia_usada = crudo - offset_NVS
```

Regla de seguridad: **si el crudo es `≤100 mm`, el offset NO se aplica**. Así una lectura de 10 cm nunca puede volverse verde por un offset negativo.

Si `crudo > 100 mm` y el resultado corregido es `≤0`, se reporta `1 mm` (rojo), nunca `0` (sin lectura).

### 3.3. Timeout

`TOF_INVALID_TIMEOUT_MS = 1500`

- Un timeout o lectura inválida aislada se ignora: se mantiene la última distancia válida.
- Si falla de forma persistente más de **1,5 s**, se reporta `0 mm` → LED rojo intermitente a 500 ms.

---

## 4. Decisión del LED

`firmware/node/src/drivers/led_driver.cpp`

```c
if (distance_mm == 0) {
  parpadeo_rojo();
} else if (distance_mm <= FULL_THRESHOLD_MM) {  // 100 mm
  rojo_fijo();     // lleno
} else {
  verde_fijo();    // vacío
}
```

El LED azul es independiente: lo controla el estado LoRa (`node_led_lora_on/off/blink`).

---

## 5. Solo TOF por ahora

- `firmware/node/config.h`: `ULTRASONIC_ENABLE 0`, `IR_ENABLE 0`.
- `sensor_set_mask()` fuerza los bits de HC-SR04 (2) e IR (3) a `OFF`.
- `sensor_level_distance_mm()` **ya no tiene fallback a ultrasonido**.
- En el portal, esos dos interruptores aparecen deshabilitados como “forzado OFF”.
- Batería, MQ-135 y GPS siguen reportando telemetría, pero **no intervienen en el LED**.

---

## 6. Portal web

SSID del AP del nodo: `IoT-Node-Config` → `http://192.168.4.1`
Login: `admin` / `130798`

La tarjeta **Calibracion del Sensor Laser ToF (VL53L0X)**, dentro de *Sensores*, muestra:

- Última lectura cruda (cm, 1 decimal).
- Distancia filtrada usada por los LEDs (cm, 1 decimal).
- Offset guardado (cm, 1 decimal).
- Umbral único: `10.0 cm`.
- Indicador de nivel en la tarjeta **Laser ToF**: `LLENO (rojo)`, `VACIO (verde)` o `SIN LECTURA`.

### Calibrar

1. Colocar un objeto/pared a **10 cm** del sensor.
2. Pulsar **Calibrar aquí**.
3. El firmware toma la mediana de 3 lecturas y guarda:

   ```
   offset = mediana - 100 mm
   ```

4. El offset se guarda en NVS con la clave `t_offset`.

También hay offset manual (se escribe en cm y se convierte a mm para NVS) y el botón **Quitar calibración** (offset = 0).

> El HTML embebido se regenera con:
> `node firmware\scripts\generate-web.cjs`

---

## 7. Reporte LoRa y gateway

El payload del nodo incluye:

```
...,TOF%d,IR%d,FL%d,...
```

- `TOF`: distancia en **cm enteros redondeada** (`9 mm → 1`) o `-1` sin lectura.
- `FL`: `fill_pct` calculado con la misma señal del LED: `0..100` o `-1` sin lectura.
- `CRC` sigue siendo el último campo (no se tocó).

El gateway parsea `TOF → tof_cm` y `FL → fill_pct` (`firmware/gateway/src/services/parser_service.cpp`). El backend persiste/emite `fill_pct` y el dashboard lo consume primero; la fórmula local solo es fallback para reportes antiguos.

### 7.1. Contrato único de llenado

| Capa | Valor |
|---|---|
| Firmware | `NIVEL_ALTURA_MM=1000`, `NIVEL_LLENO_MM=100`, `FULL_THRESHOLD_MM=100` |
| Fórmula | `fill = (1000 - distancia_mm) / (1000 - 100) * 100`, truncada; `distancia ≤ 100 mm → 100`, `≥ 1000 mm → 0` |
| Sin lectura | `FL=-1` y `TOF=-1` → dashboard “Sin lectura” + `Warning` |
| Lleno | `FL=100` → LED rojo fijo + `Warning` en backend |
| Vacío | `FL=0` → LED verde fijo |
| Backend | `backend/src/config/thresholds.ts` (misma fórmula, usada como fallback) |
| Dashboard | `web_app/src/config/container.ts` + `getFillPercentage()` (sin `localStorage`) |

> En el VPS, tras el despliegue, **N4** debe estar en la **whitelist del portal del gateway**; si no, el gateway almacena el paquete pero no publica MQTT y el watchdog lo ve Offline en ~70–75 s.

---

## 8. Serial de depuración

Ejemplos de líneas esperadas:

```
VL53L0X OK (largo alcance, 200 ms)
[LED] distancia=1.0 cm (umbral 10.0 cm) -> ROJO (lleno/cerca)
  Crudo: 0.9 cm  estado: 0  timeout: NO
```

Si se acerca un objeto a 9 mm:

```
[LED] distancia=1.0 cm (umbral 10.0 cm) -> ROJO (lleno/cerca)
```

Si el sensor está desactivado:

```
VL53L0X: DESACTIVADO (no se lee)
```

---

## 9. Archivos relacionados

| Archivo | Función |
|---|---|
| `firmware/node/config.h` | Pines, umbral `FULL_THRESHOLD_MM`, timeout, `LED_ACTIVE_HIGH`, flags de sensores |
| `firmware/node/src/drivers/tof_driver.cpp/.h` | Lectura I2C, detección de “demasiado cerca”, debug |
| `firmware/node/src/services/sensor_service.cpp/.h` | Offset, lectura directa, `sensor_level_distance_mm()` |
| `firmware/node/src/drivers/led_driver.cpp/.h` | Máquina de estados de los LEDs |
| `firmware/node/src/app/node_app.cpp` | Orden de init, máscara de sensores, llamada a `node_led_update()` |
| `firmware/node/src/services/node_config_service.cpp/.h` | NVS `t_offset`, `/api/config`, `/api/sensors` |
| `firmware/node/web/index.html` | Portal de calibración e indicador de nivel |
| `firmware/node/src/web/index_html.h` | HTML embebido generado |
| `firmware/gateway/src/services/parser_service.cpp` | Parseo de `TOF` → `tof_cm` y `FL` → `fill_pct` |
| `backend/src/config/thresholds.ts` | Umbrales/fórmula del backend y normalización de `FL` |
| `web_app/src/config/container.ts` | Umbrales del dashboard (sin calibración por navegador) |
| `web_app/src/utils/fillCalculator.ts` | `getFillPercentage()`: `fill_pct` first, fallback con la misma fórmula |
| `.github/workflows/deploy.yml` | Deploy automático apuntando a `/opt/ecolora` |

---

## 10. Compilación y grabado

```powershell
# Compilar nodo
powershell -NoProfile -ExecutionPolicy Bypass -File firmware\scripts\build.ps1 -Target node

# Tests host
powershell -NoProfile -ExecutionPolicy Bypass -File firmware\tests\host\run.ps1
```

Binario a grabar: `firmware/build/node/node.ino.bin`.

> Los binarios en `firmware/node/build/` y `firmware/gateway/build/` son viejos; usar el de `firmware/build/node/`.

> Si el hardware ya tenía guardado `N3` en NVS, regrabar con `NODE_ID "N4"` **no basta**: el portal carga `n_id` de NVS antes que el valor de `config.h`. Después de grabar, entra al portal del nodo y confirma **Identificador del Nodo = N4** (o usa *Restablecer* y vuelve a configurar WiFi/LoRa). Si no, seguirá reportando como `N3`.

---

## 11. Resolución de problemas rápida

| Síntoma | Causa / acción |
|---|---|
| Cerca enciende verde, lejos rojo | Nivel eléctrico invertido → `LED_ACTIVE_HIGH` al revés (0 ↔ 1) y regrabar |
| `TOF1`/`FL100` en verde | Falta el firmware con `sensor_fill_percent()` y el umbral de 100 mm → regrabar nodo |
| 10 cm en verde | Offset negativo aplicado al crudo → ya está bloqueado; regrabar |
| Rojo intermitente | Timeout >1,5 s: revisar 3,3 V, GND, SDA/SCL, XSHUT y resistencias pull-up |
| Portal no muestra `LLENO` | Revisar `/api/sensors` → `fill_pct`, `tof_cm` y `tof_enabled` |
| Dashboard dice 100% pero LED verde | Falta firmware nuevo con `FL`, o se usa caché/frontend viejo: limpiar caché y regrabar nodo+gateway |
| Dashboard dice “Sin lectura” con LED rojo fijo | Revisar que `FL` no sea `-1` en MQTT; regrabar nodo |
| N4 se conecta/desconecta | Whitelist de N4 en el portal del gateway y telemetría cada ~30 s; revisar `lora/gateway_01/N4/telemetry` |
| Sensor no detectado | Serial debe mostrar `VL53L0X OK`; si dice “ID incorrecto”, el módulo no es L0X |
