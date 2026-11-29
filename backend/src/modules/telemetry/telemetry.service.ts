import { FastifyInstance } from 'fastify';
import { db, Telemetry } from '../../db/db';
import { config } from '../../config/env';
import { influxService } from '../../db/influx';
import { devicesService } from '../devices/devices.service';
import { computeFillPercent, normalizeFillPercent, FULL_FILL_PCT, NO_FILL_PCT } from '../../config/thresholds';

export const telemetryService = {
  
  /**
   * Save telemetry data in SQL/local DB and/or InfluxDB
   */
  async saveTelemetry(fastify: FastifyInstance, telemetry: Omit<Telemetry, 'id'>): Promise<Telemetry> {
    let telemetryToSave = { ...telemetry };

    // 1. Try to save to InfluxDB if it is active
    if (influxService.isActive()) {
      fastify.log.info(`[INFLUXDB] 1. Guardando telemetría en InfluxDB para ${telemetry.device_id}...`);
      await influxService.writeTelemetry(telemetry.device_id, telemetry);
      
      // 2. Query the absolute latest data back from InfluxDB to serve as the source of truth
      try {
        const latestFromInflux = await influxService.queryLatestTelemetry(telemetry.device_id);
        if (latestFromInflux) {
          fastify.log.info(`[INFLUXDB] 2. Telemetría recuperada con éxito de InfluxDB para ${telemetry.device_id}: T=${latestFromInflux.temperature}, H=${latestFromInflux.humidity}, RSSI=${latestFromInflux.rssi}`);
          
          telemetryToSave = {
            device_id: latestFromInflux.device_id ?? telemetry.device_id,
            sequence: latestFromInflux.sequence !== undefined && latestFromInflux.sequence !== null ? Number(latestFromInflux.sequence) : telemetry.sequence,
            temperature: latestFromInflux.temperature !== undefined && latestFromInflux.temperature !== null ? Number(latestFromInflux.temperature) : telemetry.temperature,
            humidity: latestFromInflux.humidity !== undefined && latestFromInflux.humidity !== null ? Number(latestFromInflux.humidity) : telemetry.humidity,
            air_quality: latestFromInflux.air_quality !== undefined && latestFromInflux.air_quality !== null ? Number(latestFromInflux.air_quality) : telemetry.air_quality,
            ultrasonic_cm: latestFromInflux.ultrasonic_cm !== undefined && latestFromInflux.ultrasonic_cm !== null ? Number(latestFromInflux.ultrasonic_cm) : telemetry.ultrasonic_cm,
            tof_cm: latestFromInflux.tof_cm !== undefined && latestFromInflux.tof_cm !== null ? Number(latestFromInflux.tof_cm) : telemetry.tof_cm,
            fill_pct: latestFromInflux.fill_pct !== undefined && latestFromInflux.fill_pct !== null
              ? Number(latestFromInflux.fill_pct)
              : (telemetry.fill_pct ?? NO_FILL_PCT),
            obstacle: latestFromInflux.obstacle !== undefined && latestFromInflux.obstacle !== null ? Number(latestFromInflux.obstacle) : telemetry.obstacle,
            altitude: latestFromInflux.altitude !== undefined && latestFromInflux.altitude !== null ? Number(latestFromInflux.altitude) : telemetry.altitude,
            satellites: latestFromInflux.satellites !== undefined && latestFromInflux.satellites !== null ? Number(latestFromInflux.satellites) : telemetry.satellites,
            rssi: latestFromInflux.rssi !== undefined && latestFromInflux.rssi !== null ? Number(latestFromInflux.rssi) : telemetry.rssi,
            snr: latestFromInflux.snr !== undefined && latestFromInflux.snr !== null ? Number(latestFromInflux.snr) : telemetry.snr,
            pkts: latestFromInflux.pkts !== undefined && latestFromInflux.pkts !== null ? Number(latestFromInflux.pkts) : telemetry.pkts,
            crc_ok: telemetry.crc_ok ?? 1,
            crc_err: telemetry.crc_err ?? 0,
            source_timestamp_ms: latestFromInflux.source_timestamp_ms !== undefined && latestFromInflux.source_timestamp_ms !== null ? Number(latestFromInflux.source_timestamp_ms) : telemetry.source_timestamp_ms,
            spreading_factor: latestFromInflux.spreading_factor !== undefined && latestFromInflux.spreading_factor !== null ? Number(latestFromInflux.spreading_factor) : telemetry.spreading_factor,
            bandwidth_hz: latestFromInflux.bandwidth_hz !== undefined && latestFromInflux.bandwidth_hz !== null ? Number(latestFromInflux.bandwidth_hz) : telemetry.bandwidth_hz,
            coding_rate: latestFromInflux.coding_rate !== undefined && latestFromInflux.coding_rate !== null ? Number(latestFromInflux.coding_rate) : telemetry.coding_rate,
            tx_power_dbm: latestFromInflux.tx_power_dbm !== undefined && latestFromInflux.tx_power_dbm !== null ? Number(latestFromInflux.tx_power_dbm) : telemetry.tx_power_dbm,
            battery: latestFromInflux.battery !== undefined && latestFromInflux.battery !== null ? Number(latestFromInflux.battery) : telemetry.battery,
            battery_pct: (() => {
              const fromInflux = latestFromInflux.battery_pct;
              if (fromInflux !== undefined && fromInflux !== null) {
                const pct = Number(fromInflux);
                // Older points stored 0 when only voltage was known: keep the computed SoC.
                if (Number.isFinite(pct) && (pct > 0 || !telemetry.battery_pct)) return pct;
              }
              return telemetry.battery_pct;
            })(),
            batt_current_ma: latestFromInflux.batt_current_ma !== undefined && latestFromInflux.batt_current_ma !== null ? Number(latestFromInflux.batt_current_ma) : telemetry.batt_current_ma,
            batt_power_mw: latestFromInflux.batt_power_mw !== undefined && latestFromInflux.batt_power_mw !== null ? Number(latestFromInflux.batt_power_mw) : telemetry.batt_power_mw,
            batt_remaining_mah: latestFromInflux.batt_remaining_mah !== undefined && latestFromInflux.batt_remaining_mah !== null ? Number(latestFromInflux.batt_remaining_mah) : telemetry.batt_remaining_mah,
            batt_consumed_mah: latestFromInflux.batt_consumed_mah !== undefined && latestFromInflux.batt_consumed_mah !== null ? Number(latestFromInflux.batt_consumed_mah) : telemetry.batt_consumed_mah,
            batt_runtime_min: latestFromInflux.batt_runtime_min !== undefined && latestFromInflux.batt_runtime_min !== null ? Number(latestFromInflux.batt_runtime_min) : telemetry.batt_runtime_min,
            batt_energy_consumed_mwh: latestFromInflux.batt_energy_consumed_mwh !== undefined && latestFromInflux.batt_energy_consumed_mwh !== null ? Number(latestFromInflux.batt_energy_consumed_mwh) : telemetry.batt_energy_consumed_mwh,
            batt_energy_total_mwh: latestFromInflux.batt_energy_total_mwh !== undefined && latestFromInflux.batt_energy_total_mwh !== null ? Number(latestFromInflux.batt_energy_total_mwh) : telemetry.batt_energy_total_mwh,
            batt_low: latestFromInflux.batt_low !== undefined && latestFromInflux.batt_low !== null ? Number(latestFromInflux.batt_low) : telemetry.batt_low,
            batt_critical: latestFromInflux.batt_critical !== undefined && latestFromInflux.batt_critical !== null ? Number(latestFromInflux.batt_critical) : telemetry.batt_critical,
            timestamp: latestFromInflux.timestamp ? new Date(latestFromInflux.timestamp).toISOString() : telemetry.timestamp
          };
        } else {
          fastify.log.warn(`[INFLUXDB] No se pudo encontrar registro tras guardar telemetría para ${telemetry.device_id}, usando payload original.`);
        }
      } catch (err) {
        fastify.log.error(`[INFLUXDB] Error leyendo de vuelta desde InfluxDB para ${telemetry.device_id}: ${err}`);
      }
    }

    // 3. Save in base DB mode as well for unified API querying or fallback
    if (config.db.mode === 'prisma') {
      const newTelemetry = await fastify.prisma.telemetry.create({
        data: {
          device_id: telemetryToSave.device_id,
          sequence: telemetryToSave.sequence,
          temperature: telemetryToSave.temperature,
          humidity: telemetryToSave.humidity,
          air_quality: telemetryToSave.air_quality,
          ultrasonic_cm: telemetryToSave.ultrasonic_cm,
          tof_cm: telemetryToSave.tof_cm,
          fill_pct: telemetryToSave.fill_pct ?? NO_FILL_PCT,
          obstacle: telemetryToSave.obstacle,
          altitude: telemetryToSave.altitude,
          satellites: telemetryToSave.satellites,
          rssi: telemetryToSave.rssi,
          snr: telemetryToSave.snr,
          pkts: telemetryToSave.pkts,
          crc_ok: telemetryToSave.crc_ok ?? 1,
          crc_err: telemetryToSave.crc_err ?? 0,
          source_timestamp_ms: telemetryToSave.source_timestamp_ms,
          spreading_factor: telemetryToSave.spreading_factor,
          bandwidth_hz: telemetryToSave.bandwidth_hz,
          coding_rate: telemetryToSave.coding_rate,
          tx_power_dbm: telemetryToSave.tx_power_dbm,
          battery: telemetryToSave.battery ?? 0,
          battery_pct: telemetryToSave.battery_pct ?? 0,
          batt_current_ma: telemetryToSave.batt_current_ma ?? 0,
          batt_power_mw: telemetryToSave.batt_power_mw ?? 0,
          batt_remaining_mah: telemetryToSave.batt_remaining_mah ?? 0,
          batt_consumed_mah: telemetryToSave.batt_consumed_mah ?? 0,
          batt_runtime_min: telemetryToSave.batt_runtime_min ?? 0,
          batt_energy_consumed_mwh: telemetryToSave.batt_energy_consumed_mwh ?? 0,
          batt_energy_total_mwh: telemetryToSave.batt_energy_total_mwh ?? 0,
          batt_low: telemetryToSave.batt_low ?? 0,
          batt_critical: telemetryToSave.batt_critical ?? 0,
          timestamp: telemetryToSave.timestamp ? new Date(telemetryToSave.timestamp) : new Date()
        }
      });
      return newTelemetry as unknown as Telemetry;
    } else {
      return db.saveTelemetry(telemetryToSave);
    }
  },

  /**
   * Fetch the most recent telemetry readings for all devices
   */
  async getLatestTelemetry(fastify: FastifyInstance): Promise<Record<string, Telemetry>> {
    if (config.db.mode === 'prisma') {
      // Find latest telemetry per device
      // Since prisma doesn't support raw DISTINCT ON directly without raw queries in postgres,
      // we can perform a clean raw query or a group query. In PostgreSQL, DISTINCT ON is highly performant.
      try {
        const rawLatest = await fastify.prisma.$queryRawUnsafe<any[]>(`
          SELECT DISTINCT ON (device_id) *
          FROM telemetry
          ORDER BY device_id, timestamp DESC
        `);

        const latestMap: Record<string, Telemetry> = {};
        for (const t of rawLatest) {
          latestMap[t.device_id] = {
            id: t.id,
            device_id: t.device_id,
            sequence: t.sequence,
            temperature: Number(t.temperature),
            humidity: Number(t.humidity),
            air_quality: t.air_quality,
            ultrasonic_cm: Number(t.ultrasonic_cm),
            tof_cm: Number(t.tof_cm),
            fill_pct: t.fill_pct !== undefined && t.fill_pct !== null ? Number(t.fill_pct) : NO_FILL_PCT,
            obstacle: t.obstacle,
            altitude: Number(t.altitude),
            satellites: t.satellites,
            rssi: t.rssi,
            snr: Number(t.snr),
            pkts: t.pkts,
            crc_ok: t.crc_ok,
            crc_err: t.crc_err,
            source_timestamp_ms: Number(t.source_timestamp_ms ?? 0),
            spreading_factor: Number(t.spreading_factor ?? 0),
            bandwidth_hz: Number(t.bandwidth_hz ?? 0),
            coding_rate: Number(t.coding_rate ?? 0),
            tx_power_dbm: Number(t.tx_power_dbm ?? 0),
            battery: Number(t.battery ?? 0),
            battery_pct: Number(t.battery_pct ?? 0),
            batt_current_ma: Number(t.batt_current_ma ?? 0),
            batt_power_mw: Number(t.batt_power_mw ?? 0),
            batt_remaining_mah: Number(t.batt_remaining_mah ?? 0),
            batt_consumed_mah: Number(t.batt_consumed_mah ?? 0),
            batt_runtime_min: Number(t.batt_runtime_min ?? 0),
            batt_energy_consumed_mwh: Number(t.batt_energy_consumed_mwh ?? 0),
            batt_energy_total_mwh: Number(t.batt_energy_total_mwh ?? 0),
            batt_low: Number(t.batt_low ?? 0),
            batt_critical: Number(t.batt_critical ?? 0),
            timestamp: t.timestamp.toISOString()
          };
        }
        return latestMap;
      } catch (err) {
        // Fallback simple query
        fastify.log.warn(`[PRISMA] Error fetching distinct telemetry, using simple fallback: ${err}`);
        const allTelemetry = await fastify.prisma.telemetry.findMany({
          orderBy: { timestamp: 'desc' }
        });
        const latestMap: Record<string, Telemetry> = {};
        for (const t of allTelemetry) {
          if (!latestMap[t.device_id]) {
            latestMap[t.device_id] = t as unknown as Telemetry;
          }
        }
        return latestMap;
      }
    } else {
      return db.getLatestTelemetry();
    }
  },

  /**
   * Fetch timeline historical telemetry for a specific device
   */
  async getTelemetryHistory(fastify: FastifyInstance, deviceId: string, range: string = '24h'): Promise<Telemetry[]> {
    // Determine range minutes
    const RANGE_MINUTES: Record<string, number> = {
      '5m': 5,
      '15m': 15,
      '1h': 60,
      '5h': 300,
      '6h': 360,
      '24h': 1440,
      '7d': 10080,
    };
    const minutes = RANGE_MINUTES[range] ?? (parseInt(range, 10) || 1440);

    // 1. Try to read from InfluxDB if active
    if (influxService.isActive()) {
      const influxHistory = await influxService.queryTelemetryHistory(deviceId, minutes);
      if (influxHistory.length > 0) {
        return influxHistory;
      }
    }

    // 2. Fallback to SQL or JSON DB
    if (config.db.mode === 'prisma') {
      const cutoff = new Date(Date.now() - minutes * 60 * 1000);
      const history = await fastify.prisma.telemetry.findMany({
        where: {
          device_id: deviceId,
          timestamp: { gte: cutoff }
        },
        orderBy: { timestamp: 'asc' }
      });
      return history as unknown as Telemetry[];
    } else {
      return db.getTelemetryHistory(deviceId, range);
    }
  },

  /**
   * Fetch all telemetry stats for a given range, organized by device
   */
  async getAllStats(fastify: FastifyInstance, range: string = '5m'): Promise<Record<string, any[]>> {
    const RANGE_MINUTES: Record<string, number> = {
      '5m': 5,
      '15m': 15,
      '1h': 60,
      '5h': 300,
      '6h': 360,
      '24h': 1440,
      '7d': 10080,
    };
    const minutes = RANGE_MINUTES[range] ?? (parseInt(range, 10) || 5);
    const stats: Record<string, any[]> = {};

    // 1. Try InfluxDB first
    if (influxService.isActive()) {
      const raw = await influxService.queryAllTelemetryHistory(minutes);
      for (const entry of raw) {
        const devId = entry.device_id || 'unknown';
        if (!stats[devId]) stats[devId] = [];
        stats[devId].push(entry);
      }
      if (Object.keys(stats).length > 0) return stats;
    }

    // 2. Fallback to SQL / JSON DB
    const devices = await devicesService.getDevices(fastify);
    for (const device of devices) {
      const history = await this.getTelemetryHistory(fastify, device.device_id, range);
      if (history.length > 0) {
        stats[device.device_id] = history;
      }
    }

    return stats;
  },

  /**
   * MQTT listener callback: Processes incoming node telemetry
   */
  async processNodeTelemetry(fastify: FastifyInstance, nodeId: string, data: any, gatewayId?: string) {
    try {
      const normalizedGatewayId = gatewayId?.trim() || undefined;
      const devices = await devicesService.getDevices(fastify);
      const device = devices.find(d => d.device_id === nodeId);

      // 0. Resolve battery state-of-charge (0-100) BEFORE building the entry so
      // `battery_pct` is never persisted as 0 when only voltage was reported.
      // Priority: explicit percentage (battery_pct/BATP) > battery_level > percentage > voltage.
      const toNumber = (value: unknown): number | undefined => {
        const n = typeof value === 'string' ? Number(value) : value;
        return typeof n === 'number' && Number.isFinite(n) ? n : undefined;
      };
      const explicitPct = toNumber(data.battery_pct ?? data.BATP ?? data.batp ?? data.batteryPercent);
      const explicitLevel = toNumber(data.battery_level);
      const rawBattery = toNumber(data.battery);
      const sequenceValue = toNumber(data.sequence) ?? 0;

      // El campo FL del nodo es la fuente de verdad del llenado. Si es un
      // reporte antiguo sin FL, se calcula con la misma fórmula usando TOF.
      const reportedFill = normalizeFillPercent(data.fill_pct ?? data.FL);
      const tofDistance = toNumber(data.tof_cm);
      const ultrasonicDistance = toNumber(data.ultrasonic_cm);
      const fallbackDistance = tofDistance !== undefined && tofDistance > 0
        ? tofDistance
        : (ultrasonicDistance !== undefined && ultrasonicDistance > 0 ? ultrasonicDistance : undefined);
      const fill_pct = reportedFill !== undefined && reportedFill >= 0
        ? reportedFill
        : (fallbackDistance !== undefined ? computeFillPercent(fallbackDistance) : NO_FILL_PCT);

      let battery_level = 100;
      if (explicitPct !== undefined) {
        battery_level = Math.round(Math.max(0, Math.min(100, explicitPct)));
      } else if (explicitLevel !== undefined) {
        battery_level = Math.round(Math.max(0, Math.min(100, explicitLevel)));
      } else if (rawBattery !== undefined) {
        if (rawBattery > 5.0) {
          // Viene directamente en porcentaje (ej. 85%)
          battery_level = Math.round(Math.max(0, Math.min(100, rawBattery)));
        } else if (rawBattery > 0) {
          // Viene en formato voltaje (ej. 3.63V). Mapeamos de 3.0V (0%) a 4.2V (100%)
          const percentage = ((rawBattery - 3.0) / (4.2 - 3.0)) * 100;
          battery_level = Math.round(Math.max(0, Math.min(100, percentage)));
        }
      } else {
        // Fallback estimado basado en secuencia
        battery_level = 95 - Math.min(15, Math.floor(sequenceValue / 100));
      }

      // 1. Format telemetry entry
      const telemetryEntry = {
        device_id: nodeId,
        sequence: sequenceValue,
        temperature: Number(data.temperature ?? 24),
        humidity: Number(data.humidity ?? 50),
        air_quality: Number(data.air_quality ?? 100),
        ultrasonic_cm: Number(data.ultrasonic_cm ?? data.tof_cm ?? 0),
        tof_cm: Number(data.tof_cm ?? data.ultrasonic_cm ?? 0),
        fill_pct,
        obstacle: Number(data.obstacle || 0),
        altitude: Number(data.altitude ?? 2335),
        satellites: Number(data.satellites ?? 10),
        rssi: Number(data.rssi ?? -70),
        snr: Number(data.snr ?? 8.0),
        pkts: Number(data.pkts ?? 1),
        crc_ok: Number(data.crc_ok ?? 1),
        crc_err: Number(data.crc_err ?? 0),
        source_timestamp_ms: Number(data.source_timestamp_ms ?? 0),
        spreading_factor: Number(data.spreading_factor ?? 0),
        bandwidth_hz: Number(data.bandwidth_hz ?? 0),
        coding_rate: Number(data.coding_rate ?? 0),
        tx_power_dbm: Number(data.tx_power_dbm ?? 0),
        battery: Number(data.battery ?? 0),
        battery_pct: battery_level,
        batt_current_ma: Number(data.batt_current_ma ?? 0),
        batt_power_mw: Number(data.batt_power_mw ?? 0),
        batt_remaining_mah: Number(data.batt_remaining_mah ?? 0),
        batt_consumed_mah: Number(data.batt_consumed_mah ?? 0),
        batt_runtime_min: Number(data.batt_runtime_min ?? 0),
        batt_energy_consumed_mwh: Number(data.batt_energy_consumed_mwh ?? 0),
        batt_energy_total_mwh: Number(data.batt_energy_total_mwh ?? 0),
        batt_low: Number(data.batt_low ?? 0),
        batt_critical: Number(data.batt_critical ?? 0),
        timestamp: new Date().toISOString()
      };

      // 2. Save in database
      const savedTelemetry = await this.saveTelemetry(fastify, telemetryEntry);
      
      // 3. Estado: el contenedor se considera lleno exactamente cuando el LED
      // del nodo está rojo (FL=100 / 10 cm), no a 15 cm. Sin lectura (FL=-1)
      // también se marca Warning, igual que el parpadeo rojo del hardware.
      let status: 'Online' | 'Warning' | 'Offline' = 'Online';
      if (
        fill_pct === NO_FILL_PCT ||
        fill_pct >= FULL_FILL_PCT ||
        battery_level <= 15 ||
        telemetryEntry.rssi <= -95 ||
        telemetryEntry.snr <= 1.0
      ) {
        status = 'Warning';
      }

      // Extract dynamic GPS coordinates sent by MQTT broker
      let gpsLat: number | undefined = undefined;
      let gpsLng: number | undefined = undefined;

      if (typeof data.latitude === 'number' && data.latitude !== 0) {
        gpsLat = data.latitude;
      } else if (typeof data.la === 'number' && data.la !== 0) {
        gpsLat = data.la;
      }

      if (typeof data.longitude === 'number' && data.longitude !== 0) {
        gpsLng = data.longitude;
      } else if (typeof data.lo === 'number' && data.lo !== 0) {
        gpsLng = data.lo;
      }

      // 4. Update or Auto-Register Device

      if (device) {
        const deviceUpdates: Partial<any> = {
          status,
          signal_strength: telemetryEntry.rssi,
          battery_level,
          last_seen: new Date().toISOString(),
          gateway_id: normalizedGatewayId || device.gateway_id || null
        };

        // Si el broker envió coordenadas GPS dinámicas en la trama (no cero), las usamos.
        // Si no las envió (o envió 0), mantenemos las coordenadas registradas en base de datos.
        // Si tampoco hay coordenadas en la base de datos (son 0 o nulas), usamos por mientras la ubicación de Plaza Yanahuara.
        const currentLat = gpsLat !== undefined ? gpsLat : (device.latitude && device.latitude !== 0 ? device.latitude : -16.3888);
        const currentLng = gpsLng !== undefined ? gpsLng : (device.longitude && device.longitude !== 0 ? device.longitude : -71.5415);
        
        deviceUpdates.latitude = currentLat;
        deviceUpdates.longitude = currentLng;
        
        // Sincronizar dinámicamente las coordenadas del MapPoint enlazado para actualizar el mapa 3D en tiempo real
        if (device.map_point_id) {
          try {
            await devicesService.updateMapPoint(fastify, device.map_point_id, {
              latitude: currentLat,
              longitude: currentLng
            });
            if (gpsLat !== undefined && gpsLng !== undefined) {
              fastify.log.info(`[GPS] Coordenadas del punto de mapa [ID: ${device.map_point_id}] actualizadas con GPS real a: ${gpsLat}, ${gpsLng}`);
            } else {
              fastify.log.info(`[GPS] Usando ubicación guardada/temporal para el punto de mapa [ID: ${device.map_point_id}]: ${currentLat}, ${currentLng}`);
            }
          } catch (err) {
            fastify.log.error(`[GPS] Error actualizando coordenadas de MapPoint para ${nodeId}: ${err}`);
          }
        }

        await devicesService.updateDevice(fastify, nodeId, deviceUpdates);
      } else {
        // DO NOT Auto-Register in DB! Instead, put in memory discovery queue!
        await devicesService.addDiscoveredDevice(fastify, {
          device_id: nodeId,
          type: 'Nodo Sensor',
          battery_level,
          signal_strength: telemetryEntry.rssi,
          gateway_id: normalizedGatewayId || null
        });
        fastify.log.info(`[MQTT] Nuevo dispositivo [${nodeId}] detectado pero NO registrado. Guardado en la cola de descubrimiento.`);
      }

      // 5. Broadcast to connected WebSocket clients in real-time!
      fastify.broadcast({
        event: 'telemetry',
        device_id: nodeId,
        data: {
          ...(savedTelemetry as any),
          fill_pct: (savedTelemetry as any)?.fill_pct ?? fill_pct,
          battery: battery_level,
          battery_level: battery_level,
          batt_current_ma: telemetryEntry.batt_current_ma,
          batt_power_mw: telemetryEntry.batt_power_mw,
          batt_remaining_mah: telemetryEntry.batt_remaining_mah,
          batt_consumed_mah: telemetryEntry.batt_consumed_mah,
          batt_runtime_min: telemetryEntry.batt_runtime_min,
          batt_energy_consumed_mwh: telemetryEntry.batt_energy_consumed_mwh,
          batt_energy_total_mwh: telemetryEntry.batt_energy_total_mwh,
          batt_low: telemetryEntry.batt_low,
          batt_critical: telemetryEntry.batt_critical
        }
      });
      
    } catch (err) {
      fastify.log.error(`[MQTT] Error procesando telemetría de nodo [${nodeId}]: ${err}`);
    }
  }
};
