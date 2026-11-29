# Preparacion para produccion del firmware

Estado: **candidato de campo, no liberacion final**.

## Verificado automaticamente

- Compilacion para gateway ESP32-S3 y nodo ESP32 clasico.
- CRC, secuencia, sesion, deduplicacion, rollover de `millis()` y reinicios.
- Registro acotado de 16 nodos y persistencia NVS con deteccion de corrupcion.
- Comandos correlacionados por CID, idempotencia, timeout, reintento con backoff y limite TTL.
- Cola MQTT acotada, prioridad de ACK, proteccion ante saturacion y backoff exponencial.
- Limites de payload LoRa/MQTT sin truncamiento.
- Watchdog, recuperacion del SX1278 y retorno a RX continuo.
- Sesiones web de 128 bits, volatiles, exactas y sin tokens en URL.
- EUI-64 local derivado de eFuse y alias operativo separado.

## Bloqueadores antes de una liberacion comercial

1. **Autenticacion RF:** CRC-8 no impide suplantacion. Incorporar un contador monotono y un MAC criptografico por nodo (por ejemplo AES-CMAC) con claves provisionadas fuera del repositorio.
2. **MQTT seguro:** el transporte actual usa TCP/1883 y publicaciones QoS 0. Migrar a TLS/8883, validar la CA del broker y usar una biblioteca que confirme PUBACK para QoS 1.
3. **Cadena de arranque:** habilitar Secure Boot, flash encryption y actualizaciones OTA firmadas en una variante de produccion. La activacion de eFuses requiere un procedimiento irreversible y ensayado.
4. **Credenciales:** los secretos ya fueron retirados de `config.h`; rotar los valores que alguna vez estuvieron en el repositorio y provisionar `secrets.local.h` por unidad. Aun falta forzar el cambio en el primer acceso.
5. **Toolchain:** fijar una version estable del core ESP32; no liberar con un core alpha sin una excepcion formal y pruebas completas.
6. **Particion:** el gateway ocupa aproximadamente 93 % de la particion de aplicacion. Definir una tabla de particiones con margen para OTA y reservar al menos 15 % para crecimiento.

## Ensayos fisicos obligatorios

- Soak test continuo minimo de 7 dias con broker disponible/no disponible, reinicios y cortes de energia.
- Prueba de 16 nodos con colisiones, nodos dormidos, perdida de ACK y trafico MQTT congestionado.
- Barrido RF por SF/BW/potencia, PER, RSSI/SNR y distancia en el entorno real de instalacion.
- Medicion de consumo, autonomia, brownout y recuperacion de bateria descargada.
- Ciclos de escritura/corrupcion NVS y recuperacion despues de corte durante una configuracion.
- OTA valida, imagen corrupta, interrupcion de energia y rollback.
- Pruebas de penetracion sobre AP, API web, MQTT y suplantacion LoRa.

La liberacion solo debe marcarse como aprobada cuando estos puntos tengan evidencia, version de hardware, version de firmware y resultado reproducible.
