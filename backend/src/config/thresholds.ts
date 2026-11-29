/**
 * Contrato de llenado de contenedores.
 *
 * Debe coincidir con firmware/node/config.h y web_app/src/config/container.ts.
 * El nodo calcula el porcentaje con la MISMA señal que decide el LED, lo envía
 * en el campo FL y el backend lo persiste/emite como `fill_pct`.
 */
export const CONTAINER_HEIGHT_CM = 100;
export const CONTAINER_FULL_CM = 10;
export const FULL_FILL_PCT = 100;
export const NO_FILL_PCT = -1;

/**
 * Normaliza un `fill_pct` recibido por MQTT (FL). Devuelve undefined si el
 * campo no existe o no es numérico, para permitir el fallback por distancia.
 */
export function normalizeFillPercent(value: unknown): number | undefined {
  const n = typeof value === 'string' ? Number(value) : value;
  if (typeof n !== 'number' || !Number.isFinite(n)) return undefined;
  if (n === NO_FILL_PCT) return NO_FILL_PCT;
  return Math.max(0, Math.min(FULL_FILL_PCT, Math.round(n)));
}

/**
 * Fallback para nodos antiguos que no envían FL. Usa la misma fórmula y
 * truncamiento que el firmware (101 mm => 99%, nunca 100%).
 * -1 = sin lectura válida.
 */
export function computeFillPercent(distanceCm: unknown): number {
  const d = typeof distanceCm === 'string' ? Number(distanceCm) : distanceCm;
  if (typeof d !== 'number' || !Number.isFinite(d) || d <= 0) return NO_FILL_PCT;
  const span = CONTAINER_HEIGHT_CM - CONTAINER_FULL_CM;
  if (span <= 0) return NO_FILL_PCT;
  if (d <= CONTAINER_FULL_CM) return FULL_FILL_PCT;
  if (d >= CONTAINER_HEIGHT_CM) return 0;
  return Math.max(0, Math.min(FULL_FILL_PCT - 1, Math.floor(((CONTAINER_HEIGHT_CM - d) / span) * 100)));
}
