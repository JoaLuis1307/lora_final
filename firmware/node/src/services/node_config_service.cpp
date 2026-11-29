#include "node_config_service.h"
#include "../../config.h"
#include "../drivers/lora_driver.h"
#include "../drivers/mq135_driver.h"
#include "../drivers/ultrasonic_driver.h"
#include "../drivers/ir_driver.h"
#include "../drivers/tof_driver.h"
#include "../drivers/gps_driver.h"
#include "../drivers/ina219_driver.h"
#include "sensor_service.h"
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <DNSServer.h>
#include <Update.h>
#include <ArduinoJson.h>
#include <EcoLoRaProtocol.h>
#include <ArduinoOTA.h>

static WebServer server(NODE_WEB_PORT);
static DNSServer dns_server;
static Preferences cfg_prefs;
static bool ap_active = false;

static char cfg_node_id[32] = NODE_ID;
static char cfg_ap_ssid[32] = NODE_AP_SSID;
static char cfg_ap_pass[32] = NODE_AP_PASS;
static int cfg_ap_ch = NODE_AP_CHANNEL;
static int cfg_ap_max = NODE_AP_MAX_CONN;
static int cfg_send_interval = SEND_INTERVAL;
static int cfg_lora_freq = (int)(LORA_FREQ / 1000000);
static int cfg_lora_sf = LORA_SPREADING_FACTOR;
static long cfg_lora_bw = LORA_BANDWIDTH_HZ;
static int cfg_lora_cr = LORA_CODING_RATE;
static int cfg_lora_txp = LORA_TX_POWER_DBM;
static int cfg_lora_sync = LORA_SYNC_WORD;
static int cfg_deep_sleep = DEEP_SLEEP_ENABLE;
static uint8_t cfg_sensor_mask = DEFAULT_SENSOR_MASK;
static int cfg_tof_offset_mm = 0;
static char cfg_admin_user[32] = NODE_ADMIN_USER;
static char cfg_admin_pass[32] = NODE_ADMIN_PASS;
static char active_token[33] = "";
static unsigned long last_auth_ms = 0;
static int login_fails = 0;
static unsigned long lockout_started_ms = 0;
static bool lockout_active = false;
static bool ota_authorized = false;
static bool require_auth();

// ===================== HTML DASHBOARD =====================

#include "../web/index_html.h"


// ===================== HANDLERS =====================

static void handle_index() {
  server.sendHeader("Content-Encoding", "gzip");
  server.send_P(200, "text/html", reinterpret_cast<const char*>(INDEX_HTML), sizeof(INDEX_HTML));
}

static void handle_status() {
  if (!require_auth()) return;
  SensorData sd = sensor_read_all();
  int sensors_ok = 0;
  int sensors_enabled_count = 0;
  for (int i = 0; i < SENSOR_COUNT; i++) {
    if (sensor_enabled[i]) sensors_enabled_count++;
    if (sensor_enabled[i] && sensor_healthy[i]) sensors_ok++;
  }

  String json = "{";
  json += "\"uptime\":" + String(millis() / 1000);
  json += ",\"heap\":" + String(ESP.getFreeHeap());
  json += ",\"node_id\":\"" + String(cfg_node_id) + "\"";
  json += ",\"ap_ssid\":\"" + String(cfg_ap_ssid) + "\"";
  json += ",\"ap_ch\":" + String(cfg_ap_ch);
  json += ",\"lora_ready\":" + String(lora_ready ? "true" : "false");
  json += ",\"lora_freq\":" + String(cfg_lora_freq);
  json += ",\"send_interval\":" + String(cfg_send_interval);
  json += ",\"deep_sleep\":" + String(cfg_deep_sleep ? "true" : "false");
  json += ",\"lora_tx_count\":" + String(lora_tx_count);
  json += ",\"lora_rx_count\":" + String(lora_rx_count);
  json += ",\"lora_tx_bytes\":" + String((unsigned long)lora_tx_bytes);
  json += ",\"lora_rx_bytes\":" + String((unsigned long)lora_rx_bytes);
  json += ",\"lora_last_tx_bytes\":" + String(lora_last_tx_bytes);
  json += ",\"lora_last_rx_bytes\":" + String(lora_last_rx_bytes);
  json += ",\"lora_tx_rejected\":" + String(lora_tx_rejected);
  json += ",\"lora_payload_limit\":" + String(LORA_APP_MAX_PAYLOAD);
  json += ",\"sensors_ok\":" + String(sensors_ok);
  json += ",\"sensors_enabled\":" + String(sensors_enabled_count);
  json += ",\"sensor_mask\":" + String(cfg_sensor_mask);
  json += ",\"batt_voltage\":" + String(sd.batt_voltage, 2);
  json += ",\"batt_current_ma\":" + String(sd.batt_current_ma, 1);
  json += ",\"batt_soc_percent\":" + String(sd.batt_soc_percent, 1);
  json += ",\"batt_low\":" + String(sd.batt_low ? "true" : "false");
  json += ",\"batt_critical\":" + String(sd.batt_critical ? "true" : "false");
  json += ",\"ip\":\"192.168.4.1\"";
  json += "}";
  server.send(200, "application/json", json);
}

static void handle_sensors() {
  if (!require_auth()) return;
  SensorData sd = sensor_read_all();

  String json = "{";
  json += "\"batt_voltage\":" + String(sd.batt_voltage, 2);
  json += ",\"batt_current_ma\":" + String(sd.batt_current_ma, 1);
  json += ",\"batt_power_mw\":" + String(sd.batt_power_mw, 0);
  json += ",\"batt_soc_percent\":" + String(sd.batt_soc_percent, 1);
  json += ",\"batt_remaining_mah\":" + String(sd.batt_remaining_mah, 0);
  json += ",\"batt_consumed_mah\":" + String(sd.batt_consumed_mah, 1);
  json += ",\"batt_runtime_min\":" + String(sd.batt_runtime_min, 0);
  json += ",\"batt_energy_consumed_mwh\":" + String(sd.batt_energy_consumed_mwh, 1);
  json += ",\"batt_energy_total_mwh\":" + String(sd.batt_energy_total_mwh, 0);
  json += ",\"batt_low\":" + String(sd.batt_low ? "true" : "false");
  json += ",\"batt_critical\":" + String(sd.batt_critical ? "true" : "false");
  json += ",\"air_quality\":" + String(sd.air_quality_raw);
  json += ",\"ultrasonic_cm\":" + String(sd.distance_cm, 1);
  json += ",\"ir_obstacle\":" + String(sd.obstacle ? "true" : "false");
  json += ",\"tof_cm\":" + String(sd.tof_mm / 10.0, 1);
  json += ",\"fill_pct\":" + String((int)sensor_fill_percent(sd.tof_mm));
  json += ",\"tof_enabled\":" + String(sensor_enabled[SENSOR_TOF] ? "true" : "false");
  json += ",\"tof_raw_mm\":" + String(sensor_enabled[SENSOR_TOF] ? tof_last_raw_mm() : 0);
  json += ",\"tof_offset_mm\":" + String(cfg_tof_offset_mm);
  json += ",\"tof_threshold_mm\":" + String(FULL_THRESHOLD_MM);
  json += ",\"lat\":" + String(sd.lat, 6);
  json += ",\"lng\":" + String(sd.lng, 6);
  json += ",\"satellites\":" + String(sd.satellites);
  json += ",\"gps_valid\":" + String(sd.gps_valid ? "true" : "false");
  json += ",\"sensor_health\":[";
  for (int i = 0; i < SENSOR_COUNT; i++) {
    if (i > 0) json += ",";
    json += String(sensor_healthy[i] ? "true" : "false");
  }
  json += "],\"sensor_enabled_arr\":[";
  for (int i = 0; i < SENSOR_COUNT; i++) {
    if (i > 0) json += ",";
    json += String(sensor_enabled[i] ? "true" : "false");
  }
  json += "]}";
  server.send(200, "application/json", json);
}

static void handle_config_get() {
  String json = "{";
  json += "\"node_id\":\"" + String(cfg_node_id) + "\"";
  json += ",\"ap_ssid\":\"" + String(cfg_ap_ssid) + "\"";
  json += ",\"ap_ch\":" + String(cfg_ap_ch);
  json += ",\"ap_max\":" + String(cfg_ap_max);
  json += ",\"send_interval\":" + String(cfg_send_interval);
  json += ",\"lora_freq\":" + String(cfg_lora_freq);
  json += ",\"lora_sf\":" + String(cfg_lora_sf);
  json += ",\"lora_bw\":" + String(cfg_lora_bw / 1000);
  json += ",\"lora_cr\":" + String(cfg_lora_cr);
  json += ",\"lora_txp\":" + String(cfg_lora_txp);
  json += ",\"lora_sync\":" + String(cfg_lora_sync);
  json += ",\"deep_sleep\":" + String(cfg_deep_sleep ? "true" : "false");
  json += ",\"sensor_mask\":" + String(cfg_sensor_mask);
  json += ",\"tof_offset_mm\":" + String(cfg_tof_offset_mm);
  json += ",\"tof_threshold_mm\":" + String(FULL_THRESHOLD_MM);
  json += ",\"admin_user\":\"" + String(cfg_admin_user) + "\"";
  json += "}";
  server.send(200, "application/json", json);
}

static int extract_int(const String& body, const char* key) {
  JsonDocument doc;
  if (deserializeJson(doc, body) || !doc[key].is<int>()) return -1;
  return doc[key].as<int>();
}

static String extract_str(const String& body, const char* key) {
  JsonDocument doc;
  if (deserializeJson(doc, body) || !doc[key].is<const char*>()) return "";
  return String(doc[key].as<const char*>());
}

static void generate_session_token() {
  snprintf(active_token, sizeof(active_token), "%08lX%08lX%08lX%08lX",
    (unsigned long)esp_random(), (unsigned long)esp_random(),
    (unsigned long)esp_random(), (unsigned long)esp_random());
}

static bool check_auth() {
  if (active_token[0] != '\0') {
    if ((millis() - last_auth_ms) < NODE_SESSION_TIMEOUT_MS) {
      String hdr = server.header("X-Auth-Token");
      if (hdr.length() > 0 && hdr == String(active_token)) {
        last_auth_ms = millis();
        return true;
      }
    } else {
      active_token[0] = '\0';
    }
  }
  if (server.authenticate(cfg_admin_user, cfg_admin_pass)) {
    return true;
  }
  return false;
}

static bool require_auth() {
  if (check_auth()) return true;
  server.send(401, "application/json", "{\"ok\":false,\"auth\":false,\"error\":\"Sesion AAA no iniciada o expirada\"}");
  return false;
}

static void handle_login() {
  unsigned long now = millis();
  if (lockout_active && (uint32_t)(now - lockout_started_ms) < NODE_LOCKOUT_MS) {
    unsigned long rem = (NODE_LOCKOUT_MS - (uint32_t)(now - lockout_started_ms)) / 1000UL + 1UL;
    server.send(429, "application/json",
      "{\"ok\":false,\"error\":\"Bloqueo temporal AAA activo por intentos fallidos. Espere " + String(rem) + "s.\"}");
    return;
  }
  String body = server.arg("plain");
  String usr = extract_str(body, "user");
  String psw = extract_str(body, "pass");

  bool is_configured = (usr == String(cfg_admin_user) && psw == String(cfg_admin_pass));
  bool is_compiled = (usr == String(NODE_ADMIN_USER) && psw == String(NODE_ADMIN_PASS));

  if (is_configured || is_compiled) {
    if (is_compiled && !is_configured) {
      strncpy(cfg_admin_user, NODE_ADMIN_USER, sizeof(cfg_admin_user) - 1);
      strncpy(cfg_admin_pass, NODE_ADMIN_PASS, sizeof(cfg_admin_pass) - 1);
      cfg_prefs.begin("node", false);
      cfg_prefs.putString("adm_user", cfg_admin_user);
      cfg_prefs.putString("adm_pass", cfg_admin_pass);
      cfg_prefs.end();
      ArduinoOTA.setPassword(cfg_admin_pass);
    }
    login_fails = 0;
    lockout_active = false;
    generate_session_token();
    last_auth_ms = now;
    Serial.printf("[AAA-Node] Login exitoso: operador '%s'\n", usr.c_str());
    server.send(200, "application/json",
      "{\"ok\":true,\"token\":\"" + String(active_token) + "\",\"user\":\"" + String(cfg_admin_user) + "\"}");
  } else {
    login_fails++;
    Serial.printf("[AAA-Node] Fallo de autenticacion para '%s' (intento %d/%d)\n",
                  usr.c_str(), login_fails, NODE_MAX_LOGIN_ATTEMPTS);
    if (login_fails >= NODE_MAX_LOGIN_ATTEMPTS) {
      lockout_started_ms = now; lockout_active = true;
      login_fails = 0;
      server.send(429, "application/json",
        "{\"ok\":false,\"error\":\"Demasiados intentos fallidos. Consola bloqueada por 30 segundos.\"}");
    } else {
      int rem = NODE_MAX_LOGIN_ATTEMPTS - login_fails;
      server.send(401, "application/json",
        "{\"ok\":false,\"error\":\"Credenciales AAA invalidas (" + String(rem) + " intentos restantes)\"}");
    }
  }
}

static void handle_logout() {
  active_token[0] = '\0';
  last_auth_ms = 0;
  server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Sesion cerrada\"}");
}

static void handle_auth_check() {
  bool authed = check_auth();
  server.send(200, "application/json", "{\"ok\":true,\"authed\":" + String(authed ? "true" : "false") + ",\"user\":\"" + String(cfg_admin_user) + "\"}");
}

// El ID viaja como primer campo del paquete LoRa y como segmento del topic
// MQTT; no puede contener separadores ni comodines.
static bool node_id_is_valid(const char* id) {
  return eco::valid_node_id(id);
}

static void handle_config_post() {
  if (!require_auth()) return;
  String body = server.arg("plain");
  JsonDocument doc;
  if (deserializeJson(doc, body) || !doc.is<JsonObject>()) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"JSON invalido\"}");
    return;
  }

  // Calibracion del TOF: "Calibrar aqui" mide el crudo y calcula el offset
  // necesario para que esa posicion valga FULL_THRESHOLD_MM (10 cm).
  uint16_t tof_cal_raw_mm = 0;
  int tof_cal_offset_mm = 0;
  bool tof_calibrated = false;
  if (doc.containsKey("tof_calibrate") && doc["tof_calibrate"].is<bool>() && doc["tof_calibrate"].as<bool>()) {
    if (!sensor_calibrate_tof_offset(tof_cal_raw_mm, tof_cal_offset_mm)) {
      server.send(400, "application/json",
        "{\"ok\":false,\"error\":\"No hay lectura valida del VL53L0X. Coloque el objeto a 10 cm y reintente.\"}");
      return;
    }
    cfg_tof_offset_mm = tof_cal_offset_mm;
    tof_calibrated = true;
  } else if (doc.containsKey("tof_offset_mm") && doc["tof_offset_mm"].is<int>()) {
    int tof_off = doc["tof_offset_mm"].as<int>();
    if (tof_off < TOF_OFFSET_MIN_MM || tof_off > TOF_OFFSET_MAX_MM) {
      server.send(400, "application/json",
        "{\"ok\":false,\"error\":\"Offset TOF fuera de rango (-2000 a 2000 mm)\"}");
      return;
    }
    cfg_tof_offset_mm = tof_off;
  }

  String adu = extract_str(body, "admin_user");
  String adp = extract_str(body, "admin_pass");

  String nid = extract_str(body, "node_id");
  int lf = extract_int(body, "lora_freq");

  if (nid.length() > 0 && !node_id_is_valid(nid.c_str())) {
    server.send(400, "application/json",
      "{\"ok\":false,\"error\":\"Node ID invalido: 1-15 caracteres sin comas, barras ni espacios\"}");
    return;
  }
  if (lf > 0 && (lf < LORA_FREQ_MIN_MHZ || lf > LORA_FREQ_MAX_MHZ)) {
    server.send(400, "application/json",
      "{\"ok\":false,\"error\":\"Frecuencia fuera de rango para el SX1278 (410-525 MHz)\"}");
    return;
  }
  if (adu.length() >= sizeof(cfg_admin_user) || (adp.length() > 0 && adp.length() < 6) || adp.length() >= sizeof(cfg_admin_pass)) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"Credenciales invalidas: usuario maximo 31 y clave minimo 6/maximo 31 caracteres\"}");
    return;
  }
  const bool credentials_changed = (adu.length() && adu != String(cfg_admin_user)) ||
    (adp.length() && adp != String(cfg_admin_pass));
  if (adu.length()) strncpy(cfg_admin_user, adu.c_str(), sizeof(cfg_admin_user) - 1);
  if (adp.length()) { strncpy(cfg_admin_pass, adp.c_str(), sizeof(cfg_admin_pass) - 1); ArduinoOTA.setPassword(cfg_admin_pass); }

  if (nid.length() > 0) {
    strncpy(cfg_node_id, nid.c_str(), sizeof(cfg_node_id) - 1);
  }

  String aps = extract_str(body, "ap_ssid");
  if (aps.length() > 0) strncpy(cfg_ap_ssid, aps.c_str(), sizeof(cfg_ap_ssid) - 1);

  String app = extract_str(body, "ap_pass");
  if (app.length() >= 8) strncpy(cfg_ap_pass, app.c_str(), sizeof(cfg_ap_pass) - 1);

  int apc = extract_int(body, "ap_ch");
  if (apc >= 1 && apc <= 13) cfg_ap_ch = apc;

  int apm = extract_int(body, "ap_max");
  if (apm >= 1 && apm <= 8) cfg_ap_max = apm;

  bool lora_changed = false;
  if (lf > 0) { cfg_lora_freq = lf; lora_changed = true; }

  int lsf = extract_int(body, "lora_sf");
  if (lsf >= 7 && lsf <= 12) { cfg_lora_sf = lsf; lora_changed = true; }

  int lbw = extract_int(body, "lora_bw");
  if (lbw > 0) {
    long bwhz = (lbw == 62) ? 62500 : (long)lbw * 1000L;
    if (bwhz == 62500 || bwhz == 125000 || bwhz == 250000 || bwhz == 500000) {
      cfg_lora_bw = bwhz;
      lora_changed = true;
    }
  }

  int lcr = extract_int(body, "lora_cr");
  if (lcr >= 5 && lcr <= 8) { cfg_lora_cr = lcr; lora_changed = true; }

  int ltxp = extract_int(body, "lora_txp");
  if (ltxp >= 2 && ltxp <= 20) { cfg_lora_txp = ltxp; lora_changed = true; }

  int lsync = extract_int(body, "lora_sync");
  if (lsync > 0 && lsync <= 255) { cfg_lora_sync = lsync; lora_changed = true; }

  int si = extract_int(body, "send_interval");
  if (si >= MIN_SEND_INTERVAL) cfg_send_interval = si;
  if (cfg_send_interval > MAX_SEND_INTERVAL) cfg_send_interval = MAX_SEND_INTERVAL;

  int ds = extract_int(body, "deep_sleep");
  if (ds == 0 || ds == 1) cfg_deep_sleep = ds;

  int sm = extract_int(body, "sensor_mask");
  if (sm >= 0 && sm <= 63) {
    cfg_sensor_mask = (uint8_t)sm;
    bool tof_was_enabled = sensor_enabled[SENSOR_TOF];
    sensor_set_mask(cfg_sensor_mask);
    // Si se acaba de reactivar, inicializarlo ahora en vez de esperar al retry.
    if (sensor_enabled[SENSOR_TOF] && !tof_was_enabled && !sensor_healthy[SENSOR_TOF]) {
      sensor_healthy[SENSOR_TOF] = tof_init();
    }
  }

  node_config_save();
  if (lora_changed) {
    lora_reconfigure((float)cfg_lora_freq * 1000000.0f, cfg_lora_sf, cfg_lora_bw, cfg_lora_cr, cfg_lora_txp, (uint8_t)cfg_lora_sync);
  }
  if (credentials_changed) { active_token[0] = '\0'; last_auth_ms = 0; }
  if (tof_calibrated) {
    String resp = "{\"ok\":true,\"msg\":\"TOF calibrado y guardado en NVS.\",\"raw_mm\":";
    resp += String(tof_cal_raw_mm);
    resp += ",\"offset_mm\":" + String(tof_cal_offset_mm);
    resp += ",\"threshold_mm\":" + String(FULL_THRESHOLD_MM) + "}";
    server.send(200, "application/json", resp);
    return;
  }
  server.send(200, "application/json", credentials_changed ?
    "{\"ok\":true,\"msg\":\"Configuracion guardada. Inicie sesion de nuevo.\",\"reauth_required\":true}" :
    "{\"ok\":true,\"msg\":\"Configuracion guardada.\"}");
}

static void handle_fix() {
  if (!require_auth()) return;
  String body = server.arg("plain");
  String act = extract_str(body, "action");
  if (act == "lora_reset") {
    lora_reconfigure((float)cfg_lora_freq * 1000000.0f, cfg_lora_sf, cfg_lora_bw, cfg_lora_cr, cfg_lora_txp, (uint8_t)cfg_lora_sync);
    if (lora_ready) {
      server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Transceptor SX1278 reiniciado via SPI.\"}");
    } else {
      server.send(500, "application/json", "{\"ok\":false,\"error\":\"El chip SX1278 no respondio en SPI.\"}");
    }
  } else if (act == "sensors_reinit") {
    sensor_init();
    sensor_set_mask(cfg_sensor_mask);
    server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Buses I2C y perifericos re-inicializados.\"}");
  } else if (act == "clear_stats") {
    lora_tx_count = 0;
    lora_rx_count = 0;
    lora_tx_bytes = lora_rx_bytes = 0; lora_last_tx_bytes = lora_last_rx_bytes = 0; lora_tx_rejected = 0;
    server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Contadores RF TX/RX reiniciados.\"}");
  } else {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"Accion desconocida\"}");
  }
}

static void handle_reboot() {
  if (!require_auth()) return;
  server.send(200, "application/json", "{\"ok\":true}");
  delay(1000);
  ESP.restart();
}

static void handle_reset() {
  if (!require_auth()) return;
  strncpy(cfg_admin_user, NODE_ADMIN_USER, sizeof(cfg_admin_user) - 1);
  strncpy(cfg_admin_pass, NODE_ADMIN_PASS, sizeof(cfg_admin_pass) - 1);
  cfg_prefs.begin("node", false);
  cfg_prefs.clear();
  cfg_prefs.end();
  strncpy(cfg_node_id, NODE_ID, sizeof(cfg_node_id) - 1);
  strncpy(cfg_ap_ssid, NODE_AP_SSID, sizeof(cfg_ap_ssid) - 1);
  strncpy(cfg_ap_pass, NODE_AP_PASS, sizeof(cfg_ap_pass) - 1);
  cfg_ap_ch = NODE_AP_CHANNEL;
  cfg_ap_max = NODE_AP_MAX_CONN;
  cfg_send_interval = SEND_INTERVAL;
  cfg_lora_freq = (int)(LORA_FREQ / 1000000);
  cfg_lora_sf = LORA_SPREADING_FACTOR;
  cfg_lora_bw = LORA_BANDWIDTH_HZ;
  cfg_lora_cr = LORA_CODING_RATE;
  cfg_lora_txp = LORA_TX_POWER_DBM;
  cfg_lora_sync = LORA_SYNC_WORD;
  cfg_deep_sleep = DEEP_SLEEP_ENABLE;
  cfg_sensor_mask = DEFAULT_SENSOR_MASK;
  cfg_tof_offset_mm = 0;
  bool tof_was_enabled = sensor_enabled[SENSOR_TOF];
  sensor_set_mask(cfg_sensor_mask);
  if (sensor_enabled[SENSOR_TOF] && !tof_was_enabled && !sensor_healthy[SENSOR_TOF]) {
    sensor_healthy[SENSOR_TOF] = tof_init();
  }
  node_config_save();
  lora_reconfigure((float)cfg_lora_freq * 1000000.0f, cfg_lora_sf, cfg_lora_bw, cfg_lora_cr, cfg_lora_txp, (uint8_t)cfg_lora_sync);
  server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Valores por defecto restaurados.\"}");
}

static void handle_exit_ap() {
  if (!require_auth()) return;
  server.send(200, "application/json", "{\"ok\":true}");
  delay(500);
  WiFi.mode(WIFI_OFF);
  WiFi.disconnect(true);
  delay(300);
  ESP.restart();
}

static bool ota_success = false;
static String ota_error_msg = "";

static void handle_ota_upload() {
  HTTPUpload& upload = server.upload();
  if (upload.status == UPLOAD_FILE_START) {
    ota_success = false;
    ota_authorized = check_auth();
    if (!ota_authorized) {
      ota_error_msg = "No autorizado (Sesion AAA requerida)";
      Serial.println("[OTA] Intento no autorizado bloqueado");
      return;
    }
    ota_success = false;
    ota_error_msg = "";
    Serial.printf("[OTA] Recibiendo firmware: %s\n", upload.filename.c_str());
    if (!Update.begin(UPDATE_SIZE_UNKNOWN)) {
      ota_error_msg = Update.errorString();
      Serial.printf("[OTA] Error al iniciar Update: %s\n", ota_error_msg.c_str());
    }
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (!ota_authorized) return;
    if (!Update.hasError()) {
      if (Update.write(upload.buf, upload.currentSize) != upload.currentSize) {
        ota_error_msg = Update.errorString();
        Serial.printf("[OTA] Error de escritura: %s\n", ota_error_msg.c_str());
      }
    }
  } else if (upload.status == UPLOAD_FILE_END) {
    if (!ota_authorized) return;
    if (Update.end(true)) {
      ota_success = true;
      Serial.printf("[OTA] Exito: %u bytes escritos. Reiniciando...\n", upload.totalSize);
    } else {
      ota_error_msg = Update.errorString();
      Serial.printf("[OTA] Error al finalizar: %s\n", ota_error_msg.c_str());
    }
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    if (ota_authorized) Update.end();
    ota_success = false;
    ota_error_msg = "Subida abortada";
    Serial.println("[OTA] Subida abortada");
  }
}

static void handle_ota_done() {
  if (!ota_authorized) {
    server.send(401, "application/json", "{\"ok\":false,\"error\":\"No autorizado para actualizacion OTA\"}");
    return;
  }
  if (ota_success && !Update.hasError()) {
    // Mantener el nodo en modo AP tras reiniciar si se desea verificar, o reiniciar normal
    server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Firmware actualizado correctamente. Reiniciando...\"}");
    delay(800);
    ESP.restart();
  } else {
    String err = ota_error_msg.length() > 0 ? ota_error_msg : String(Update.errorString());
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"" + err + "\"}");
  }
}

static void handle_lora_radio() {
  if (!require_auth()) return;
  float noise = lora_ready ? lora_read_noise() : -127;

  String quality;
  if (lora_last_rssi == 0 && noise > -100) quality = "Sin paquetes";
  else if (lora_last_rssi > -80) quality = "Excelente";
  else if (lora_last_rssi > -100) quality = "Buena";
  else if (lora_last_rssi > -110) quality = "Regular";
  else if (lora_last_rssi != 0) quality = "Debil";
  else quality = "Sin datos";

  String json = "{";
  json += "\"lora_ready\":" + String(lora_ready ? "true" : "false");
  json += ",\"freq\":" + String(cfg_lora_freq);
  json += ",\"bw\":" + String(cfg_lora_bw / 1000);
  json += ",\"sf\":" + String(cfg_lora_sf);
  json += ",\"cr\":\"4/" + String(cfg_lora_cr) + "\"";
  json += ",\"tx_power\":" + String(cfg_lora_txp);
  json += ",\"rssi\":" + String(lora_last_rssi, 1);
  json += ",\"snr\":" + String(lora_last_snr, 1);
  json += ",\"noise\":" + String(noise, 1);
  json += ",\"tx_count\":" + String(lora_tx_count);
  json += ",\"rx_count\":" + String(lora_rx_count);
  json += ",\"quality\":\"" + quality + "\"";
  json += "}";
  server.send(200, "application/json", json);
}

// ===================== PUBLIC =====================

void node_config_load() {
  cfg_prefs.begin("node", true);
  strncpy(cfg_node_id, cfg_prefs.getString("n_id", NODE_ID).c_str(), sizeof(cfg_node_id) - 1);
  if (!node_id_is_valid(cfg_node_id)) {
    strncpy(cfg_node_id, NODE_ID, sizeof(cfg_node_id) - 1);
  }
  strncpy(cfg_ap_ssid, cfg_prefs.getString("ap_ssid", NODE_AP_SSID).c_str(), sizeof(cfg_ap_ssid) - 1);
  strncpy(cfg_ap_pass, cfg_prefs.getString("ap_pass", NODE_AP_PASS).c_str(), sizeof(cfg_ap_pass) - 1);
#ifdef NODE_FORCE_AP_PASS
  // Viene de secrets.local.h: gana sobre una clave vieja guardada en NVS.
  strncpy(cfg_ap_pass, NODE_AP_PASS, sizeof(cfg_ap_pass) - 1);
  cfg_ap_pass[sizeof(cfg_ap_pass) - 1] = '\0';
#endif
  cfg_ap_ch = cfg_prefs.getInt("ap_ch", NODE_AP_CHANNEL);
  if (cfg_ap_ch < 1 || cfg_ap_ch > 13) cfg_ap_ch = NODE_AP_CHANNEL;
  cfg_ap_max = cfg_prefs.getInt("ap_max", NODE_AP_MAX_CONN);
  if (cfg_ap_max < 1 || cfg_ap_max > 8) cfg_ap_max = NODE_AP_MAX_CONN;
  cfg_send_interval = cfg_prefs.getInt("s_int", SEND_INTERVAL);
  if (cfg_send_interval < MIN_SEND_INTERVAL) cfg_send_interval = MIN_SEND_INTERVAL;
  if (cfg_send_interval > MAX_SEND_INTERVAL) cfg_send_interval = MAX_SEND_INTERVAL;
  cfg_lora_freq = cfg_prefs.getInt("l_freq", (int)(LORA_FREQ / 1000000));
  if (cfg_lora_freq < LORA_FREQ_MIN_MHZ || cfg_lora_freq > LORA_FREQ_MAX_MHZ) {
    cfg_lora_freq = (int)(LORA_FREQ / 1000000);
  }
  cfg_lora_sf = cfg_prefs.getInt("l_sf", LORA_SPREADING_FACTOR);
  if (cfg_lora_sf < 7 || cfg_lora_sf > 12) cfg_lora_sf = LORA_SPREADING_FACTOR;
  cfg_lora_bw = cfg_prefs.getLong("l_bw", LORA_BANDWIDTH_HZ);
  if (cfg_lora_bw != 62500 && cfg_lora_bw != 125000 && cfg_lora_bw != 250000 && cfg_lora_bw != 500000) {
    cfg_lora_bw = LORA_BANDWIDTH_HZ;
  }
  cfg_lora_cr = cfg_prefs.getInt("l_cr", LORA_CODING_RATE);
  if (cfg_lora_cr < 5 || cfg_lora_cr > 8) cfg_lora_cr = LORA_CODING_RATE;
  cfg_lora_txp = cfg_prefs.getInt("l_txp", LORA_TX_POWER_DBM);
  if (cfg_lora_txp < 2 || cfg_lora_txp > 20) cfg_lora_txp = LORA_TX_POWER_DBM;
  cfg_lora_sync = cfg_prefs.getInt("l_sync", LORA_SYNC_WORD);
  if (cfg_lora_sync <= 0 || cfg_lora_sync > 255) cfg_lora_sync = LORA_SYNC_WORD;
  cfg_deep_sleep = cfg_prefs.getInt("d_sleep", DEEP_SLEEP_ENABLE);
  cfg_deep_sleep = cfg_deep_sleep == 1 ? 1 : 0;
  cfg_sensor_mask = cfg_prefs.getUChar("s_mask", DEFAULT_SENSOR_MASK);
  cfg_tof_offset_mm = cfg_prefs.getInt("t_offset", 0);
  if (cfg_tof_offset_mm < TOF_OFFSET_MIN_MM || cfg_tof_offset_mm > TOF_OFFSET_MAX_MM) cfg_tof_offset_mm = 0;
  strncpy(cfg_admin_user, cfg_prefs.getString("adm_user", NODE_ADMIN_USER).c_str(), sizeof(cfg_admin_user) - 1);
  strncpy(cfg_admin_pass, cfg_prefs.getString("adm_pass", NODE_ADMIN_PASS).c_str(), sizeof(cfg_admin_pass) - 1);
  if (cfg_admin_user[0] == '\0') strncpy(cfg_admin_user, NODE_ADMIN_USER, sizeof(cfg_admin_user) - 1);
  if (strlen(cfg_admin_pass) < 6) strncpy(cfg_admin_pass, NODE_ADMIN_PASS, sizeof(cfg_admin_pass) - 1);
#ifdef NODE_FORCE_ADMIN_PASS
  // Viene de secrets.local.h: gana sobre credenciales viejas guardadas en NVS.
  strncpy(cfg_admin_user, NODE_ADMIN_USER, sizeof(cfg_admin_user) - 1);
  cfg_admin_user[sizeof(cfg_admin_user) - 1] = '\0';
  strncpy(cfg_admin_pass, NODE_ADMIN_PASS, sizeof(cfg_admin_pass) - 1);
  cfg_admin_pass[sizeof(cfg_admin_pass) - 1] = '\0';
#endif
  cfg_prefs.end();

  lora_curr_sf = cfg_lora_sf;
  lora_curr_bw = cfg_lora_bw;
  lora_curr_cr = cfg_lora_cr;
  lora_curr_txp = cfg_lora_txp;
  lora_curr_sync = (uint8_t)cfg_lora_sync;
}

void node_config_save() {
  cfg_prefs.begin("node", false);
  cfg_prefs.putString("n_id", cfg_node_id);
  cfg_prefs.putString("ap_ssid", cfg_ap_ssid);
  cfg_prefs.putString("ap_pass", cfg_ap_pass);
  cfg_prefs.putInt("ap_ch", cfg_ap_ch);
  cfg_prefs.putInt("ap_max", cfg_ap_max);
  cfg_prefs.putInt("s_int", cfg_send_interval);
  cfg_prefs.putInt("l_freq", cfg_lora_freq);
  cfg_prefs.putInt("l_sf", cfg_lora_sf);
  cfg_prefs.putLong("l_bw", cfg_lora_bw);
  cfg_prefs.putInt("l_cr", cfg_lora_cr);
  cfg_prefs.putInt("l_txp", cfg_lora_txp);
  cfg_prefs.putInt("l_sync", cfg_lora_sync);
  cfg_prefs.putInt("d_sleep", cfg_deep_sleep);
  cfg_prefs.putUChar("s_mask", cfg_sensor_mask);
  cfg_prefs.putInt("t_offset", cfg_tof_offset_mm);
  cfg_prefs.putString("adm_user", cfg_admin_user);
  cfg_prefs.putString("adm_pass", cfg_admin_pass);
  cfg_prefs.end();
}

void node_config_start_ap() {
  node_config_load();
  sensor_set_mask(cfg_sensor_mask);

  WiFi.mode(WIFI_AP);
  WiFi.softAP(cfg_ap_ssid, cfg_ap_pass, cfg_ap_ch, 0, cfg_ap_max);
  ap_active = true;

  Serial.println("=== MODO AP ACTIVADO ===");
  Serial.print("SSID: ");
  Serial.println(cfg_ap_ssid);
  Serial.print("IP: ");
  Serial.println(WiFi.softAPIP());
  Serial.print("Sensores mask: 0b");
  Serial.println(cfg_sensor_mask, BIN);

  const char* header_keys[] = {"X-Auth-Token", "Authorization"};
  server.collectHeaders(header_keys, 2);

  server.on("/", HTTP_GET, handle_index);
  server.on("/api/login", HTTP_POST, handle_login);
  server.on("/api/logout", HTTP_POST, handle_logout);
  server.on("/api/auth_check", HTTP_GET, handle_auth_check);
  server.on("/api/status", HTTP_GET, handle_status);
  server.on("/api/sensors", HTTP_GET, handle_sensors);
  server.on("/api/config", HTTP_GET, handle_config_get);
  server.on("/api/config", HTTP_POST, handle_config_post);
  server.on("/api/fix", HTTP_POST, handle_fix);
  server.on("/api/reboot", HTTP_POST, handle_reboot);
  server.on("/api/reset", HTTP_POST, handle_reset);
  server.on("/api/exit_ap", HTTP_POST, handle_exit_ap);
  server.on("/api/lora_radio", HTTP_GET, handle_lora_radio);
  server.on("/api/ota", HTTP_POST, handle_ota_done, handle_ota_upload);

  server.enableCORS(true);
  server.begin();
  dns_server.start(53, "*", WiFi.softAPIP());

  ArduinoOTA.setHostname(cfg_node_id);
  ArduinoOTA.setPassword(cfg_admin_pass);
  ArduinoOTA.begin();

  Serial.println("Web server nodo iniciado en puerto " + String(NODE_WEB_PORT));
  Serial.println("DNS: nodo.lora -> " + WiFi.softAPIP().toString());
  Serial.println("OTA inalambrico habilitado (Web /api/ota + ArduinoOTA)");
}

void node_config_web_loop() {
  if (ap_active) {
    dns_server.processNextRequest();
    server.handleClient();
    ArduinoOTA.handle();
  }
}

bool node_config_is_ap_active() {
  return ap_active;
}

const char* node_config_get_id() {
  return cfg_node_id;
}

int node_config_get_interval() {
  return cfg_send_interval;
}

void node_config_set_interval(unsigned long interval) {
  int bounded = (int)constrain(interval, (unsigned long)MIN_SEND_INTERVAL, (unsigned long)MAX_SEND_INTERVAL);
  if (bounded == cfg_send_interval) return;
  cfg_send_interval = bounded;
  node_config_save();
}

int node_config_get_lora_freq() {
  return cfg_lora_freq;
}

int node_config_get_deep_sleep() {
  return cfg_deep_sleep;
}

uint8_t node_config_get_sensor_mask() {
  return cfg_sensor_mask;
}

int node_config_get_tof_offset_mm() {
  return cfg_tof_offset_mm;
}

int node_config_get_wifi_mode() {
  return 1;
}

void node_config_set_ap_request() {
  cfg_prefs.begin("node", false);
  cfg_prefs.putBool("ap_request", true);
  cfg_prefs.end();
}
