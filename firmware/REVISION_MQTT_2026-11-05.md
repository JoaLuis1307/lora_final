# Revisión nodo, gateway y control MQTT — 5 de noviembre de 2026

## Resultado y alcance

Se revisaron el protocolo compartido, generación de reportes, recepción y despacho
de comandos, configuración del nodo, cola MQTT, registro de nodos y recorrido
backend/interfaz web. Se conservaron los cambios locales existentes.

El control está disponible en **Dispositivos → editar un equipo registrado →
Control remoto MQTT**. El registro en la aplicación y la autorización en el
gateway son operaciones independientes: el nodo debe estar autorizado también
en el portal local del gateway. Guardar la asociación con el gateway antes de
enviar comandos.

## Errores corregidos en esta revisión

| Hallazgo | Corrección |
|---|---|
| La aplicación no tenía controles para los comandos que ya admite el firmware. | Panel de acciones de nodo/gateway, intervalo editable, estado MQTT y últimas respuestas. |
| El backend no se suscribía a los ACK del nodo. | Suscripción a `lora/+/+/ack`, estado de comando con CID y difusión `command_update` por WebSocket. Un ACK crudo posterior no borra el resultado correlacionado. |
| Las consultas `info`/`stats` no llegaban a la aplicación. | Suscripciones y presentación de estado, uptime, RSSI WiFi, paquetes, CRC y número de nodos. |
| El endpoint aceptaba cualquier comando y podía inventar `gateway_01`. | Validación de comandos, enteros y rangos; exige dispositivo existente y asociación válida. Los comandos de gateway se publican sin segmento de nodo. |
| Un ID guardado en minúsculas podía producir un downlink a un nodo cuyo ID físico usa mayúsculas. | Se reutiliza el ID exacto observado por MQTT. Antes de la primera observación, el inventario debe coincidir con el firmware. |
| El parser compacto del backend no traducía los campos V2 de configuración. | Traducción de PV, IV, SID, SL, UH y UL; conserva configuración vigente en un almacén de control acotado. |
| Marcar un equipo como `Configuring` enviaba `request`, aunque el comentario prometía cambiar el intervalo. | Se eliminó ese efecto implícito. El intervalo se cambia mediante el comando explícito validado. |
| El nodo ajustaba silenciosamente un intervalo remoto fuera de rango, mientras el gateway lo rechazaba. | El nodo devuelve ACK9 y conserva el intervalo anterior. Límites compartidos: 5000–3600000 ms. |
| El mensaje de error del gateway anunciaba un rango distinto al implementado. | Mensaje alineado con 5000–3600000 ms. |
| Los comandos MQTT del gateway se interpretaban por búsqueda de texto y podían aceptar JSON inválido o números parciales. | ArduinoJson: objeto de una sola acción y valor entero válido. |
| Las fases WRITE/END/ABORT del OTA del nodo no comprobaban la autorización de la subida. | Guardas en todas las fases y limpieza del indicador de éxito al iniciar/abortar. |
| Los encabezados web generados no coincidían con sus HTML locales. | Regeneración con el generador existente y validación de sintaxis de ambos portales. |

## Valores que se pueden modificar

### Nodo a través de MQTT

Topic: `lora/{gateway_id}/{node_id}/command`.

| Payload | Efecto | ACK |
|---|---|---|
| `{"cmd":"interval","value":30000}` | Guarda intervalo en NVS, expresado en ms; entero de 5000 a 3600000. | 1 |
| `{"cmd":"ping"}` | Comprueba comunicación. | 0 |
| `{"cmd":"request"}` | Solicita un reporte inmediato. | 3 |
| `{"cmd":"reboot"}` | Programa reinicio del nodo. | 2 |

El gateway asigna CID y, para protocolo V2, protege el downlink con CRC y
correlaciona la respuesta. Publica las transiciones en
`lora/{gateway_id}/{node_id}/ack`: `queued`, `awaiting_ack`, `completed`,
`failed`, `expired`, `cancelled` o `rejected`. `legacy_ack` indica compatibilidad
antigua sin la misma garantía de correlación. El ACK de `request` confirma la
aceptación del comando; comprobar aparte que llegue la telemetría solicitada.

La respuesta HTTP 202 significa envío al cliente MQTT, no ejecución física.
Un nodo dormido recibe comandos en la ventana posterior a su reporte. Reinicio
no se reintenta automáticamente. La interfaz identifica la última respuesta y
su fecha; no sustituye un historial de auditoría por solicitud HTTP.

### Gateway a través de MQTT

Topic: `lora/{gateway_id}/command`.

| Payload | Efecto |
|---|---|
| `{"display":0}` | OLED: estado; 1 telemetría; 2 señal. |
| `{"info":1}` | Publica información en `lora/{gateway_id}/info`. |
| `{"stats":1}` | Publica estadísticas en `lora/{gateway_id}/stats`. |
| `{"status":1}` | Publica estado en `lora/{gateway_id}/status`. |

Estas acciones no generan un ACK de ejecución equivalente al del nodo.

### Configuración local, fuera del control MQTT implementado

En el portal del nodo se pueden ajustar ID, intervalo, deep sleep, máscara de
sensores, frecuencia, SF, BW, CR, potencia, sync word y acceso al portal/AP.
El gateway permite configurar su red WiFi, broker MQTT, radio y lista de nodos.
Cambiar radio exige coordinar ambos extremos para conservar el enlace.
El firmware actual no admite comandos MQTT para modificar sensores, GPS,
credenciales, frecuencia o deep sleep; no se anuncian como opciones remotas.

## Qué reporta realmente el firmware

Topic de datos: `lora/{gateway_id}/{node_id}/telemetry`.

| Grupo | Campos JSON | Naturaleza |
|---|---|---|
| Configuración activa | `report_interval_ms`, `sleeping`, `spreading_factor`, `bandwidth_hz`, `coding_rate`, `tx_power_dbm` | Describe configuración del nodo; únicamente el intervalo se modifica con el comando MQTT actual. |
| Identidad y protocolo | `sequence`, `source_timestamp_ms`, `protocol_version`, `session`, `device_uid_high`, `device_uid_low` | Identidad/contadores; no son campos editables del panel. |
| Sensores | `air_quality`, `ultrasonic_cm`, `tof_cm`, `obstacle` | Mediciones. MQ135 publica ADC raw, no ppm calibradas. |
| GPS | `latitude`, `longitude`, `altitude`, `satellites` | Mediciones. Sin fix válido el reporte usa ceros. |
| Batería | `battery`, `battery_pct`, `batt_current_ma`, `batt_power_mw`, `batt_low`, `batt_critical` | Mediciones/estimaciones del nodo. |
| Derivados opcionales | `batt_remaining_mah`, `batt_consumed_mah`, `batt_runtime_min`, `batt_energy_consumed_mwh`, `batt_energy_total_mwh` | Se omiten si no caben en los 255 bytes LoRa. Su ausencia no significa cero real. |
| Añadido por gateway | `timestamp`, `timestamp_utc`, `rssi`, `snr`, `pkts`, `crc_ok`, `crc_err` | Tiempo, enlace y contadores. `timestamp` es uptime; `timestamp_utc` puede ser null hasta sincronizar NTP. |

La configuración y las respuestas del nuevo panel se conservan en RAM del
backend, con un máximo de 256 pares gateway/nodo. Se repueblan al recibir
mensajes tras un reinicio; no se añadieron columnas ni migraciones de historial.
Las lecturas marcadas con `crc_ok:0` se excluyen de la ingesta normal.

## Límites y pendientes de campo

- No se cargó firmware en placas ni se enviaron comandos al broker de producción.
  Faltan pruebas físicas de radio, sensores, recepción durante deep sleep,
  reconexión, cortes eléctricos y OTA.
- El backend expone el endpoint de comandos sin verificación JWT en esta
  arquitectura existente. La sesión de la web no protege por sí sola la API.
  Unificar autenticación y permisos antes de exponer el control en Internet.
- MQTT sigue usando TCP sin TLS y el CRC LoRa no autentica emisores. Ver
  `PRODUCTION_READINESS.md` para los requisitos de producción ya identificados.
- La autorización RF del gateway no se sincroniza automáticamente al registrar
  un equipo en la aplicación. Debe provisionarse en el gateway.
- El portal local del nodo conserva validaciones históricas que ignoran o
  limitan algunos valores fuera de rango en lugar de devolver errores por
  campo. No confundir ese comportamiento con el contrato MQTT estricto.
- Los campos derivados de batería son opcionales y las rutas históricas de
  almacenamiento todavía pueden representarlos con cero cuando no se reciben.
  El panel remoto conserva solamente configuración/confirmaciones separadas.

## Verificación reproducible

```powershell
# Desde la raíz
./firmware/scripts/build.ps1 -RunTests
node firmware/scripts/generate-web.cjs --check

# Desde backend
npm run build
node --test tests/device-control.test.cjs

# Desde web_app
./node_modules/.bin/tsc --noEmit
npm test -- --watchAll=false --runInBand --runTestsByPath src/components/DeviceControl.test.tsx
```

Las pruebas nuevas comprueban límites del intervalo, rechazo de comandos no
admitidos, selección de topics de nodo/gateway, conservación de IDs físicos,
ausencia de gateway por defecto, capacidad acotada del estado, conservación de
confirmaciones y que la interfaz no confunda publicación con confirmación.
