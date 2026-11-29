#include "wifi_driver.h"
#include "../../config.h"
#include <Preferences.h>
#include <DNSServer.h>
#include <time.h>

static bool ap_active = false;
static bool sta_connected = false;
static bool retry_default_credentials = false;  // Alterna NVS / config.h al reconectar
static String ip_addr = "";
static Preferences prefs;
static DNSServer dns_server;

// Estado del boton
static int btn_state = 0;  // 0=esperando, 1=primer pulso, 2=esperando segundo
static unsigned long btn_timer = 0;
static bool last_btn_raw = false;
static unsigned long last_btn_change = 0;
static bool stable_pressed = false;
static bool confirm_armed = false;
static bool confirm_pressed = false;

// Modo confirmacion
static bool confirm_mode = false;
static unsigned long confirm_timer = 0;

void wifi_init() {
  // Leer configuracion guardada en NVS ("gw")
  prefs.begin("gw", true);
  bool ap_requested = prefs.getBool("ap_request", false);
  String saved_ssid = prefs.getString("w_ssid", WIFI_SSID);
  String saved_pass = prefs.getString("w_pass", WIFI_PASSWORD);
  String saved_ap_ssid = prefs.getString("ap_ssid", AP_SSID);
  String saved_ap_pass = prefs.getString("ap_pass", AP_PASSWORD);
  int saved_ap_ch = prefs.getInt("ap_ch", AP_CHANNEL);
  int saved_ap_max = prefs.getInt("ap_max", AP_MAX_CONN);
  prefs.end();

  if (saved_ap_ch < 1 || saved_ap_ch > 13) saved_ap_ch = AP_CHANNEL;
  if (saved_ap_max < 1 || saved_ap_max > 8) saved_ap_max = AP_MAX_CONN;
  if (saved_ap_ssid.length() == 0) saved_ap_ssid = AP_SSID;
  if (saved_ap_pass.length() < 8) saved_ap_pass = AP_PASSWORD;

  if (ap_requested) {
    // Borrar flag y entrar en modo AP
    prefs.begin("gw", false);
    prefs.putBool("ap_request", false);
    prefs.end();

    WiFi.mode(WIFI_AP);
    WiFi.softAP(saved_ap_ssid.c_str(), saved_ap_pass.c_str(), saved_ap_ch, 0, saved_ap_max);
    ap_active = true;
    ip_addr = WiFi.softAPIP().toString();
    dns_server.start(53, "*", WiFi.softAPIP());
    Serial.println("MODO AP por peticion del usuario");
    Serial.print("WiFi AP SSID: ");
    Serial.println(saved_ap_ssid);
    Serial.print("IP: ");
    Serial.println(WiFi.softAPIP());
    Serial.println("DNS: gateway.lora -> " + ip_addr);
    return;
  }

  if (saved_ssid.length() == 0) saved_ssid = WIFI_SSID;
  if (saved_pass.length() == 0) saved_pass = WIFI_PASSWORD;

  // Modo normal: STA
  WiFi.mode(WIFI_STA);
  Serial.print("Conectando WiFi STA a: ");
  Serial.println(saved_ssid);
  WiFi.begin(saved_ssid.c_str(), saved_pass.c_str());

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 10000) {
    delay(500);
    Serial.print(".");
  }

  // Si fallo con las credenciales de NVS y son distintas a las de config.h,
  // probar respaldo de config.h y actualizar NVS si conecta.
  if (WiFi.status() != WL_CONNECTED &&
      (saved_ssid != String(WIFI_SSID) || saved_pass != String(WIFI_PASSWORD))) {
    Serial.print("\nReintentando con credenciales por defecto config.h: ");
    Serial.println(WIFI_SSID);
    WiFi.disconnect();
    delay(100);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < 12000) {
      delay(500);
      Serial.print(".");
    }
    if (WiFi.status() == WL_CONNECTED) {
      prefs.begin("gw", false);
      prefs.putString("w_ssid", WIFI_SSID);
      prefs.putString("w_pass", WIFI_PASSWORD);
      prefs.end();
    }
  }

  if (WiFi.status() == WL_CONNECTED) {
    sta_connected = true;
    Serial.print("\nWiFi conectado: ");
    Serial.println(WiFi.localIP());
    Serial.print("WiFi SSID: ");
    Serial.println(WiFi.SSID());
    Serial.print("WiFi RSSI: ");
    Serial.print(WiFi.RSSI());
    Serial.println(" dBm");
    Serial.print("WiFi gateway: ");
    Serial.println(WiFi.gatewayIP());
    Serial.print("WiFi DNS: ");
    Serial.println(WiFi.dnsIP());
    ip_addr = WiFi.localIP().toString();
    configTime(0, 0, "pool.ntp.org", "time.nist.gov", "time.google.com");
    Serial.println("NTP sincronizacion UTC iniciada");
  } else {
    Serial.print("\nFallo WiFi. Estado=");
    Serial.println((int)WiFi.status());
  }
}

// === BOTON: deteccion doble pulsacion con debounce ===

void wifi_button_init() {
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  btn_state = 0;
  confirm_mode = false;
  last_btn_raw = false;
  stable_pressed = false;
  confirm_armed = false;
  last_btn_change = millis();
  Serial.print("Boton GPIO ");
  Serial.print(BUTTON_PIN);
  Serial.print(" = ");
  Serial.println(digitalRead(BUTTON_PIN));
}

// Estado estable del boton (sin delay, debounce por tiempo)
static bool read_button_stable() {
  bool raw = (digitalRead(BUTTON_PIN) == LOW);
  unsigned long now = millis();

  if (raw != last_btn_raw) {
    last_btn_change = now;
    last_btn_raw = raw;
  }

  // Necesita estar estable por 30ms
  if (now - last_btn_change >= 30) stable_pressed = raw;
  return stable_pressed;
}

// Detectar pulsacion larga (3 segundos)
static bool check_long_press() {
  return stable_pressed && millis() - last_btn_change >= 3000;
}

// Llamar desde app_loop() cada ciclo
void wifi_button_check() {
  bool pressed = read_button_stable();
  unsigned long now = millis();

  // En modo AP: detectar pulsacion larga para SALIR
  if (ap_active) {
    if (check_long_press()) {
      Serial.println("PULSACION LARGA en AP -> Saliendo...");
      prefs.begin("gw", false);
      prefs.putBool("ap_request", false);
      prefs.end();
      delay(500);
      ESP.restart();
    }
    return;
  }

  // En modo confirmacion: detectar pulsacion larga para CANCELAR
  if (confirm_mode) {
    if (check_long_press()) {
      Serial.println("PULSACION LARGA -> Cancelando confirmacion");
      confirm_mode = false;
      btn_state = 3;
    }
    return;
  }

  // Doble pulsacion para ENTRAR a confirmacion
  switch (btn_state) {
    case 0:  // Esperando primer pulso
      if (pressed) {
        btn_state = 1;
        btn_timer = now;
        Serial.println("Boton: pulso 1");
      }
      break;

    case 1:  // Primer pulso, esperando soltar
      if (!pressed) {
        btn_state = 2;
        btn_timer = now;
      }
      if (pressed && now - btn_timer > 800) {
        btn_state = 3;
      }
      break;

    case 2:  // Soltado, esperando segundo pulso
      if (pressed) {
        Serial.println("Boton: pulso 2 -> DOBLE PULSACION!");
        confirm_mode = true;
        confirm_armed = false;
        confirm_pressed = false;
        confirm_timer = now;
        btn_state = 0;
      }
      if (now - btn_timer > BUTTON_DOUBLE_MS) {
        btn_state = 0;
      }
      break;
    case 3:
      if (!pressed) btn_state = 0;
      break;
  }
}

// Esta en modo confirmacion?
bool wifi_is_confirm_mode() {
  return confirm_mode;
}

// Segundos restantes para confirmar
unsigned long wifi_confirm_remaining() {
  if (!confirm_mode) return 0;
  unsigned long elapsed = (millis() - confirm_timer) / 1000;
  if (elapsed >= 5) return 0;
  return 5 - elapsed;
}

// Confirmar entrada a modo AP (guardar flag y reiniciar)
static void request_ap_mode() {
  prefs.begin("gw", false);
  prefs.putBool("ap_request", true);
  prefs.end();
  Serial.println("Guardado flag AP -> Reiniciando...");
  delay(500);
  ESP.restart();
}

// Llamar desde app_loop() cuando esta en modo confirmacion
// Retorna true si sigue confirmado, false si cancelo
bool wifi_handle_confirm() {
  if (!confirm_mode) return false;

  unsigned long elapsed = millis() - confirm_timer;

  // Timeout 5 segundos -> cancelar
  if (elapsed > 5000) {
    Serial.println("Confirmacion cancelada (timeout)");
    confirm_mode = false;
    return false;
  }

  // Una pulsacion simple para confirmar
  bool pressed = read_button_stable();
  if (!pressed) confirm_armed = true;
  if (confirm_armed && pressed) confirm_pressed = true;
  if (confirm_pressed && !pressed) {
    Serial.println("CONFIRMADO -> Entrando modo AP!");
    confirm_mode = false;
    request_ap_mode();
  }

  return confirm_mode;
}

bool wifi_is_connected() {
  return WiFi.status() == WL_CONNECTED;
}

void wifi_reconnect() {
  prefs.begin("gw", true);
  String saved_ssid = prefs.getString("w_ssid", WIFI_SSID);
  String saved_pass = prefs.getString("w_pass", WIFI_PASSWORD);
  prefs.end();

  if (saved_ssid.length() == 0) saved_ssid = WIFI_SSID;
  if (saved_pass.length() == 0) saved_pass = WIFI_PASSWORD;

  // Si las credenciales guardadas fallan de forma persistente, probar tambien
  // las compiladas (config.h / secrets.local.h) en los reintentos al aire.
  const bool defaults_differ = (saved_ssid != String(WIFI_SSID) ||
                                saved_pass != String(WIFI_PASSWORD));
  const bool use_defaults = defaults_differ && retry_default_credentials;
  const String ssid = use_defaults ? String(WIFI_SSID) : saved_ssid;
  const String pass = use_defaults ? String(WIFI_PASSWORD) : saved_pass;
  retry_default_credentials = !retry_default_credentials;

  Serial.println("WiFi reconectando a " + ssid +
                 (use_defaults ? " (config.h)" : " (NVS)") + "...");
  WiFi.disconnect();
  delay(100);
  WiFi.begin(ssid.c_str(), pass.c_str());
}

void wifi_ap_enter() {
  request_ap_mode();
}

bool wifi_is_ap_active() {
  return ap_active;
}

int wifi_ap_client_count() {
  if (!ap_active) return 0;
  return WiFi.softAPgetStationNum();
}

void wifi_ap_exit() {
  Serial.println("Saliendo de modo AP...");
  prefs.begin("gw", false);
  prefs.putBool("ap_request", false);
  prefs.end();
  delay(500);
  ESP.restart();
}

String wifi_get_ip() {
  if (ap_active) return WiFi.softAPIP().toString();
  if (WiFi.status() == WL_CONNECTED) return WiFi.localIP().toString();
  return "0.0.0.0";
}

String wifi_get_mode_str() {
  if (ap_active) return "AP";
  return "STA";
}

void wifi_dns_loop() {
  if (ap_active) dns_server.processNextRequest();
}
