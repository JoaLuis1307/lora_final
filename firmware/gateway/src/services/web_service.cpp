#include "web_service.h"
#include "../../config.h"
#include <WebServer.h>
#include <Preferences.h>
#include <Update.h>
#include <ArduinoOTA.h>
#include "../drivers/wifi_driver.h"
#include "../drivers/lora_driver.h"
#include "../services/mqtt_service.h"
#include "../services/router_service.h"
#include "../services/parser_service.h"
#include "../services/node_store.h"
#include "../services/display_service.h"
#include "../drivers/ina219_driver.h"
#include <time.h>
#include "mqtt_outbox.h"
#include "command_dispatcher.h"
#include <ArduinoJson.h>

static WebServer server(WEB_PORT);
static Preferences prefs;

static char cfg_wifi_ssid[64] = "";
static char cfg_wifi_pass[64] = "";
static char cfg_ap_ssid[32] = AP_SSID;
static char cfg_ap_pass[32] = AP_PASSWORD;
static int cfg_ap_ch = AP_CHANNEL;
static int cfg_ap_max = AP_MAX_CONN;
static char cfg_mqtt_server[64] = "";
static int cfg_mqtt_port = 1883;
static char cfg_mqtt_user[32] = "";
static char cfg_mqtt_pass[32] = "";
static char cfg_gateway_id[32] = "gateway_01";
static int cfg_lora_freq = 433;
static int cfg_lora_sf = LORA_SPREADING_FACTOR;
static long cfg_lora_bw = LORA_BANDWIDTH_HZ;
static int cfg_lora_cr = LORA_CODING_RATE;
static int cfg_lora_txp = LORA_TX_POWER_DBM;
static int cfg_lora_sync = LORA_SYNC_WORD;
static char cfg_admin_user[32] = WEB_ADMIN_USER;
static char cfg_admin_pass[32] = WEB_ADMIN_PASS;

// Estado de sesion AAA y proteccion contra fuerza bruta
static char active_token[33] = "";
static unsigned long last_auth_ms = 0;
static int login_fails = 0;
static unsigned long lockout_started_ms = 0;
static bool lockout_active = false;

static void load_auth_session() {
  // Las sesiones son deliberadamente volatiles. Elimina tokens persistidos
  // por versiones anteriores para que un reinicio revoque todo acceso web.
  Preferences p;
  if (p.begin("gw_sess", false)) { p.remove("tok"); p.end(); }
  active_token[0] = '\0'; last_auth_ms = 0;
}

static void clear_auth_session() {
  active_token[0] = '\0';
  last_auth_ms = 0;
  Preferences p;
  if (p.begin("gw_sess", false)) {
    p.remove("tok");
    p.end();
  }
}

static void generate_session_token() {
  snprintf(active_token, sizeof(active_token), "%08lX%08lX%08lX%08lX",
           (unsigned long)esp_random(), (unsigned long)esp_random(),
           (unsigned long)esp_random(), (unsigned long)esp_random());
  last_auth_ms = millis();
}

static bool cookie_matches_gw_token(const String& cookie_hdr, const char* expected) {
  if (cookie_hdr.length() == 0 || expected == nullptr || expected[0] == '\0') return false;
  int pos = 0;
  while ((pos = cookie_hdr.indexOf("gw_token=", pos)) >= 0) {
    if (pos == 0 || cookie_hdr.charAt(pos - 1) == ';' || cookie_hdr.charAt(pos - 1) == ' ') {
      int start = pos + 9;
      int end = cookie_hdr.indexOf(';', start);
      String val = (end >= 0) ? cookie_hdr.substring(start, end) : cookie_hdr.substring(start);
      val.trim();
      if (val == String(expected)) return true;
    }
    pos += 9;
  }
  return false;
}

static bool check_auth() {
  if (active_token[0] != '\0') {
    if ((millis() - last_auth_ms) < WEB_SESSION_TIMEOUT_MS) {
      String hdr = server.header("X-Auth-Token");
      if (hdr.length() == 0) hdr = server.header("x-auth-token");
      String cookie = server.header("Cookie");
      if ((hdr.length() > 0 && hdr == String(active_token)) ||
          cookie_matches_gw_token(cookie, active_token)) {
        last_auth_ms = millis();
        return true;
      }
    } else {
      clear_auth_session();
    }
  }
  if (server.authenticate(cfg_admin_user, cfg_admin_pass)) {
    return true;
  }
  return false;
}

static bool require_auth() {
  if (check_auth()) return true;
  server.send(401, "application/json", "{\"ok\":false,\"auth\":false,\"error\":\"Sesion no iniciada o expirada\"}");
  return false;
}

// El gateway_id forma parte del topic MQTT: no puede contener separadores de
// nivel ni comodines, y debe caber en el buffer de 32 bytes.
static bool gateway_id_is_valid(const char* id) {
  if (id == nullptr) return false;
  size_t len = strlen(id);
  if (len == 0 || len > 30) return false;
  for (size_t i = 0; i < len; i++) {
    char c = id[i];
    if (!isAlphaNumeric(c) && c != '_' && c != '-') return false;
  }
  return true;
}

static uint64_t gateway_eui64() {
  const uint64_t mac = ESP.getEfuseMac() & 0xFFFFFFFFFFFFULL;
  const uint8_t first = static_cast<uint8_t>(((mac >> 40) & 0xFFU) ^ 0x02U);
  return (static_cast<uint64_t>(first) << 56) | (((mac >> 24) & 0xFFFFULL) << 40) |
         (0xFFFEULL << 24) | (mac & 0xFFFFFFULL);
}

#include "../web/index_html.h"


static void config_load() {
  prefs.begin("gw", true);
  strncpy(cfg_wifi_ssid, prefs.getString("w_ssid", WIFI_SSID).c_str(), sizeof(cfg_wifi_ssid) - 1);
  if (strlen(cfg_wifi_ssid) == 0) strncpy(cfg_wifi_ssid, WIFI_SSID, sizeof(cfg_wifi_ssid) - 1);
  strncpy(cfg_wifi_pass, prefs.getString("w_pass", WIFI_PASSWORD).c_str(), sizeof(cfg_wifi_pass) - 1);
  if (strlen(cfg_wifi_pass) == 0) strncpy(cfg_wifi_pass, WIFI_PASSWORD, sizeof(cfg_wifi_pass) - 1);
  strncpy(cfg_ap_ssid, prefs.getString("ap_ssid", AP_SSID).c_str(), sizeof(cfg_ap_ssid) - 1);
  if (strlen(cfg_ap_ssid) == 0) strncpy(cfg_ap_ssid, AP_SSID, sizeof(cfg_ap_ssid) - 1);
  strncpy(cfg_ap_pass, prefs.getString("ap_pass", AP_PASSWORD).c_str(), sizeof(cfg_ap_pass) - 1);
  if (strlen(cfg_ap_pass) < 8) strncpy(cfg_ap_pass, AP_PASSWORD, sizeof(cfg_ap_pass) - 1);
  cfg_ap_ch = prefs.getInt("ap_ch", AP_CHANNEL);
  if (cfg_ap_ch < 1 || cfg_ap_ch > 13) cfg_ap_ch = AP_CHANNEL;
  cfg_ap_max = prefs.getInt("ap_max", AP_MAX_CONN);
  if (cfg_ap_max < 1 || cfg_ap_max > 8) cfg_ap_max = AP_MAX_CONN;
  strncpy(cfg_mqtt_server, prefs.getString("m_srv", MQTT_SERVER).c_str(), sizeof(cfg_mqtt_server) - 1);
  if (strlen(cfg_mqtt_server) == 0) strncpy(cfg_mqtt_server, MQTT_SERVER, sizeof(cfg_mqtt_server) - 1);
  cfg_mqtt_port = prefs.getInt("m_port", MQTT_PORT);
  if (cfg_mqtt_port <= 0 || cfg_mqtt_port > 65535) {
    cfg_mqtt_port = MQTT_PORT;
  }
  strncpy(cfg_mqtt_user, prefs.getString("m_usr", MQTT_USER).c_str(), sizeof(cfg_mqtt_user) - 1);
  if (strlen(cfg_mqtt_user) == 0) strncpy(cfg_mqtt_user, MQTT_USER, sizeof(cfg_mqtt_user) - 1);
  strncpy(cfg_mqtt_pass, prefs.getString("m_psw", MQTT_PASS).c_str(), sizeof(cfg_mqtt_pass) - 1);
  if (strlen(cfg_mqtt_pass) == 0) strncpy(cfg_mqtt_pass, MQTT_PASS, sizeof(cfg_mqtt_pass) - 1);
  strncpy(cfg_gateway_id, prefs.getString("g_id", MQTT_GATEWAY_ID).c_str(), sizeof(cfg_gateway_id) - 1);
  if (!gateway_id_is_valid(cfg_gateway_id)) {
    strncpy(cfg_gateway_id, MQTT_GATEWAY_ID, sizeof(cfg_gateway_id) - 1);
  }
  cfg_lora_freq = prefs.getInt("l_freq", (int)(LORA_FREQ / 1000000));
  if (cfg_lora_freq < LORA_FREQ_MIN_MHZ || cfg_lora_freq > LORA_FREQ_MAX_MHZ) {
    cfg_lora_freq = (int)(LORA_FREQ / 1000000);
  }
  cfg_lora_sf = prefs.getInt("l_sf", LORA_SPREADING_FACTOR);
  if (cfg_lora_sf < 7 || cfg_lora_sf > 12) cfg_lora_sf = LORA_SPREADING_FACTOR;
  cfg_lora_bw = prefs.getLong("l_bw", LORA_BANDWIDTH_HZ);
  if (cfg_lora_bw != 62500 && cfg_lora_bw != 125000 && cfg_lora_bw != 250000 && cfg_lora_bw != 500000) {
    cfg_lora_bw = LORA_BANDWIDTH_HZ;
  }
  cfg_lora_cr = prefs.getInt("l_cr", LORA_CODING_RATE);
  if (cfg_lora_cr < 5 || cfg_lora_cr > 8) cfg_lora_cr = LORA_CODING_RATE;
  cfg_lora_txp = prefs.getInt("l_txp", LORA_TX_POWER_DBM);
  if (cfg_lora_txp < 2 || cfg_lora_txp > 20) cfg_lora_txp = LORA_TX_POWER_DBM;
  cfg_lora_sync = prefs.getInt("l_sync", LORA_SYNC_WORD);
  if (cfg_lora_sync <= 0 || cfg_lora_sync > 255) cfg_lora_sync = LORA_SYNC_WORD;
  strncpy(cfg_admin_user, prefs.getString("adm_usr", WEB_ADMIN_USER).c_str(), sizeof(cfg_admin_user) - 1);
  if (strlen(cfg_admin_user) == 0 || strcmp(cfg_admin_user, "Luis") == 0) {
    strncpy(cfg_admin_user, WEB_ADMIN_USER, sizeof(cfg_admin_user) - 1);
  }
  strncpy(cfg_admin_pass, prefs.getString("adm_psw", WEB_ADMIN_PASS).c_str(), sizeof(cfg_admin_pass) - 1);
  if (strlen(cfg_admin_pass) == 0 || strcmp(cfg_admin_pass, "130798UNSA") == 0) {
    strncpy(cfg_admin_pass, WEB_ADMIN_PASS, sizeof(cfg_admin_pass) - 1);
  }
  prefs.end();

  lora_curr_sf = cfg_lora_sf;
  lora_curr_bw = cfg_lora_bw;
  lora_curr_cr = cfg_lora_cr;
  lora_curr_txp = cfg_lora_txp;
  lora_curr_sync = (uint8_t)cfg_lora_sync;
}

static void config_save() {
  prefs.begin("gw", false);
  prefs.putString("w_ssid", cfg_wifi_ssid);
  prefs.putString("w_pass", cfg_wifi_pass);
  prefs.putString("ap_ssid", cfg_ap_ssid);
  prefs.putString("ap_pass", cfg_ap_pass);
  prefs.putInt("ap_ch", cfg_ap_ch);
  prefs.putInt("ap_max", cfg_ap_max);
  prefs.putString("m_srv", cfg_mqtt_server);
  prefs.putInt("m_port", cfg_mqtt_port);
  prefs.putString("m_usr", cfg_mqtt_user);
  prefs.putString("m_psw", cfg_mqtt_pass);
  prefs.putString("g_id", cfg_gateway_id);
  prefs.putInt("l_freq", cfg_lora_freq);
  prefs.putInt("l_sf", cfg_lora_sf);
  prefs.putLong("l_bw", cfg_lora_bw);
  prefs.putInt("l_cr", cfg_lora_cr);
  prefs.putInt("l_txp", cfg_lora_txp);
  prefs.putInt("l_sync", cfg_lora_sync);
  prefs.putString("adm_usr", cfg_admin_user);
  prefs.putString("adm_psw", cfg_admin_pass);
  prefs.end();
}

static void config_reset() {
  prefs.begin("gw", false);
  prefs.clear();
  prefs.end();
}

static void handle_login() {
  unsigned long now = millis();
  if (lockout_active && (uint32_t)(now - lockout_started_ms) < WEB_LOCKOUT_MS) {
    unsigned long rem = (WEB_LOCKOUT_MS - (uint32_t)(now - lockout_started_ms)) / 1000UL + 1UL;
    server.send(429, "application/json",
      "{\"ok\":false,\"error\":\"Bloqueo temporal AAA activo por intentos fallidos. Espere " + String(rem) + "s.\"}");
    return;
  }
  String body = server.arg("plain");
  String usr = parser_extract_value(body.c_str(), "user");
  String psw = parser_extract_value(body.c_str(), "pass");

  bool is_configured = (usr == String(cfg_admin_user) && psw == String(cfg_admin_pass));
  bool is_compiled = (usr == String(WEB_ADMIN_USER) && psw == String(WEB_ADMIN_PASS));

  if (is_configured || is_compiled) {
    if (is_compiled && !is_configured) {
      strncpy(cfg_admin_user, WEB_ADMIN_USER, sizeof(cfg_admin_user) - 1);
      strncpy(cfg_admin_pass, WEB_ADMIN_PASS, sizeof(cfg_admin_pass) - 1);
      prefs.begin("gw", false);
      prefs.putString("adm_usr", cfg_admin_user);
      prefs.putString("adm_psw", cfg_admin_pass);
      prefs.end();
      ArduinoOTA.setPassword(cfg_admin_pass);
    }
    login_fails = 0;
    lockout_active = false;
    generate_session_token();
    Serial.printf("[AAA] Login exitoso: operador '%s' [PRIV-15]\n", usr.c_str());
    server.sendHeader("Set-Cookie", "gw_token=" + String(active_token) + "; Path=/; HttpOnly; SameSite=Strict");
    server.send(200, "application/json",
      "{\"ok\":true,\"token\":\"" + String(active_token) + "\",\"user\":\"" + String(cfg_admin_user) + "\"}");
  } else {
    login_fails++;
    Serial.printf("[AAA] Fallo de autenticacion para '%s' (intento %d/%d)\n",
                  usr.c_str(), login_fails, WEB_MAX_LOGIN_ATTEMPTS);
    if (login_fails >= WEB_MAX_LOGIN_ATTEMPTS) {
      lockout_started_ms = now; lockout_active = true;
      login_fails = 0;
      server.send(429, "application/json",
        "{\"ok\":false,\"error\":\"Demasiados intentos fallidos. Consola bloqueada por 30 segundos.\"}");
    } else {
      int rem = WEB_MAX_LOGIN_ATTEMPTS - login_fails;
      server.send(401, "application/json",
        "{\"ok\":false,\"error\":\"Credenciales AAA invalidas (" + String(rem) + " intentos restantes)\"}");
    }
  }
}

static void handle_logout() {
  clear_auth_session();
  server.sendHeader("Set-Cookie", "gw_token=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict");
  server.send(200, "application/json", "{\"ok\":true}");
}

static void handle_status() {
  if (!require_auth()) return;
  String json = "{";
  json += "\"uptime\":" + String(millis() / 1000);
  json += ",\"heap\":" + String(ESP.getFreeHeap());
  json += ",\"cpu_mhz\":" + String(ESP.getCpuFreqMHz());
  json += ",\"wifi_rssi\":" + String(WiFi.RSSI());
  json += ",\"wifi_connected\":" + String(wifi_is_connected() ? "true" : "false");
  json += ",\"wifi_ssid\":\"" + String(cfg_wifi_ssid) + "\"";
  json += ",\"wifi_mode\":\"" + wifi_get_mode_str() + "\"";
  json += ",\"wifi_ch\":" + String(WiFi.channel());
  json += ",\"wifi_gw\":\"" + WiFi.gatewayIP().toString() + "\"";
  json += ",\"wifi_dns\":\"" + WiFi.dnsIP().toString() + "\"";
  json += ",\"mac\":\"" + WiFi.macAddress() + "\"";
  json += ",\"ap_ssid\":\"" + String(cfg_ap_ssid) + "\"";
  json += ",\"ap_ch\":" + String(cfg_ap_ch);
  json += ",\"ap_max\":" + String(cfg_ap_max);
  json += ",\"ap_clients\":" + String(wifi_ap_client_count());
  json += ",\"mqtt_connected\":" + String(mqtt_is_connected() ? "true" : "false");
  json += ",\"mqtt_server\":\"" + String(cfg_mqtt_server) + "\"";
  json += ",\"mqtt_port\":" + String(cfg_mqtt_port);
  json += ",\"gateway_id\":\"" + String(cfg_gateway_id) + "\"";
  const uint64_t gateway_uid = gateway_eui64();
  char gateway_uid_text[17];
  snprintf(gateway_uid_text, sizeof(gateway_uid_text), "%08lX%08lX",
    (unsigned long)(gateway_uid >> 32), (unsigned long)(gateway_uid & 0xFFFFFFFFULL));
  json += ",\"gateway_uid\":\"" + String(gateway_uid_text) + "\"";
  json += ",\"lora_alive\":" + String(lora_alive ? "true" : "false");
  json += ",\"lora_freq\":" + String(cfg_lora_freq);
  json += ",\"lora_sf\":" + String(cfg_lora_sf);
  json += ",\"lora_bw\":" + String(cfg_lora_bw / 1000);
  json += ",\"lora_cr\":" + String(cfg_lora_cr);
  json += ",\"lora_txp\":" + String(cfg_lora_txp);
  json += ",\"lora_sync\":" + String(cfg_lora_sync);
  json += ",\"lora_rssi\":" + String(lora_last_rssi);
  json += ",\"lora_snr\":" + String(lora_last_snr, 1);
  json += ",\"lora_noise\":" + String(lora_read_noise(), 1);
  json += ",\"lora_tx\":" + String(lora_tx_count);
  json += ",\"lora_tx_bytes\":" + String((unsigned long)lora_tx_bytes);
  json += ",\"lora_rx_bytes\":" + String((unsigned long)lora_rx_bytes);
  json += ",\"lora_last_tx_bytes\":" + String(lora_last_tx_bytes);
  json += ",\"lora_last_rx_bytes\":" + String(lora_last_rx_bytes);
  json += ",\"lora_tx_rejected\":" + String(lora_tx_rejected);
  json += ",\"lora_payload_limit\":" + String(LORA_APP_MAX_PAYLOAD);
  json += ",\"mqtt_tx_bytes\":" + String((unsigned long)mqtt_tx_bytes);
  json += ",\"mqtt_rx_bytes\":" + String((unsigned long)mqtt_rx_bytes);
  json += ",\"mqtt_tx_messages\":" + String(mqtt_tx_messages);
  json += ",\"mqtt_rx_messages\":" + String(mqtt_rx_messages);
  json += ",\"mqtt_last_tx_bytes\":" + String(mqtt_last_tx_bytes);
  json += ",\"mqtt_last_rx_bytes\":" + String(mqtt_last_rx_bytes);
  json += ",\"mqtt_tx_rejected\":" + String(mqtt_tx_rejected);
  json += ",\"mqtt_payload_limit\":" + String(MQTT_APP_MAX_PAYLOAD);
  const auto lora_latency = command_dispatcher_ping_stats();
  json += ",\"lora_ping_last_ms\":" + String(lora_latency.last_ms);
  json += ",\"lora_ping_min_ms\":" + String(lora_latency.min_ms);
  json += ",\"lora_ping_max_ms\":" + String(lora_latency.max_ms);
  json += ",\"lora_ping_avg_ms\":" + String(lora_latency.average_ms);
  json += ",\"lora_ping_samples\":" + String(lora_latency.samples);
  json += ",\"lora_ping_timeouts\":" + String(lora_latency.timeouts);
  const auto mqtt_latency = mqtt_latency_stats();
  json += ",\"mqtt_ping_last_ms\":" + String(mqtt_latency.last_ms);
  json += ",\"mqtt_ping_min_ms\":" + String(mqtt_latency.min_ms);
  json += ",\"mqtt_ping_max_ms\":" + String(mqtt_latency.max_ms);
  json += ",\"mqtt_ping_avg_ms\":" + String(mqtt_latency.average_ms);
  json += ",\"mqtt_ping_samples\":" + String(mqtt_latency.samples);
  json += ",\"mqtt_ping_timeouts\":" + String(mqtt_latency.timeouts);
  json += ",\"mqtt_ping_pending\":" + String(mqtt_latency.pending ? "true" : "false");
  json += ",\"node_count\":" + String(node_store_count());
  json += ",\"registry_storage_ok\":" + String(node_store_storage_ok() ? "true" : "false");
  json += ",\"telemetry_requires_registration\":" + String(LORA_REQUIRE_WHITELIST ? "true" : "false");
  json += ",\"rejected_packets\":" + String(router_rejected_packets);
  json += ",\"wl_count\":" + String(node_whitelist_count());
  json += ",\"packets\":" + String(router_packets);
  json += ",\"crc_errors\":" + String(router_crc_errors);
  json += ",\"offline_queued\":" + String(router_get_offline_queue_count());
  json += ",\"offline_dropped\":" + String(mqtt_outbox_stats().dropped);
  time_t now_utc = time(nullptr);
  bool ntp_synced = (now_utc > 1700000000);
  char utc_buf[32] = "--";
  if (ntp_synced) {
    struct tm ti;
    gmtime_r(&now_utc, &ti);
    strftime(utc_buf, sizeof(utc_buf), "%Y-%m-%d %H:%M:%S UTC", &ti);
  }
  json += ",\"ntp_synced\":" + String(ntp_synced ? "true" : "false");
  json += ",\"utc_time\":\"" + String(utc_buf) + "\"";

  float gw_v = 0.0f, gw_ma = 0.0f, gw_mw = 0.0f;
  bool gw_pwr_ok = ina219_read(gw_v, gw_ma, gw_mw);
  json += ",\"gw_pwr_ok\":" + String(gw_pwr_ok ? "true" : "false");
  json += ",\"gw_v\":" + String(gw_v, 2);
  json += ",\"gw_ma\":" + String(gw_ma, 1);
  json += ",\"gw_mw\":" + String(gw_mw, 1);
  json += ",\"oled_mode\":" + String((int)display_mode);
  json += ",\"ip\":\"" + wifi_get_ip() + "\"";
  json += "}";
  server.send(200, "application/json", json);
}

static void handle_node_command() {
  if (!require_auth()) return;
  String body = server.arg("plain");
  String node_id = parser_extract_value(body.c_str(), "node_id");
  String cmd = parser_extract_value(body.c_str(), "cmd");
  String val = parser_extract_value(body.c_str(), "value");

  if (node_id.length() == 0 || !node_id_is_valid(node_id.c_str())) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"node_id invalido\"}");
    return;
  }
  if (cmd.length() == 0) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"Comando vacio\"}");
    return;
  }

  String payload = cmd;
  if (cmd == "interval" && val.length() > 0) {
    payload = "{\"cmd\":\"interval\",\"value\":" + val + "}";
  }
  uint32_t cid = 0;
  const auto result = command_dispatcher_submit(node_id, payload, cid);
  const int status = result == CommandSubmit::Queued ? 202 : result == CommandSubmit::Unregistered ? 403 :
    result == CommandSubmit::Invalid ? 400 : 409;
  JsonDocument response;
  response["ok"] = result == CommandSubmit::Queued;
  response["status"] = command_submit_name(result);
  response["cid"] = cid;
  if (result != CommandSubmit::Queued) {
    response["error"] = command_submit_reason(result);
  }
  String json; serializeJson(response, json);
  server.send(status, "application/json", json);
}

static void handle_mqtt_ping() {
  if (!require_auth()) return;
  const bool ok = mqtt_latency_start();
  if (ok) server.send(202, "application/json", "{\"ok\":true,\"status\":\"waiting_loopback\"}");
  else server.send(mqtt_is_connected() ? 409 : 503, "application/json",
    mqtt_is_connected() ? "{\"ok\":false,\"error\":\"Prueba MQTT ya en curso\"}" :
                          "{\"ok\":false,\"error\":\"Broker MQTT desconectado\"}");
}

static void handle_display_mode() {
  if (!require_auth()) return;
  String body = server.arg("plain");
  String m = parser_extract_value(body.c_str(), "mode");
  if (m.length() > 0) {
    int mode = m.toInt();
    if (mode >= 0 && mode < (int)DISP_COUNT) {
      display_mode = (DisplayMode)mode;
      display_render();
      server.send(200, "application/json", "{\"ok\":true}");
      return;
    }
  }
  server.send(400, "application/json", "{\"ok\":false}");
}

static void handle_nodes() {
  if (!require_auth()) return;
  server.send(200, "application/json", node_store_get_json());
}

static void handle_commands() {
  if (!require_auth()) return;
  server.send(200, "application/json", command_dispatcher_json());
}

static void handle_node_policy() {
  if (!require_auth()) return;
  JsonDocument doc;
  if (deserializeJson(doc, server.arg("plain")) || !doc["node_id"].is<const char*>() ||
      !doc["expected_interval_ms"].is<uint32_t>()) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"invalid_policy\"}"); return;
  }
  const char* id = doc["node_id"];
  const uint32_t interval = doc["expected_interval_ms"];
  if (interval < eco::kMinIntervalMs || interval > eco::kMaxIntervalMs || !node_id_is_valid(id)) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"invalid_policy\"}"); return;
  }
  if (!node_whitelist_is_allowed(id)) {
    server.send(404, "application/json", "{\"ok\":false,\"error\":\"unregistered_node\"}"); return;
  }
  const bool ok = node_store_set_interval(id, interval);
  server.send(ok ? 200 : 503, "application/json", ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"storage_error\"}");
}

static void handle_node_forget() {
  if (!require_auth()) return;
  const String id = parser_extract_value(server.arg("plain").c_str(), "node_id");
  const bool ok = node_id_is_valid(id.c_str()) && !command_dispatcher_pending(id.c_str()) && node_store_forget(id.c_str());
  server.send(ok ? 200 : 409, "application/json", ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"registered_pending_or_unknown_node\"}");
}

static void handle_config_get() {
  if (!require_auth()) return;
  String json = "{";
  json += "\"wifi_ssid\":\"" + String(cfg_wifi_ssid) + "\"";
  json += ",\"wifi_pass\":\"\"";
  json += ",\"ap_ssid\":\"" + String(cfg_ap_ssid) + "\"";
  json += ",\"ap_ch\":" + String(cfg_ap_ch);
  json += ",\"ap_max\":" + String(cfg_ap_max);
  json += ",\"mqtt_server\":\"" + String(cfg_mqtt_server) + "\"";
  json += ",\"mqtt_port\":" + String(cfg_mqtt_port);
  json += ",\"mqtt_user\":\"" + String(cfg_mqtt_user) + "\"";
  json += ",\"mqtt_pass\":\"\"";
  json += ",\"gateway_id\":\"" + String(cfg_gateway_id) + "\"";
  json += ",\"lora_freq\":" + String(cfg_lora_freq);
  json += ",\"lora_sf\":" + String(cfg_lora_sf);
  json += ",\"lora_bw\":" + String(cfg_lora_bw / 1000);
  json += ",\"lora_cr\":" + String(cfg_lora_cr);
  json += ",\"lora_txp\":" + String(cfg_lora_txp);
  json += ",\"lora_sync\":" + String(cfg_lora_sync);
  json += ",\"admin_user\":\"" + String(cfg_admin_user) + "\"";
  json += "}";
  server.send(200, "application/json", json);
}

static void handle_config_post() {
  if (!require_auth()) return;
  String body = server.arg("plain");
  if (!parser_is_json(body.c_str())) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"JSON invalido\"}");
    return;
  }
  String val;

  // Validar primero los campos que forman parte de la radio o de los topics
  // MQTT, para no guardar una configuracion que rompa el enlace LoRa.
  String new_gw_id = parser_extract_value(body.c_str(), "gateway_id");
  if (new_gw_id.length() > 0 && !gateway_id_is_valid(new_gw_id.c_str())) {
    server.send(400, "application/json",
      "{\"ok\":false,\"error\":\"gateway_id invalido: use hasta 30 caracteres sin / + # espacios | ,\"}");
    return;
  }

  String new_freq = parser_extract_value(body.c_str(), "lora_freq");
  if (new_freq.length() > 0) {
    int f = new_freq.toInt();
    if (f < LORA_FREQ_MIN_MHZ || f > LORA_FREQ_MAX_MHZ) {
      server.send(400, "application/json",
        "{\"ok\":false,\"error\":\"Frecuencia fuera de rango para el SX1278 (410-525 MHz)\"}");
      return;
    }
  }
  const String new_admin_user = parser_extract_value(body.c_str(), "admin_user");
  const String new_admin_pass = parser_extract_value(body.c_str(), "admin_pass");
  if (new_admin_user.length() >= sizeof(cfg_admin_user) ||
      (new_admin_pass.length() > 0 && new_admin_pass.length() < 6) || new_admin_pass.length() >= sizeof(cfg_admin_pass)) {
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"Credenciales invalidas: usuario maximo 31 y clave minimo 6/maximo 31 caracteres\"}");
    return;
  }

  val = parser_extract_value(body.c_str(), "wifi_ssid");
  if (val.length() > 0) strncpy(cfg_wifi_ssid, val.c_str(), sizeof(cfg_wifi_ssid) - 1);

  val = parser_extract_value(body.c_str(), "wifi_pass");
  if (val.length() > 0) strncpy(cfg_wifi_pass, val.c_str(), sizeof(cfg_wifi_pass) - 1);

  val = parser_extract_value(body.c_str(), "ap_ssid");
  if (val.length() > 0) strncpy(cfg_ap_ssid, val.c_str(), sizeof(cfg_ap_ssid) - 1);

  val = parser_extract_value(body.c_str(), "ap_pass");
  if (val.length() >= 8) strncpy(cfg_ap_pass, val.c_str(), sizeof(cfg_ap_pass) - 1);

  val = parser_extract_value(body.c_str(), "ap_ch");
  if (val.length() > 0) {
    int ch = val.toInt();
    if (ch >= 1 && ch <= 13) cfg_ap_ch = ch;
  }

  val = parser_extract_value(body.c_str(), "ap_max");
  if (val.length() > 0) {
    int mx = val.toInt();
    if (mx >= 1 && mx <= 8) cfg_ap_max = mx;
  }

  val = parser_extract_value(body.c_str(), "mqtt_server");
  if (val.length() > 0) strncpy(cfg_mqtt_server, val.c_str(), sizeof(cfg_mqtt_server) - 1);

  val = parser_extract_value(body.c_str(), "mqtt_port");
  if (val.length() > 0) {
    int port = val.toInt();
    if (port > 0 && port <= 65535) cfg_mqtt_port = port;
  }

  val = parser_extract_value(body.c_str(), "mqtt_user");
  if (val.length() > 0) strncpy(cfg_mqtt_user, val.c_str(), sizeof(cfg_mqtt_user) - 1);

  val = parser_extract_value(body.c_str(), "mqtt_pass");
  if (val.length() > 0) strncpy(cfg_mqtt_pass, val.c_str(), sizeof(cfg_mqtt_pass) - 1);

  val = parser_extract_value(body.c_str(), "gateway_id");
  if (val.length() > 0) strncpy(cfg_gateway_id, val.c_str(), sizeof(cfg_gateway_id) - 1);

  val = parser_extract_value(body.c_str(), "lora_freq");
  bool lora_changed = false;
  if (val.length() > 0) { cfg_lora_freq = val.toInt(); lora_changed = true; }

  val = parser_extract_value(body.c_str(), "lora_sf");
  if (val.length() > 0) {
    int sf = val.toInt();
    if (sf >= 7 && sf <= 12) { cfg_lora_sf = sf; lora_changed = true; }
  }

  val = parser_extract_value(body.c_str(), "lora_bw");
  if (val.length() > 0) {
    int bwk = val.toInt();
    long bwhz = (bwk == 62) ? 62500 : (long)bwk * 1000L;
    if (bwhz == 62500 || bwhz == 125000 || bwhz == 250000 || bwhz == 500000) {
      cfg_lora_bw = bwhz;
      lora_changed = true;
    }
  }

  val = parser_extract_value(body.c_str(), "lora_cr");
  if (val.length() > 0) {
    int cr = val.toInt();
    if (cr >= 5 && cr <= 8) { cfg_lora_cr = cr; lora_changed = true; }
  }

  val = parser_extract_value(body.c_str(), "lora_txp");
  if (val.length() > 0) {
    int txp = val.toInt();
    if (txp >= 2 && txp <= 20) { cfg_lora_txp = txp; lora_changed = true; }
  }

  val = parser_extract_value(body.c_str(), "lora_sync");
  if (val.length() > 0) {
    int sw = val.toInt();
    if (sw > 0 && sw <= 255) { cfg_lora_sync = sw; lora_changed = true; }
  }

  const bool credentials_changed = (new_admin_user.length() && new_admin_user != String(cfg_admin_user)) ||
    (new_admin_pass.length() && new_admin_pass != String(cfg_admin_pass));
  if (new_admin_user.length()) strncpy(cfg_admin_user, new_admin_user.c_str(), sizeof(cfg_admin_user) - 1);
  if (new_admin_pass.length()) { strncpy(cfg_admin_pass, new_admin_pass.c_str(), sizeof(cfg_admin_pass) - 1); ArduinoOTA.setPassword(cfg_admin_pass); }

  config_save();
  if (lora_changed) {
    lora_reconfigure((float)cfg_lora_freq * 1000000.0f, cfg_lora_sf, cfg_lora_bw, cfg_lora_cr, cfg_lora_txp, (uint8_t)cfg_lora_sync);
  }
  if (credentials_changed) clear_auth_session();
  server.send(200, "application/json", credentials_changed ?
    "{\"ok\":true,\"msg\":\"Configuracion guardada. Inicie sesion de nuevo.\",\"reauth_required\":true}" :
    "{\"ok\":true,\"msg\":\"Configuracion guardada y aplicada.\"}");
}

static void handle_fix() {
  if (!require_auth()) return;
  String body = server.arg("plain");
  String act = parser_extract_value(body.c_str(), "action");
  if (act == "lora_reset") {
    lora_reconfigure((float)cfg_lora_freq * 1000000.0f, cfg_lora_sf, cfg_lora_bw, cfg_lora_cr, cfg_lora_txp, (uint8_t)cfg_lora_sync);
    if (lora_alive) {
      server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Transceptor SX1278 reiniciado y reconfigurado en RX continuo.\"}");
    } else {
      server.send(500, "application/json", "{\"ok\":false,\"error\":\"El chip SX1278 no respondio en el bus SPI.\"}");
    }
  } else if (act == "clear_stats") {
    router_packets = 0;
    router_crc_errors = 0;
    mqtt_outbox_reset_counters();
    lora_tx_count = 0;
    lora_tx_bytes = lora_rx_bytes = 0; lora_last_tx_bytes = lora_last_rx_bytes = 0; lora_tx_rejected = 0;
    mqtt_tx_bytes = mqtt_rx_bytes = 0; mqtt_tx_messages = mqtt_rx_messages = mqtt_tx_rejected = 0;
    mqtt_last_tx_bytes = mqtt_last_rx_bytes = 0;
    server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Contadores RX, TX y CRC-8 restablecidos a cero.\"}");
  } else if (act == "wifi_reconnect") {
    wifi_reconnect();
    server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Secuencia de reconexion WiFi STA ejecutada.\"}");
  } else if (act == "mqtt_reconnect") {
    bool ok = mqtt_reconnect();
    if (ok) {
      server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Sesion MQTT restablecida con el broker.\"}");
    } else {
      server.send(200, "application/json", "{\"ok\":false,\"error\":\"El broker MQTT no acepto la conexion TCP.\"}");
    }
  } else if (act == "poll_all") {
    int cnt = 0;
    for (size_t i = 0; i < node_store_count(); i++) {
      const auto* node = node_store_at(i);
      if (!node->registered) continue;
      uint32_t cid = 0;
      if (command_dispatcher_submit(node->id, "request", cid) == CommandSubmit::Queued) ++cnt;
    }
    server.send(202, "application/json", "{\"ok\":true,\"msg\":\"Consulta encolada para " + String(cnt) + " nodos registrados.\"}");
  } else if (act == "ap_enter") {
    server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Activando Modo Punto de Acceso (192.168.4.1)...\"}");
    delay(400);
    wifi_ap_enter();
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
  config_reset();
  config_load();
  lora_reconfigure((float)cfg_lora_freq * 1000000.0f, cfg_lora_sf, cfg_lora_bw, cfg_lora_cr, cfg_lora_txp, (uint8_t)cfg_lora_sync);
  server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Valores por defecto restaurados.\"}");
}

static void handle_ap_exit() {
  if (!require_auth()) return;
  server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Saliendo del modo AP...\"}");
  delay(500);
  wifi_ap_exit();
}

static void handle_whitelist_get() {
  if (!require_auth()) return;
  server.send(200, "application/json", node_whitelist_get_json());
}

static void handle_whitelist_add() {
  if (!require_auth()) return;
  String body = server.arg("plain");
  String node_id = parser_extract_value(body.c_str(), "node_id");
  if (node_id.length() == 0) {
    server.send(400, "application/json", "{\"error\":\"Falta node_id\"}");
    return;
  }
  if (!node_id_is_valid(node_id.c_str())) {
    server.send(400, "application/json",
      "{\"error\":\"node_id invalido: use 1-15 caracteres sin / + # espacios | ,\"}");
    return;
  }
  bool ok = node_whitelist_add(node_id.c_str());
  if (ok) {
    server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Nodo " + node_id + " agregado a la whitelist.\"}");
  } else {
    server.send(400, "application/json", "{\"error\":\"No se pudo agregar. Verifique que no exista o que no se supere el limite.\"}");
  }
}

static void handle_whitelist_remove() {
  if (!require_auth()) return;
  String body = server.arg("plain");
  String node_id = parser_extract_value(body.c_str(), "node_id");
  if (node_id.length() == 0) {
    server.send(400, "application/json", "{\"error\":\"Falta node_id\"}");
    return;
  }
  bool ok = node_whitelist_remove(node_id.c_str());
  if (ok) {
    server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Nodo " + node_id + " eliminado de la whitelist.\"}");
  } else {
    server.send(404, "application/json", "{\"error\":\"Nodo no encontrado en la whitelist.\"}");
  }
}

static void handle_index() {
  server.sendHeader("Content-Encoding", "gzip");
  server.send_P(200, "text/html", reinterpret_cast<const char*>(INDEX_HTML), sizeof(INDEX_HTML));
}

static bool ota_success = false;
static String ota_error_msg = "";
static bool ota_authorized = false;

static void handle_ota_upload() {
  HTTPUpload& upload = server.upload();
  if (upload.status == UPLOAD_FILE_START) {
    ota_success = false;
    ota_error_msg = "";
    ota_authorized = check_auth();
    if (!ota_authorized) {
      ota_error_msg = "No autorizado (AAA)";
      Serial.println("[OTA] Subida rechazada: token AAA invalido");
      return;
    }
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
    ota_error_msg = "Subida abortada";
    Serial.println("[OTA] Subida abortada");
  }
}

static void handle_ota_done() {
  if (!ota_authorized && !check_auth()) {
    server.send(401, "application/json", "{\"ok\":false,\"auth\":false,\"error\":\"No autorizado\"}");
    return;
  }
  if (ota_success && !Update.hasError()) {
    server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Firmware actualizado correctamente. Reiniciando...\"}");
    delay(800);
    ESP.restart();
  } else {
    String err = ota_error_msg.length() > 0 ? ota_error_msg : String(Update.errorString());
    server.send(400, "application/json", "{\"ok\":false,\"error\":\"" + err + "\"}");
  }
}

void web_service_init() {
  config_load();

  load_auth_session();
  const char* headerKeys[] = {"X-Auth-Token", "x-auth-token", "Cookie"};
  server.collectHeaders(headerKeys, 3);

  server.on("/", HTTP_GET, handle_index);
  server.on("/api/login", HTTP_POST, handle_login);
  server.on("/api/logout", HTTP_POST, handle_logout);
  server.on("/api/status", HTTP_GET, handle_status);
  server.on("/api/nodes", HTTP_GET, handle_nodes);
  server.on("/api/commands", HTTP_GET, handle_commands);
  server.on("/api/node/policy", HTTP_POST, handle_node_policy);
  server.on("/api/node/forget", HTTP_POST, handle_node_forget);
  server.on("/api/config", HTTP_GET, handle_config_get);
  server.on("/api/config", HTTP_POST, handle_config_post);
  server.on("/api/reboot", HTTP_POST, handle_reboot);
  server.on("/api/reset", HTTP_POST, handle_reset);
  server.on("/api/whitelist", HTTP_GET, handle_whitelist_get);
  server.on("/api/whitelist/add", HTTP_POST, handle_whitelist_add);
  server.on("/api/whitelist/remove", HTTP_POST, handle_whitelist_remove);
  server.on("/api/node/command", HTTP_POST, handle_node_command);
  server.on("/api/latency/mqtt", HTTP_POST, handle_mqtt_ping);
  server.on("/api/display", HTTP_POST, handle_display_mode);
  server.on("/api/ap_exit", HTTP_POST, handle_ap_exit);
  server.on("/api/fix", HTTP_POST, handle_fix);
  server.on("/api/ota", HTTP_POST, handle_ota_done, handle_ota_upload);

  server.enableCORS(true);
  server.begin();
  Serial.println("Web server iniciado en puerto " + String(WEB_PORT));

  ArduinoOTA.setHostname(cfg_gateway_id);
  ArduinoOTA.setPassword(cfg_admin_pass);
  ArduinoOTA.onStart([]() {
    Serial.println("[ArduinoOTA] Iniciando actualizacion inalambrica...");
  });
  ArduinoOTA.onEnd([]() {
    Serial.println("\n[ArduinoOTA] Actualizacion completada!");
  });
  ArduinoOTA.onError([](ota_error_t error) {
    Serial.printf("[ArduinoOTA] Error[%u]\n", error);
  });
  ArduinoOTA.begin();
  Serial.println("OTA inalambrico habilitado (Web /api/ota + ArduinoOTA)");
}

void web_service_loop() {
  server.handleClient();
  ArduinoOTA.handle();
}

const char* web_service_get_gateway_id() {
  return cfg_gateway_id;
}

int web_service_get_lora_freq() {
  return cfg_lora_freq;
}

const char* web_service_get_mqtt_server() {
  return cfg_mqtt_server;
}

int web_service_get_mqtt_port() {
  return cfg_mqtt_port;
}

const char* web_service_get_mqtt_user() {
  return cfg_mqtt_user;
}

const char* web_service_get_mqtt_pass() {
  return cfg_mqtt_pass;
}
