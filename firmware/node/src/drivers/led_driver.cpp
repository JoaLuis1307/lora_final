#include "led_driver.h"
#include "../../config.h"

// Nivel electrico de los LEDs segun el montaje real.
// Nota: el LED azul integrado de la placa comparte GPIO 2 con LED_VERDE.
#if LED_ACTIVE_HIGH
#define LED_ON  HIGH
#define LED_OFF LOW
#else
#define LED_ON  LOW
#define LED_OFF HIGH
#endif

static const unsigned long NIVEL_FALLO_BLINK_MS = 500;  // sin lectura valida

static bool lora_blink_active = false;
static unsigned long lora_blink_start = 0;
static const unsigned long LORA_BLINK_DURATION = 200;

enum NivelLedEstado {
  NIVEL_INICIAL,  // obliga a aplicar el estado en el primer update
  NIVEL_VERDE,    // contenedor vacio (TOF ~1000 mm)
  NIVEL_ROJO,     // contenedor lleno / objeto cerca
  NIVEL_ROJO_INTERMITENTE_FALLO
};

static NivelLedEstado nivel_estado = NIVEL_INICIAL;
static bool nivel_blink_on = false;
static unsigned long nivel_blink_start = 0;

void node_led_init() {
  pinMode(LED_ROJO, OUTPUT);
  pinMode(LED_VERDE, OUTPUT);
  pinMode(LED_AZUL, OUTPUT);

  // No asumir "disponible" al despertar: dejar todos apagados hasta que
  // node_led_update() aplique la lectura real del TOF.
  nivel_estado = NIVEL_INICIAL;
  nivel_blink_on = false;
  nivel_blink_start = millis();

  digitalWrite(LED_ROJO, LED_OFF);
  digitalWrite(LED_VERDE, LED_OFF);
  digitalWrite(LED_AZUL, LED_OFF);

  Serial.println("LEDs init: R=" + String(LED_ROJO) +
                 " V=" + String(LED_VERDE) +
                 " A=" + String(LED_AZUL));
}

void node_led_lleno_on()  { digitalWrite(LED_ROJO, LED_ON); }
void node_led_lleno_off() { digitalWrite(LED_ROJO, LED_OFF); }

void node_led_disponible_on()  { digitalWrite(LED_VERDE, LED_ON); }
void node_led_disponible_off() { digitalWrite(LED_VERDE, LED_OFF); }

void node_led_lora_on()  {
  lora_blink_active = false;
  digitalWrite(LED_AZUL, LED_ON);
}
void node_led_lora_off() {
  lora_blink_active = false;
  digitalWrite(LED_AZUL, LED_OFF);
}

void node_led_lora_blink() {
  lora_blink_active = true;
  lora_blink_start = millis();
  digitalWrite(LED_AZUL, LED_ON);
}

static void nivel_set_state(NivelLedEstado estado, unsigned long now) {
  if (estado == nivel_estado) {
    // Unico parpadeo: fallo de lectura (nunca simular "disponible").
    if (estado == NIVEL_ROJO_INTERMITENTE_FALLO &&
        now - nivel_blink_start >= NIVEL_FALLO_BLINK_MS) {
      nivel_blink_start = now;
      nivel_blink_on = !nivel_blink_on;
      if (nivel_blink_on) node_led_lleno_on();
      else node_led_lleno_off();
    }
    return;
  }

  nivel_estado = estado;
  nivel_blink_start = now;
  nivel_blink_on = true;

  switch (estado) {
    case NIVEL_VERDE:
      node_led_lleno_off();
      node_led_disponible_on();
      break;
    case NIVEL_ROJO:
      node_led_lleno_on();
      node_led_disponible_off();
      break;
    default:  // NIVEL_INICIAL y NIVEL_ROJO_INTERMITENTE_FALLO
      node_led_disponible_off();
      node_led_lleno_on();
      break;
  }
}

static const char* nivel_nombre(NivelLedEstado estado) {
  switch (estado) {
    case NIVEL_VERDE: return "VERDE (vacio)";
    case NIVEL_ROJO: return "ROJO (lleno/cerca)";
    case NIVEL_ROJO_INTERMITENTE_FALLO: return "ROJO intermitente (sin lectura)";
    default: return "INICIAL";
  }
}

static void nivel_apply(NivelLedEstado estado, unsigned long now, uint16_t distance_mm) {
  if (estado != nivel_estado) {
    // Mostrar en centimetros; el umbral interno sigue siendo en mm.
    Serial.print("[LED] distancia=");
    Serial.print(distance_mm / 10.0f, 1);
    Serial.print(" cm (umbral ");
    Serial.print(FULL_THRESHOLD_MM / 10.0f, 1);
    Serial.print(" cm) -> ");
    Serial.println(nivel_nombre(estado));
  }
  nivel_set_state(estado, now);
}

void node_led_update(uint16_t distance_mm) {
  unsigned long now = millis();

  if (distance_mm == 0) {
    // Sin lectura valida: rojo intermitente, nunca verde.
    nivel_apply(NIVEL_ROJO_INTERMITENTE_FALLO, now, distance_mm);
  } else {
    // Umbral unico e inmediato: 10 cm o menos = lleno (rojo); mas lejos = verde.
    // Incluye 0 mm: objeto pegado al sensor tambien es lleno.
    nivel_apply(distance_mm <= FULL_THRESHOLD_MM ? NIVEL_ROJO : NIVEL_VERDE,
                now, distance_mm);
  }

  // LoRa blink no bloqueante
  if (lora_blink_active && (now - lora_blink_start >= LORA_BLINK_DURATION)) {
    digitalWrite(LED_AZUL, LED_OFF);
    lora_blink_active = false;
  }
}
