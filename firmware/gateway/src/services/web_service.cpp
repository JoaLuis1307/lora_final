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
static unsigned long lockout_until_ms = 0;

static void save_auth_session() {
  Preferences p;
  if (p.begin("gw_sess", false)) {
    p.putString("tok", active_token);
    p.end();
  }
}

static void load_auth_session() {
  Preferences p;
  if (p.begin("gw_sess", true)) {
    String tok = p.getString("tok", "");
    p.end();
    if (tok.length() == 32) {
      strncpy(active_token, tok.c_str(), sizeof(active_token) - 1);
      active_token[sizeof(active_token) - 1] = '\0';
      last_auth_ms = millis();
      Serial.println("[AAA] Sesion previa restaurada desde NVS");
    }
  }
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
  save_auth_session();
}

static bool check_auth() {
  if (active_token[0] != '\0') {
    if ((millis() - last_auth_ms) < WEB_SESSION_TIMEOUT_MS) {
      String hdr = server.header("X-Auth-Token");
      if (hdr.length() == 0) hdr = server.header("x-auth-token");
      String qtk = server.arg("token");
      String cookie = server.header("Cookie");
      if ((hdr.length() > 0 && hdr.equalsIgnoreCase(active_token)) ||
          (qtk.length() > 0 && qtk.equalsIgnoreCase(active_token)) ||
          (cookie.length() > 0 && cookie.indexOf(active_token) >= 0)) {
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
    if (c == '/' || c == '+' || c == '#' || c == ' ' || c == '|' || c == ',') return false;
  }
  return true;
}

static const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html lang="es"><head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>IoT Gateway - Consola de Administracion</title>
<style>
*{margin:0;padding:0;box-sizing:border-box;border-radius:0!important;box-shadow:none!important}
:root{--hdr:#1b2631;--side:#1b2631;--side-act:#253544;--cisco:#005073;--cisco-h:#003d59;--accent:#00bceb;--ok:#16a34a;--err:#dc2626;--warn:#d97706;--bg:#ebedf0;--panel:#ffffff;--line:#e5e7eb;--line-lt:#f1f3f5;--txt:#1e293b;--muted:#64748b;--th-bg:#f8fafc}
body{font-family:-apple-system,BlinkMacSystemFont,'Segoe UI',Roboto,Arial,sans-serif;background:var(--bg);color:var(--txt);min-height:100vh;font-size:13.5px;line-height:1.5}
.topbar{background:linear-gradient(90deg,#111827 0%,#1a2639 55%,#132f4c 100%);color:#fff;height:48px;display:flex;align-items:center;padding:0 22px 0 0;position:fixed;top:0;left:0;right:0;z-index:200;border:none}
.topbar-brand{width:210px;height:100%;display:flex;flex-direction:column;justify-content:center;padding:0 20px;border-right:1px solid rgba(255,255,255,.08);flex-shrink:0}
.topbar-brand .b-title{font-size:14px;font-weight:700;color:#ffffff;letter-spacing:.4px;line-height:1.2}
.topbar-brand .b-sub{font-size:10.5px;color:#94a3b8;letter-spacing:.2px;margin-top:1px}
.topbar-title{padding-left:20px;font-size:12.5px;color:#cbd5e1;font-weight:400;white-space:nowrap}
.topbar-right{margin-left:auto;display:flex;align-items:center;gap:18px}
.top-kv{display:flex;align-items:center;gap:6px;font-size:12px;white-space:nowrap}
.top-kv span{color:#94a3b8;font-weight:400}
.top-kv b{color:#f8fafc;font-weight:600;font-family:Consolas,monospace;font-size:12px}
.topbar .sep{width:1px;height:14px;background:rgba(255,255,255,.14);flex-shrink:0}
.topbar .status-badge{font-size:12px;padding:0;font-weight:600;background:transparent!important;color:#f8fafc;border:none;display:inline-flex;align-items:center;gap:7px;white-space:nowrap}
.topbar .status-badge::before{content:"";width:8px;height:8px;border-radius:50%!important;background:#94a3b8;display:inline-block}
.topbar .status-badge.on{color:#f8fafc}.topbar .status-badge.on::before{background:#22c55e}
.topbar .status-badge.off{color:#fca5a5}.topbar .status-badge.off::before{background:#ef4444}
.sidebar{position:fixed;top:48px;left:0;bottom:0;width:210px;background:linear-gradient(180deg,#162234 0%,#0f172a 100%);z-index:100;overflow-y:auto;border:none}
.sidebar-hdr{padding:16px 20px 6px;font-size:10px;font-weight:600;color:#64748b;text-transform:uppercase;letter-spacing:.6px}
.sidebar nav a{display:flex;align-items:center;gap:10px;padding:11px 20px;color:#94a3b8;text-decoration:none;font-size:13px;font-weight:400;border:none;cursor:pointer}
.sidebar nav a:hover{background:rgba(255,255,255,.05);color:#fff}
.sidebar nav a.on{background:linear-gradient(90deg,rgba(0,188,235,.18) 0%,rgba(0,80,115,.05) 100%);color:#fff;font-weight:600}
.sidebar nav a svg{width:15px;height:15px;opacity:.65;flex-shrink:0}
.sidebar nav a.on svg{opacity:1;color:#38bdf8}
.main{margin-left:210px;margin-top:48px;min-height:calc(100vh - 48px);background:linear-gradient(180deg,#e9eef4 0%,#dfe6ef 100%)}
.breadcrumb{padding:11px 24px;font-size:12px;color:var(--muted);border-bottom:1px solid var(--line);background:#fff}
.breadcrumb b{color:var(--txt);font-weight:600}
.content{padding:20px 24px;max-width:1440px;margin:0 auto}
.page{display:none}.page.on{display:block}
.card{background:var(--panel);border:none;margin-bottom:16px;overflow-x:auto}
.card-head{padding:12px 18px;background:#fff;border-bottom:1px solid var(--line-lt);font-size:12px;font-weight:700;color:#0f172a;display:flex;align-items:center;gap:8px;letter-spacing:.2px}
.card-head .dot{display:none}
.card-body{padding:18px}
.tbl{width:100%;border-collapse:collapse;font-size:13px}
.tbl th{text-align:left;padding:10px 16px;background:var(--th-bg);border-bottom:1px solid var(--line-lt);font-weight:600;color:#475569;font-size:11.5px;white-space:nowrap}
.tbl td{padding:10px 16px;border-bottom:1px solid var(--line-lt);color:var(--txt)}
.tbl tr:last-child td{border-bottom:none}
.tbl .mono{font-family:Consolas,monospace;font-size:12.5px}
.status-grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(240px,1fr));gap:14px;margin-bottom:16px;border:none}
.status-item{padding:16px 20px;background:#fff;display:flex;flex-direction:column;gap:4px;border:none}
.status-top{display:flex;align-items:center;gap:8px}
.status-dot{width:8px;height:8px;border-radius:50%!important;flex-shrink:0;background:#94a3b8;border:none}
.status-dot.ok{background:var(--ok)}
.status-dot.er{background:var(--err)}
.status-dot.warn{background:var(--warn)}
.status-label{font-size:11px;color:var(--muted);text-transform:uppercase;font-weight:600;letter-spacing:.3px}
.status-value{font-size:16px;font-weight:700;color:var(--txt)}
.status-sub{font-size:12px;color:var(--muted);margin-left:16px}
.stats{display:grid;grid-template-columns:repeat(auto-fit,minmax(155px,1fr));gap:12px;background:transparent;border:none;margin-bottom:16px}
.stat{background:#fff;padding:14px 16px;text-align:left;border:none}
.stat .val{font-size:18px;font-weight:700;color:var(--txt);font-family:Consolas,monospace}
.stat .lbl{font-size:11px;color:var(--muted);margin-top:3px;font-weight:500}
.fg{margin-bottom:14px}
.fg label{display:block;font-size:12px;color:#334155;margin-bottom:5px;font-weight:600}
.fg input,.fg select{width:100%;padding:9px 12px;border:none;background:#f1f5f9;font-size:13px;font-family:inherit;color:var(--txt)}
.fg input:focus,.fg select:focus{outline:none;background:#e2e8f0}
.fg .help{font-size:11.5px;color:var(--muted);margin-top:4px}
.row2{display:grid;grid-template-columns:repeat(auto-fit,minmax(340px,1fr));gap:16px}
.row3{display:grid;grid-template-columns:repeat(auto-fit,minmax(230px,1fr));gap:16px}
.btn{padding:9px 16px;border:none;cursor:pointer;font-size:12px;font-weight:600;font-family:inherit;display:inline-flex;align-items:center;gap:6px}
.btn-primary{background:linear-gradient(90deg,#005073 0%,#006b99 100%);color:#fff}.btn-primary:hover{background:linear-gradient(90deg,#003d59 0%,#005073 100%)}
.btn-danger{background:#991b1b;color:#fff}.btn-danger:hover{background:#7f1d1d}
.btn-outline{background:#e2e8f0;color:#1e293b}.btn-outline:hover{background:#cbd5e1}
.actions{display:flex;gap:10px;margin-top:14px;flex-wrap:wrap}
.node-card{border:none;margin-bottom:12px;background:#fff}
.node-header{padding:11px 16px;background:var(--th-bg);border-bottom:1px solid var(--line-lt);display:flex;align-items:center;gap:12px;flex-wrap:wrap}
.node-id{font-weight:700;font-family:Consolas,monospace;font-size:13px;color:var(--txt)}
.node-badge{font-size:12px;padding:0;font-weight:600;background:transparent!important;color:#334155;border:none;display:inline-flex;align-items:center;gap:6px}
.node-badge::before{content:"";width:7px;height:7px;border-radius:50%!important;background:#64748b;display:inline-block}
.node-badge.on{color:#15803d}.node-badge.on::before{background:#16a34a}
.node-badge.off{color:#b91c1c}.node-badge.off::before{background:#dc2626}
.node-time{margin-left:auto;font-size:11.5px;color:var(--muted);font-family:Consolas,monospace}
.node-body{padding:0}
.node-grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(135px,1fr));gap:1px;background:var(--line-lt)}
.node-cell{background:#fff;padding:10px 14px;text-align:left}
.node-cell .k{font-size:10px;color:var(--muted);display:block;font-weight:500}
.node-cell .v{font-size:13.5px;font-weight:700;font-family:Consolas,monospace;display:block;margin-top:2px;color:var(--txt)}
.node-footer{padding:10px 16px;background:#f8fafc;border-top:1px solid var(--line-lt);font-size:12px;color:var(--muted);display:flex;align-items:center;gap:10px;flex-wrap:wrap}
.chart-wrap{position:relative;background:#ffffff;border:none;padding:0}
.chart-hdr{display:flex;justify-content:space-between;align-items:center;flex-wrap:wrap;gap:8px;padding:10px 18px;background:#f8fafc;border-bottom:1px solid var(--line-lt);font-size:12px;color:var(--txt)}
.chart-hdr b{font-family:Consolas,monospace;color:#0f172a;font-size:12.5px}
.chart-legend{display:flex;gap:16px;font-size:11px;color:#475569;font-weight:600}
.chart-legend span{display:inline-flex;align-items:center;gap:6px}
.chart-legend i{width:10px;height:3px;display:inline-block;border:none}
canvas.rt-chart{width:100%;height:190px;display:block;background:#ffffff}
.rf-chain{display:grid;grid-template-columns:repeat(auto-fit,minmax(200px,1fr));gap:1px;background:var(--line-lt);border-bottom:1px solid var(--line-lt)}
.rf-step{background:#ffffff;padding:14px 18px}
.rf-step-hdr{font-size:11px;font-weight:700;color:#64748b;margin-bottom:8px;display:flex;justify-content:space-between;align-items:center}
.rf-step-val{font-size:18px;font-weight:700;color:#0f172a;font-family:Consolas,monospace;margin-bottom:4px}
.rf-step-sub{font-size:11.5px;color:#475569}
.rf-meter-box{padding:16px 20px;background:#ffffff}
.rf-meter-top{display:flex;justify-content:space-between;align-items:center;flex-wrap:wrap;gap:8px;margin-bottom:10px;font-size:12px;color:#334155}
.rf-track{position:relative;height:14px;background:#f1f5f9;width:100%;overflow:hidden}
.rf-zone-cut{position:absolute;left:0;top:0;bottom:0;background:rgba(185,28,28,0.14)}
.rf-zone-noise{position:absolute;left:0;top:0;bottom:0;background:rgba(100,116,139,0.18)}
.rf-bar-rssi{position:absolute;top:2px;bottom:2px;background:linear-gradient(90deg,#005073 0%,#0284c7 100%);transition:width .3s,left .3s}
.rf-scale{display:flex;justify-content:space-between;margin-top:6px;font-size:10.5px;font-family:Consolas,monospace;color:#64748b}
.rf-markers{display:flex;gap:22px;flex-wrap:wrap;margin-top:10px;padding-top:10px;border-top:1px solid var(--line-lt);font-size:11.5px;color:#475569}
.rf-markers span b{font-family:Consolas,monospace;color:#0f172a}
.rf-filter-bar{display:flex;align-items:center;justify-content:space-between;flex-wrap:wrap;gap:10px;padding:10px 18px;background:#f8fafc;border-bottom:1px solid var(--line-lt);font-size:12px;color:#334155}
.rf-pills{display:flex;gap:6px;flex-wrap:wrap;align-items:center}
.rf-pill{padding:5px 11px;font-size:11.5px;font-weight:600;background:#ffffff;color:#475569;border:none;cursor:pointer;display:inline-flex;align-items:center;gap:6px}
.rf-pill:hover{background:#e2e8f0;color:#0f172a}
.rf-pill.on{background:#0f172a;color:#ffffff}
.nd-dot{width:8px;height:8px;border-radius:50%!important;display:inline-block}
.empty{text-align:center;padding:28px;color:var(--muted);font-size:12px}
.menu-toggle{display:none;background:none;border:none;color:#fff;font-size:18px;cursor:pointer;margin-right:12px}
/* PRO UX: TOASTS, CONFIRM MODAL, TOOLTIP & PULSE */
.toast-container{position:fixed;top:60px;right:20px;z-index:99999;display:flex;flex-direction:column;gap:10px;pointer-events:none}
.toast{pointer-events:auto;min-width:280px;max-width:380px;background:#ffffff;border-left:4px solid var(--cisco);color:var(--txt);padding:12px 16px;box-shadow:0 4px 16px rgba(0,0,0,0.15)!important;font-size:12.5px;display:flex;align-items:center;gap:12px;animation:toastIn .22s cubic-bezier(0,0,0.2,1);cursor:pointer;transition:opacity .2s,transform .2s}
.toast.success{border-left-color:var(--ok)}
.toast.error{border-left-color:var(--err)}
.toast.warning{border-left-color:var(--warn)}
.toast.info{border-left-color:var(--accent)}
.toast-msg{flex:1;line-height:1.4}
@keyframes toastIn{from{opacity:0;transform:translateX(30px)}to{opacity:1;transform:translateX(0)}}

.confirm-overlay{position:fixed;inset:0;background:rgba(15,23,42,0.6);backdrop-filter:blur(2px);z-index:99998;display:flex;justify-content:center;align-items:center;padding:20px}
.confirm-overlay.hide{display:none}
.confirm-box{background:#ffffff;width:100%;max-width:420px;box-shadow:0 12px 36px rgba(0,0,0,0.25)!important;overflow:hidden;animation:confirmIn .18s ease-out}
.confirm-head{padding:14px 20px;background:#f8fafc;border-bottom:1px solid var(--line-lt);font-size:13px;font-weight:700;color:var(--txt)}
.confirm-body{padding:18px 20px;font-size:13px;color:#334155;line-height:1.5}
.confirm-actions{padding:12px 20px;background:#f8fafc;border-top:1px solid var(--line-lt);display:flex;justify-content:flex-end;gap:10px}
@keyframes confirmIn{from{opacity:0;transform:scale(0.95)}to{opacity:1;transform:scale(1)}}

.live-pulse{width:8px;height:8px;border-radius:50%!important;background:#22c55e;position:relative;display:inline-block;flex-shrink:0}
.live-pulse::after{content:'';position:absolute;inset:-3px;border-radius:50%!important;border:2px solid #22c55e;animation:pulseAnim 2s cubic-bezier(0,0,0.2,1) infinite;opacity:0}
@keyframes pulseAnim{0%{transform:scale(0.6);opacity:0.9}100%{transform:scale(2.2);opacity:0}}

.nav-badge{margin-left:auto;background:rgba(255,255,255,0.14);color:#e2e8f0;font-size:10px;padding:2px 7px;font-weight:700;font-family:Consolas,monospace}
.sidebar nav a.on .nav-badge{background:var(--accent);color:#0f172a}
.copyable{cursor:pointer;transition:color .15s}
.copyable:hover{color:var(--accent)!important;text-decoration:underline}

.chart-tooltip{position:absolute;pointer-events:none;background:#0f172a;color:#ffffff;padding:5px 9px;font-size:11px;font-family:Consolas,monospace;box-shadow:0 2px 8px rgba(0,0,0,0.3)!important;z-index:50;display:none;white-space:nowrap}

.auth-overlay{position:fixed;inset:0;background:radial-gradient(circle at 82% 18%,rgba(0,188,235,.22) 0%,transparent 42%),radial-gradient(circle at 18% 85%,rgba(14,116,144,.28) 0%,transparent 48%),linear-gradient(135deg,#07111e 0%,#0c233c 48%,#004b6b 100%);z-index:9999;display:flex;flex-direction:column;justify-content:center;align-items:center;padding:20px}
.auth-overlay.hide{display:none}
.auth-card{width:100%;max-width:390px;background:#ffffff;border:none;overflow:hidden}
.auth-bar{height:4px;background:linear-gradient(90deg,#005073 0%,#00bceb 100%)}
.auth-head{padding:28px 32px 18px;background:linear-gradient(180deg,#f8fafc 0%,#ffffff 100%)}
.auth-brand{display:flex;align-items:center;gap:10px;margin-bottom:14px}
.auth-icon{width:34px;height:34px;background:linear-gradient(135deg,#005073 0%,#0088b8 100%);color:#fff;display:flex;align-items:center;justify-content:center}
.auth-icon svg{width:18px;height:18px}
.auth-btxt{display:flex;flex-direction:column}
.auth-bname{font-size:14px;font-weight:700;color:#0f172a;letter-spacing:.2px}
.auth-bsub{font-size:11px;color:#64748b}
.auth-title{font-size:17px;font-weight:600;color:#0f172a;margin-bottom:4px}
.auth-desc{font-size:12px;color:#64748b}
.auth-body{padding:8px 32px 30px;background:#ffffff}
.auth-body .fg{margin-bottom:14px}
.auth-body .fg label{font-size:11px;color:#475569;font-weight:600;margin-bottom:5px}
.auth-body .fg input{padding:10px 12px;background:#f1f5f9;border:none;font-size:13px;color:#0f172a}
.auth-body .fg input:focus{background:#e2e8f0;outline:none}
.auth-err{display:none;padding:9px 12px;background:#fef2f2;border:none;color:#b91c1c;font-size:11px;font-weight:600;margin-bottom:14px}
.auth-footer-txt{margin-top:18px;font-size:11px;color:rgba(255,255,255,.55);letter-spacing:.3px;text-align:center}
.btn-logout{background:rgba(255,255,255,.1);color:#e2e8f0;border:none;padding:4px 10px;font-size:11px;font-weight:600;cursor:pointer;margin-left:10px}
.btn-logout:hover{background:#991b1b;color:#fff}
@media(max-width:768px){
  .sidebar{transform:translateX(-100%);width:210px;transition:transform .2s}.sidebar.open{transform:translateX(0)}
  .main{margin-left:0}.menu-toggle{display:block;margin-left:14px}
  .topbar-brand{width:auto;border-right:none;padding:0 12px}
  .topbar-title,.top-kv.hide-sm,.topbar .sep{display:none}
  .content{padding:12px}
}
</style>
</head><body>

<div id="authOverlay" class="auth-overlay hide">
<div class="auth-card">
<div class="auth-bar"></div>
<div class="auth-head">
<div class="auth-brand">
<div class="auth-btxt">
<span class="auth-bname">IoT Gateway</span>
<span class="auth-bsub">ESP32-S3 · LoRa 433 MHz · MQTT</span>
</div>
</div>
<div class="auth-title">Iniciar sesion</div>
<div class="auth-desc">Consola de administracion y telemetria</div>
</div>
<div class="auth-body">
<div id="authErr" class="auth-err">Credenciales invalidas</div>
<div class="fg">
<label>Usuario</label>
<input id="loginUser" placeholder="Ingrese su usuario" autocomplete="username" onkeydown="if(event.key==='Enter')doLogin()">
</div>
<div class="fg">
<label>Contrasena</label>
<input id="loginPass" type="password" placeholder="Ingrese su contrasena" autocomplete="current-password" onkeydown="if(event.key==='Enter')doLogin()">
</div>
<div style="margin-top:18px">
<button class="btn btn-primary" id="btnLogin" style="width:100%;justify-content:center;padding:11px;font-size:12px" onclick="doLogin()">Acceder al Sistema</button>
</div>
</div>
</div>
<div class="auth-footer-txt">ESP32-S3 Industrial Concentrator · Acceso Protegido</div>
</div>

<div id="toastContainer" class="toast-container"></div>
<div id="confirmModal" class="confirm-overlay hide">
<div class="confirm-box">
<div class="confirm-head" id="confirmTitle">Confirmar Accion</div>
<div class="confirm-body" id="confirmMsg">¿Desea proceder con esta operacion?</div>
<div class="confirm-actions">
<button class="btn btn-outline" onclick="closeConfirm(false)">Cancelar</button>
<button class="btn btn-primary" id="btnConfirmOk" onclick="closeConfirm(true)">Aceptar</button>
</div>
</div>
</div>
<div id="chartTip" class="chart-tooltip"></div>
<div class="topbar">
<button class="menu-toggle" onclick="document.getElementById('sidebar').classList.toggle('open')">&#9776;</button>
<div class="topbar-brand">
<div class="b-title">IoT Gateway</div>
<div class="b-sub">ESP32-S3 · LoRa 433 MHz</div>
</div>
<div class="topbar-title">Plataforma de Gestion y Telemetria</div>
<div class="topbar-right">
<div class="top-kv hide-sm"><span>Nodo</span><b id="top_gwid" class="copyable" onclick="copyTxt(this.textContent,'ID Gateway')" title="Clic para copiar">gateway_01</b></div>
<div class="sep"></div>
<div class="top-kv hide-sm"><span>IPv4</span><b id="top_ip" class="copyable" onclick="copyTxt(this.textContent,'IPv4')" title="Clic para copiar">--</b></div>
<div class="sep hide-sm"></div>
<div class="top-kv hide-sm"><span>NTP</span><b id="top_ntp" title="Hora UTC sincronizada">--</b></div>
<div class="sep"></div>
<div class="top-kv hide-sm"><span>Salud</span><b id="top_sla">100%</b></div>
<div class="sep"></div>
<span class="status-badge on" id="badge"><i class="live-pulse"></i>En linea</span>
<div class="sep"></div>
<div class="top-kv"><span>Operador</span><b id="top_user">Luis</b></div>
<button class="btn-logout" onclick="doLogout()">Cerrar sesion</button>
</div>
</div>

<div class="sidebar" id="sidebar">
<div class="sidebar-hdr">Administracion</div>
<nav id="nv">
<a class="on" data-p="panel" onclick="go('panel')">
<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2"><rect x="3" y="3" width="7" height="7"/><rect x="14" y="3" width="7" height="7"/><rect x="3" y="14" width="7" height="7"/><rect x="14" y="14" width="7" height="7"/></svg>
Resumen del Sistema</a>
<a data-p="diag" onclick="go('diag')">
<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2"><path d="M22 12h-4l-3 9L9 3l-3 9H2"/></svg>
Diagnostico y Limites</a>
<a data-p="red" onclick="go('red')">
<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2"><path d="M5 12.55a11 11 0 0 1 14.08 0"/><path d="M1.42 9a16 16 0 0 1 21.16 0"/><path d="M8.53 16.11a6 6 0 0 1 6.95 0"/><circle cx="12" cy="20" r="1"/></svg>
Interfaces de Red</a>
<a data-p="lora" onclick="go('lora')">
<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2"><path d="M2 12s3-7 10-7 10 7 10 7-3 7-10 7-10-7-10-7z"/><circle cx="12" cy="12" r="3"/></svg>
Radio LoRa / Nodos<span class="nav-badge" id="nav_nodes">0</span></a>
<a data-p="nodos" onclick="go('nodos')">
<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2"><path d="M16 21v-2a4 4 0 0 0-4-4H5a4 4 0 0 0-4 4v2"/><circle cx="8.5" cy="7" r="4"/><line x1="20" y1="8" x2="20" y2="14"/><line x1="23" y1="11" x2="17" y2="11"/></svg>
Control de Acceso (ACL)<span class="nav-badge" id="nav_acl">0</span></a>
<a data-p="config" onclick="go('config')">
<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2"><circle cx="12" cy="12" r="3"/><path d="M19.4 15a1.65 1.65 0 0 0 .33 1.82l.06.06a2 2 0 0 1-2.83 2.83l-.06-.06a1.65 1.65 0 0 0-1.82-.33 1.65 1.65 0 0 0-1 1.51V21a2 2 0 0 1-4 0v-.09A1.65 1.65 0 0 0 9 19.4a1.65 1.65 0 0 0-1.82.33l-.06.06a2 2 0 0 1-2.83-2.83l.06-.06A1.65 1.65 0 0 0 4.68 15a1.65 1.65 0 0 0-1.51-1H3a2 2 0 0 1 0-4h.09A1.65 1.65 0 0 0 4.6 9a1.65 1.65 0 0 0-.33-1.82l-.06-.06a2 2 0 0 1 2.83-2.83l.06.06A1.65 1.65 0 0 0 9 4.68a1.65 1.65 0 0 0 1-1.51V3a2 2 0 0 1 4 0v.09a1.65 1.65 0 0 0 1 1.51 1.65 1.65 0 0 0 1.82-.33l.06-.06a2 2 0 0 1 2.83 2.83l-.06.06A1.65 1.65 0 0 0 19.4 9a1.65 1.65 0 0 0 1.51 1H21a2 2 0 0 1 0 4h-.09a1.65 1.65 0 0 0-1.51 1z"/></svg>
Parametros MQTT / RF</a>
<a data-p="tools" onclick="go('tools')">
<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2"><polyline points="4 17 10 11 4 5"/><line x1="12" y1="19" x2="20" y2="19"/></svg>
Mantenimiento y OTA</a>
</nav>
</div>

<div class="main">
<div class="breadcrumb">IoT Gateway &rsaquo; <b id="pt">Resumen del Sistema</b></div>
<div class="content">

<div id="panel" class="page on">
<div class="status-grid">
<div class="status-item">
<div class="status-label">Red WiFi</div>
<div class="status-top"><span class="status-dot ok" id="sd_w"></span><span class="status-value" id="sv_w">Conectado</span></div>
<div class="status-sub" id="ss_w">--</div>
</div>
<div class="status-item">
<div class="status-label">Broker MQTT</div>
<div class="status-top"><span class="status-dot ok" id="sd_m"></span><span class="status-value" id="sv_m">Conectado</span></div>
<div class="status-sub" id="ss_m">--</div>
</div>
<div class="status-item">
<div class="status-label">Radio LoRa</div>
<div class="status-top"><span class="status-dot ok" id="sd_l"></span><span class="status-value" id="sv_l">En linea</span></div>
<div class="status-sub" id="ss_l">433 MHz</div>
</div>
</div>

<div class="stats">
<div class="stat"><div class="val" id="vu">--</div><div class="lbl">Tiempo Activo</div></div>
<div class="stat"><div class="val" id="vh">--</div><div class="lbl">Memoria Libre</div></div>
<div class="stat"><div class="val" id="vp">0</div><div class="lbl">Paquetes RX</div></div>
<div class="stat"><div class="val" id="vtx">0</div><div class="lbl">Paquetes TX</div></div>
<div class="stat"><div class="val" id="ve">0 (0.0%)</div><div class="lbl">Errores CRC</div></div>
<div class="stat"><div class="val" id="vn2">0</div><div class="lbl">Nodos Activos</div></div>
<div class="stat"><div class="val" id="v_off">0 / 30</div><div class="lbl">Buffer Offline MQTT</div></div>
<div class="stat"><div class="val" id="v_drop">0</div><div class="lbl">Descartes Buffer</div></div>
</div>

<div class="card"><div class="card-head">Estado de Interfaces del Concentrador</div><div class="card-body" style="padding:0">
<table class="tbl">
<thead><tr><th>Interfaz</th><th>Estado</th><th>Protocolo / Modulacion</th><th>Direccion / Destino</th><th>Metrica RF / Enlace</th><th>Actividad</th></tr></thead>
<tbody>
<tr>
<td class="mono" style="font-weight:700">wlan0</td>
<td><span class="node-badge" id="if_w_st">--</span></td>
<td class="mono" id="if_w_md">IEEE 802.11 STA</td>
<td class="mono" id="if_w_ip">--</td>
<td class="mono" id="if_w_rf">-- dBm</td>
<td class="mono" id="if_w_ssid">--</td>
</tr>
<tr>
<td class="mono" style="font-weight:700">lora0</td>
<td><span class="node-badge" id="if_l_st">--</span></td>
<td class="mono" id="if_l_md">SX1278 CSS SF7/125k</td>
<td class="mono" id="if_l_fq">433.000 MHz</td>
<td class="mono" id="if_l_rf">Ruido: -- dBm</td>
<td class="mono" id="if_l_cnt">RX:0 / TX:0</td>
</tr>
<tr>
<td class="mono" style="font-weight:700">mqtt0</td>
<td><span class="node-badge" id="if_m_st">--</span></td>
<td class="mono">MQTT v3.1.1 / TCP</td>
<td class="mono" id="if_m_ip">--</td>
<td class="mono" id="if_m_id">ID: gateway_01</td>
<td class="mono">Pub/Sub Telemetry</td>
</tr>
</tbody>
</table>
</div></div>

<div class="row2">
<div class="card"><div class="card-head">Informacion de Hardware y Red IP</div><div class="card-body" style="padding:0">
<table class="tbl">
<tr><td style="width:42%">Hostname / Gateway ID</td><td class="mono" id="vgw">gateway_01</td></tr>
<tr><td>Unidad de Procesamiento</td><td class="mono" id="vcpu">ESP32-S3 @ 240 MHz</td></tr>
<tr><td>Direccion Fisica (MAC)</td><td class="mono" id="vmac">--</td></tr>
<tr><td>Direccion IPv4 / Modo</td><td class="mono" id="vi">--</td></tr>
<tr><td>Puerta de Enlace (Gateway)</td><td class="mono" id="vgwip">--</td></tr>
<tr><td>SSID / Canal WiFi</td><td class="mono" id="vssid">--</td></tr>
<tr><td>Hora del Sistema (NTP UTC)</td><td class="mono" id="vntp">--</td></tr>
<tr><td>Alimentacion Gateway (INA219)</td><td class="mono" id="vpwr">--</td></tr>
</table>
</div></div>

<div class="card"><div class="card-head">Resumen del Transceptor Radio LoRa (SX1278)</div><div class="card-body" style="padding:0">
<table class="tbl">
<tr><td style="width:45%">Frecuencia Portadora</td><td class="mono" id="vlf">433 MHz (Banda ISM)</td></tr>
<tr><td>Modulacion / Parametros PHY</td><td class="mono" id="vphy">SF7 | BW 125 kHz | CR 4/5</td></tr>
<tr><td>Potencia TX / SyncWord</td><td class="mono" id="vtxp">17 dBm (PA_BOOST) | 0x12</td></tr>
<tr><td>Piso de Ruido RF (Ambiente)</td><td class="mono" id="vnoise">-- dBm</td></tr>
<tr><td>Ultimo Paquete Recibido</td><td class="mono" id="vlast">RSSI: -- dBm | SNR: -- dB</td></tr>
<tr><td>Pantalla OLED Local</td><td class="mono" id="voled">Modo 0 (Estado)</td></tr>
</table>
</div></div>
</div>

<div class="card"><div class="card-head">Balance de Enlace y Parametros de Operacion LoRa (SX1278)</div><div class="card-body" style="padding:0" id="rfBoxMain"></div></div>

<div class="row2">
<div class="card"><div class="card-head">Nivel de Senal Recibida por Nodo (RSSI) frente a Piso de Ruido (dBm)</div><div class="card-body" style="padding:0">
<div class="chart-wrap">
<div class="chart-hdr"><span id="ch1_val">LoRa RSSI: <b>-- dBm</b></span>
<div class="chart-legend" id="legRfMain">
<span><i style="background:#005073"></i>LoRa RSSI</span>
<span><i style="background:#64748b"></i>Piso de Ruido</span>
<span><i style="background:#15803d"></i>WiFi STA</span>
</div></div>
<canvas id="cvRfMain" class="rt-chart"></canvas>
</div>
</div></div>

<div class="card"><div class="card-head">Calidad de Demodulacion por Nodo — Relacion Senal a Ruido (SNR en dB)</div><div class="card-body" style="padding:0">
<div class="chart-wrap">
<div class="chart-hdr"><span id="ch2_val">SNR: <b>-- dB</b></span>
<div class="chart-legend" id="legSnrMain">
<span><i style="background:#005073"></i>SNR Medido</span>
<span><i style="background:#b91c1c"></i>Umbral Minimo SF</span>
</div></div>
<canvas id="cvSnrMain" class="rt-chart"></canvas>
</div>
</div></div>
</div>
</div>

<div id="red" class="page">
<div class="card"><div class="card-head">Estado de Interfaz Inalambrica (wlan0)</div><div class="card-body" style="padding:0">
<table class="tbl">
<tr><td style="width:40%">Modo de Operacion</td><td class="mono" id="rm">STA</td></tr>
<tr><td>Estado del Enlace</td><td class="mono" id="rs">--</td></tr>
<tr><td>SSID Asociado</td><td class="mono" id="rssid">--</td></tr>
<tr><td>Canal / Nivel de Senal (RSSI)</td><td class="mono" id="rr">--</td></tr>
<tr><td>Direccion IPv4</td><td class="mono" id="ri">--</td></tr>
<tr><td>Puerta de Enlace Predeterminada</td><td class="mono" id="rgw">--</td></tr>
<tr><td>Servidor DNS Primario</td><td class="mono" id="rdns">--</td></tr>
<tr><td>Direccion MAC (Hardware)</td><td class="mono" id="rmac">--</td></tr>
</table>
</div></div>
<div class="card"><div class="card-head">Estacion (STA) - Configuracion de Cliente WiFi</div><div class="card-body">
<div class="row2">
<div class="fg"><label>SSID de la Red</label><input id="cws" placeholder="Nombre de red WiFi"><div class="help">Red 2.4 GHz a la que se conecta el concentrador</div></div>
<div class="fg"><label>Clave de Acceso (WPA2-PSK)</label><input id="cwp" type="password" placeholder="Dejar vacio para conservar actual"></div>
</div>
<div class="actions"><button class="btn btn-primary" onclick="saveWifi()">Guardar Configuracion WiFi</button></div>
</div></div>
<div class="card"><div class="card-head">Punto de Acceso de Administracion Local (ap0) — Estado y Configuracion</div><div class="card-body">
<table class="tbl" style="margin-bottom:14px">
<tr><td style="width:40%">SSID Activo del AP</td><td class="mono" id="ap_st_ssid">IoT-Gateway</td></tr>
<tr><td>Direccion IP del Portal Local</td><td class="mono">192.168.4.1 (DNS: gateway.lora)</td></tr>
<tr><td>Canal / Clientes Conectados</td><td class="mono" id="ap_st_cli">Canal 1 / 0 clientes</td></tr>
</table>
<div class="row2">
<div class="fg"><label>SSID del Punto de Acceso (AP)</label><input id="caps" placeholder="IoT-Gateway" maxlength="31"><div class="help">Nombre de la red WiFi emitida por el Gateway en modo AP</div></div>
<div class="fg"><label>Clave WPA2 del AP</label><input id="capp" type="password" placeholder="Minimo 8 caracteres (vacio = no cambiar)"><div class="help">Por defecto: 12345678 (minimo 8 caracteres requeridos por WPA2)</div></div>
</div>
<div class="row2">
<div class="fg"><label>Canal RF 2.4 GHz (1 - 13)</label>
<select id="capc">
<option value="1">Canal 1 (2412 MHz - Recomendado)</option>
<option value="6">Canal 6 (2437 MHz - Estandar)</option>
<option value="11">Canal 11 (2462 MHz - Bajo solapamiento)</option>
<option value="3">Canal 3 (2422 MHz)</option>
<option value="9">Canal 9 (2452 MHz)</option>
</select></div>
<div class="fg"><label>Maximo de Clientes Simultaneos (1 - 8)</label>
<select id="capm">
<option value="1">1 cliente (Maxima seguridad)</option>
<option value="2">2 clientes</option>
<option value="4">4 clientes (Estandar)</option>
<option value="8">8 clientes (Maximo ESP32-S3)</option>
</select></div>
</div>
<div class="actions">
<button class="btn btn-primary" onclick="saveAp()">Guardar Configuracion AP</button>
<button class="btn btn-outline" onclick="runFix('ap_enter')">Activar Modo AP Ahora (192.168.4.1)</button>
<button class="btn btn-outline" onclick="doApExit()">Salir de Modo AP (Volver a STA)</button>
</div>
<div style="margin-top:10px;padding:8px 10px;background:#f8fafc;border:1px solid var(--line);font-size:11px;color:var(--muted)">Activacion por hardware: Doble pulsacion en boton fisico BOOT (GPIO 4) + 1 pulsacion de confirmacion. Para salir: mantener presionado 3 segundos.</div>
</div></div>
</div>

<div id="diag" class="page">
<div class="stats">
<div class="stat"><div class="val" id="dg_score">100%</div><div class="lbl">Indice Salud (SLA)</div></div>
<div class="stat"><div class="val" id="dg_state">OPTIMO</div><div class="lbl">Estado Operativo</div></div>
<div class="stat"><div class="val" id="dg_per">0.0%</div><div class="lbl">Tasa Error CRC (PER)</div></div>
<div class="stat"><div class="val" id="dg_margin">-- dB</div><div class="lbl">Margen Enlace RF</div></div>
<div class="stat"><div class="val" id="dg_heap_pct">--%</div><div class="lbl">Disponibilidad RAM</div></div>
<div class="stat"><div class="val" id="dg_anomalies">0</div><div class="lbl">Alertas Activas</div></div>
</div>

<div class="card"><div class="card-head">Detector de Errores de Subsistema y Auto-Correccion en Tiempo Real</div><div class="card-body" style="padding:0">
<table class="tbl">
<thead><tr><th style="width:22%">Subsistema Auditado</th><th style="width:12%">Estado</th><th style="width:24%">Metrica Actual vs Umbral Ideal</th><th style="width:24%">Diagnostico / Causa Detectada</th><th style="width:18%">Accion Correctiva Directa</th></tr></thead>
<tbody>
<tr>
<td class="mono" style="font-weight:700">1. Radio LoRa SX1278 (SPI)</td>
<td><span class="node-badge on" id="st_d_lora">OK</span></td>
<td class="mono" id="mt_d_lora">Reg 0x42 = 0x12 (Activo)</td>
<td id="msg_d_lora">Transceptor sincronizado en RX continuo</td>
<td><button class="btn btn-outline" style="padding:4px 8px;font-size:10px" onclick="runFix('lora_reset')">Reiniciar SX1278 (SPI)</button></td>
</tr>
<tr>
<td class="mono" style="font-weight:700">2. Integridad Tramas (CRC-8)</td>
<td><span class="node-badge on" id="st_d_crc">OK</span></td>
<td class="mono" id="mt_d_crc">PER: 0.0% (Ideal &lt; 2.0%)</td>
<td id="msg_d_crc">Sin colisiones ni corrupcion de paquetes</td>
<td><button class="btn btn-outline" style="padding:4px 8px;font-size:10px" onclick="runFix('clear_stats')">Resetear Contadores</button></td>
</tr>
<tr>
<td class="mono" style="font-weight:700">3. Espectro RF 433 MHz</td>
<td><span class="node-badge on" id="st_d_rf">OK</span></td>
<td class="mono" id="mt_d_rf">Ruido: -- dBm (Ideal &lt; -95)</td>
<td id="msg_d_rf">Canal ISM 433 MHz limpio de interferencias</td>
<td><button class="btn btn-outline" style="padding:4px 8px;font-size:10px" onclick="go('config')">Ajustar SF / BW / Freq</button></td>
</tr>
<tr>
<td class="mono" style="font-weight:700">4. Enlace Backhaul WiFi</td>
<td><span class="node-badge on" id="st_d_wifi">OK</span></td>
<td class="mono" id="mt_d_wifi">RSSI: -- dBm (Ideal &gt; -75)</td>
<td id="msg_d_wifi">Asociacion IPv4 y Gateway operativos</td>
<td><button class="btn btn-outline" style="padding:4px 8px;font-size:10px" onclick="runFix('wifi_reconnect')">Reconectar WiFi STA</button></td>
</tr>
<tr>
<td class="mono" style="font-weight:700">5. Sesion Broker MQTT</td>
<td><span class="node-badge on" id="st_d_mqtt">OK</span></td>
<td class="mono" id="mt_d_mqtt">TCP 1883 (KeepAlive 15s)</td>
<td id="msg_d_mqtt">Publicacion y suscripcion de comandos activa</td>
<td><button class="btn btn-outline" style="padding:4px 8px;font-size:10px" onclick="runFix('mqtt_reconnect')">Forzar Conexion MQTT</button></td>
</tr>
<tr>
<td class="mono" style="font-weight:700">6. Nodos Remotos y Energia</td>
<td><span class="node-badge on" id="st_d_nodes">OK</span></td>
<td class="mono" id="mt_d_nodes">0 nodos (Timeout &lt; 90s)</td>
<td id="msg_d_nodes">Esperando tramas periodicas de nodos</td>
<td><button class="btn btn-primary" style="padding:4px 8px;font-size:10px" onclick="runFix('poll_all')">Sondear Todos (POLL)</button></td>
</tr>
</tbody>
</table>
<div id="fixStatus" style="padding:8px 12px;background:#f8fafc;border-top:1px solid var(--line);font-size:11px;font-family:'SF Mono',Consolas,monospace;color:var(--muted)">Auditor automatico activo (muestreo cada 2 segundos).</div>
</div></div>

<div class="row2">
<div class="card"><div class="card-head">Limites Fisicos y Cotas de Capacidad del Gateway</div><div class="card-body" style="padding:0">
<table class="tbl">
<thead><tr><th>Recurso / Parametro</th><th>Uso Actual</th><th>Limite Maximo Hardware</th><th>Estado</th></tr></thead>
<tbody>
<tr>
<td>Tabla de Nodos en RAM</td>
<td class="mono" id="lim_nodes">0 / 10 nodos</td>
<td class="mono">MAX_STORED_NODES = 10</td>
<td><span class="node-badge on" id="lim_nodes_st">0%</span></td>
</tr>
<tr>
<td>Lista Control Acceso (ACL NVS)</td>
<td class="mono" id="lim_acl">0 / 16 IDs</td>
<td class="mono">MAX_ALLOWED_NODES = 16</td>
<td><span class="node-badge on" id="lim_acl_st">0%</span></td>
</tr>
<tr>
<td>Memoria SRAM Libre (Free Heap)</td>
<td class="mono" id="lim_heap">-- KB</td>
<td class="mono">Minimo critico: 40 KB</td>
<td><span class="node-badge on" id="lim_heap_st">OK</span></td>
</tr>
<tr>
<td>Clientes WiFi en Modo AP</td>
<td class="mono" id="lim_ap">0 / 4 clientes</td>
<td class="mono">Max configurable: 8</td>
<td><span class="node-badge on">OK</span></td>
</tr>
<tr>
<td>FIFO Transceptor SX1278 (Payload)</td>
<td class="mono">~64 B / trama</td>
<td class="mono">LORA_MAX_PAYLOAD = 255 B</td>
<td><span class="node-badge on">25%</span></td>
</tr>
<tr>
<td>Buffer Trama JSON MQTT</td>
<td class="mono">~580 B / pub</td>
<td class="mono">MQTT_BUFFER_SIZE = 1024 B</td>
<td><span class="node-badge on">57%</span></td>
</tr>
<tr>
<td>Rango Frecuencia / Potencia SX1278</td>
<td class="mono" id="lim_rf">433 MHz / 17 dBm</td>
<td class="mono">410-525 MHz / 2-20 dBm</td>
<td><span class="node-badge on">NOMINAL</span></td>
</tr>
</tbody>
</table>
</div></div>

<div class="card"><div class="card-head">Criterios de Operacion Perfecta (Guia de Ingenieria SLA)</div><div class="card-body" style="padding:0">
<table class="tbl">
<thead><tr><th>Indicador</th><th>Rango Perfecto (SLA 100%)</th><th>Alerta Preventiva</th><th>Fallo Critico</th></tr></thead>
<tbody>
<tr><td><b>LoRa RSSI</b></td><td class="mono">&gt; -95 dBm</td><td class="mono">-95 a -112 dBm</td><td class="mono">&lt; -115 dBm</td></tr>
<tr><td><b>LoRa SNR</b></td><td class="mono">&gt; +3.0 dB</td><td class="mono">-5.0 a +3.0 dB</td><td class="mono">&lt; Umbral SF</td></tr>
<tr><td><b>Piso de Ruido RF</b></td><td class="mono">&lt; -105 dBm</td><td class="mono">-105 a -92 dBm</td><td class="mono">&gt; -90 dBm (Ruido)</td></tr>
<tr><td><b>Tasa Error CRC (PER)</b></td><td class="mono">0.0% - 1.5%</td><td class="mono">1.5% - 8.0%</td><td class="mono">&gt; 8.0% (Colision)</td></tr>
<tr><td><b>Senal WiFi STA</b></td><td class="mono">&gt; -68 dBm</td><td class="mono">-68 a -80 dBm</td><td class="mono">&lt; -82 dBm</td></tr>
<tr><td><b>Bateria Nodos 18650</b></td><td class="mono">3.65V - 4.20V (&gt;35%)</td><td class="mono">3.45V - 3.65V</td><td class="mono">&lt; 3.40V (&lt;15%)</td></tr>
<tr><td><b>Memoria Libre (Heap)</b></td><td class="mono">&gt; 120 KB</td><td class="mono">50 KB - 120 KB</td><td class="mono">&lt; 40 KB (Fragment.)</td></tr>
</tbody>
</table>
</div></div>
</div>
</div>

<div id="lora" class="page">
<div class="card"><div class="card-head">Telemetria Fisica del Transceptor Radio LoRa (SX1278 - lora0)</div><div class="card-body" style="padding:0">
<div class="stats" style="margin-bottom:0;border:none">
<div class="stat"><div class="val" id="lf">433 MHz</div><div class="lbl">Frecuencia Portadora</div></div>
<div class="stat"><div class="val" id="ls">--</div><div class="lbl">Estado Transceptor</div></div>
<div class="stat"><div class="val" id="lphy">SF7 / 125k</div><div class="lbl">Modulacion CSS</div></div>
<div class="stat"><div class="val" id="ltxp">17 dBm</div><div class="lbl">Potencia TX / CR 4/5</div></div>
<div class="stat"><div class="val" id="lnoise">-- dBm</div><div class="lbl">Piso de Ruido RF</div></div>
<div class="stat"><div class="val" id="llast">-- / --</div><div class="lbl">Ultimo RSSI / SNR</div></div>
</div>
</div></div>

<div class="card"><div class="card-head">Balance de Enlace y Parametros de Operacion LoRa (SX1278)</div><div class="card-body" style="padding:0" id="rfBoxLora"></div></div>

<div class="row2">
<div class="card"><div class="card-head">Nivel de Recepcion RF por Nodo (RSSI vs Piso de Ruido vs Sensibilidad RX)</div><div class="card-body" style="padding:0">
<div class="chart-wrap">
<div class="chart-hdr"><span id="ch3_val">Margen de Enlace: <b>-- dB</b></span>
<div class="chart-legend" id="legLoraRf">
<span><i style="background:#005073"></i>RSSI Paquete</span>
<span><i style="background:#64748b"></i>Piso de Ruido</span>
<span><i style="background:#b91c1c"></i>Sensibilidad RX</span>
</div></div>
<canvas id="cvLoraRf" class="rt-chart"></canvas>
</div>
</div></div>

<div class="card"><div class="card-head">Evolucion de Sensores por Nodo Activo</div><div class="card-body" style="padding:0">
<div class="chart-wrap">
<div class="chart-hdr"><span id="ch4_val">Esperando lecturas de nodos...</span>
<div class="chart-legend" id="legNodeTel">
<span><i style="background:#15803d"></i>Bateria (%)</span>
<span><i style="background:#005073"></i>Ultrasonido (cm)</span>
<span><i style="background:#b45309"></i>Laser ToF (cm)</span>
</div></div>
<canvas id="cvNodeTel" class="rt-chart"></canvas>
</div>
</div></div>
</div>

<div class="card"><div class="card-head">Consola de Comandos Downlink LoRa (Transmision Directa a Nodos)</div><div class="card-body">
<div class="row3">
<div class="fg" style="margin-bottom:0"><label>ID del Nodo Destino</label><input id="cmdNodeId" placeholder="Ej: N4" value="N4"></div>
<div class="fg" style="margin-bottom:0"><label>Comando de Control</label>
<select id="cmdType" onchange="toggleCmdVal()">
<option value="ping">PING (Verificar enlace RF)</option>
<option value="request">POLL / REQUEST (Forzar lectura inmediata)</option>
<option value="reboot">REBOOT (Reiniciar MCU del nodo)</option>
<option value="interval">INTERVAL (Cambiar periodo de muestreo ms)</option>
</select>
</div>
<div class="fg" style="margin-bottom:0"><label>Parametro / Accion</label>
<div style="display:flex;gap:8px">
<input id="cmdVal" type="number" placeholder="30000 (ms)" value="30000" style="display:none;flex:1">
<button class="btn btn-primary" style="flex:1;justify-content:center" onclick="sendDownlinkForm()">Transmitir Downlink LoRa</button>
</div>
</div>
</div>
<div id="cmdStatus" style="margin-top:8px;font-size:11px;font-family:'SF Mono',Consolas,monospace;color:var(--muted)">Listo para transmitir en 433 MHz (trama protegida con CRC-8).</div>
</div></div>

<div class="card"><div class="card-head" style="justify-content:space-between">
<div>Inventario y Telemetria de Nodos Registrados (<span id="ln">0</span> activos)</div>
<button class="btn btn-outline" style="padding:4px 10px;font-size:11px" onclick="exportTelemetryCsv()">Exportar Telemetria CSV</button>
</div><div class="card-body">
<div style="margin-bottom:12px"><input id="nodeSearch" placeholder="Filtrar inventario por ID de nodo (ej: N4)..." oninput="filterNodes()" style="width:100%;padding:8px 10px;border:none;background:#f1f5f9;font-size:12px;font-family:inherit"></div>
<div id="ncl"><div class="empty">Esperando recepcion de tramas LoRa...</div></div>
</div></div>
</div>

<div id="nodos" class="page">
<div class="row2">
<div class="card"><div class="card-head">Provisionamiento y Alta Rapida de Nodos LoRa</div><div class="card-body">
<p style="font-size:12px;color:var(--muted);margin-bottom:12px;line-height:1.5">Cualquier nodo que transmita con el perfil RF del concentrador (<b>433 MHz · SF7 · BW 125 kHz · CR 4/5 · Sync 0x12 · CRC-8</b>) es descubierto automaticamente. Registre su ID aqui para autorizar su publicacion en MQTT o interrogarlo inmediatamente por radio.</p>
<div class="fg"><label>Identificador del Nuevo Nodo (1 a 15 caracteres)</label>
<div style="display:flex;gap:8px;flex-wrap:wrap">
<input id="newNid" placeholder="Ej: N1, N4, NODO_SUR..." style="flex:1;min-width:160px">
<button class="btn btn-primary" onclick="addNode(false)">Autorizar en ACL</button>
<button class="btn btn-outline" onclick="addNode(true)">Autorizar y Sondear (POLL)</button>
</div>
</div>
<div id="wlStatus" style="font-size:11px;font-family:'SF Mono',Consolas,monospace;color:var(--muted)">Capacidad ACL: hasta 16 IDs en NVS · Descubrimiento RF activo (hasta 10 nodos simultaneos en RAM).</div>
</div></div>

<div class="card"><div class="card-head">Perfil de Compatibilidad para Nuevos Nodos</div><div class="card-body" style="padding:8px 18px">
<div class="kv"><span class="k">Modo de Operacion ACL</span><span class="v" id="aclPolicyLbl">PERMIT ALL (Plug &amp; Play)</span></div>
<div class="kv"><span class="k">Parametros Radio (SX1278)</span><span class="v mono" id="aclRfLbl">433 MHz / SF7 / BW 125 kHz</span></div>
<div class="kv"><span class="k">Trama de Telemetria</span><span class="v mono">ID,SEQ,BAT,AIR,ULT,TOF,OBS*CRC8</span></div>
<div class="kv"><span class="k">Comandos Remotos Soportados</span><span class="v">Ping · Poll · Intervalo · Reboot</span></div>
</div></div>
</div>

<div class="card"><div class="card-head">Auto-Descubrimiento en Radiofrecuencia (Nodos Detectados en 433 MHz)</div><div class="card-body">
<div id="discBox"><div class="empty" style="padding:18px">Escuchando espectro 433 MHz... Encienda un nodo para detectarlo automaticamente.</div></div>
</div></div>

<div class="card"><div class="card-head">Lista de Control de Acceso (ACL / Whitelist MQTT)</div><div class="card-body">
<p style="font-size:12px;color:var(--muted);margin-bottom:14px">Los nodos incluidos en la tabla ACL tienen permiso explicito para publicar en el broker MQTT. Si la tabla esta vacia, el concentrador opera en modo <b>Plug &amp; Play (PERMIT ALL)</b> y publica cualquier nodo valido detectado.</p>
<table class="tbl"><thead><tr><th>ID del Nodo</th><th>Politica MQTT</th><th>Estado de Enlace RF</th><th>Administracion Directa</th></tr></thead><tbody id="wlt"></tbody></table>
<div id="wlempty" class="empty" style="padding:20px">Tabla ACL vacia — Modo Plug &amp; Play activo (todos los nodos detectados publican en MQTT)</div>
</div></div>
</div>

<div id="config" class="page">
<div class="card"><div class="card-head">Parametros de Enlace con Broker MQTT</div><div class="card-body">
<div class="row2">
<div class="fg"><label>Direccion del Servidor (IPv4 / FQDN)</label><input id="cms" placeholder="192.168.1.100"><div class="help">Host del broker MQTT (Mosquitto / EMQX)</div></div>
<div class="fg"><label>Puerto TCP</label><input id="cmp" type="number" placeholder="1883"></div>
</div>
<div class="row2">
<div class="fg"><label>Usuario MQTT</label><input id="cmu" placeholder="Usuario de autenticacion"></div>
<div class="fg"><label>Contrasena MQTT</label><input id="cmw" type="password" placeholder="Dejar vacio para conservar actual"></div>
</div>
<div class="fg"><label>Identificador del Concentrador (Gateway ID)</label><input id="cmg" placeholder="gateway_01"><div class="help">Prefijo de jerarquia MQTT: <span class="mono">gateway_id/node_id/telemetry</span></div></div>
<div class="actions"><button class="btn btn-primary" onclick="saveMqtt()">Guardar Parametros MQTT</button></div>
</div></div>
<div class="card"><div class="card-head">Parametros Fisicos del Transceptor Radio LoRa (SX1278 PHY)</div><div class="card-body">
<p style="font-size:12px;color:var(--muted);margin-bottom:12px">El transceptor Semtech SX1278 permite configurar todos los parametros de modulacion Chirp Spread Spectrum (CSS) en caliente via SPI. <b>Importante:</b> Frecuencia, SF, BW y SyncWord deben coincidir entre el Gateway y los Nodos para demodular las tramas.</p>
<div class="row3">
<div class="fg"><label>Frecuencia Portadora (MHz)</label><input id="clf" type="number" min="410" max="525" placeholder="433" oninput="calcRf()"><div class="help">Rango SX1278 LF: 410 - 525 MHz (ISM: 433 MHz)</div></div>
<div class="fg"><label>Spreading Factor (SF)</label>
<select id="clsf" onchange="calcRf()">
<option value="7">SF7 (Alta velocidad / Menor tiempo aire)</option>
<option value="8">SF8 (Balanceado +2.5 dB)</option>
<option value="9">SF9 (Alcance medio +5.0 dB)</option>
<option value="10">SF10 (Largo alcance +7.5 dB)</option>
<option value="11">SF11 (Ultra alcance +10.0 dB)</option>
<option value="12">SF12 (Maxima cobertura +12.5 dB)</option>
</select>
<div class="help">Mayor SF aumenta alcance pero incrementa el Time-on-Air</div></div>
<div class="fg"><label>Ancho de Banda (Bandwidth)</label>
<select id="clbw" onchange="calcRf()">
<option value="62">62.5 kHz (Mayor sensibilidad)</option>
<option value="125">125 kHz (Estandar Industrial LoRa)</option>
<option value="250">250 kHz (Doble tasa de bits)</option>
<option value="500">500 kHz (Maxima velocidad)</option>
</select>
<div class="help">Ancho del canal RF en el espectro</div></div>
</div>
<div class="row3">
<div class="fg"><label>Tasa de Codificacion FEC (Coding Rate)</label>
<select id="clcr" onchange="calcRf()">
<option value="5">4/5 (Sobrecarga FEC 25% - Estandar)</option>
<option value="6">4/6 (Sobrecarga FEC 50%)</option>
<option value="7">4/7 (Sobrecarga FEC 75%)</option>
<option value="8">4/8 (Maxima inmunidad a interferencias 100%)</option>
</select>
<div class="help">Correccion de errores hacia adelante (FEC)</div></div>
<div class="fg"><label>Potencia de Transmision TX (PA_BOOST)</label>
<select id="cltxp" onchange="calcRf()">
<option value="2">2 dBm (1.6 mW - Pruebas de laboratorio)</option>
<option value="7">7 dBm (5.0 mW - Corto alcance)</option>
<option value="10">10 dBm (10 mW - Interior)</option>
<option value="14">14 dBm (25 mW - Estandar ISM)</option>
<option value="17">17 dBm (50 mW - Alta potencia continua)</option>
<option value="20">20 dBm (100 mW - Maximo pico PA_BOOST)</option>
</select>
<div class="help">Potencia de salida del amplificador RF</div></div>
<div class="fg"><label>Palabra de Sincronizacion (SyncWord)</label>
<select id="clsync" onchange="calcRf()">
<option value="18">0x12 (Red Privada LoRa - Por defecto)</option>
<option value="52">0x34 (Red Publica LoRaWAN)</option>
</select>
<div class="help">Aisla tramas de otras redes LoRa en la misma frecuencia</div></div>
</div>
<div class="stats" style="margin-top:6px;margin-bottom:12px">
<div class="stat"><div class="val" id="rf_sens">-123.0 dBm</div><div class="lbl">Sensibilidad RX</div></div>
<div class="stat"><div class="val" id="rf_lb">140.0 dB</div><div class="lbl">Link Budget Max</div></div>
<div class="stat"><div class="val" id="rf_snmin">-7.5 dB</div><div class="lbl">Umbral SNR Demod</div></div>
<div class="stat"><div class="val" id="rf_br">5469 bps</div><div class="lbl">Tasa de Bits Nominal</div></div>
<div class="stat"><div class="val" id="rf_toa">71.9 ms</div><div class="lbl">Time-on-Air (32B)</div></div>
<div class="stat"><div class="val" id="rf_hot">EN CALIENTE</div><div class="lbl">Modo de Aplicacion</div></div>
</div>
<div class="actions"><button class="btn btn-primary" onclick="saveLora()">Aplicar Parametros PHY al SX1278 (Sin Reiniciar)</button></div>
</div></div>

<div class="card"><div class="card-head">Seguridad AAA de Consola Web (Credenciales de Operador)</div><div class="card-body">
<div class="row2">
<div class="fg"><label>Usuario Administrador (PRIV-15)</label><input id="cadu" placeholder="Luis" maxlength="30"><div class="help">Usuario requerido para acceso HTTP y API REST</div></div>
<div class="fg"><label>Nueva Contrasena AAA</label><input id="cadp" type="password" placeholder="Dejar vacio para conservar actual (130798UNSA)"><div class="help">Protege la consola web y la actualizacion inalambrica OTA</div></div>
</div>
<div class="actions"><button class="btn btn-primary" onclick="saveAdmin()">Actualizar Credenciales AAA</button></div>
</div></div>
</div>

<div id="tools" class="page">
<div class="card"><div class="card-head">Actualizacion de Firmware Inalambrica (OTA)</div><div class="card-body">
<p style="font-size:12px;color:var(--muted);margin-bottom:12px">Seleccione una imagen binaria compilada (<b>.bin</b>) para actualizar la particion de aplicacion del ESP32-S3 a traves de HTTP.</p>
<div class="fg">
<label>Imagen de Firmware (.bin)</label>
<input id="otaFile" type="file" accept=".bin" style="padding:6px">
</div>
<div id="otaProgWrap" style="display:none;margin:12px 0">
<div style="display:flex;justify-content:space-between;font-size:11px;font-weight:700;margin-bottom:4px;font-family:Consolas,monospace"><span id="otaStatus">Subiendo imagen...</span><span id="otaPct">0%</span></div>
<div style="background:#e2e8f0;height:12px;overflow:hidden;border:none"><div id="otaBar" style="height:100%;width:0%;background:var(--cisco);transition:width .2s"></div></div>
</div>
<div class="actions">
<button class="btn btn-primary" id="btnOta" onclick="uploadOTA()">Cargar y Grabar Firmware</button>
</div>
</div></div>

<div class="row2">
<div class="card"><div class="card-head">Control de Pantalla OLED Local (SSD1306)</div><div class="card-body">
<p style="font-size:12px;color:var(--muted);margin-bottom:12px">Cambie remotamente la vista activa en el display fisico del concentrador:</p>
<div class="actions" style="margin-top:0">
<button class="btn btn-outline" onclick="setOled(0)">Vista 0: Estado Enlaces</button>
<button class="btn btn-outline" onclick="setOled(1)">Vista 1: Telemetria Nodo</button>
<button class="btn btn-outline" onclick="setOled(2)">Vista 2: Diagnostico RF</button>
</div>
</div></div>

<div class="card"><div class="card-head">Operaciones de Sistema</div><div class="card-body">
<p style="font-size:12px;color:var(--muted);margin-bottom:12px">Acciones administrativas sobre el controlador y almacenamiento NVS:</p>
<div class="actions" style="margin-top:0">
<button class="btn btn-primary" onclick="doReboot()">Reiniciar Concentrador</button>
<button class="btn btn-danger" onclick="doReset()">Restaurar NVS de Fabrica</button>
<button class="btn btn-outline" onclick="doApExit()">Cerrar Modo AP</button>
</div>
</div></div>
</div>

<div class="card"><div class="card-head">Especificaciones del Sistema y Firmware</div><div class="card-body" style="padding:0">
<table class="tbl"><tr><td style="width:40%">Revision de Firmware</td><td class="mono">v2.1-INDUSTRIAL (OTA + RF Console)</td></tr>
<tr><td>Arquitectura MCU</td><td class="mono">Espressif ESP32-S3 Dual-Core Xtensa LX7</td></tr>
<tr><td>Memoria Heap Libre</td><td class="mono" id="th">--</td></tr>
<tr><td>Tiempo de Actividad Continua</td><td class="mono" id="tu">--</td></tr>
<tr><td>Transceptor de Radio</td><td class="mono" id="tf">Semtech SX1278 @ 433 MHz</td></tr></table>
</div></div>
</div>

</div>
</div>

<script>
var $=id=>document.getElementById(id);

function toast(msg, type, duration){
  type = type || 'info';
  duration = duration || 3200;
  var c = $('toastContainer');
  if(!c) return;
  var t = document.createElement('div');
  t.className = 'toast ' + type;
  t.innerHTML = '<span class="toast-msg">' + msg + '</span>';
  t.onclick = function(){ t.remove(); };
  c.appendChild(t);
  setTimeout(function(){
    t.style.opacity = '0';
    t.style.transform = 'translateY(-10px)';
    setTimeout(function(){ t.remove(); }, 220);
  }, duration);
}

var confirmCallback = null;
function showConfirm(title, msg, okText, okClass, onOk){
  $('confirmTitle').textContent = title || 'Confirmacion';
  $('confirmMsg').textContent = msg || '¿Desea continuar?';
  var b = $('btnConfirmOk');
  b.textContent = okText || 'Aceptar';
  b.className = 'btn ' + (okClass || 'btn-primary');
  confirmCallback = onOk;
  $('confirmModal').classList.remove('hide');
}
function closeConfirm(confirmed){
  $('confirmModal').classList.add('hide');
  if(confirmed && typeof confirmCallback === 'function'){
    confirmCallback();
  }
  confirmCallback = null;
}

function copyTxt(txt, label){
  if(!txt || txt === '--') return;
  if(navigator.clipboard){
    navigator.clipboard.writeText(txt).then(function(){
      toast((label ? label : 'Texto') + ' copiado al portapapeles', 'info', 2000);
    });
  }
}

// Atajos de teclado: Alt + 1 a 7 para navegacion instantanea
window.addEventListener('keydown', function(e){
  if(e.key === 'Escape'){
    if(!$('confirmModal').classList.contains('hide')) closeConfirm(false);
  }
  if((e.altKey || e.metaKey) && e.key >= '1' && e.key <= '7'){
    var pages = ['panel','diag','red','lora','nodos','config','tools'];
    var idx = parseInt(e.key) - 1;
    if(pages[idx]){
      e.preventDefault();
      go(pages[idx]);
    }
  }
});

var authToken=localStorage.getItem('gw_token')||sessionStorage.getItem('gw_token')||'';
var authUser=localStorage.getItem('gw_user')||sessionStorage.getItem('gw_user')||'Luis';
if($('loginUser')&&authUser)$('loginUser').value=authUser;
var _fetch=window.fetch.bind(window);
window.fetch=function(url,opts){
opts=opts||{};
opts.headers=opts.headers||{};
if(authToken){
opts.headers['X-Auth-Token']=authToken;
var sep=url.indexOf('?')>=0?'&':'?';
url=url+sep+'token='+encodeURIComponent(authToken);
}
return _fetch(url,opts).then(function(r){
if(r.status===401&&String(url).indexOf('/api/login')<0){
authToken='';localStorage.removeItem('gw_token');sessionStorage.removeItem('gw_token');
if($('authOverlay'))$('authOverlay').classList.remove('hide');
}
return r;
});
};
async function doLogin(){
var u=$('loginUser').value.trim(),p=$('loginPass').value;
var err=$('authErr');err.style.display='none';
if(!u||!p){err.textContent='Ingrese ID de operador y contrasena AAA';err.style.display='block';return}
$('btnLogin').disabled=true;
try{
var r=await _fetch('/api/login',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({user:u,pass:p})});
var d=await r.json();
$('btnLogin').disabled=false;
if(r.ok&&d.ok&&d.token){
authToken=d.token;authUser=d.user||u;
localStorage.setItem('gw_token',authToken);
localStorage.setItem('gw_user',authUser);
sessionStorage.setItem('gw_token',authToken);
sessionStorage.setItem('gw_user',authUser);
if($('top_user'))$('top_user').textContent=authUser;
$('loginPass').value='';
$('authOverlay').classList.add('hide');
poll();loadCfg();loadWL();
}else{
err.textContent=d.error||'Acceso denegado por subsistema AAA';
err.style.display='block';
}
}catch(e){
$('btnLogin').disabled=false;
err.textContent='Error de comunicacion con el concentrador';
err.style.display='block';
}
}
function doLogout(){
fetch('/api/logout',{method:'POST'}).catch(function(){});
authToken='';localStorage.removeItem('gw_token');sessionStorage.removeItem('gw_token');
$('authOverlay').classList.remove('hide');
$('loginPass').value='';
}
async function saveAdmin(){
var u=$('cadu').value.trim(),p=$('cadp').value;
if(!u){alert('El usuario administrador no puede estar vacio');return}
if(p.length>0&&p.length<6){alert('La nueva contrasena AAA debe tener al menos 6 caracteres');return}
var c={admin_user:u,admin_pass:p};
try{
var r=await fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(c)});
if(r.ok){
authUser=u;localStorage.setItem('gw_user',u);sessionStorage.setItem('gw_user',u);
if($('top_user'))$('top_user').textContent=u;
$('cadp').value='';
alert('Credenciales AAA actualizadas en NVS.');
}else alert('Error al actualizar credenciales AAA');
}catch(e){alert('Error de red')}
}
var T={panel:'Resumen del Sistema',diag:'Diagnostico y Limites',red:'Interfaces de Red',lora:'Radio LoRa / Nodos',nodos:'Control de Acceso (ACL)',config:'Parametros MQTT / RF',tools:'Mantenimiento y OTA'};
function go(p,skipHash){
if(!p)p='panel';if(p==='nodosp')p='nodos';
if(!$(p))p='panel';
document.querySelectorAll('.page').forEach(function(x){x.classList.remove('on');});
document.querySelectorAll('#nv a').forEach(function(x){x.classList.remove('on');});
var target=$(p);if(target)target.classList.add('on');
var navLink=document.querySelector('#nv a[data-p="'+p+'"]');if(navLink)navLink.classList.add('on');
$('pt').textContent=T[p]||p;
$('sidebar').classList.remove('open');
localStorage.setItem('gw_tab',p);
if(!skipHash&&window.location.hash!=='#'+p){try{history.replaceState(null,'','#'+p);}catch(e){}}
requestAnimationFrame(function(){drawAllCharts();});
}
window.addEventListener('hashchange',function(){var h=window.location.hash?window.location.hash.substring(1):'';if(h)go(h,true);});
function fmt(s){if(s<60)return s+'s';if(s<3600)return Math.floor(s/60)+'m '+s%60+'s';return Math.floor(s/3600)+'h '+Math.floor((s%3600)/60)+'m'}
function toggleCmdVal(){$('cmdVal').style.display=$('cmdType').value==='interval'?'block':'none'}

var MAX_PTS=45;
var hist={rssi:[],noise:[],wifi:[],snr:[],sens:[],bat:[],ultra:[],tof:[]};
function pushH(arr,v){arr.push(v);if(arr.length>MAX_PTS)arr.shift()}

function drawPlot(cid,yMin,yMax,unit,series){
var cv=$(cid);if(!cv||!cv.offsetWidth)return;
var dpr=window.devicePixelRatio||1;
var w=cv.clientWidth,h=cv.clientHeight||190;
if(cv.width!==w*dpr||cv.height!==h*dpr){cv.width=w*dpr;cv.height=h*dpr}
var ctx=cv.getContext('2d');
ctx.save();ctx.scale(dpr,dpr);
ctx.fillStyle='#ffffff';ctx.fillRect(0,0,w,h);
var padL=56,padR=20,padT=16,padB=28;
var pw=w-padL-padR,ph=h-padT-padB;
ctx.fillStyle='#fafbfc';ctx.fillRect(padL,padT,pw,ph);
ctx.strokeStyle='#f1f5f9';ctx.lineWidth=1;
ctx.fillStyle='#64748b';ctx.font='10.5px Consolas,monospace';ctx.textAlign='right';
for(var i=0;i<=4;i++){
var y=Math.round(padT+(ph*i/4))+0.5;
var val=yMax-((yMax-yMin)*i/4);
ctx.beginPath();ctx.moveTo(padL,y);ctx.lineTo(w-padR,y);ctx.stroke();
ctx.fillText(val.toFixed(0)+(unit?' '+unit:''),padL-8,y+3.5);
}

ctx.textAlign='center';ctx.font='10.5px Segoe UI,sans-serif';
var tLabels=['-90 s','-60 s','-30 s','Ahora'];
for(var j=0;j<tLabels.length;j++){
var x=Math.round(padL+(pw*j/(tLabels.length-1)))+0.5;
ctx.beginPath();ctx.moveTo(x,padT);ctx.lineTo(x,padT+ph);ctx.stroke();
ctx.fillText(tLabels[j],x,padT+ph+17);
}

ctx.strokeStyle='#e2e8f0';ctx.strokeRect(padL+0.5,padT+0.5,pw-1,ph-1);

series.forEach(function(s){
var d=s.data;if(!d||!d.length)return;
ctx.strokeStyle=s.color;ctx.lineWidth=s.dash?1.3:2;
if(s.dash)ctx.setLineDash([5,4]);else ctx.setLineDash([]);
ctx.beginPath();
var lastX=padL,lastY=padT+ph;
for(var k=0;k<d.length;k++){
var px=d.length===1?(padL+pw):(padL+(pw*(k/(MAX_PTS-1))));
var v=Math.max(yMin,Math.min(yMax,d[k]));
var py=padT+ph-((v-yMin)/(yMax-yMin))*ph;
if(k===0)ctx.moveTo(px,py);else ctx.lineTo(px,py);
lastX=px;lastY=py;
}
ctx.stroke();
ctx.setLineDash([]);
if(s.fill&&d.length>1){
ctx.lineTo(lastX,padT+ph);
ctx.lineTo(padL,padT+ph);ctx.closePath();
ctx.fillStyle=s.fill;ctx.fill();
}
if(!s.dash&&d.length>0){
ctx.fillStyle=s.color;
ctx.beginPath();ctx.arc(lastX,lastY,3.2,0,Math.PI*2);ctx.fill();
}
});
ctx.restore();
}

var loraState={freq:433,sf:7,bw:125,cr:5,txp:17,sync:0x12,rssi:-68,snr:8.5,noise:-112,rx:0,tx:0,err:0,alive:true,nodes:0};
var NODE_PALETTE=['#005073','#15803d','#b45309','#6d28d9','#0284c7','#b91c1c','#0f766e','#c026d3'];
var nodeHist={},nodeOrder=[],selNodeFilter='ALL';

function getNodeHist(id){
if(!nodeHist[id]){
var cIdx=nodeOrder.length%NODE_PALETTE.length;
nodeOrder.push(id);
nodeHist[id]={id:id,color:NODE_PALETTE[cIdx],rssi:[],snr:[],bat:[],ultra:[],tof:[],last:null};
}
return nodeHist[id];
}
function setNodeFilter(nid){
selNodeFilter=nid;
drawAllCharts();
}

function renderRfBox(cid){
var el=$(cid);if(!el)return;
var st=loraState;
var bwHz=st.bw===62?62500:(st.bw*1000);
var snrLim={7:-7.5,8:-10.0,9:-12.5,10:-15.0,11:-17.5,12:-20.0}[st.sf]||-7.5;
var sens=-174+10*Math.log10(bwHz)+6.0+snrLim;
var lb=st.txp-sens;
var rb=st.sf*(bwHz/Math.pow(2,st.sf))*(4.0/st.cr);
var tsym=(Math.pow(2,st.sf)/bwHz)*1000.0;
var de=(tsym>=16.0)?1:0;
var nPld=8+Math.max(Math.ceil((8*32-4*st.sf+44)/(4*(st.sf-2*de)))*st.cr,0);
var toa=(8+4.25+nPld)*tsym;

var focusNode=null;
if(selNodeFilter!=='ALL'&&nodeHist[selNodeFilter]&&nodeHist[selNodeFilter].last){
focusNode=nodeHist[selNodeFilter].last;
}
var rssiCur=focusNode?focusNode.rssi:(st.rx>0?st.rssi:st.noise);
var snrCur=focusNode?focusNode.snr:st.snr;
var margin=(st.rx>0||focusNode)?(rssiCur-sens):0;
var mw=Math.round(Math.pow(10,st.txp/10));

function toPct(dbm){return Math.max(0,Math.min(100,((dbm+140)/120)*100));}
var pSens=toPct(sens);
var pNoise=toPct(st.noise);
var pRssi=toPct(rssiCur);
var barLeft=Math.min(pSens,pRssi);
var barWidth=Math.max(1.5,pRssi-pSens);

var qTxt=(st.rx===0&&!focusNode)?'En espera de paquetes':(margin>=35?'Enlace fuerte':(margin>=15?'Enlace estable':'Enlace al limite'));
var qCls=(st.rx===0&&!focusNode)?'on':(margin>=15?'on':'off');

var h='<div class="rf-filter-bar"><span><b>Seleccion de Enlace Nodo ⇄ Gateway:</b> Filtre las graficas por nodo individual o compare todos en simultaneo</span><div class="rf-pills">';
h+='<button class="rf-pill '+(selNodeFilter==='ALL'?'on':'')+'" onclick="setNodeFilter(\'ALL\')">Todos los Nodos ('+nodeOrder.length+')</button>';
for(var i=0;i<nodeOrder.length;i++){
var nid=nodeOrder[i],nh=nodeHist[nid];
var onCls=(selNodeFilter===nid)?'on':'';
h+='<button class="rf-pill '+onCls+'" onclick="setNodeFilter(\''+nid+'\')"><i class="nd-dot" style="background:'+nh.color+'"></i>Nodo '+nid+(nh.last?(' ('+nh.last.rssi+' dBm)'):'')+'</button>';
}
h+='</div></div>';

h+='<div class="rf-chain">';
h+='<div class="rf-step"><div class="rf-step-hdr"><span>1. Transmisor SX1278</span><span class="node-badge '+(st.alive?'on':'off')+'">'+(st.alive?'Activo':'Fallo')+'</span></div>';
h+='<div class="rf-step-val">'+st.freq+'.000 MHz</div>';
h+='<div class="rf-step-sub">Potencia TX: <b>'+st.txp+' dBm</b> (~'+mw+' mW) · Sync <b>0x'+st.sync.toString(16).toUpperCase()+'</b></div></div>';

h+='<div class="rf-step"><div class="rf-step-hdr"><span>2. Modulacion LoRa CSS</span><span>Banda ISM</span></div>';
h+='<div class="rf-step-val">SF'+st.sf+' / '+st.bw+' kHz</div>';
h+='<div class="rf-step-sub">'+Math.pow(2,st.sf)+' chips/simbolo · FEC <b>CR 4/'+st.cr+'</b> · Umbral SNR <b>'+snrLim+' dB</b></div></div>';

h+='<div class="rf-step"><div class="rf-step-hdr"><span>3. Capacidad del Canal</span><span>Payload 32 B</span></div>';
h+='<div class="rf-step-val">'+Math.round(rb)+' bps</div>';
h+='<div class="rf-step-sub">Tiempo en aire (ToA): <b>'+toa.toFixed(1)+' ms</b> · Link Budget: <b>'+lb.toFixed(1)+' dB</b></div></div>';

var step4Title=focusNode?('4. Enlace Nodo '+focusNode.id):'4. Nivel Recibido y Margen';
h+='<div class="rf-step"><div class="rf-step-hdr"><span>'+step4Title+'</span><span class="node-badge '+qCls+'">'+qTxt+'</span></div>';
h+='<div class="rf-step-val">'+((st.rx>0||focusNode)?(rssiCur.toFixed(0)+' dBm'):'Sin tramas')+'</div>';
h+='<div class="rf-step-sub">'+((st.rx>0||focusNode)?('SNR: <b>'+(snrCur>=0?'+':'')+snrCur.toFixed(1)+' dB</b> · Holgura: <b>+'+margin.toFixed(1)+' dB</b>'):('Sensibilidad limite: <b>'+sens.toFixed(1)+' dBm</b>'))+'</div></div>';
h+='</div>';

h+='<div class="rf-meter-box">';
if(lastNodes&&lastNodes.length>0){
h+='<div class="rf-meter-top"><span><b>Comparativa de Radioenlace por Nodo (-140 dBm a -20 dBm)</b> — Nivel de recepcion, atenuacion y margen individual de cada nodo</span>';
h+='<span>Sensibilidad RX: <b>'+sens.toFixed(1)+' dBm</b> · Piso de Ruido: <b>'+st.noise.toFixed(0)+' dBm</b></span></div>';
h+='<table class="tbl" style="margin-bottom:6px"><thead><tr><th>Nodo</th><th>Estado / Trama</th><th>RSSI / SNR</th><th>Perdida Trayecto</th><th>Margen Enlace</th><th style="width:36%">Nivel de Potencia en Escala (-140 a -20 dBm)</th></tr></thead><tbody>';
lastNodes.forEach(function(n){
var nh=getNodeHist(n.id);
var nMargin=n.rssi-sens;
var pathLoss=st.txp-n.rssi;
var npRssi=toPct(n.rssi);
var nLeft=Math.min(pSens,npRssi);
var nWidth=Math.max(2,npRssi-pSens);
var g=n.last_seen_sec<60;
h+='<tr style="'+(selNodeFilter===n.id?'background:#f1f5f9':'')+';cursor:pointer" onclick="setNodeFilter(\''+(selNodeFilter===n.id?'ALL':n.id)+'\')">';
h+='<td class="mono" style="font-weight:700"><i class="nd-dot" style="background:'+nh.color+';margin-right:7px"></i>Nodo '+n.id+'</td>';
h+='<td><span class="node-badge '+(g?'on':'off')+'">'+(g?('En linea ('+n.last_seen_sec+'s)'):('Inactivo ('+n.last_seen_sec+'s)'))+'</span> <span class="mono" style="color:var(--muted);font-size:11px">#Seq '+n.sequence+'</span></td>';
h+='<td class="mono"><b>'+n.rssi+' dBm</b> / '+(n.snr>=0?'+':'')+n.snr.toFixed(1)+' dB</td>';
h+='<td class="mono">'+pathLoss.toFixed(0)+' dB</td>';
h+='<td class="mono" style="color:'+(nMargin>=20?'#15803d':'#b45309')+';font-weight:700">+'+nMargin.toFixed(1)+' dB</td>';
h+='<td><div class="rf-track" style="height:11px"><div class="rf-zone-cut" style="width:'+pSens.toFixed(1)+'%"></div><div class="rf-zone-noise" style="left:'+pSens.toFixed(1)+'%;width:'+Math.max(0,pNoise-pSens).toFixed(1)+'%"></div><div class="rf-bar-rssi" style="left:'+nLeft.toFixed(1)+'%;width:'+nWidth.toFixed(1)+'%;background:'+nh.color+'"></div></div></td>';
h+='</tr>';
});
h+='</tbody></table>';
}else{
h+='<div class="rf-meter-top"><span><b>Escala Lineal de Potencia en Recepcion (-140 dBm a -20 dBm)</b> — Muestra que tan lejos esta la senal recibida del limite de corte</span>';
h+='<span>Margen sobre sensibilidad: <b>'+(st.rx>0?('+'+margin.toFixed(1)+' dB'):'--')+'</b></span></div>';
h+='<div class="rf-track">';
h+='<div class="rf-zone-cut" style="width:'+pSens.toFixed(1)+'%" title="Zona bajo sensibilidad"></div>';
h+='<div class="rf-zone-noise" style="left:'+pSens.toFixed(1)+'%;width:'+Math.max(0,pNoise-pSens).toFixed(1)+'%" title="Piso de ruido termico"></div>';
if(st.rx>0)h+='<div class="rf-bar-rssi" style="left:'+barLeft.toFixed(1)+'%;width:'+barWidth.toFixed(1)+'%"></div>';
h+='</div>';
}
h+='<div class="rf-scale"><span>-140 dBm (Corte)</span><span>-120 dBm</span><span>-100 dBm</span><span>-80 dBm</span><span>-60 dBm</span><span>-40 dBm</span><span>-20 dBm (Fuerte)</span></div>';
h+='<div class="rf-markers">';
h+='<span>Sensibilidad limite (SF'+st.sf+'): <b>'+sens.toFixed(1)+' dBm</b></span>';
h+='<span>Piso de ruido canal: <b>'+st.noise.toFixed(0)+' dBm</b></span>';
h+='<span>Nodos detectados: <b>'+nodeOrder.length+' activos</b></span>';
h+='<span>Trafico acumulado: <b>RX '+st.rx+' · TX '+st.tx+' · Errores CRC '+st.err+'</b></span>';
h+='</div></div>';
el.innerHTML=h;
}

function drawAllCharts(){
renderRfBox('rfBoxMain');
renderRfBox('rfBoxLora');
var st=loraState;
var bwHz=st.bw===62?62500:(st.bw*1000);
var snrLim={7:-7.5,8:-10.0,9:-12.5,10:-15.0,11:-17.5,12:-20.0}[st.sf]||-7.5;
var sens=-174+10*Math.log10(bwHz)+6.0+snrLim;

var activeIds=[];
if(selNodeFilter!=='ALL'&&nodeHist[selNodeFilter]){
activeIds=[selNodeFilter];
}else{
activeIds=nodeOrder.slice();
}

var rssiSeries=[],snrSeries=[],loraRfSeries=[];
var legRfHtml='',legSnrHtml='',legLoraHtml='';

if(activeIds.length>0){
activeIds.forEach(function(id,idx){
var nh=nodeHist[id];
var fillCol=(activeIds.length===1||idx===0)?'rgba(0,80,115,0.06)':null;
rssiSeries.push({data:nh.rssi,color:nh.color,fill:fillCol});
snrSeries.push({data:nh.snr,color:nh.color,fill:fillCol});
loraRfSeries.push({data:nh.rssi,color:nh.color,fill:fillCol});
var lastR=nh.last?(nh.last.rssi+' dBm'):'';
var lastS=nh.last?((nh.last.snr>=0?'+':'')+nh.last.snr.toFixed(1)+' dB'):'';
legRfHtml+='<span><i style="background:'+nh.color+'"></i>Nodo '+id+(lastR?' ('+lastR+')':'')+'</span>';
legSnrHtml+='<span><i style="background:'+nh.color+'"></i>Nodo '+id+(lastS?' ('+lastS+')':'')+'</span>';
legLoraHtml+='<span><i style="background:'+nh.color+'"></i>Nodo '+id+(lastR?' ('+lastR+')':'')+'</span>';
});
}else{
rssiSeries.push({data:hist.rssi,color:'#005073',fill:'rgba(0,80,115,0.06)'});
snrSeries.push({data:hist.snr,color:'#005073',fill:'rgba(0,80,115,0.06)'});
loraRfSeries.push({data:hist.rssi,color:'#005073',fill:'rgba(0,80,115,0.06)'});
legRfHtml+='<span><i style="background:#005073"></i>LoRa RSSI</span>';
legSnrHtml+='<span><i style="background:#005073"></i>SNR Medido</span>';
legLoraHtml+='<span><i style="background:#005073"></i>RSSI Paquete</span>';
}

rssiSeries.push({data:hist.noise,color:'#64748b'});
rssiSeries.push({data:hist.wifi,color:'#15803d',dash:true});
legRfHtml+='<span><i style="background:#64748b"></i>Piso de Ruido</span><span><i style="background:#15803d"></i>WiFi STA</span>';

snrSeries.push({data:hist.sens,color:'#b91c1c',dash:true});
legSnrHtml+='<span><i style="background:#b91c1c"></i>Umbral SF'+st.sf+' ('+snrLim+' dB)</span>';

loraRfSeries.push({data:hist.noise,color:'#64748b'});
loraRfSeries.push({data:hist.sens.map(function(){return sens}),color:'#b91c1c',dash:true});
legLoraHtml+='<span><i style="background:#64748b"></i>Piso de Ruido</span><span><i style="background:#b91c1c"></i>Sensibilidad ('+sens.toFixed(0)+' dBm)</span>';

if($('legRfMain'))$('legRfMain').innerHTML=legRfHtml;
if($('legSnrMain'))$('legSnrMain').innerHTML=legSnrHtml;
if($('legLoraRf'))$('legLoraRf').innerHTML=legLoraHtml;

drawPlot('cvRfMain',-140,-20,'dBm',rssiSeries);
drawPlot('cvSnrMain',-20,15,'dB',snrSeries);
drawPlot('cvLoraRf',-140,-20,'dBm',loraRfSeries);

// Grafica 4: Sensores del nodo seleccionado (o primer nodo activo)
var telNodeId=(selNodeFilter!=='ALL'&&nodeHist[selNodeFilter])?selNodeFilter:(nodeOrder[0]||null);
if(telNodeId&&nodeHist[telNodeId]){
var tnh=nodeHist[telNodeId];
drawPlot('cvNodeTel',0,200,'',[
{data:tnh.bat,color:'#15803d'},
{data:tnh.ultra,color:'#005073'},
{data:tnh.tof,color:'#b45309'}
]);
if(tnh.last&&$('ch4_val')){
$('ch4_val').innerHTML='Sensores de <b>Nodo '+tnh.id+'</b> · Bateria: <b>'+tnh.last.battery_pct.toFixed(1)+'% ('+tnh.last.battery.toFixed(2)+'V)</b> · Ultrasonido: <b>'+tnh.last.ultrasonic_cm.toFixed(1)+' cm</b> · Laser ToF: <b>'+tnh.last.tof_cm+' cm</b>';
}
}else{
drawPlot('cvNodeTel',0,200,'',[
{data:hist.bat,color:'#15803d'},
{data:hist.ultra,color:'#005073'},
{data:hist.tof,color:'#b45309'}
]);
}
}

function calcRf(){
var sf=parseInt($('clsf').value)||7;
var bwK=parseInt($('clbw').value)||125;
var bwHz=bwK===62?62500:(bwK*1000);
var cr=parseInt($('clcr').value)||5;
var txp=parseInt($('cltxp').value)||17;
var snrLim={7:-7.5,8:-10.0,9:-12.5,10:-15.0,11:-17.5,12:-20.0}[sf]||-7.5;
var nf=6.0;
var sens=-174+10*Math.log10(bwHz)+nf+snrLim;
var lb=txp-sens;
var rb=sf*(bwHz/Math.pow(2,sf))*(4.0/cr);
var tsym=(Math.pow(2,sf)/bwHz)*1000.0;
var de=(tsym>=16.0)?1:0;
var pl=32;
var num=8*pl-4*sf+28+16;
var den=4*(sf-2*de);
var nPld=8+Math.max(Math.ceil(num/den)*cr,0);
var toa=(8+4.25+nPld)*tsym;
if($('rf_sens'))$('rf_sens').textContent=sens.toFixed(1)+' dBm';
if($('rf_lb'))$('rf_lb').textContent=lb.toFixed(1)+' dB';
if($('rf_snmin'))$('rf_snmin').textContent=snrLim.toFixed(1)+' dB';
if($('rf_br'))$('rf_br').textContent=Math.round(rb)+' bps';
if($('rf_toa'))$('rf_toa').textContent=toa.toFixed(1)+' ms';
}
function upd(d){
var w=d.wifi_connected,m=d.mqtt_connected,l=d.lora_alive;
var gwid=(d.gateway_id||'gateway_01');
$('top_gwid').textContent=gwid;
$('top_ip').textContent=d.ip||'--';
$('badge').textContent=(w&&l)?'En linea':'Alerta';
$('badge').className='status-badge '+((w&&l)?'on':'off');

if($('sd_w')){$('sd_w').className='status-dot '+(w?'ok':'er');$('sv_w').textContent=w?'Conectado':(d.wifi_mode==='AP'?'Modo AP':'Desconectado');$('ss_w').textContent=(d.wifi_ssid||'--')+' · '+(d.ip||'0.0.0.0')}
if($('sd_m')){$('sd_m').className='status-dot '+(m?'ok':'er');$('sv_m').textContent=m?'Conectado':'Sin sesion';$('ss_m').textContent=(d.mqtt_server||'--')+':'+(d.mqtt_port||1883)}
if($('sd_l')){$('sd_l').className='status-dot '+(l?'ok':'er');$('sv_l').textContent=l?'En linea':'Sin respuesta';$('ss_l').textContent=(d.lora_freq||433)+' MHz · SF'+(d.lora_sf||7)+' / '+(d.lora_bw||125)+' kHz'}

var rx=d.packets||0,tx=d.lora_tx||0,err=d.crc_errors||0;
var tot=rx+err;
var per=tot>0?((err/tot)*100).toFixed(1):'0.0';

$('vu').textContent=fmt(d.uptime||0);
$('vh').textContent=d.heap?Math.round(d.heap/1024)+' KB':'--';
$('vp').textContent=rx;
$('vtx').textContent=tx;
$('ve').textContent=err+' ('+per+'%)';
$('vn2').textContent=d.node_count||0; if($('nav_nodes'))$('nav_nodes').textContent=d.node_count||0;
if($('top_ntp'))$('top_ntp').textContent=d.utc_time?d.utc_time.replace(' UTC',''):(d.ntp_synced?'Sincronizado':'Sin sincronia');
if($('vntp'))$('vntp').textContent=d.utc_time||(d.ntp_synced?'Sincronizado':'Pendiente sincronizacion NTP');
if($('v_off'))$('v_off').textContent=(d.offline_queued||0)+' / 30';
if($('v_drop'))$('v_drop').textContent=(d.offline_dropped||0);
if($('vpwr'))$('vpwr').textContent=d.gw_pwr_ok?(d.gw_v.toFixed(2)+' V · '+d.gw_ma.toFixed(1)+' mA ('+d.gw_mw.toFixed(0)+' mW)'):'Sensor no detectado';

$('if_w_st').textContent=w?'Conectado':'Desconectado';$('if_w_st').className='node-badge '+(w?'on':'off');
$('if_w_md').textContent='802.11 '+(d.wifi_mode||'STA')+' (CH '+(d.wifi_ch||1)+')';
$('if_w_ip').textContent=d.ip||'0.0.0.0';
$('if_w_rf').textContent=(d.wifi_rssi||0)+' dBm';
$('if_w_ssid').textContent='SSID: '+(d.wifi_ssid||'--');

$('if_l_st').textContent=l?'Activo':'Fallo';$('if_l_st').className='node-badge '+(l?'on':'off');
$('if_l_md').textContent='SX1278 SF'+(d.lora_sf||7)+' / '+(d.lora_bw||125)+' kHz';
$('if_l_fq').textContent=(d.lora_freq||433)+'.000 MHz';
$('if_l_rf').textContent='Piso: '+(d.lora_noise!==undefined?d.lora_noise.toFixed(0):'--')+' dBm';
$('if_l_cnt').textContent='RX:'+rx+' / TX:'+tx+' / CRC:'+err;

$('if_m_st').textContent=m?'Conectado':'Desconectado';$('if_m_st').className='node-badge '+(m?'on':'off');
$('if_m_ip').textContent=(d.mqtt_server||'--')+':'+(d.mqtt_port||1883);
$('if_m_id').textContent='ID: '+gwid;

$('vgw').textContent=gwid;
$('vcpu').textContent='ESP32-S3 @ '+(d.cpu_mhz||240)+' MHz';
$('vmac').textContent=d.mac||'--';
$('vi').textContent=(d.ip||'--')+' ('+(d.wifi_mode||'STA')+')';
$('vgwip').textContent=(d.wifi_gw||'--')+' / DNS: '+(d.wifi_dns||'--');
$('vssid').textContent=(d.wifi_ssid||'--')+' (Canal '+(d.wifi_ch||1)+')';

$('vlf').textContent=(d.lora_freq||433)+' MHz (ISM 433)';
$('vphy').textContent='SF'+(d.lora_sf||7)+' | BW '+(d.lora_bw||125)+' kHz | CR 4/'+(d.lora_cr||5);
$('vtxp').textContent=(d.lora_txp||17)+' dBm (PA_BOOST) | Sync 0x'+(d.lora_sync?d.lora_sync.toString(16).toUpperCase():'12');
$('vnoise').textContent=(d.lora_noise!==undefined?d.lora_noise.toFixed(1):'--')+' dBm';
$('vlast').textContent=rx>0?('RSSI: '+d.lora_rssi+' dBm | SNR: '+Number(d.lora_snr||0).toFixed(1)+' dB'):'Sin tramas recibidas';
var omodes=['Modo 0 (Estado Enlaces)','Modo 1 (Telemetria Nodo)','Modo 2 (Senal RF)'];
$('voled').textContent=omodes[d.oled_mode||0]||'Modo 0';

$('rm').textContent=d.wifi_mode||'STA';
$('rs').textContent=w?'Conectado':'Desconectado';
$('rssid').textContent=d.wifi_ssid||'--';
$('rr').textContent='Canal '+(d.wifi_ch||1)+' / '+(d.wifi_rssi||0)+' dBm';
$('ri').textContent=d.ip||'--';
$('rgw').textContent=d.wifi_gw||'--';
$('rdns').textContent=d.wifi_dns||'--';
$('rmac').textContent=d.mac||'--';

$('lf').textContent=(d.lora_freq||433)+' MHz';
$('ls').textContent=l?'En linea':'Sin respuesta';
$('lphy').textContent='SF'+(d.lora_sf||7)+' / '+(d.lora_bw||125)+'k';
$('ltxp').textContent=(d.lora_txp||17)+' dBm (4/'+(d.lora_cr||5)+')';
$('lnoise').textContent=(d.lora_noise!==undefined?d.lora_noise.toFixed(0):'--')+' dBm';
$('llast').textContent=rx>0?(d.lora_rssi+'dBm / '+Number(d.lora_snr||0).toFixed(1)+'dB'):'-- / --';
$('ln').textContent=d.node_count||0;

$('th').textContent=d.heap?Math.round(d.heap/1024)+' KB ('+d.heap+' bytes)':'--';
$('tu').textContent=fmt(d.uptime||0);
$('tf').textContent='Semtech SX1278 @ '+(d.lora_freq||433)+' MHz';

if($('ap_st_ssid'))$('ap_st_ssid').textContent=(d.ap_ssid||'IoT-Gateway')+' (Canal '+(d.ap_ch||1)+')';
if($('ap_st_cli'))$('ap_st_cli').textContent=(d.ap_clients||0)+' / '+(d.ap_max||4)+' estaciones';

var rssiVal=rx>0?(d.lora_rssi||-110):(d.lora_noise||-115);
var noiseVal=d.lora_noise!==undefined?d.lora_noise:-115;
var wifiVal=d.wifi_rssi||-70;
var snrVal=rx>0?Number(d.lora_snr||0):0;
var sfCur=d.lora_sf||7;
var snrMin={7:-7.5,8:-10,9:-12.5,10:-15,11:-17.5,12:-20}[sfCur]||-7.5;
loraState={
freq:d.lora_freq||433,
sf:sfCur,
bw:d.lora_bw||125,
cr:d.lora_cr||5,
txp:d.lora_txp||17,
sync:d.lora_sync||18,
rssi:rssiVal,
snr:snrVal,
noise:noiseVal,
rx:rx,
tx:tx,
err:err,
alive:!!l,
nodes:d.node_count||0
};
var bwHzCur=(loraState.bw===62)?62500:(loraState.bw*1000);
var sensCur=-174+10*Math.log10(bwHzCur)+6.0+snrMin;
pushH(hist.rssi,rssiVal);
pushH(hist.noise,noiseVal);
pushH(hist.wifi,wifiVal);
pushH(hist.snr,snrVal);
pushH(hist.sens,snrMin);
if($('ch1_val'))$('ch1_val').innerHTML='LoRa RSSI: <b>'+(rx>0?rssiVal+' dBm':'--')+'</b> · Piso de Ruido: <b>'+noiseVal.toFixed(0)+' dBm</b> · WiFi: <b>'+wifiVal+' dBm</b>';
if($('ch2_val'))$('ch2_val').innerHTML='SNR Actual: <b>'+(rx>0?(snrVal>=0?'+':'')+snrVal.toFixed(1)+' dB':'--')+'</b> · Umbral Minimo (SF'+sfCur+'): <b>'+snrMin+' dB</b>';
if($('ch3_val'))$('ch3_val').innerHTML='Margen sobre Sensibilidad: <b>'+(rx>0?'+'+(rssiVal-sensCur).toFixed(1)+' dB':'--')+'</b> · Sensibilidad RX: <b>'+sensCur.toFixed(1)+' dBm</b>';

var score=100,anom=0;
var perNum=parseFloat(per)||0;
if(!l){score-=35;anom++;$('st_d_lora').textContent='Fallo';$('st_d_lora').className='node-badge off';$('mt_d_lora').textContent='SPI Reg 0x42 != 0x12';$('msg_d_lora').textContent='Transceptor SX1278 no responde en bus SPI'}
else{$('st_d_lora').textContent='Normal';$('st_d_lora').className='node-badge on';$('mt_d_lora').textContent='Reg 0x42 = 0x12 (SF'+sfCur+')';$('msg_d_lora').textContent='Transceptor sincronizado en RX continuo'}

if(perNum>8.0){score-=20;anom++;$('st_d_crc').textContent='Critico';$('st_d_crc').className='node-badge off';$('msg_d_crc').textContent='Alta corrupcion CRC-8: colision o ruido RF'}
else if(perNum>2.0){score-=8;anom++;$('st_d_crc').textContent='Alerta';$('st_d_crc').className='node-badge off';$('msg_d_crc').textContent='PER moderado: verifique antena o interferencia'}
else{$('st_d_crc').textContent='Normal';$('st_d_crc').className='node-badge on';$('msg_d_crc').textContent='Sin colisiones ni corrupcion de paquetes'}
$('mt_d_crc').textContent='PER: '+per+'% ('+err+' err / '+tot+' tot)';

if(noiseVal>-90){score-=15;anom++;$('st_d_rf').textContent='Ruido alto';$('st_d_rf').className='node-badge off';$('msg_d_rf').textContent='Piso de ruido elevado: interferencia en 433 MHz'}
else{$('st_d_rf').textContent='Limpio';$('st_d_rf').className='node-badge on';$('msg_d_rf').textContent='Canal ISM '+(d.lora_freq||433)+' MHz limpio de interferencias'}
$('mt_d_rf').textContent='Ruido: '+noiseVal.toFixed(0)+' dBm (Ideal < -95)';

if(!w&&d.wifi_mode!=='AP'){score-=20;anom++;$('st_d_wifi').textContent='Desconectado';$('st_d_wifi').className='node-badge off';$('msg_d_wifi').textContent='Enlace WiFi STA desconectado del AP'}
else if(w&&wifiVal<-82){score-=10;anom++;$('st_d_wifi').textContent='Senal debil';$('st_d_wifi').className='node-badge off';$('msg_d_wifi').textContent='Senal WiFi debil (< -82 dBm), riesgo de perdida'}
else{$('st_d_wifi').textContent='Conectado';$('st_d_wifi').className='node-badge on';$('msg_d_wifi').textContent=d.wifi_mode==='AP'?'Modo Punto de Acceso Local Activo':'Asociacion IPv4 y Gateway operativos'}
$('mt_d_wifi').textContent=d.wifi_mode==='AP'?('Modo AP ('+(d.ap_clients||0)+' cli)'):('RSSI: '+wifiVal+' dBm (Ideal > -75)');

if(!m){score-=15;anom++;$('st_d_mqtt').textContent='Sin sesion';$('st_d_mqtt').className='node-badge off';$('msg_d_mqtt').textContent='Sin sesion con broker '+d.mqtt_server+':'+d.mqtt_port}
else{$('st_d_mqtt').textContent='Conectado';$('st_d_mqtt').className='node-badge on';$('msg_d_mqtt').textContent='Publicacion y suscripcion de comandos activa'}
$('mt_d_mqtt').textContent=(d.mqtt_server||'--')+':'+(d.mqtt_port||1883);

var heapKb=Math.round((d.heap||0)/1024);
var heapPct=Math.min(100,Math.round(((d.heap||0)/327680)*100));
if(heapKb<40){score-=15;anom++;}
score=Math.max(0,score);
$('top_sla').textContent=score+'%';
$('dg_score').textContent=score+'%';
$('dg_state').textContent=score>=90?'Optimo':(score>=70?'Advertencia':'Degradado');
$('dg_per').textContent=per+'%';
$('dg_margin').textContent=rx>0?((snrVal-snrMin).toFixed(1)+' dB'):'-- dB';
$('dg_heap_pct').textContent=heapKb+' KB ('+heapPct+'%)';
$('dg_anomalies').textContent=anom;

var nc=d.node_count||0,wlc=d.wl_count||0;
$('lim_nodes').textContent=nc+' / 10 nodos';
$('lim_nodes_st').textContent=Math.round((nc/10)*100)+'%';
$('lim_nodes_st').className='node-badge '+(nc>=10?'off':'on');
$('lim_acl').textContent=wlc+' / 16 IDs'; if($('nav_acl'))$('nav_acl').textContent=wlc;
$('lim_acl_st').textContent=Math.round((wlc/16)*100)+'%';
$('lim_acl_st').className='node-badge '+(wlc>=16?'off':'on');
$('lim_heap').textContent=heapKb+' KB libres';
$('lim_heap_st').textContent=heapKb>=50?'Normal':'Baja';
$('lim_heap_st').className='node-badge '+(heapKb>=50?'on':'off');
$('lim_ap').textContent=(d.ap_clients||0)+' / '+(d.ap_max||4)+' clientes';
$('lim_rf').textContent=(d.lora_freq||433)+' MHz / '+(d.lora_txp||17)+' dBm';
if($('aclRfLbl'))$('aclRfLbl').textContent=(d.lora_freq||433)+' MHz / SF'+(d.lora_sf||7)+' / BW '+(d.lora_bw||125)+' kHz';
if($('aclPolicyLbl'))$('aclPolicyLbl').textContent=wlc>0?('ACL Estricta ('+wlc+' autorizados)'):'PERMIT ALL (Plug & Play)';

drawAllCharts();
}
var lastNodes=[],lastWL=null;
function updn(a){
lastNodes=a||[];
if(a&&a.length){
var n0=a[0];
pushH(hist.bat,n0.battery_pct||0);
pushH(hist.ultra,n0.ultrasonic_cm||0);
pushH(hist.tof,n0.tof_cm||0);
var tout=0,lowb=0;
a.forEach(function(x){
var nh=getNodeHist(x.id);
nh.last=x;
pushH(nh.rssi,x.rssi);
pushH(nh.snr,x.snr);
pushH(nh.bat,x.battery_pct||0);
pushH(nh.ultra,x.ultrasonic_cm||0);
pushH(nh.tof,x.tof_cm||0);
if(x.last_seen_sec>90)tout++;
if(x.battery_pct<20)lowb++;
});
if($('st_d_nodes')){
if(tout>0||lowb>0){
$('st_d_nodes').textContent='Alerta';$('st_d_nodes').className='node-badge off';
$('mt_d_nodes').textContent=a.length+' reg ('+tout+' inactivos, '+lowb+' bat baja)';
$('msg_d_nodes').textContent=tout>0?'Nodos sin reportar > 90s (use POLL)':'Bateria baja detectada en nodo (<20%)';
}else{
$('st_d_nodes').textContent='Normal';$('st_d_nodes').className='node-badge on';
$('mt_d_nodes').textContent=a.length+' activos (100% en linea)';
$('msg_d_nodes').textContent='Todos los nodos reportando dentro del SLA';
}}
drawAllCharts();
}else if($('st_d_nodes')){
$('st_d_nodes').textContent='En espera';$('st_d_nodes').className='node-badge on';
$('mt_d_nodes').textContent='0 nodos registrados';
$('msg_d_nodes').textContent='Esperando tramas periodicas de nodos en 433 MHz';
}
var db=$('discBox');
if(db){
if(!a||!a.length){
db.innerHTML='<div class="empty" style="padding:18px">Escuchando espectro 433 MHz... Encienda un nodo para detectarlo automaticamente.</div>';
}else{
var dh='<table class="tbl"><thead><tr><th>Nodo</th><th>Estado RF</th><th> Enlace (RSSI / SNR)</th><th>Bateria</th><th>Estado ACL</th><th>Acciones Rapidas</th></tr></thead><tbody>';
a.forEach(function(n){
var g=n.last_seen_sec<60,nh=getNodeHist(n.id);
dh+='<tr><td class="mono" style="font-weight:700"><i class="nd-dot" style="background:'+nh.color+';margin-right:7px"></i>'+n.id+'</td>';
dh+='<td><span class="node-badge '+(g?'on':'off')+'">'+(g?('En linea ('+n.last_seen_sec+'s)'):('Inactivo ('+n.last_seen_sec+'s)'))+'</span></td>';
dh+='<td class="mono">'+n.rssi+' dBm / '+n.snr.toFixed(1)+' dB (Seq #'+n.sequence+')</td>';
dh+='<td class="mono">'+n.battery.toFixed(2)+' V ('+n.battery_pct.toFixed(0)+'%)</td>';
dh+='<td><span class="node-badge '+(n.whitelisted?'on':'off')+'">'+(n.whitelisted?'Autorizado':'No listado')+'</span></td>';
dh+='<td style="display:flex;gap:6px;flex-wrap:wrap">';
if(!n.whitelisted)dh+='<button class="btn btn-primary" style="padding:4px 9px;font-size:11px" onclick="addNodeDirect(\''+n.id+'\')">Autorizar ACL</button>';
else dh+='<button class="btn btn-danger" style="padding:4px 9px;font-size:11px" onclick="rmNode(\''+n.id+'\')">Quitar ACL</button>';
dh+='<button class="btn btn-outline" style="padding:4px 9px;font-size:11px" onclick="sendNodeCmd(\''+n.id+'\',\'request\')">Sondear</button>';
dh+='<button class="btn btn-outline" style="padding:4px 9px;font-size:11px" onclick="sendNodeCmd(\''+n.id+'\',\'ping\')">Ping</button>';
dh+='</td></tr>';
});
dh+='</tbody></table>';
db.innerHTML=dh;
}}
if(lastWL)updw(lastWL);
var c=$('ncl');if(!a||!a.length){c.innerHTML='<div class="empty">Esperando recepcion de tramas LoRa...</div>';return}
var h='';a.forEach(function(n){
var s=n.last_seen_sec,g=s<60,nh=getNodeHist(n.id);
h+='<div class="node-card" data-id="'+n.id+'"><div class="node-header"><span class="node-id"><i class="nd-dot" style="background:'+nh.color+';margin-right:7px"></i>Nodo '+n.id+'</span>';
h+='<span class="node-badge '+(g?'on':'off')+'">'+(g?'En linea':'Inactivo')+'</span>';
if(n.whitelisted) h+='<span class="node-badge on">Autorizado</span>';
h+='<span class="node-time">Seq #'+n.sequence+' · RSSI '+n.rssi+' dBm · SNR '+n.snr.toFixed(1)+' dB · '+(g?'hace '+s+'s':'inactivo '+s+'s')+'</span></div>';
h+='<div class="node-body"><div class="node-grid">';
var curStr=n.current_ma>0?(' · '+n.current_ma.toFixed(0)+' mA'):'';
var mahStr=n.remaining_mah>0?(' · '+n.remaining_mah.toFixed(0)+' mAh'):'';
h+='<div class="node-cell"><span class="k">Tension Bateria</span><span class="v">'+n.battery.toFixed(2)+' V'+curStr+'</span></div>';
h+='<div class="node-cell"><span class="k">Carga (SOC)</span><span class="v">'+n.battery_pct.toFixed(1)+' %'+mahStr+'</span></div>';
h+='<div class="node-cell"><span class="k">Calidad Aire</span><span class="v">'+n.air_quality+' PPM</span></div>';
h+='<div class="node-cell"><span class="k">Ultrasonido</span><span class="v">'+n.ultrasonic_cm.toFixed(1)+' cm</span></div>';
h+='<div class="node-cell"><span class="k">Laser ToF</span><span class="v">'+n.tof_cm+' cm</span></div>';
h+='<div class="node-cell"><span class="k">Obstaculo IR</span><span class="v">'+(n.obstacle?'Detectado':'Libre')+'</span></div>';
if(n.satellites>0||n.latitude!==0){
h+='<div class="node-cell"><span class="k">Posicion GPS ('+n.satellites+' sat)</span><span class="v">'+n.latitude.toFixed(5)+', '+n.longitude.toFixed(5)+'</span></div>';
}
h+='</div></div>';
h+='<div class="node-footer"><span>Administrar:</span>';
h+='<button class="btn btn-outline" style="padding:5px 10px;font-size:11px" onclick="setNodeFilter(\''+n.id+'\');window.scrollTo({top:0,behavior:\'smooth\'})">Ver en Graficas</button>';
h+='<button class="btn btn-outline" style="padding:5px 10px;font-size:11px" onclick="sendNodeCmd(\''+n.id+'\',\'ping\')">Ping</button>';
h+='<button class="btn btn-outline" style="padding:5px 10px;font-size:11px" onclick="sendNodeCmd(\''+n.id+'\',\'request\')">Solicitar lectura</button>';
h+='<select style="padding:4px 8px;font-size:11px;background:#f8fafc;border:none;color:var(--text);font-family:inherit" onchange="if(this.value){sendNodeCmd(\''+n.id+'\',\'interval\',parseInt(this.value));this.selectedIndex=0}">';
h+='<option value="">Muestreo...</option><option value="5000">Cada 5 s</option><option value="10000">Cada 10 s</option><option value="30000">Cada 30 s</option><option value="60000">Cada 60 s</option><option value="300000">Cada 5 min</option></select>';
h+='<button class="btn btn-outline" style="padding:5px 10px;font-size:11px" onclick="sendNodeCmd(\''+n.id+'\',\'reboot\')">Reiniciar</button>';
h+='<span style="margin-left:auto">';
if(n.whitelisted) h+='<button class="btn btn-danger" style="padding:5px 10px;font-size:11px" onclick="rmNode(\''+n.id+'\')">Quitar de ACL</button>';
else h+='<button class="btn btn-primary" style="padding:5px 10px;font-size:11px" onclick="addNodeDirect(\''+n.id+'\')">Autorizar ACL</button>';
h+='</span></div></div>';
});c.innerHTML=h;
}
function sendNodeCmd(nid,cmd,val){
var body={node_id:nid,cmd:cmd};
if(val!==undefined)body.value=val;
if($('cmdStatus'))$('cmdStatus').textContent='Transmitiendo downlink ['+cmd.toUpperCase()+'] hacia '+nid+'...';
if($('wlStatus'))$('wlStatus').textContent='Transmitiendo comando ['+cmd.toUpperCase()+'] hacia '+nid+' en 433 MHz...';
fetch('/api/node/command',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)})
.then(r=>r.json()).then(d=>{
var msg=d.ok?('OK: Trama TX enviada a '+nid+' ('+cmd+')'):('ERROR: '+(d.error||'Fallo TX'));
if($('cmdStatus'))$('cmdStatus').textContent=msg;
if($('wlStatus'))$('wlStatus').textContent=msg;
poll();
}).catch(()=>{if($('cmdStatus'))$('cmdStatus').textContent='Error de comunicacion HTTP';});
}
function sendDownlinkForm(){
var nid=$('cmdNodeId').value.trim();
if(!nid){alert('Ingrese el ID del nodo destino');return}
var cmd=$('cmdType').value;
var val=cmd==='interval'?(parseInt($('cmdVal').value)||30000):undefined;
sendNodeCmd(nid,cmd,val);
}
function setOled(m){
fetch('/api/display',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({mode:m})}).then(()=>poll());
}
function filterNodes(){
var q=$('nodeSearch').value.toLowerCase();
document.querySelectorAll('.node-card').forEach(function(el){
el.style.display=el.dataset.id.toLowerCase().indexOf(q)>=0?'':'none';
});
}
function exportTelemetryCsv(){
if(!lastNodes||lastNodes.length===0){
toast('No hay nodos con telemetria para exportar','info');
return;
}
var hdr=['Nodo_ID','Secuencia','Bateria_V','Bateria_Pct','Corriente_mA','Potencia_mW','Calidad_Aire_PPM','Ultrasonido_cm','ToF_cm','Obstaculo','Latitud','Longitud','Altitud_m','Satelites','RSSI_dBm','SNR_dB','Ultimo_Visto_s'];
var rows=[hdr.join(',')];
lastNodes.forEach(function(n){
var r=[
'"'+(n.id||'')+'"',
n.sequence||0,
n.battery!==undefined?n.battery:0,
n.battery_pct!==undefined?n.battery_pct:0,
n.batt_current_ma!==undefined?n.batt_current_ma:0,
n.batt_power_mw!==undefined?n.batt_power_mw:0,
n.air_quality||0,
n.ultrasonic_cm||0,
n.tof_cm||0,
n.obstacle?1:0,
n.latitude||0,
n.longitude||0,
n.altitude||0,
n.satellites||0,
n.rssi||0,
n.snr||0,
n.last_seen_sec||0
];
rows.push(r.join(','));
});
var blob=new Blob([rows.join('\r\n')],{type:'text/csv;charset=utf-8;'});
var url=URL.createObjectURL(blob);
var a=document.createElement('a');
var nowStr=new Date().toISOString().replace(/[:.]/g,'-').slice(0,19);
a.href=url;
a.download='telemetria_lora_'+nowStr+'.csv';
document.body.appendChild(a);
a.click();
document.body.removeChild(a);
URL.revokeObjectURL(url);
toast('Telemetria exportada a CSV con exito ('+lastNodes.length+' nodos)','success');
}
function updw(data){
lastWL=data;
var t=$('wlt'),e=$('wlempty');
if(!data||!data.nodes||!data.nodes.length){t.innerHTML='';e.style.display='block';return}
e.style.display='none';
var h='';data.nodes.forEach(function(id){
var nf=null;
for(var i=0;i<lastNodes.length;i++){if(lastNodes[i].id===id){nf=lastNodes[i];break;}}
var rfHtml=nf?('<span class="node-badge '+(nf.last_seen_sec<60?'on':'off')+'">'+(nf.last_seen_sec<60?('En linea · '+nf.rssi+' dBm'):('Inactivo hace '+nf.last_seen_sec+'s'))+'</span>'):'<span style="color:var(--muted);font-size:12px">Pre-provisionado (esperando RF)</span>';
h+='<tr><td class="mono" style="font-weight:700">'+id+'</td>';
h+='<td><span class="node-badge on">Permitido en MQTT</span></td>';
h+='<td>'+rfHtml+'</td>';
h+='<td style="display:flex;gap:6px;flex-wrap:wrap">';
h+='<button class="btn btn-outline" style="padding:4px 9px;font-size:11px" onclick="sendNodeCmd(\''+id+'\',\'request\')">Sondear (POLL)</button>';
h+='<button class="btn btn-outline" style="padding:4px 9px;font-size:11px" onclick="sendNodeCmd(\''+id+'\',\'ping\')">Ping</button>';
h+='<button class="btn btn-danger" style="padding:4px 9px;font-size:11px" onclick="rmNode(\''+id+'\')">Revocar ACL</button>';
h+='</td></tr>';
});t.innerHTML=h;
}
async function poll(){if(!authToken)return;try{var r=await fetch('/api/status');if(r.ok)upd(await r.json());var r2=await fetch('/api/nodes');if(r2.ok)updn(await r2.json())}catch(e){}}
async function loadCfg(){if(!authToken)return;try{var r=await fetch('/api/config');if(r.ok){var c=await r.json();$('cws').value=c.wifi_ssid||'';if($('caps'))$('caps').value=c.ap_ssid||'IoT-Gateway';if($('capc'))$('capc').value=c.ap_ch||1;if($('capm'))$('capm').value=c.ap_max||4;$('cms').value=c.mqtt_server||'';$('cmp').value=c.mqtt_port||1883;$('cmu').value=c.mqtt_user||'';$('cmg').value=c.gateway_id||'';$('clf').value=c.lora_freq||433;if($('clsf'))$('clsf').value=c.lora_sf||7;if($('clbw'))$('clbw').value=c.lora_bw||125;if($('clcr'))$('clcr').value=c.lora_cr||5;if($('cltxp'))$('cltxp').value=c.lora_txp||17;if($('clsync'))$('clsync').value=c.lora_sync||18;if($('cadu'))$('cadu').value=c.admin_user||'Luis';calcRf()}}catch(e){}}
async function loadWL(){if(!authToken)return;try{var r=await fetch('/api/whitelist');if(r.ok)updw(await r.json())}catch(e){}}
async function saveWifi(){var c={wifi_ssid:$('cws').value,wifi_pass:$('cwp').value};try{var r=await fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(c)});if(r.ok)toast('Credenciales WiFi guardadas. Reinicie para asociar.','success');else toast('Error al guardar credenciales WiFi','error')}catch(e){toast('Error de conexion HTTP','error')}}
async function saveAp(){var p=$('capp').value;if(p.length>0&&p.length<8){toast('La clave WPA2 debe tener minimo 8 caracteres','warning');return}var c={ap_ssid:$('caps').value.trim()||'IoT-Gateway',ap_pass:p,ap_ch:parseInt($('capc').value)||1,ap_max:parseInt($('capm').value)||4};try{var r=await fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(c)});if(r.ok){toast('Parametros AP guardados en NVS correctamente.','success');$('capp').value='';poll()}else toast('Error al guardar AP','error')}catch(e){toast('Error de comunicacion','error')}}
function doApEnter(){showConfirm('Activar Modo AP','¿Activar Punto de Acceso ahora? Se creara la red local 192.168.4.1 temporalmente.','Activar AP','btn-primary',function(){runFix('ap_enter');toast('Iniciando modo Punto de Acceso...','info')});}
function runFix(act){
if($('fixStatus'))$('fixStatus').textContent='Ejecutando accion correctiva ['+act.toUpperCase()+']...';
fetch('/api/fix',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({action:act})})
.then(r=>r.json()).then(d=>{
if($('fixStatus'))$('fixStatus').textContent=d.ok?('OK: '+d.msg):('ERROR: '+(d.error||'Fallo la correccion'));
poll();
}).catch(()=>{if($('fixStatus'))$('fixStatus').textContent='Error de comunicacion con el concentrador';});
}
async function saveMqtt(){var c={mqtt_server:$('cms').value,mqtt_port:parseInt($('cmp').value)||1883,mqtt_user:$('cmu').value,mqtt_pass:$('cmw').value,gateway_id:$('cmg').value};try{var r=await fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(c)});if(r.ok)toast('Parametros MQTT guardados en NVS.','success');else toast('Error al guardar MQTT','error')}catch(e){toast('Error de conexion','error')}}
async function saveLora(){var c={lora_freq:parseInt($('clf').value)||433,lora_sf:parseInt($('clsf').value)||7,lora_bw:parseInt($('clbw').value)||125,lora_cr:parseInt($('clcr').value)||5,lora_txp:parseInt($('cltxp').value)||17,lora_sync:parseInt($('clsync').value)||18};try{var r=await fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(c)});if(r.ok){toast('Parametros PHY LoRa aplicados en caliente al SX1278.','success');poll()}else toast('Error al reconfigurar radio LoRa','error')}catch(e){toast('Error de comunicacion con el SX1278','error')}}
function addNode(doPoll){
var id=$('newNid').value.trim();
if(!id){toast('Ingrese un ID de nodo (ej: N1, N4)','warning');return}
if(id.length>15){toast('El ID no puede exceder 15 caracteres','warning');return}
fetch('/api/whitelist/add',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({node_id:id})})
.then(function(r){return r.json()}).then(function(d){
if(d.ok){
$('newNid').value='';
if($('wlStatus'))$('wlStatus').textContent='Nodo ['+id+'] autorizado en ACL NVS correctamente.';
loadWL();poll();
if(doPoll)sendNodeCmd(id,'request');
}else{toast(d.error||'Error al autorizar nodo en ACL','error')}
}).catch(function(){toast('Error de comunicacion HTTP','error')});
}
function rmNode(id){
showConfirm('Revocar Permiso ACL','¿Revocar permiso ACL del nodo '+id+'? No podra publicar telemetria hacia MQTT.','Revocar','btn-danger',function(){
fetch('/api/whitelist/remove',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({node_id:id})})
.then(function(r){return r.json()}).then(function(d){
if(d.ok){toast('Permiso ACL revocado para '+id,'info');if($('wlStatus'))$('wlStatus').textContent='Permiso ACL revocado para ['+id+'].';loadWL();poll()}
else{toast(d.error||'Error al eliminar nodo','error')}
}).catch(function(){toast('Error de red','error')});
});
}
function addNodeDirect(id){
fetch('/api/whitelist/add',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({node_id:id})})
.then(function(r){return r.json()}).then(function(d){
if(d.ok){if($('wlStatus'))$('wlStatus').textContent='Nodo ['+id+'] autorizado en ACL.';loadWL();poll()}else{alert(d.error||'Error al agregar nodo')}
}).catch(function(){alert('Error de conexion')});
}
function doReboot(){showConfirm('Reiniciar Concentrador','¿Reiniciar el concentrador ESP32-S3 ahora? El servicio se restablecera en pocos segundos.','Reiniciar','btn-primary',function(){fetch('/api/reboot',{method:'POST'}).then(()=>{toast('Reiniciando concentrador...','info',6000)});});}
function doReset(){showConfirm('Restablecer Fabrica','¿Restablecer toda la configuracion de fabrica en NVS? Se borraran credenciales WiFi y ACL.','Restablecer','btn-danger',function(){fetch('/api/reset',{method:'POST'}).then(()=>{toast('Valores de fabrica restaurados.','warning',5000);loadCfg()});});}
function doApExit(){showConfirm('Cerrar Modo AP','¿Salir del modo AP? El gateway se reiniciara para intentar conectar a la red WiFi normal.','Cerrar AP','btn-primary',function(){fetch('/api/ap_exit',{method:'POST'}).then(()=>{toast('Cerrando modo AP y reiniciando...','info')});});}
function uploadOTA(){
var f=$('otaFile').files[0];
if(!f){alert('Seleccione un archivo .bin primero');return}
if(!f.name.endsWith('.bin')){alert('El archivo debe tener extension .bin');return}
if(!confirm('Actualizar firmware con '+f.name+' ('+Math.round(f.size/1024)+' KB)?'))return;
var fd=new FormData();fd.append('update',f);
var xhr=new XMLHttpRequest();
$('otaProgWrap').style.display='block';
$('btnOta').disabled=true;
$('otaBar').style.background='var(--cisco)';
xhr.upload.onprogress=function(e){
if(e.lengthComputable){
var p=Math.round((e.loaded/e.total)*100);
$('otaBar').style.width=p+'%';
$('otaPct').textContent=p+'%';
$('otaStatus').textContent=p<100?'Subiendo firmware...':'Verificando y grabando en Flash...';
}};
xhr.onload=function(){
$('btnOta').disabled=false;
try{var d=JSON.parse(xhr.responseText);
if(xhr.status===200&&d.ok){
$('otaBar').style.background='var(--ok)';
$('otaStatus').textContent='Actualizacion exitosa! Reiniciando ESP32-S3...';
setTimeout(function(){location.reload()},8000);
}else{
$('otaBar').style.background='var(--err)';
$('otaStatus').textContent='Error: '+(d.error||'Fallo la actualizacion');
}}catch(e){$('otaBar').style.background='var(--err)';$('otaStatus').textContent='Error de respuesta';}};
xhr.onerror=function(){
$('btnOta').disabled=false;
$('otaBar').style.background='var(--err)';
$('otaStatus').textContent='Error de conexion durante la subida';
};
xhr.open('POST','/api/ota?token='+encodeURIComponent(authToken),true);
if(authToken)xhr.setRequestHeader('X-Auth-Token',authToken);
xhr.send(fd);
}
if($('top_user'))$('top_user').textContent=authUser;
var savedTab=(window.location.hash?window.location.hash.substring(1):'')||localStorage.getItem('gw_tab')||'panel';
go(savedTab,true);
if(authToken){$('authOverlay').classList.add('hide');poll();loadCfg();loadWL();}
else{
$('authOverlay').classList.remove('hide');
setTimeout(function(){
if($('loginUser')&&$('loginUser').value&&$('loginPass'))$('loginPass').focus();
else if($('loginUser'))$('loginUser').focus();
},150);
}
setInterval(poll,2000);setInterval(loadWL,10000);
</script>
</body></html>
)rawliteral";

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
  if (strlen(cfg_admin_user) == 0) strncpy(cfg_admin_user, WEB_ADMIN_USER, sizeof(cfg_admin_user) - 1);
  strncpy(cfg_admin_pass, prefs.getString("adm_psw", WEB_ADMIN_PASS).c_str(), sizeof(cfg_admin_pass) - 1);
  if (strlen(cfg_admin_pass) == 0) strncpy(cfg_admin_pass, WEB_ADMIN_PASS, sizeof(cfg_admin_pass) - 1);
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
  if (lockout_until_ms > now) {
    unsigned long rem = (lockout_until_ms - now) / 1000UL + 1UL;
    server.send(429, "application/json",
      "{\"ok\":false,\"error\":\"Bloqueo temporal AAA activo por intentos fallidos. Espere " + String(rem) + "s.\"}");
    return;
  }
  String body = server.arg("plain");
  String usr = parser_extract_value(body.c_str(), "user");
  String psw = parser_extract_value(body.c_str(), "pass");

  if (usr == String(cfg_admin_user) && psw == String(cfg_admin_pass)) {
    login_fails = 0;
    lockout_until_ms = 0;
    generate_session_token();
    Serial.printf("[AAA] Login exitoso: operador '%s' [PRIV-15]\n", usr.c_str());
    server.sendHeader("Set-Cookie", "gw_token=" + String(active_token) + "; Path=/; Max-Age=2592000; SameSite=Lax");
    server.send(200, "application/json",
      "{\"ok\":true,\"token\":\"" + String(active_token) + "\",\"user\":\"" + String(cfg_admin_user) + "\"}");
  } else {
    login_fails++;
    Serial.printf("[AAA] Fallo de autenticacion para '%s' (intento %d/%d)\n",
                  usr.c_str(), login_fails, WEB_MAX_LOGIN_ATTEMPTS);
    if (login_fails >= WEB_MAX_LOGIN_ATTEMPTS) {
      lockout_until_ms = now + WEB_LOCKOUT_MS;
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
  server.sendHeader("Set-Cookie", "gw_token=; Path=/; Max-Age=0; SameSite=Lax");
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
  json += ",\"node_count\":" + String(stored_node_count);
  json += ",\"wl_count\":" + String(node_whitelist_count());
  json += ",\"packets\":" + String(router_packets);
  json += ",\"crc_errors\":" + String(router_crc_errors);
  json += ",\"offline_queued\":" + String(router_get_offline_queue_count());
  json += ",\"offline_dropped\":" + String(router_offline_dropped);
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
  router_send_command_to_lora(node_id, payload);
  server.send(200, "application/json", "{\"ok\":true}");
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

  val = parser_extract_value(body.c_str(), "admin_user");
  if (val.length() > 0) strncpy(cfg_admin_user, val.c_str(), sizeof(cfg_admin_user) - 1);

  val = parser_extract_value(body.c_str(), "admin_pass");
  if (val.length() >= 6) {
    strncpy(cfg_admin_pass, val.c_str(), sizeof(cfg_admin_pass) - 1);
    ArduinoOTA.setPassword(cfg_admin_pass);
  }

  config_save();
  if (lora_changed) {
    lora_reconfigure((float)cfg_lora_freq * 1000000.0f, cfg_lora_sf, cfg_lora_bw, cfg_lora_cr, cfg_lora_txp, (uint8_t)cfg_lora_sync);
  }
  server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Configuracion guardada y aplicada.\"}");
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
    router_offline_buffered = 0;
    router_offline_dropped = 0;
    lora_tx_count = 0;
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
    for (int i = 0; i < stored_node_count; i++) {
      if (stored_nodes[i].active) {
        router_send_command_to_lora(String(stored_nodes[i].id), "request");
        cnt++;
      }
    }
    server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Trama POLL transmitida a " + String(cnt) + " nodos registrados.\"}");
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
  server.send_P(200, "text/html", INDEX_HTML);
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
  node_store_init();

  load_auth_session();
  const char* headerKeys[] = {"X-Auth-Token", "x-auth-token", "Cookie"};
  server.collectHeaders(headerKeys, 3);

  server.on("/", HTTP_GET, handle_index);
  server.on("/api/login", HTTP_POST, handle_login);
  server.on("/api/logout", HTTP_POST, handle_logout);
  server.on("/api/status", HTTP_GET, handle_status);
  server.on("/api/nodes", HTTP_GET, handle_nodes);
  server.on("/api/config", HTTP_GET, handle_config_get);
  server.on("/api/config", HTTP_POST, handle_config_post);
  server.on("/api/reboot", HTTP_POST, handle_reboot);
  server.on("/api/reset", HTTP_POST, handle_reset);
  server.on("/api/whitelist", HTTP_GET, handle_whitelist_get);
  server.on("/api/whitelist/add", HTTP_POST, handle_whitelist_add);
  server.on("/api/whitelist/remove", HTTP_POST, handle_whitelist_remove);
  server.on("/api/node/command", HTTP_POST, handle_node_command);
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
