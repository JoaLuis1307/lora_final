# Despliegue fácil en una VPS nueva (EcoLoRa)

Guía corta y copy/paste. Fuente: revisión real de `root@179.197.88.129` el 2026-11-30.

> **No guardes contraseñas en este archivo ni en Git.** Conéctate con tu método habitual (`ssh root@IP`) y pega los comandos.

---

## 0. Estado de la VPS ya revisada (referencia)

| Item | Valor encontrado |
|------|------------------|
| Host | `srv2107477` — `179.197.88.129` |
| OS | Ubuntu 26.04.1 LTS, kernel 7.0.0 |
| Docker | 29.9.2 / Compose v5.6.1, servicio `active` |
| Disco | 96 G total, 86 G libres |
| Ruta del proyecto | `/opt/ecolora` |
| Repo | `https://github.com/JoaLuis1307/lora_final.git`, rama `main` |
| HEAD en la VPS | `8316289` |
| HEAD en GitHub | `7eacbdb` (**falta 1 commit**: el cambio a nodo `N4`) |
| Contenedores | `ecolora-db`, `ecolora-mqtt`, `ecolora-influxdb`, `ecolora-backend`, `ecolora-frontend` — todos **healthy** |
| Datos | 5 devices, 15.496 filas en `telemetry`; `N3` y `N4` aparecen Offline |
| Red | UFW **inactivo**, fail2ban **activo**; no hay nginx/certbot en el host, ni dominio/TLS |
| Puertos | 22 (SSH), 80 (dashboard), 1883 (MQTT), 3001 (API), 5432 y 8086 solo localhost |
| `/root/.ssh/authorized_keys` | **Vacío** → el deploy automático por GitHub Actions fallaría tal cual |
| Columna `fill_pct` | Ya existe en `telemetry` (pero el backend desplegado aún es el viejo) |

**Conclusión:** la VPS está sana, pero desactualizada. Para traer `N4`, `FL → fill_pct` y el timeout de 70 s, basta el paso 5 de abajo.

---

## 1. Preparar la VPS nueva (una sola vez)

```bash
sudo apt update && sudo apt upgrade -y
sudo apt install -y git curl ca-certificates docker.io docker-compose-plugin
sudo systemctl enable --now docker
sudo apt install -y fail2ban && sudo systemctl enable --now fail2ban
```

Si vas a usar UFW, abre solo lo necesario:

```bash
sudo ufw allow 22/tcp
sudo ufw allow 80/tcp
sudo ufw allow 1883/tcp
sudo ufw allow 3001/tcp
sudo ufw enable
```

> En la VPS revisada UFW está inactivo y fail2ban activo. No hace falta activar UFW si tu proveedor ya filtra.

---

## 2. Clonar el proyecto en la ruta canónica

```bash
sudo git clone https://github.com/JoaLuis1307/lora_final.git /opt/ecolora
cd /opt/ecolora
sudo git checkout main
```

La ruta **debe ser `/opt/ecolora`**: el workflow de GitHub y `scripts/deploy.sh` la dan por hecha.

---

## 3. Secretos del firmware (solo si vas a grabar ESP32)

Los archivos `secrets.local.h` **no están en Git**. Copiar desde la copia de seguridad local:

```powershell
copy BACKUP_VPS_179-197-88-129\configs\firmware.gateway.secrets.local.h firmware\gateway\secrets.local.h
copy BACKUP_VPS_179-197-88-129\configs\firmware.node.secrets.local.h firmware\node\secrets.local.h
```

Después edita `firmware/gateway/secrets.local.h` y cambia `ECO_MQTT_SERVER` por la IP de la VPS nueva. Si no grabas firmware, este paso se salta: el gateway también se configura desde su portal WiFi.

Binarios ya compilados en el backup: `BACKUP_VPS_179-197-88-129/firmware/node.ino.bin` (nodo **N4**) y `.../gateway.ino.bin`.

---

## 4. (Opcional) Configurar el despliegue automático por GitHub

El workflow `.github/workflows/deploy.yml` hace `cd /opt/ecolora && ./scripts/deploy.sh` al pushear a `main`. Necesita tres secrets en GitHub y una llave pública en la VPS:

```bash
sudo mkdir -p /root/.ssh
sudo ssh-keygen -t ed25519 -f /root/.ssh/ecolora_deploy -N ''
sudo cat /root/.ssh/ecolora_deploy.pub >> /root/.ssh/authorized_keys
sudo chmod 700 /root/.ssh && sudo chmod 600 /root/.ssh/authorized_keys
sudo cat /root/.ssh/ecolora_deploy
```

En GitHub → repo → **Settings → Secrets and variables → Actions → New repository secret**:

| Secret | Valor |
|--------|-------|
| `VPS_HOST` | IP de la VPS |
| `VPS_USER` | `root` |
| `VPS_SSH_KEY` | La clave privada que imprimió el último comando |

Si no quieres automatizarlo, **ignora este paso** y usa el comando manual del paso 5.

---

## 5. Desplegar (el comando importante)

```bash
cd /opt/ecolora && sudo ./scripts/deploy.sh
```

Ese script hace, en orden:

1. `git pull --ff-only origin main`
2. `docker compose build` (backend y frontend)
3. `docker compose up -d --remove-orphans`
4. `docker compose exec -T backend npx prisma db push --skip-generate`
5. `docker compose ps`

Si el script no existe o no tiene permisos, el equivalente manual es:

```bash
cd /opt/ecolora
sudo git pull --ff-only origin main
sudo docker compose build
sudo docker compose up -d --remove-orphans
sudo docker compose exec -T backend npx prisma db push --skip-generate < /dev/null
sudo docker compose ps
```

> `db push` es seguro: solo agrega columnas/tablas nuevas. **Nunca** uses `docker compose down -v`: eso borra PostgreSQL, InfluxDB y Mosquitto.

---

## 6. Verificar que quedó bien

```bash
cd /opt/ecolora
sudo docker compose ps
curl -fsS http://127.0.0.1:3001/health && echo
curl -s -o /dev/null -w "Dashboard HTTP %{http_code}\n" http://127.0.0.1/
sudo docker compose exec -T db psql -U admin -d iot_db -c "select column_name from information_schema.columns where table_name='telemetry' and column_name='fill_pct';"
sudo docker compose exec -T mqtt mosquitto_sub -h 127.0.0.1 -t 'lora/gateway_01/+/telemetry' -v -C 1 -W 40
```

Esperado: 5 contenedores `healthy`, `{"status":"healthy"...}`, dashboard `HTTP 200`, una fila con `fill_pct`, y telemetría MQTT (`...TOF...,FL...`).

Desde tu PC: `http://IP_DE_LA_VPS/` para el dashboard y `http://IP_DE_LA_VPS:3001/api/v1` para la API (configúralo también en los ajustes de la app móvil).

---

## 7. Después de desplegar (hardware / dashboard)

1. Portal del gateway → **Whitelist** → autorizar `N4`. Si no está, el gateway guarda el paquete pero no publica MQTT y el watchdog lo marca Offline en ~70–75 s.
2. Portal del nodo → confirmar **Identificador del Nodo = N4**. Si el ESP32 guardaba `N3` en NVS, regrabarlo no basta: usa *Restablecer* o cambia el ID en el portal.
3. Dashboard → **Dispositivos → Dispositivos Descubiertos** → botón **Registrar** en `N4` si aparece como nuevo.
4. Verificar en MQTT: `lora/gateway_01/N4/telemetry` debe traer `...,TOF1,IR1,FL100,...`.
5. Prueba de caída: apagar el nodo y esperar ~70–75 s desde el último reporte para verlo como desconectado.

---

## 8. Backup y restauración

### Crear backup en la VPS

```bash
mkdir -p /root/ecolora-backup
cd /opt/ecolora
sudo docker compose exec -T db pg_dump -U admin -d iot_db -Fc > /root/ecolora-backup/iot_db.dump
sudo docker run --rm -v ecolora_influxdb_data:/data -v /root/ecolora-backup:/backup alpine:3.20 sh -c "tar -czf /backup/influxdb_data.tar.gz -C /data ."
sudo docker run --rm -v ecolora_mosquitto_data:/data -v /root/ecolora-backup:/backup alpine:3.20 sh -c "tar -czf /backup/mosquitto_data.tar.gz -C /data ."
sudo tar -czf /root/ecolora-backup/configs.tar.gz docker-compose.yml mosquitto web_app/nginx.conf web_app/.env.production backend/.env.example scripts/deploy.sh
```

### Bajarlo a Windows (PuTTY)

```powershell
pscp -pw TU_PASSWORD root@IP:/root/ecolora-backup/* .\BACKUP_VPS_179-197-88-129\db\
```

Ya existe una copia descargada en `BACKUP_VPS_179-197-88-129/` con DB, volúmenes, configuraciones y binarios (ver su `README.md`).

### Restaurar

```bash
cd /opt/ecolora
# Base de datos:
sudo docker compose exec -T db pg_restore -U admin -d iot_db --clean --if-exists < /root/ecolora-backup/iot_db.dump

# Un volumen (ejemplo InfluxDB):
sudo docker compose stop influxdb
sudo docker run --rm -v ecolora_influxdb_data:/data -v /root/ecolora-backup:/backup alpine:3.20 sh -c "cd /data && tar -xzf /backup/influxdb_data.tar.gz"
sudo docker compose start influxdb
```

---

## 9. Problemas típicos

| Síntoma | Solución rápida |
|---------|-----------------|
| `docker compose ps` muestra `unhealthy` | `docker compose logs -f <servicio>`; casi siempre es DB/MQTT aún no listo. Espera 30 s. |
| Dashboard abre pero API falla | Revisa `curl http://127.0.0.1:3001/health` y que el puerto 3001 esté abierto. |
| `fill_pct` no aparece en `telemetry` | No se corrió `prisma db push`; ejecuta el paso 5. |
| N4 no publica MQTT | Whitelist de `N4` en el portal del gateway y telemetría cada ~30 s. |
| Nodo sigue reportando `N3` | NVS viejo: cambia el ID en el portal del nodo o *Restablecer*. |
| GitHub Actions falla | `authorized_keys` vacío o secrets `VPS_*` mal puestos (ver paso 4). |
| Frontend muestra datos viejos | Cache del navegador: Ctrl+F5. Las variables de `web_app/.env.production` se hornean al compilar; cambiarlas exige `docker compose build frontend`. |
| Mosquitto lleno de logs | `docker compose exec mqtt sh -c "truncate -s 0 /mosquitto/log/mosquitto.log"`. |

---

## 10. Seguridad pendiente (no bloquea la demo)

- Las credenciales de Postgres, Influx y JWT están **en claro en `docker-compose.yml`** (versionado). Cámbialas antes de exponer la VPS públicamente.
- MQTT va por **1883 sin TLS y con `allow_anonymous true`**. Migrar a 8883 con `password_file` es recomendable.
- No hay dominio ni HTTPS; el dashboard se sirve por `http://IP`. WebSocket usa `ws://` en consecuencia.
- La contraseña de root **no está en ningún archivo del repo ni del backup**.

---

## Referencia rápida

| Servicio | Contenedor | Puerto | Volumen |
|----------|------------|--------|---------|
| PostgreSQL | `ecolora-db` | `127.0.0.1:5432` | `ecolora_postgres_data` |
| Mosquitto | `ecolora-mqtt` | `1883` | `ecolora_mosquitto_data`, `ecolora_mosquitto_log` |
| InfluxDB | `ecolora-influxdb` | `127.0.0.1:8086` | `ecolora_influxdb_data` |
| Backend | `ecolora-backend` | `3001` | — |
| Dashboard | `ecolora-frontend` | `80` | — |

IDs: gateway `gateway_01`, nodo `N4`. Tópicos: `lora/gateway_01/<ID>/telemetry`, `.../command`, `.../ack`, `lora/gateway_01/status|info|stats`.
