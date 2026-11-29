/**
 * Contrato de llenado compartido con firmware/node/config.h y
 * backend/src/config/thresholds.ts. No editable desde el navegador:
 * el nodo es la fuente de verdad del estado del contenedor.
 */
export const CONTAINER_HEIGHT_CM = 100;
export const CONTAINER_FULL_CM = 10;
export const FULL_FILL_PCT = 100;
export const NO_FILL_PCT = -1;

/** Alcance del VL53L0X; por encima de 100 cm el contenedor se considera vacío. */
export const MAX_VALID_DISTANCE_CM = 200;
