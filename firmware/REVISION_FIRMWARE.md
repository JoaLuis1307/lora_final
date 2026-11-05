# Revision del firmware — 4 de noviembre de 2026

> Esta revisión describe la corrección inicial. La reorganización y el modelo
> de administración posterior están en [ARQUITECTURA_FIRMWARE.md](ARQUITECTURA_FIRMWARE.md),
> que es la referencia actual de protocolo, estructura y compilación.

Placas confirmadas: **gateway ESP32-S3 y nodo ESP32 clasico**. Se mantienen los
pines de cada placa. Las correcciones estan en `gateway/src` y `node/src`;
los archivos `.ino` delegan el funcionamiento a esas carpetas.

## Errores corregidos

| Area | Error y correccion |
|---|---|
| Salud LoRa del gateway | Se leia `0x20` como ModemConfig2; el registro correcto es `0x1E`. Se evita recuperar innecesariamente una radio sana. |
| Recuperacion LoRa del nodo | Se recuperaba siempre a 433 MHz. Ahora conserva la frecuencia elegida, revisa SF/CRC y restablece esos parametros si el modulo se reinicia. |
| Recepcion y CAD | Se vuelve a recepcion tras leer y tras CAD. Un timeout de CAD se considera canal ocupado y se respeta su resultado antes de transmitir. Se comprueba `beginPacket()` antes de escribir. |
| Construccion de telemetria | Los retornos de `snprintf` podian producir offsets fuera del buffer antes de verificar el limite LoRa. Cada agregado comprueba el espacio disponible; un reporte demasiado grande se rechaza sin leer/escribir fuera de memoria. Se reportan los parametros reales de radio. |
| Cola MQTT offline | Los 384 bytes por registro recortaban el JSON de telemetria. Cada entrada admite el buffer MQTT completo y comprueba topic, datos y cabecera. Tambien se encola al fallar `publish()` aunque el cliente aun figure conectado. Se mantiene la politica de descartar el mas antiguo al llenarse las 64 entradas. |
| CRC y ACK | Se aceptaban paquetes compactos sin CRC y ACK con CRC incorrecto. Ahora se valida presencia, formato decimal y rango 0–255 antes de procesarlos. `LORA_PUBLISH_CRC_ERRORS` permite diagnosticar telemetria, pero no aceptar ACK corruptos. |
| JSON y comandos | Se reemplaza la busqueda de subcadenas por ArduinoJson 7.x para interpretar valores y comandos. Se admiten espacios y escapes JSON, se rechazan comandos mal formados y valores compactos no numericos. El payload con `|` no se recorta al extraerlo del formato legado. |
| Intervalo de envio | AP, modo normal y comandos usaban copias distintas del intervalo. Ahora comparten la configuracion del nodo; el comando `interval` la limita al rango permitido y la guarda. |
| Configuracion del nodo | Las credenciales guardadas no se cargaban tras reiniciar. Ahora se recuperan desde NVS. La interfaz tambien corrige la doble conversion del ancho de banda al cargar la configuracion. |
| Boton AP | Faltaba inicializar el boton al arrancar en AP. Se inicializa en ambos modos, se elimina la espera bloqueante para pulsacion larga y se exige soltar la segunda pulsacion antes de confirmar con una tercera. Una tercera pulsacion larga cancela. |
| Bateria | El conteo de carga suponia bateria llena en cada arranque, elevando artificialmente el porcentaje de una bateria descargada. Se inicializa con el voltaje medido, se respeta el signo de corriente al cargar y se descartan datos no finitos. |
| Sensores | Se invalida la cache al cambiar la mascara. El GPS sin bytes nuevos deja de marcarse sano por su contador historico. El INA219 usa los pines I2C del nodo y detecta desconexiones al leer; en el gateway el bus I2C se inicializa antes del INA219. |
| Watchdog | En ESP-IDF 5+ se configura tanto si el watchdog existe como si aun requiere inicializacion. Se alimenta tras la espera inicial de WiFi y se limita la espera MQTT. |
| Sesion MQTT | El ID del cliente incorpora el ID del gateway para que gateways diferentes no se desconecten entre si. La conexion conserva el Last Will y publica los contadores reales tras reconectar. |
| Deep sleep | La opcion web estaba ignorada por los condicionales de compilacion. Ahora se consulta en ejecucion, se duerme solo tras enviar correctamente y se despierta por el boton GPIO 4, sin compartir el ECHO del ultrasonido. Se conserva la secuencia en memoria RTC y se restaura el uso digital del boton al despertar. En AP se mantiene activo. |
| IDs y whitelist | Se aceptan IDs con letras, digitos, guion y guion bajo. Se evitan caracteres que rompan JSON o topics. Una whitelist vacia no autoriza nodos cuando se exige whitelist; el descubrimiento abierto sigue controlado por `LORA_REQUIRE_WHITELIST=0`. Se ignoran tipos de paquete desconocidos. |

## Verificacion

Ambos firmwares compilan para las placas indicadas. Se usan Arduino CLI 1.0.4,
el core ESP32 **4.0.0-alpha1 instalado localmente**,
LoRa 0.8.0, PubSubClient 2.8 y ArduinoJson 7.4.3. La compilacion con este core
no certifica otras versiones del core ESP32.

El gateway ocupa aproximadamente el **96 %** de la particion de aplicacion
predeterminada y el nodo el **92 %**. Ambos caben; si se amplian, revisar el
esquema de particiones y conservar soporte OTA si se utiliza esa funcion.

```powershell
arduino-cli compile --fqbn esp32:esp32:esp32s3:CDCOnBoot=cdc --build-path firmware/build/gateway --warnings all firmware/gateway
arduino-cli compile --fqbn esp32:esp32:esp32 --build-path firmware/build/node --warnings all firmware/node
./firmware/tests/host/run.ps1
```

Las pruebas de host verifican conversion JSON, escapes, rechazo de CRC
invalido/ausente/fuera de rango, ACK, whitelist, conservacion de telemetria
mayor a 384 bytes, fallo de publicacion, llenado y vaciado de cola, estado de
bateria al arrancar descargada, carga/descarga, reportes demasiado grandes,
parametros PHY reales, comandos e intervalo, confirmacion/cancelacion del
boton y recuperacion de radio con otra frecuencia y configuracion perdida.

## Comprobacion en placas

No se ha cargado firmware ni probado el enlace fisico con estas correcciones.
Falta verificar sensores, botones, OLED, transmision entre placas, reconexion
al broker, OTA y despertar de deep sleep con el cableado real. El buffer offline
esta en RAM y se pierde al reiniciar. Los parametros PHY deben coincidir en
gateway y nodo; el deep sleep deja al nodo sin escucha de comandos mientras duerme.

## Mejoras de Robustez, Sesiones y Confiabilidad (5 de noviembre de 2026)

Esta actualización complementa la arquitectura modular del concentrador y resuelve cuatro comportamientos críticos de operación continua en campo y gestión web:

| Componente | Mejora introducida | Cómo funciona internamente |
|---|---|---|
| **Gestión de Nodos y Filtro Replay** (`node_registry.cpp`) | Los paquetes antiguos, demorados o duplicados ya no mantienen un nodo como conectado. | En `NodeRegistry::observe()`, el avance de `last_seen_ms`, `seen`, `rssi` y `snr` se ejecuta **después** de comprobar el orden de secuencia (`eco::newer_sequence`) y la sesión previa. Si la trama se evalúa como `OutOfOrder` o `Duplicate`, se rechaza sin renovar la marca de tiempo de conexión, garantizando que un nodo que dejó de reportar transicione fielmente a `degraded` y `offline`. |
| **Cola MQTT Outbox y Backoff** (`mqtt_outbox.cpp`) | Prevención de reintentos infinitos y atasco de la cola FIFO ante fallos de publicación en el broker. | Cada paquete encola un contador `attempts` (`uint8_t`). Si `mqtt_publish()` falla, se impone un backoff de `500 ms` (`kRetryBackoffMs`). Al alcanzar `kMaxAttempts = 3`, el paquete tóxico o inaceptable se descarta automáticamente (`++stats.dropped`) y se avanza la cabeza de la cola, permitiendo el despacho continuo del resto de paquetes almacenados. |
| **Autenticación Web y Cookies** (`web_service.cpp`) | Validación estricta y delimitada del token de sesión en cookies HTTP. | Se implementó el analizador `cookie_matches_gw_token()` en lugar de `cookie.indexOf()`. Busca exclusivamente la clave `gw_token=`, valida que inicie en el primer byte o precedida de `;` o espacio, aísla el valor hasta el siguiente `;` o fin de cabecera, descarta espacios marginales (`trim()`) y compara estrictamente con el token activo en NVS. |
| **Diagnóstico de Comandos Downlink** (`command_dispatcher.cpp`, `router_service.cpp`, `web_service.cpp`) | Respuestas explícitas con causas humanas en errores de comandos (HTTP y MQTT). | Se creó `command_submit_reason()` que retorna mensajes descriptivos (`"unregistered_node"`, `"node_busy"`, `"invalid_command"`, `"command_queue_full"`) en el campo `"error"` del endpoint `/api/node/command` (HTTP 400/403/409). Asimismo, en el topic MQTT `lora/<gw>/<nodo>/ack`, las transiciones de comando fallido o cancelado ahora adjuntan la causa técnica en `"error"` (`"ack_timeout"`, `"ttl_expired"`, `"node_revoked"`, `"node_nack"`, `"lora_tx_failed"`). |
| **Supervisión de Hardware y Telemetría Gateway** (`ina219_driver.cpp`, `gateway_app.cpp`, `node_app.cpp`) | Watchdog Timer por hardware (`esp_task_wdt`), reloj NTP en vivo y telemetría de potencia DC. | El Gateway y el Nodo configuran un temporizador WDT por hardware de `30 segundos` que se restablece en cada iteración de `app_loop()`, recuperando el microcontrolador ante eventuales bloqueos de buses I2C/SPI. El concentrador sincroniza la hora UTC vía NTP para la API y la interfaz web. En el concentrador (alimentado permanentemente por USB 5V sin sensor INA219 en bus I2C), el driver retorna de inmediato `false` sin invocar `Wire.begin()`, protegiendo el pin `LORA_RST` (GPIO 9) de colisiones con los pines I2C por defecto (GPIO 8/9). |
| **Exportación de Telemetría a CSV** (`web_service.cpp` / portal web) | Descarga instantánea de historial de mediciones de todos los nodos. | La consola web genera directamente en el navegador un archivo `.csv` mediante `Blob` y `URL.createObjectURL()`, sin requerir buffer de memoria en el microcontrolador ni consumo de heap. |
| **Topología Empresarial y Desacoplamiento de Nodos** (`firmware/gateway/web/index.html`) | Rediseño visual estilo Cisco/Huawei con tarjetas de hardware independientes por nodo. | Se eliminó el encapsulamiento de todos los nodos en un cuadro único de texto. Ahora cada nodo terminal descubierto se renderiza como una tarjeta física individual con su indicador LED de enlace en vivo, alias de nodo, EUI-64 en eFuse, RSSI, SNR, nivel de batería remota y tiempo transcurrido desde la última transmisión. Se incorporaron puentes técnicos de enlace LoRa P2P (frecuencia, SF, BW, CR, RTT) y backhaul WiFi/IP (SSID, RSSI, puerto, RTT), vinculando las tarjetas dedicadas del Gateway Concentrador y del Broker MQTT. |
| **Estabilidad del Servidor Web y Prevención de Bloqueos** (`web_service.cpp`, `generate-web.cjs`, `build.ps1`) | Validación integral de sintaxis JS en tiempo de compilación y empaquetado gzip completo. | Se corrigió la causa de congelamiento del servidor web: se garantizó la integridad estructural del código JavaScript mediante validación estricta con `node:vm` antes de generar `index_html.h`, asegurando que los intervalos de sondeo continuo (`setInterval(poll, 2000)`), el despacho de comandos y el cierre de etiquetas HTML permanezcan siempre completos e ininterrumpidos. |

