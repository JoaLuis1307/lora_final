# Administración de nodos y organización del firmware

Esta es la referencia de la arquitectura actual. Las placas son gateway
**ESP32-S3** y nodo **ESP32 clásico**, comunicadas por LoRa P2P. Se conservan
los topics MQTT y las APIs de configuración anteriores.

## Modelo elegido

El gateway es el administrador de una red estrella con capacidad acotada de
**16 nodos**. El registro persistente de autorizaciones está separado de las
observaciones de radio y de la última telemetría. Descubrir un nodo no concede
permiso para controlarlo.

La lógica funciona en un único bucle cooperativo: una sola entidad utiliza la
radio, sin tareas que compitan por SPI ni modificaciones concurrentes del
registro. La espera de ACK, la caducidad y los reintentos de comandos se evalúan
por tiempo; no utilizan bucles de espera ni `delay()`.

```mermaid
flowchart TD
  APP[Aplicación y bucle cooperativo] --> ROUTER[Router de tramas]
  APP --> DISPATCH[Despachador de comandos]
  WEB[API HTTP] --> STORE[Fachada de nodos]
  WEB --> DISPATCH
  MQTT[Comandos MQTT] --> DISPATCH
  ROUTER --> STORE
  STORE --> DOMAIN[Registro de dominio]
  STORE --> NVS[Repositorio NVS]
  DISPATCH --> RADIO[Driver LoRa]
  RADIO --> ROUTER
  ROUTER --> OUTBOX[Cola MQTT acotada]
  DISPATCH --> OUTBOX
  OUTBOX --> BROKER[Cliente MQTT]
```

## Responsabilidades por carpeta

| Ubicación | Responsabilidad |
|---|---|
| `libraries/EcoLoRaCore/src/EcoLoRaProtocol.h` | Identidades, CRC, enteros del protocolo y tiempos con desbordamiento de 32 bits. Compartido por ambas placas. |
| `gateway/src/domain/node_registry.*` | Capacidad, estados, secuencias, duplicados, reinicios y políticas de sustitución. No depende de HTTP, MQTT, JSON ni NVS. |
| `gateway/src/storage/node_repository.*` | Snapshot versionado de autorizaciones y migración de la whitelist anterior. |
| `gateway/src/services/node_store.*` | Validación y conversión JSON; coordina dominio y repositorio. Expone vistas de solo lectura. |
| `gateway/src/services/command_dispatcher.*` | Cola de órdenes, correlación por CID, ACK, reintentos, revocación y vencimiento. |
| `gateway/src/services/mqtt_outbox.*` | FIFO de publicaciones, política de desbordamiento y métricas. |
| `gateway/src/services/router_service.*` | Integridad de tramas, direccionamiento y conexión entre servicios. |
| `node/src/services/command_service.*` | Ejecución de comandos y caché de resultados para reenvíos. |
| `node/src/services/report_service.*` | Construcción acotada de reportes y anuncio de capacidades. |
| `<gateway o node>/web/index.html` | Fuente editable de la interfaz web. |
| `<gateway o node>/src/web/index_html.h` | Recurso gzip generado; no editar manualmente. |
| `<gateway o node>/src/drivers/` | Acceso a periféricos; sin reglas de registro ni autorización. |
| `tests/host/` | Pruebas de los servicios reales con adaptadores de hardware. |
| `scripts/` | Generación verificable de recursos y compilación. |

## Registro y estado de cada nodo

Las autorizaciones sobreviven al reinicio; las lecturas, las métricas de enlace
y las órdenes pendientes pertenecen a la sesión en RAM.

| Estado | Regla |
|---|---|
| `provisioned` | ID registrado que todavía no ha sido observado tras arrancar el gateway. |
| `online` | Último contacto hace como máximo `2 × intervalo + 10 s`. |
| `degraded` | Superó el umbral anterior, pero no `3 × intervalo + 10 s`. |
| `offline` | Superó ese último umbral. |

El intervalo inicial es 30 s. Los nodos V2 anuncian su intervalo real; para
nodos antiguos se puede fijar una política explícita. Un intervalo de una hora
ya no produce una alarma de desconexión a los 60 s.

El registro nunca expulsa un nodo autorizado para admitir un descubrimiento.
Si se llena, un descubrimiento solo puede sustituir a otro nodo sin registro
que ya esté offline. Un alta explícita puede sustituir a un descubrimiento para
reservar el espacio al nodo autorizado. Los duplicados y paquetes atrasados
no sobrescriben la telemetría, no se publican de nuevo y tampoco renuevan la
marca de tiempo de conexión (`last_seen_ms`), evitando que ecos o paquetes
vencidos mantengan erróneamente a un nodo en estado `online`. Se confirma su
recepción para evitar reenvíos innecesarios.

Cada nodo V2 anuncia una sesión de arranque. El gateway distingue un reinicio
de una secuencia atrasada y conserva la sesión anterior para descartar sus
paquetes demorados. Este filtro es acotado; no es autenticación ni protección
criptográfica contra replay.

## Persistencia y migración

Las claves antiguas `nodes/count` y `nodes/n0..n15` se migran una vez a
`nodes/registry_v1`. El snapshot contiene versión, cantidad, IDs, intervalos
y CRC-32. Se escribe con una única operación `putBytes`, evitando transacciones
de aplicación que mezclen varios contadores y claves.

Una escritura fallida no modifica la autorización en RAM. Si existe un
snapshot corrupto, no se reactivan automáticamente las claves antiguas. La API
expone `storage_ok`; un alta explícita puede reconstruir el registro. No se
borra la partición NVS ni las credenciales WiFi para recuperar este error.

La telemetría no se escribe en flash por cada reporte. Los cambios de registro
y política son las operaciones que persisten. La resistencia a cortes físicos
requiere comprobaciones en placa; las pruebas de host simulan corrupción y
fallos de escritura.

## Comandos y confirmaciones

Para controlar un nodo primero debe estar registrado. Tanto HTTP como MQTT
usan el mismo despachador. Se admiten `ping`, `request`, `interval` y `reboot`.
El intervalo permitido es de 5 s a 1 h.

Cada orden recibe un `cid` de 32 bits. Solo puede existir una orden pendiente
por nodo, hay hasta 16 órdenes en el historial/cola y una transmisión esperando
ACK a la vez. Los registros terminales más antiguos se reutilizan al admitir
órdenes nuevas.

```mermaid
stateDiagram-v2
  [*] --> queued
  queued --> awaiting_ack: transmisión
  awaiting_ack --> completed: ACK V2 con nodo, CID y resultado correctos
  awaiting_ack --> queued: timeout con intentos disponibles
  awaiting_ack --> failed: sin confirmación o rechazo
  queued --> expired: vencimiento
  awaiting_ack --> expired: vencimiento
  queued --> cancelled: autorización revocada
  awaiting_ack --> cancelled: autorización revocada
```

- Timeout de ACK: **15 s**. Hasta **3 transmisiones** para `ping`, `request` e
  `interval` en V2, manteniendo el mismo CID.
- `reboot`: **una sola transmisión**. Perder su ACK no debe provocar una cadena
  de reinicios. Un estado `failed` por timeout significa que no se confirmó;
  no demuestra que la placa no ejecutara la orden.
- Caducidad: **60 s** para nodos activos; `3 × intervalo + 60 s` para nodos con
  deep sleep. Se espera su siguiente ventana de escucha antes de transmitir.
- El nodo recuerda los últimos **8 resultados con CID** en memoria RTC y, ante
  un reenvío, repite el ACK sin repetir el efecto. Esa memoria es acotada y no
  sobrevive a una pérdida de alimentación.
- Un firmware antiguo puede devolver `legacy_ack`: se muestra expresamente
  como ACK sin correlación y no se le aplican reintentos automáticos.

La API HTTP devuelve **202 / queued** al aceptar una orden. Si la orden es rechazada,
devuelve códigos estándar (400, 403 o 409) acompañados del campo descriptivo `"error"`
y `"status"` (`unregistered_node`, `node_busy`, `invalid_command`, `command_queue_full`).
`/api/commands` y el panel web muestran su evolución. Los eventos se publican en el topic
existente `lora/{gateway}/{node}/ack`, agregando campos como `cid`, `command_status`,
`attempts`, y en estados terminales fallidos, el motivo de rechazo en `"error"` (`ack_timeout`,
`ttl_expired`, `node_revoked`, `node_nack`, `lora_tx_failed`).

## Protocolo V2 y compatibilidad

La telemetría compacta conserva los campos anteriores y agrega:

| Campo | JSON | Significado |
|---|---|---|
| `PV2` | `protocol_version` | Versión del protocolo de aplicación. |
| `IV30000` | `report_interval_ms` | Intervalo configurado de reporte. |
| `SID123456` | `session` | Sesión del nodo, conservada durante deep sleep. |
| `SL0` / `SL1` | `sleeping` | Anuncia si habrá ciclos de sueño. |

```text
N1|command|{"cmd":"interval","cid":123,"value":30000},CRC<crc8>
N1,ACK1,30000,CID123,CRC<crc8>
```

El CRC del comando cubre `N1|command|{...}` completo. Un ACK debe coincidir en
nodo, CID, tipo y valor esperado para confirmar una orden V2. Los reportes que
superarían 255 bytes omiten los derivados opcionales de batería (`BR`, `BE`,
`BT`, `BEC`, `BET`), conservando sensores, batería básica, identidad y CRC.
Si ni el reporte esencial cabe, se rechaza sin transmitirlo truncado.

Los topics MQTT no cambian. `LORA_REQUIRE_WHITELIST` conserva su valor anterior
para mantener el flujo de telemetría; en `1` limita la publicación a nodos
registrados. El control remoto siempre exige registro, independientemente de
esa opción. `NODE_ALLOW_LEGACY_COMMANDS=1` permite actualizar las placas por
etapas; se puede poner en `0` cuando todos los gateways envíen comandos V2.

CRC y registro de IDs no autentican el enlace RF. Esta implementación no
promete entrega exactamente una vez, QoS MQTT extremo a extremo ni cifrado del
enlace. La FIFO MQTT contiene 64 paquetes en RAM y se pierde al reiniciar.

## APIs de administración

Las rutas de cambio requieren la autenticación administrativa existente.

| Ruta | Función |
|---|---|
| `GET /api/nodes` | Registro, estado, telemetría, sesión y contadores por nodo. |
| `GET /api/whitelist` | IDs autorizados y estado de persistencia. |
| `POST /api/whitelist/add` | Registrar `{ "node_id": "N1" }`. |
| `POST /api/whitelist/remove` | Revocar; sus órdenes pendientes se cancelan. |
| `POST /api/node/command` | Encolar `{ "node_id": "N1", "cmd": "ping" }`. |
| `GET /api/commands` | Historial acotado de órdenes y resultados. |
| `POST /api/node/policy` | Fijar `{ "node_id": "N1", "expected_interval_ms": 60000 }` en un nodo registrado. No envía un cambio al nodo; para eso usar `interval`. |
| `POST /api/node/forget` | Retirar un descubrimiento sin autorización ni órdenes pendientes. |

## Compilación y verificación

```powershell
./firmware/scripts/build.ps1 -RunTests
```

El script utiliza las placas correctas, la biblioteca local y las dependencias
instaladas. Registra los logs y binarios en `firmware/build`. No carga placas
ni cambia la configuración del broker. Las versiones comprobadas son Arduino
CLI 1.0.4, core ESP32 4.0.0-alpha1 instalado en este equipo, ArduinoJson 7.4.3,
LoRa 0.8.0 y PubSubClient 2.8. La compilación con ese core **alpha** no certifica
un SDK de producción: antes de liberar se debe fijar y probar una versión
estable del core en las placas reales.

La compilación verificada ocupa **1 211 286 bytes (92 %)** de programa y
129 632 bytes de variables globales en el gateway; el nodo ocupa
**1 154 848 bytes (88 %)** de programa y 55 512 bytes de variables globales.
Ambos caben en la partición de aplicación predeterminada usada en las pruebas.

Para Arduino IDE, instalar la biblioteca del repositorio desde el ZIP generado
`firmware/build/EcoLoRaCore.zip`. Ya está instalada en la biblioteca de Arduino
de este equipo. Mantener gateway = ESP32-S3 y nodo = ESP32 clásico.

Después de editar una página:

```powershell
node firmware/scripts/generate-web.cjs
node firmware/scripts/generate-web.cjs --check
./firmware/tests/host/run.ps1
```

El generador comprueba sintaxis JavaScript, descompresión gzip y consistencia
del header. Las pruebas nativas compilan con `-Wall -Wextra -Werror` los
servicios y drivers reales. Cubren capacidad, arranque sin observaciones,
transiciones de estado, intervalos largos, desbordamiento de tiempo/secuencia,
duplicados, NVS, migración, fallos de escritura, corrupción, autorización,
ACK, reintentos, caducidad, nodos dormidos y una integración gateway/nodo que
intercambia tramas V2 reales.

Quedan para validación física las pérdidas/colisiones RF, cortes de energía,
OTA, sensores, consumo, recuperación de red y ensayos prolongados. El driver
LoRa conserva transmisiones síncronas y algunas inicializaciones de sensores
son bloqueantes; la nueva cola de comandos no convierte esos drivers en
asíncronos.

## Referencias y criterios de calidad

El diseño aplica separación de responsabilidades, recursos acotados,
validación de entradas, recuperación y pruebas de fallos. La referencia general
de calidad es el [modelo ISO/IEC 25010:2023](https://www.iso.org/standard/78176.html).
Esto es una decisión de diseño y verificación local, no una certificación ISO.

La persistencia sigue las propiedades documentadas de
[NVS de Espressif](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/storage/nvs_flash.html)
y el bucle evita esperas de ACK que impidan atender el
[Task Watchdog](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/system/wdts.html).
La distinción entre recepción, duplicados y confirmación de aplicación toma en
cuenta las limitaciones de entrega de
[MQTT 3.1.1](https://docs.oasis-open.org/mqtt/mqtt/v3.1.1/mqtt-v3.1.1.html);
el protocolo LoRa P2P V2 descrito aquí es propio del proyecto.

## Consola Web y Topología de Red Empresarial (Estilo Cisco Meraki / Huawei eSight)

La consola web servida por el Gateway (`web_service.cpp`) incorpora una topología visual de red y salud inspirada en consolas de gestión de red industrial (Cisco Meraki Dashboard / Huawei eSight NCE) en la sección **Mapa de Conectividad e Identidad**:

- **Barra Superior de Salud Global (`.topo-health-bar`)**:
  - Faro indicador de estado con pulso dinámico CSS (`OPERACIONAL (SALUDABLE)` en verde `#16a34a` o `ATENCIÓN REQUERIDA` en ámbar `#d97706`).
  - Chips de KPI en tiempo real: relación de nodos online vs totales (`upNodes / total`), estado L2/L3 del concentrador (`L2/L3 UP`), potencia de recepción WiFi del backhaul (`RSSI dBm`) y estado de sincronización con el broker MQTT.

- **Capa de Acceso · Nodos Terminales LoRa (Edge Layer)**:
  - Cada nodo registrado y observado se despliega como una tarjeta de dispositivo independiente (`.cisco-card.edge`), con borde distintivo verde esmeralda.
  - Indicador de estado de salud: badge Cisco con baliza luminosa (`SALUDABLE` / `DEGRADADO` / `DESCONECTADO`).
  - Identidad de hardware: Identificador único `EUI-64` derivado de eFuse y política de autorización (`ACL: AUTORIZADO` o `DESCUBIERTO P2P`).
  - Cuadrícula de 4 métricas precisas de enlace y salud:
    1. **Potencia RSSI**: Nivel en dBm con etiqueta Meraki de calidad (`Excelente` > -85 dBm, `Buena` -85 a -100 dBm, `Regular` -100 a -115 dBm, `Marginal` < -115 dBm).
    2. **Relación Señal/Ruido (SNR)**: Nivel en dB y margen dinámico calculado sobre el límite de sensibilidad (`Margen: +XX dB`).
    3. **Integridad de Flujo (Seq)**: Contador de secuencia actual (`Seq #`) y balance de paquetes perdidos (`missed`) vs recibidos (`received`).
    4. **Salud Eléctrica**: Nivel de batería remota (`%` y `Voltaje V`) monitoreado vía sensor INA219.
  - Pie de conexión: Antigüedad de la última trama recibida (`Hace Xs`) y ventana de Keep-Alive configurada.

- **Puente Físico RF LoRa P2P**:
  - Bus de interconexión con chevrons direccionales y badge central: frecuencia portadora (`433.000 MHz`), modulación (`SF7 · BW 125 kHz · CR 4/5`), palabra de sincronización (`Sync 0x12 Privado · CRC-8`) y latencia RTT medida en radio.

- **Capa Concentradora · Gateway L2/L3 (Distribution Layer)**:
  - Tarjeta de hardware central (`.cisco-card.dist`) con borde azul Cisco (`#0284c7`).
  - Identidad: Nombre de host (`gateway_01`), microcontrolador ESP32-S3 Dual-Core, EUI-64 local y dirección IP asignada en subred local.
  - Métricas de salud del concentrador:
    1. **Tráfico LoRa RX**: Bytes acumulados y paquetes válidos recibidos.
    2. **Tráfico LoRa TX**: Bytes acumulados y comandos transmitidos.
    3. **Integridad de Trama (CRC)**: Cantidad de errores CRC observados y porcentaje de error sobre el total de paquetes.
    4. **Salud de Memoria (Heap)**: Memoria dinámica libre (`KB`) disponible para el servidor web y buffers de red.
  - Uptime de operación continua y capacidad máxima de nodos (16).

- **Puente Backhaul WiFi / IP**:
  - Badge central con SSID de red, nivel de potencia WiFi (`RSSI dBm`), puerto TCP 1883 y latencia RTT hacia el broker.

- **Capa Central · Servidor Broker MQTT (Core / Cloud Layer)**:
  - Tarjeta de servidor en la nube (`.cisco-card.core`) con borde verde azulado (`#0d9488`).
  - Endpoint de conexión (`IP:Puerto`), versión MQTT v3.1.1, transporte TCP persistente y topic raíz (`lora/<gateway_id>/#`).
  - Métricas de salud del broker: bytes publicados (TX), bytes recibidos (RX), ocupación de la cola outbox (`0/30`) y tasa de descarte de paquetes (`0 drops`).

