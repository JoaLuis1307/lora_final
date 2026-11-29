import {
  CONTAINER_FULL_CM,
  CONTAINER_HEIGHT_CM,
  FULL_FILL_PCT,
  MAX_VALID_DISTANCE_CM,
  NO_FILL_PCT,
} from '../config/container';

export { CONTAINER_FULL_CM, CONTAINER_HEIGHT_CM, FULL_FILL_PCT, MAX_VALID_DISTANCE_CM, NO_FILL_PCT };

export interface FillTelemetry {
  /** Campo FL enviado por el nodo y persistido por el backend. */
  fill_pct?: number | null;
  fill?: number | null;
  tof_cm?: number | null;
  ultrasonic_cm?: number | null;
}

const normalizeFill = (value: unknown): number | undefined => {
  const n = typeof value === 'string' ? Number(value) : value;
  if (typeof n !== 'number' || !Number.isFinite(n)) return undefined;
  if (n === NO_FILL_PCT) return NO_FILL_PCT;
  return Math.max(0, Math.min(FULL_FILL_PCT, Math.round(n)));
};

/**
 * Misma fórmula del firmware, sin localStorage:
 *   fill% = (ALTURA - distancia) / (ALTURA - LLENO) * 100
 * -1 = sin lectura. Se trunca para que 10.1 cm sea 99% y el LED siga verde.
 */
export const calculateFillPercentage = (distance?: number | null): number => {
  const d = typeof distance === 'string' ? Number(distance) : distance;
  if (typeof d !== 'number' || !Number.isFinite(d) || d <= 0) return NO_FILL_PCT;
  const span = CONTAINER_HEIGHT_CM - CONTAINER_FULL_CM;
  if (span <= 0) return NO_FILL_PCT;
  if (d <= CONTAINER_FULL_CM) return FULL_FILL_PCT;
  if (d >= CONTAINER_HEIGHT_CM) return 0;
  return Math.max(0, Math.min(FULL_FILL_PCT - 1, Math.floor(((CONTAINER_HEIGHT_CM - d) / span) * 100)));
};

export const getValidFillDistance = (telemetry?: FillTelemetry | null): number | undefined => {
  if (!telemetry) return undefined;
  // El TOF manda el nivel; el ultrasonido queda solo como respaldo legacy.
  const tof = typeof telemetry.tof_cm === 'string' ? Number(telemetry.tof_cm) : telemetry.tof_cm;
  if (typeof tof === 'number' && Number.isFinite(tof) && tof > 0 && tof <= MAX_VALID_DISTANCE_CM) return tof;
  const ultrasonic = typeof telemetry.ultrasonic_cm === 'string' ? Number(telemetry.ultrasonic_cm) : telemetry.ultrasonic_cm;
  if (typeof ultrasonic === 'number' && Number.isFinite(ultrasonic) && ultrasonic > 0 && ultrasonic <= MAX_VALID_DISTANCE_CM) {
    return ultrasonic;
  }
  return undefined;
};

/** Único punto de entrada para el dashboard: prioriza FL, calcula si falta. */
export const getFillPercentage = (telemetry?: FillTelemetry | null): number => {
  if (!telemetry) return NO_FILL_PCT;
  const reported = normalizeFill(telemetry.fill_pct ?? telemetry.fill);
  if (reported !== undefined && reported >= 0) return reported;
  const distance = getValidFillDistance(telemetry);
  return distance === undefined ? NO_FILL_PCT : calculateFillPercentage(distance);
};

/** Etiqueta coherente con los LEDs: rojo=lleno, verde=vacío, parpadeo=sin lectura. */
export const getFillLabel = (percent: number): string => {
  if (percent === NO_FILL_PCT || percent < 0) return 'Sin lectura';
  if (percent >= FULL_FILL_PCT) return 'Lleno (rojo)';
  if (percent === 0) return 'Vacío (verde)';
  return `${percent}%`;
};
