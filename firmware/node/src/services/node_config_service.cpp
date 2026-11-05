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
static char cfg_admin_user[32] = NODE_ADMIN_USER;
static char cfg_admin_pass[32] = NODE_ADMIN_PASS;
static char active_token[40] = "";
static unsigned long last_auth_ms = 0;
static int login_fails = 0;
static unsigned long lockout_until_ms = 0;
static bool ota_authorized = false;

// ===================== HTML DASHBOARD =====================

static const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html lang="es"><head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Nodo IoT - Consola de Administracion y Diagnostico RF</title>
<style>
*{margin:0;padding:0;box-sizing:border-box;border-radius:0!important;box-shadow:none!important}
:root{--hdr:#111827;--side:#162234;--side-act:#1e293b;--cisco:#005073;--cisco-h:#003d59;--accent:#00bceb;--ok:#16a34a;--err:#dc2626;--warn:#d97706;--bg:#ebedf0;--panel:#ffffff;--line:#e5e7eb;--line-lt:#f1f3f5;--txt:#1e293b;--muted:#64748b;--th-bg:#f8fafc}
body{font-family:-apple-system,BlinkMacSystemFont,'Segoe UI',Roboto,Arial,sans-serif;background:var(--bg);color:var(--txt);min-height:100vh;font-size:13.5px;line-height:1.5}
.topbar{background:linear-gradient(90deg,#111827 0%,#1a2639 55%,#132f4c 100%);color:#fff;height:48px;display:flex;align-items:center;padding:0 22px 0 0;position:fixed;top:0;left:0;right:0;z-index:200;border:none}
.topbar-brand{width:210px;height:100%;display:flex;flex-direction:column;justify-content:center;padding:0 20px;border-right:1px solid rgba(255,255,255,.08);flex-shrink:0}
.topbar-brand .b-title{font-size:14px;font-weight:700;color:#ffffff;letter-spacing:.4px;line-height:1.2;font-family:Consolas,monospace}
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
.card-body{padding:18px}
.tbl{width:100%;border-collapse:collapse;font-size:13px}
.tbl th{text-align:left;padding:10px 16px;background:var(--th-bg);border-bottom:1px solid var(--line-lt);font-weight:600;color:#475569;font-size:11.5px;white-space:nowrap}
.tbl td{padding:10px 16px;border-bottom:1px solid var(--line-lt);color:var(--txt)}
.tbl tr:last-child td{border-bottom:none}
.tbl .mono{font-family:Consolas,monospace;font-size:12.5px}
.status-grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(230px,1fr));gap:14px;margin-bottom:16px;border:none}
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
.node-badge{font-size:12px;padding:0;font-weight:600;background:transparent!important;color:#334155;border:none;display:inline-flex;align-items:center;gap:6px}
.node-badge::before{content:"";width:7px;height:7px;border-radius:50%!important;background:#64748b;display:inline-block}
.node-badge.on{color:#15803d}.node-badge.on::before{background:#16a34a}
.node-badge.off{color:#b91c1c}.node-badge.off::before{background:#dc2626}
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
.sensor-grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(210px,1fr));gap:12px}
.sensor-card{background:#ffffff;border:none}
.sensor-head{padding:10px 14px;background:var(--th-bg);border-bottom:1px solid var(--line-lt);display:flex;align-items:center;gap:8px}
.sensor-icon{width:8px;height:8px;border-radius:50%!important;display:inline-block;flex-shrink:0;background:#94a3b8}
.sensor-icon.ok{background:var(--ok)}.sensor-icon.er{background:var(--err)}.sensor-icon.off{background:#94a3b8}
.sensor-name{font-weight:700;font-size:11.5px;color:var(--txt);letter-spacing:.2px}
.sensor-body{padding:14px}
.sensor-val{font-size:20px;font-weight:700;font-family:Consolas,monospace;color:var(--txt)}
.sensor-unit{font-size:11.5px;color:var(--muted);font-weight:400}
.sensor-sub{font-size:11.5px;color:var(--muted);margin-top:4px}
.toggle-row{display:flex;align-items:center;justify-content:space-between;padding:10px 0;border-bottom:1px solid var(--line-lt)}
.toggle-row:last-child{border-bottom:none}
.toggle-label{font-size:12.5px;font-weight:600;color:var(--txt)}
.toggle-sub{font-size:11.5px;color:var(--muted);font-family:Consolas,monospace}
.switch{position:relative;width:40px;height:20px;flex-shrink:0}
.switch input{opacity:0;width:0;height:0}
.slider{position:absolute;cursor:pointer;top:0;left:0;right:0;bottom:0;background:#cbd5e1;transition:.2s}
.slider:before{position:absolute;content:"";height:14px;width:14px;left:3px;bottom:3px;background:white;transition:.2s}
input:checked + .slider{background:#005073}
input:checked + .slider:before{transform:translateX(20px)}
.menu-toggle{display:none;background:none;border:none;color:#fff;font-size:18px;cursor:pointer;margin-right:12px}

/* AAA SECURITY OVERLAY STYLES (CISCO ENTERPRISE PALETTE) */
/* PRO UX: TOASTS & CONFIRM MODAL */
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

.copyable{cursor:pointer;transition:color .15s}
.copyable:hover{color:var(--accent)!important;text-decoration:underline}
.auth-overlay{position:fixed;inset:0;background:radial-gradient(circle at 82% 18%,rgba(0,188,235,.22) 0%,transparent 42%),radial-gradient(circle at 18% 85%,rgba(14,116,144,.28) 0%,transparent 48%),linear-gradient(135deg,#07111e 0%,#0c233c 48%,#004b6b 100%);z-index:9999;display:flex;flex-direction:column;justify-content:center;align-items:center;padding:20px}
.auth-overlay.hide{display:none}
.auth-card{width:100%;max-width:390px;background:#ffffff;border:none;overflow:hidden}
.auth-bar{height:4px;background:linear-gradient(90deg,#005073 0%,#00bceb 100%)}
.auth-head{padding:28px 32px 18px;background:linear-gradient(180deg,#f8fafc 0%,#ffffff 100%);border-bottom:1px solid #e2e8f0}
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
  .main{margin-left:0}
  .menu-toggle{display:inline-block}
  .topbar-brand{width:auto;border-right:none;padding:0 12px}
  .topbar-title{display:none}
}
</style></head><body>

<!-- AAA AUTHENTICATION OVERLAY -->
<div id="authOverlay" class="auth-overlay hide">
  <div class="auth-card">
    <div class="auth-bar"></div>
    <div class="auth-head">
      <div class="auth-brand">
        <div class="auth-icon"><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2"><rect x="3" y="11" width="18" height="11" rx="2" ry="2"/><path d="M7 11V7a5 5 0 0 1 10 0v4"/></svg></div>
        <div class="auth-btxt">
          <span class="auth-bname" id="loginNodeTitle">NODO IOT · SEGURIDAD AAA</span>
          <span class="auth-bsub">Consola de Mantenimiento y RF</span>
        </div>
      </div>
      <div class="auth-title">Autenticacion de Operador</div>
      <div class="auth-desc">Ingrese credenciales de administrador para desbloquear la gestion del nodo</div>
    </div>
    <div class="auth-body">
      <div class="auth-err" id="authErr"></div>
      <div class="fg">
        <label>Usuario</label>
        <input id="loginUser" placeholder="Luis" autocomplete="username">
      </div>
      <div class="fg">
        <label>Contrasena</label>
        <input id="loginPass" type="password" placeholder="••••••••••••" autocomplete="current-password" onkeydown="if(event.key==='Enter')doLogin()">
      </div>
      <div style="margin-top:16px">
        <button class="btn btn-primary" id="btnLogin" style="width:100%;justify-content:center;padding:11px;font-size:12px" onclick="doLogin()">Acceder a la Consola</button>
      </div>
    </div>
  </div>
  <div class="auth-footer-txt">ESP32 Industrial Endpoint · Control de Acceso Criptografico NVS</div>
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
<div class="topbar">
  <div class="topbar-brand">
    <div style="display:flex;align-items:center">
      <button class="menu-toggle" onclick="$('sidebar').classList.toggle('open')">&#9776;</button>
      <span class="b-title" id="top_nid">N4</span>
    </div>
    <span class="b-sub">ESP32 · LoRa Endpoint</span>
  </div>
  <div class="topbar-title">Nodo IoT - Consola de Administracion y Diagnostico RF</div>
  <div class="topbar-right">
    <div class="top-kv"><span>Portadora:</span><b id="top_freq">433 MHz</b></div>
    <div class="sep"></div>
    <div class="top-kv"><span>IP AP:</span><b id="top_ip">192.168.4.1</b></div>
    <div class="sep"></div>
    <span class="status-badge on" id="badge">Modo AP</span>
    <div class="sep"></div>
    <div class="top-kv"><span>Operador</span><b id="top_user">Luis</b></div>
    <button class="btn-logout" onclick="doLogout()">Salir</button>
  </div>
</div>

<div class="sidebar" id="sidebar">
  <div class="sidebar-hdr">Supervision Local</div>
  <nav id="nv">
    <a data-p="panel" class="on" onclick="go('panel')">
      <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2"><rect x="3" y="3" width="7" height="7"/><rect x="14" y="3" width="7" height="7"/><rect x="14" y="14" width="7" height="7"/><rect x="3" y="14" width="7" height="7"/></svg>
      Panel de Control
    </a>
    <a data-p="sensores" onclick="go('sensores')">
      <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2"><path d="M12 2v20M17 5H9.5a3.5 3.5 0 0 0 0 7h5a3.5 3.5 0 0 1 0 7H6"/></svg>
      Sensores & Bateria
    </a>
    <a data-p="lora" onclick="go('lora')">
      <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2"><path d="M4.9 19.1C1 15.2 1 8.8 4.9 4.9"/><path d="M7.8 16.2c-2.3-2.3-2.3-6.1 0-8.5"/><circle cx="12" cy="12" r="2"/><path d="M16.2 7.8c2.3 2.3 2.3 6.1 0 8.5"/><path d="M19.1 4.9C23 8.8 23 15.1 19.1 19.1"/></svg>
      Radioenlace LoRa
    </a>
  </nav>
  <div class="sidebar-hdr">Administracion</div>
  <nav>
    <a data-p="config" onclick="go('config')">
      <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2"><circle cx="12" cy="12" r="3"/><path d="M19.4 15a1.65 1.65 0 0 0 .33 1.82l.06.06a2 2 0 0 1 0 2.83 2 2 0 0 1-2.83 0l-.06-.06a1.65 1.65 0 0 0-1.82-.33 1.65 1.65 0 0 0-1 1.51V21a2 2 0 0 1-2 2 2 2 0 0 1-2-2v-.09A1.65 1.65 0 0 0 9 19.4a1.65 1.65 0 0 0-1.82.33l-.06.06a2 2 0 0 1-2.83 0 2 2 0 0 1 0-2.83l.06-.06a1.65 1.65 0 0 0 .33-1.82 1.65 1.65 0 0 0-1.51-1H3a2 2 0 0 1-2-2 2 2 0 0 1 2-2h.09A1.65 1.65 0 0 0 4.6 9a1.65 1.65 0 0 0-.33-1.82l-.06-.06a2 2 0 0 1 0-2.83 2 2 0 0 1 2.83 0l.06.06a1.65 1.65 0 0 0 1.82.33H9a1.65 1.65 0 0 0 1-1.51V3a2 2 0 0 1 2-2 2 2 0 0 1 2 2v.09a1.65 1.65 0 0 0 1 1.51 1.65 1.65 0 0 0 1.82-.33l.06-.06a2 2 0 0 1 2.83 0 2 2 0 0 1 0 2.83l-.06.06a1.65 1.65 0 0 0-.33 1.82V9a1.65 1.65 0 0 0 1.51 1H21a2 2 0 0 1 2 2 2 2 0 0 1-2 2h-.09a1.65 1.65 0 0 0-1.51 1z"/></svg>
      Ajustes de Nodo
    </a>
    <a data-p="tools" onclick="go('tools')">
      <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2"><path d="M14.7 6.3a1 1 0 0 0 0 1.4l1.6 1.6a1 1 0 0 0 1.4 0l3.77-3.77a6 6 0 0 1-7.94 7.94l-6.91 6.91a2.12 2.12 0 0 1-3-3l6.91-6.91a6 6 0 0 1 7.94-7.94l-3.76 3.76z"/></svg>
      Herramientas & OTA
    </a>
  </nav>
</div>

<div class="main">
  <div class="breadcrumb">Nodo LoRa &gt; <b id="pt">Resumen del Sistema</b></div>
  <div class="content">

    <!-- PANEL PAGE -->
    <div id="panel" class="page on">
      <div class="status-grid">
        <div class="status-item">
          <div class="status-top"><div class="status-dot ok" id="ldot"></div><span class="status-label">Transceptor LoRa</span></div>
          <div class="status-value" id="vl">Online</div>
          <div class="status-sub" id="tl">433 MHz</div>
        </div>
        <div class="status-item">
          <div class="status-top"><div class="status-dot ok" id="sdot"></div><span class="status-label">Sensores Activos</span></div>
          <div class="status-value" id="vs">--</div>
          <div class="status-sub" id="ts">--</div>
        </div>
        <div class="status-item">
          <div class="status-top"><div class="status-dot ok" id="ddot"></div><span class="status-label">Ahorro Energia</span></div>
          <div class="status-value" id="vd">--</div>
          <div class="status-sub" id="td">--</div>
        </div>
        <div class="status-item">
          <div class="status-top"><div class="status-dot ok"></div><span class="status-label">Bateria / SoC</span></div>
          <div class="status-value" id="vu2">--</div>
          <div class="status-sub" id="vt">--</div>
        </div>
        <div class="status-item">
          <div class="status-top"><div class="status-dot ok"></div><span class="status-label">Memoria Heap</span></div>
          <div class="status-value" id="vh">--</div>
          <div class="status-sub">SRAM disponible</div>
        </div>
        <div class="status-item">
          <div class="status-top"><div class="status-dot ok"></div><span class="status-label">Uptime</span></div>
          <div class="status-value" id="vu">--</div>
          <div class="status-sub">Tiempo continuo</div>
        </div>
      </div>

      <!-- LORA RF CHAIN OVERVIEW -->
      <div class="card">
        <div class="card-head">Balance de Enlace y Parametros de Operacion LoRa (SX1278)</div>
        <div class="card-body" style="padding:0" id="ndRfBox"></div>
      </div>

      <!-- DIAGNOSTICS & SYSTEM AUDIT -->
      <div class="card">
        <div class="card-head">Auditoria de Subsistemas de Hardware del Nodo</div>
        <div class="card-body" style="padding:0">
          <table class="tbl">
            <thead><tr><th>Subsistema</th><th>Estado</th><th>Metrica Actual</th><th>Diagnostico / Accion</th><th>Control</th></tr></thead>
            <tbody>
              <tr>
                <td class="mono" style="font-weight:700">1. Transceptor Semtech SX1278</td>
                <td><span class="node-badge on" id="nd_lora_st">OK</span></td>
                <td class="mono" id="nd_lora_msg">433.0 MHz / SF7 / BW 125k</td>
                <td>Enlace PHY configurado y en escucha de comandos</td>
                <td><button class="btn btn-outline" style="padding:4px 8px;font-size:10px" onclick="runNodeFix('lora_reset')">Reiniciar Radio</button></td>
              </tr>
              <tr>
                <td class="mono" style="font-weight:700">2. Bus I2C / SPI Sensores</td>
                <td><span class="node-badge on" id="nd_sens_st">OK</span></td>
                <td class="mono" id="nd_sens_msg">6 sensores habilitados</td>
                <td>Lecturas en rango optimo sin errores de bus</td>
                <td><button class="btn btn-outline" style="padding:4px 8px;font-size:10px" onclick="runNodeFix('sensors_reinit')">Escanear I2C</button></td>
              </tr>
              <tr>
                <td class="mono" style="font-weight:700">3. Monitor de Energia INA219</td>
                <td><span class="node-badge on" id="nd_bat_st">OK</span></td>
                <td class="mono" id="nd_bat_msg">3.95V / SoC 95%</td>
                <td>Bateria de polimero de litio en condicion nominal</td>
                <td><button class="btn btn-outline" style="padding:4px 8px;font-size:10px" onclick="go('sensores')">Ver Telemetria</button></td>
              </tr>
            </tbody>
          </table>
          <div id="ndFixStatus" style="padding:8px 12px;background:#f8fafc;border-top:1px solid var(--line);font-size:11px;font-family:Consolas,monospace;color:var(--muted)">Auditor de nodo activo (muestreo cada 2 segundos).</div>
        </div>
      </div>

      <div class="row2">
        <div class="card">
          <div class="card-head">Configuracion Operativa Activa</div>
          <div class="card-body" style="padding:0">
            <table class="tbl">
              <tr><td style="width:45%">Identificador de Nodo</td><td class="mono" id="vid">--</td></tr>
              <tr><td>Punto de Acceso WiFi</td><td class="mono" id="vap">--</td></tr>
              <tr><td>Frecuencia Portadora</td><td class="mono" id="vlf">433 MHz</td></tr>
              <tr><td>Intervalo de Envio</td><td class="mono" id="vsi">--</td></tr>
              <tr><td>Sensores Respondiendo</td><td class="mono" id="vsa">--</td></tr>
            </table>
          </div>
        </div>

        <div class="card">
          <div class="card-head">Habilitacion Rapida de Sensores</div>
          <div class="card-body" style="padding:10px 18px">
            <div class="toggle-row"><span class="toggle-label">Bateria / INA219</span><label class="switch"><input type="checkbox" id="sw0" onchange="toggleSensor(0,this.checked)"><span class="slider"></span></label></div>
            <div class="toggle-row"><span class="toggle-label">Calidad Aire MQ-135</span><label class="switch"><input type="checkbox" id="sw1" onchange="toggleSensor(1,this.checked)"><span class="slider"></span></label></div>
            <div class="toggle-row"><span class="toggle-label">Nivel / HC-SR04</span><label class="switch"><input type="checkbox" id="sw2" onchange="toggleSensor(2,this.checked)"><span class="slider"></span></label></div>
            <div class="toggle-row"><span class="toggle-label">Obstaculo HW-201</span><label class="switch"><input type="checkbox" id="sw3" onchange="toggleSensor(3,this.checked)"><span class="slider"></span></label></div>
            <div class="toggle-row"><span class="toggle-label">Laser VL53L0X ToF</span><label class="switch"><input type="checkbox" id="sw4" onchange="toggleSensor(4,this.checked)"><span class="slider"></span></label></div>
            <div class="toggle-row"><span class="toggle-label">GPS NEO-6M</span><label class="switch"><input type="checkbox" id="sw5" onchange="toggleSensor(5,this.checked)"><span class="slider"></span></label></div>
          </div>
        </div>
      </div>
    </div>

    <!-- SENSORES PAGE -->
    <div id="sensores" class="page">
      <div class="card">
        <div class="card-head">Monitor de Energia y Bateria Li-Ion (Texas Instruments INA219)</div>
        <div class="card-body">
          <div style="display:flex;align-items:center;justify-content:space-between;margin-bottom:8px">
            <span style="font-size:12px;font-weight:600;color:var(--muted)">ESTADO DE CARGA (SoC)</span>
            <span class="mono" id="s_bat_soc" style="font-size:22px;font-weight:700;color:var(--txt)">--%</span>
          </div>
          <div style="background:#e2e8f0;height:12px;overflow:hidden;margin-bottom:14px">
            <div id="s_bat_bar" style="height:100%;width:0%;background:var(--ok);transition:width .3s"></div>
          </div>
          <div class="stats" style="margin-bottom:0">
            <div class="stat"><div class="val" id="s_bat_v">-- V</div><div class="lbl">Voltaje Bateria</div></div>
            <div class="stat"><div class="val" id="s_bat_c">-- mA</div><div class="lbl">Corriente Instantanea</div></div>
            <div class="stat"><div class="val" id="s_bat_p">-- mW</div><div class="lbl">Potencia Consumida</div></div>
            <div class="stat"><div class="val" id="s_bat_rem">-- mAh</div><div class="lbl">Capacidad Remanente</div></div>
            <div class="stat"><div class="val" id="s_bat_cons">-- mAh</div><div class="lbl">Carga Consumida</div></div>
            <div class="stat"><div class="val" id="s_bat_run">-- min</div><div class="lbl">Autonomia Estimada</div></div>
            <div class="stat"><div class="val" id="s_bat_ew">-- mWh</div><div class="lbl">Energia Remanente</div></div>
            <div class="stat"><div class="val" id="s_bat_et">-- mWh</div><div class="lbl">Capacidad Total</div></div>
            <div class="stat"><div class="val" id="s_bat_ec">-- mWh</div><div class="lbl">Energia Consumida</div></div>
          </div>
        </div>
      </div>

      <div class="card">
        <div class="card-head">Telemetria de Sensores Ambientales y de Distancia</div>
        <div class="card-body">
          <div class="sensor-grid">
            <div class="sensor-card">
              <div class="sensor-head"><span class="sensor-icon ok" id="sh1"></span><span class="sensor-name">Calidad de Aire</span></div>
              <div class="sensor-body"><div class="sensor-val" id="s_aq">--</div><div class="sensor-sub">MQ-135 Gas / Humo</div></div>
            </div>
            <div class="sensor-card">
              <div class="sensor-head"><span class="sensor-icon ok" id="sh2"></span><span class="sensor-name">Ultrasonido</span></div>
              <div class="sensor-body"><div class="sensor-val" id="s_dist">-- cm</div><div class="sensor-sub">HC-SR04 Nivel de Llenado</div></div>
            </div>
            <div class="sensor-card">
              <div class="sensor-head"><span class="sensor-icon ok" id="sh3"></span><span class="sensor-name">Obstaculo Infrarrojo</span></div>
              <div class="sensor-body"><div class="sensor-val" id="s_ir">--</div><div class="sensor-sub">HW-201 Detector Digital</div></div>
            </div>
            <div class="sensor-card">
              <div class="sensor-head"><span class="sensor-icon ok" id="sh4"></span><span class="sensor-name">Laser ToF</span></div>
              <div class="sensor-body"><div class="sensor-val" id="s_tof">-- cm</div><div class="sensor-sub">VL53L0X Tiempo de Vuelo</div></div>
            </div>
            <div class="sensor-card">
              <div class="sensor-head"><span class="sensor-icon ok" id="sh5"></span><span class="sensor-name">Posicion GPS</span></div>
              <div class="sensor-body">
                <div class="sensor-val" style="font-size:14px" id="s_gps_lat">--</div>
                <div class="mono" style="font-size:12px;color:var(--muted)" id="s_gps_lon">--</div>
                <div class="sensor-sub">Satelites: <b id="s_gps_sats">--</b> (NEO-6M)</div>
              </div>
            </div>
            <div class="sensor-card">
              <div class="sensor-head"><span class="sensor-icon ok" id="sh0"></span><span class="sensor-name">Estado de Sensores</span></div>
              <div class="sensor-body">
                <div style="font-size:12px;color:var(--muted);line-height:1.7">
                  Habilitados: <span id="se0">INA</span> · <span id="se1">MQ</span> · <span id="se2">US</span> · <span id="se3">IR</span> · <span id="se4">ToF</span> · <span id="se5">GPS</span>
                </div>
              </div>
            </div>
          </div>
        </div>
      </div>

      <div class="row2">
        <div class="card">
          <div class="card-head">Historico de Bateria (SoC % y Corriente mA)</div>
          <div class="card-body" style="padding:0">
            <div class="chart-wrap">
              <div class="chart-hdr"><span id="nch1_val">Bateria: <b>-- %</b></span>
                <div class="chart-legend">
                  <span><i style="background:#15803d"></i>SoC (%)</span>
                  <span><i style="background:#005073"></i>Corriente (mA)</span>
                </div>
              </div>
              <canvas id="cvNodeBat" class="rt-chart"></canvas>
            </div>
          </div>
        </div>

        <div class="card">
          <div class="card-head">Historico de Telemetria (Ultrasonido vs Laser ToF)</div>
          <div class="card-body" style="padding:0">
            <div class="chart-wrap">
              <div class="chart-hdr"><span id="nch2_val">Distancia: <b>-- cm</b></span>
                <div class="chart-legend">
                  <span><i style="background:#005073"></i>Ultrasonido (cm)</span>
                  <span><i style="background:#b45309"></i>Laser ToF (cm)</span>
                  <span><i style="background:#64748b"></i>MQ-135 Gas</span>
                </div>
              </div>
              <canvas id="cvNodeSens" class="rt-chart"></canvas>
            </div>
          </div>
        </div>
      </div>
    </div>

    <!-- LORA PAGE -->
    <div id="lora" class="page">
      <div class="card">
        <div class="card-head">Parametros Fisicos del Transceptor Radio LoRa (SX1278 - SPI)</div>
        <div class="card-body" style="padding:0">
          <div class="stats" style="margin-bottom:0">
            <div class="stat"><div class="val" id="lf">433 MHz</div><div class="lbl">Frecuencia Portadora</div></div>
            <div class="stat"><div class="val" id="ls">--</div><div class="lbl">Estado Transceptor</div></div>
            <div class="stat"><div class="val" id="lr_rssi">-- dBm</div><div class="lbl">Ultimo RSSI RX</div></div>
            <div class="stat"><div class="val" id="lr_snr">-- dB</div><div class="lbl">SNR Demodulacion</div></div>
            <div class="stat"><div class="val" id="lr_noise">-- dBm</div><div class="lbl">Piso de Ruido RF</div></div>
            <div class="stat"><div class="val" id="lr_tx">0</div><div class="lbl">Tramas TX Enviadas</div></div>
            <div class="stat"><div class="val" id="lr_rx">0</div><div class="lbl">Comandos RX Recibidos</div></div>
            <div class="stat"><div class="val" id="lr_qual">--</div><div class="lbl">Calidad Radioenlace</div></div>
          </div>
        </div>
      </div>

      <!-- ANALIZADOR GRAFICO LORA (CISCO INDUSTRIAL STYLE) -->
      <div class="card">
        <div class="card-head">Analizador Grafico de Modulacion CSS, Espectro RF y Parametros Operativos del Transceptor (SX1278)</div>
        <div class="card-body" style="padding:0">
          <div id="rfAnalyzerTop" style="padding:10px 18px;background:#f8fafc;border-bottom:1px solid var(--line-lt);display:flex;justify-content:space-between;align-items:center;flex-wrap:wrap;gap:8px;font-size:12px">
            <div id="rf_sum_bar" class="mono" style="color:#0f172a;font-weight:600">Portadora: 433.000 MHz | SF7 · BW 125 kHz · CR 4/5 · TX 17 dBm | Sensib: -124.5 dBm | Link Budget: 141.5 dB</div>
            <div class="chart-legend">
              <span><i style="background:#005073"></i>Envolvente CSS / RSSI</span>
              <span><i style="background:#0284c7"></i>Barrido Chirp (SF)</span>
              <span><i style="background:#64748b"></i>Piso Ruido</span>
              <span><i style="background:#b91c1c"></i>Sensibilidad RX</span>
            </div>
          </div>

          <div style="display:grid;grid-template-columns:1fr 1fr 1fr;gap:1px;background:var(--line-lt);border-bottom:1px solid var(--line-lt)">
            <!-- 1. Espectro y Modulacion -->
            <div style="background:#fff;padding:14px 16px">
              <div style="font-size:11.5px;font-weight:700;color:#0f172a;margin-bottom:8px">1. Espectro RF (<span id="sp_freq">433.0</span> MHz) y Modulacion CSS</div>
              <canvas id="cvLoraSpectrum" style="width:100%;height:155px;display:block;background:#fff"></canvas>
              <div style="display:flex;justify-content:space-between;font-size:10.5px;font-family:Consolas,monospace;color:var(--muted);margin-top:4px">
                <span id="sp_bw_l">-62.5k</span><span id="sp_fc">433.000 MHz</span><span id="sp_bw_r">+62.5k</span>
              </div>
            </div>

            <!-- 2. Presupuesto de Enlace (Link Budget) -->
            <div style="background:#fff;padding:14px 16px">
              <div style="font-size:11.5px;font-weight:700;color:#0f172a;margin-bottom:12px">2. Presupuesto de Enlace (Link Budget)</div>
              
              <div style="margin-bottom:8px">
                <div style="display:flex;justify-content:space-between;font-size:11.5px;margin-bottom:3px"><span>Potencia TX</span><b class="mono" id="lb_txp">17 dBm</b></div>
                <div style="background:#f1f5f9;height:8px;overflow:hidden"><div id="bar_txp" style="height:100%;width:100%;background:#0284c7"></div></div>
              </div>

              <div style="margin-bottom:8px">
                <div style="display:flex;justify-content:space-between;font-size:11.5px;margin-bottom:3px"><span>Nivel RX (RSSI)</span><b class="mono" id="lb_rssi">-- dBm</b></div>
                <div style="background:#f1f5f9;height:8px;overflow:hidden"><div id="bar_rssi" style="height:100%;width:65%;background:#005073;transition:width .3s"></div></div>
              </div>

              <div style="margin-bottom:8px">
                <div style="display:flex;justify-content:space-between;font-size:11.5px;margin-bottom:3px"><span>Piso Ruido RF</span><b class="mono" id="lb_noise">-- dBm</b></div>
                <div style="background:#f1f5f9;height:8px;overflow:hidden"><div id="bar_noise" style="height:100%;width:72%;background:#64748b;transition:width .3s"></div></div>
              </div>

              <div style="margin-bottom:8px">
                <div style="display:flex;justify-content:space-between;font-size:11.5px;margin-bottom:3px"><span>Sensibilidad <span id="lb_sflbl">SF7</span></span><b class="mono" id="lb_sens">-124.5 dBm</b></div>
                <div style="background:#f1f5f9;height:8px;overflow:hidden"><div id="bar_sens" style="height:100%;width:13%;background:#b91c1c"></div></div>
              </div>

              <div style="margin-bottom:4px">
                <div style="display:flex;justify-content:space-between;font-size:11.5px;margin-bottom:3px"><span>Margen de Enlace</span><b class="mono" id="lb_margin" style="color:#15803d">+63.5 dB</b></div>
                <div style="background:#f1f5f9;height:8px;overflow:hidden"><div id="bar_margin" style="height:100%;width:53%;background:#15803d;transition:width .3s"></div></div>
              </div>
            </div>

            <!-- 3. Parametros Activos del Nodo -->
            <div style="background:#fff;padding:14px 16px">
              <div style="font-size:11.5px;font-weight:700;color:#0f172a;margin-bottom:10px">3. Parametros Activos del Nodo</div>
              <table class="tbl" style="font-size:11.5px">
                <tr><td style="padding:6px 0;color:var(--muted)">Chip / SyncWord</td><td class="mono" style="padding:6px 0;font-weight:600" id="ap_chip">SX1278 · 0x12</td></tr>
                <tr><td style="padding:6px 0;color:var(--muted)">Mod. CSS / FEC</td><td class="mono" style="padding:6px 0;font-weight:600" id="ap_fec">SF7 (128 chips) · CR 4/5</td></tr>
                <tr><td style="padding:6px 0;color:var(--muted)">Ancho de Banda</td><td class="mono" style="padding:6px 0;font-weight:600" id="ap_bw">125 kHz · Lim SNR -7.5 dB</td></tr>
                <tr><td style="padding:6px 0;color:var(--muted)">Tasa de Bits (Rb)</td><td class="mono" style="padding:6px 0;font-weight:600" id="ap_rb">5469 bps</td></tr>
                <tr><td style="padding:6px 0;color:var(--muted)">Tiempo Aire (ToA)</td><td class="mono" style="padding:6px 0;font-weight:600" id="ap_toa">71.9 ms (trama 32B)</td></tr>
                <tr><td style="padding:6px 0;color:var(--muted)">Link Budget Max</td><td class="mono" style="padding:6px 0;font-weight:600" id="ap_lb">141.5 dB (TX 17 dBm)</td></tr>
                <tr><td style="padding:6px 0;color:var(--muted)">Trafico LoRa</td><td class="mono" style="padding:6px 0;font-weight:600" id="ap_traf">RX: 0 · TX: 0 · Calidad: --</td></tr>
              </table>
            </div>
          </div>

          <div id="ndRfChainBox"></div>
        </div>
      </div>

      <div class="card">
        <div class="card-head">Evolucion Temporal de Intensidad RF (RSSI y Piso de Ruido)</div>
        <div class="card-body" style="padding:0">
          <div class="chart-wrap">
            <div class="chart-hdr"><span id="nch3_val">Nivel RF Actual: <b>-- dBm</b></span>
              <div class="chart-legend">
                <span><i style="background:#005073"></i>RSSI Recepcion</span>
                <span><i style="background:#64748b"></i>Piso de Ruido</span>
              </div>
            </div>
            <canvas id="cvNodeRf" class="rt-chart"></canvas>
          </div>
        </div>
      </div>
    </div>

    <!-- CONFIG PAGE -->
    <div id="config" class="page">
      <div class="card">
        <div class="card-head">Identidad y Ciclo de Transmision</div>
        <div class="card-body">
          <div class="row3">
            <div class="fg"><label>Identificador del Nodo (ID)</label><input id="cnid" maxlength="15" placeholder="Ej: N4"><div class="help">ID unico en la red LoRa</div></div>
            <div class="fg"><label>Intervalo de Envio (ms)</label><input id="csi" type="number" min="5000" max="3600000" step="1000" placeholder="30000"><div class="help">Periodo de telemetria periodica</div></div>
            <div class="fg"><label>Modo de Ahorro Deep Sleep</label>
              <select id="cds">
                <option value="0">Desactivado (Siempre Activo)</option>
                <option value="1">Activado (Dormir entre lecturas)</option>
              </select>
              <div class="help">Reduce consumo desconectando CPU</div>
            </div>
          </div>
          <div class="actions">
            <button class="btn btn-primary" onclick="saveNodeId()">Guardar ID</button>
            <button class="btn btn-primary" onclick="saveInterval()">Guardar Intervalo</button>
            <button class="btn btn-primary" onclick="saveDs()">Guardar Deep Sleep</button>
          </div>
        </div>
      </div>

      <div class="card">
        <div class="card-head">Parametros de Capa Fisica LoRa (SX1278 PHY)</div>
        <div class="card-body">
          <div class="row3">
            <div class="fg"><label>Frecuencia Portadora (MHz)</label>
              <select id="clf">
                <option value="433">433 MHz (Banda ISM Principal)</option>
                <option value="434">434 MHz</option>
                <option value="868">868 MHz (Europa)</option>
                <option value="915">915 MHz (America)</option>
              </select>
              <div class="help">Canal RF del transceptor</div>
            </div>
            <div class="fg"><label>Factor de Dispersion (Spreading Factor)</label>
              <select id="clsf">
                <option value="7">SF7 (128 chips/simbolo - Rapido)</option>
                <option value="8">SF8 (256 chips/simbolo)</option>
                <option value="9">SF9 (512 chips/simbolo)</option>
                <option value="10">SF10 (1024 chips/simbolo)</option>
                <option value="11">SF11 (2048 chips/simbolo)</option>
                <option value="12">SF12 (4096 chips - Max alcance)</option>
              </select>
              <div class="help">Compromiso entre velocidad y alcance</div>
            </div>
            <div class="fg"><label>Ancho de Banda (Bandwidth)</label>
              <select id="clbw">
                <option value="62">62.5 kHz</option>
                <option value="125">125 kHz (Estandar LoRa)</option>
                <option value="250">250 kHz</option>
                <option value="500">500 kHz (Alta velocidad)</option>
              </select>
              <div class="help">Ocupacion espectral del canal</div>
            </div>
          </div>

          <div class="row3">
            <div class="fg"><label>Tasa de Codificacion (Coding Rate)</label>
              <select id="clcr">
                <option value="5">4/5 (Sobrecarga 25% - Estandar)</option>
                <option value="6">4/6 (Sobrecarga 50%)</option>
                <option value="7">4/7 (Sobrecarga 75%)</option>
                <option value="8">4/8 (Maxima proteccion 100%)</option>
              </select>
              <div class="help">Proteccion FEC contra ruido</div>
            </div>
            <div class="fg"><label>Potencia de Salida TX (dBm)</label>
              <select id="cltxp">
                <option value="2">2 dBm (1.6 mW)</option>
                <option value="7">7 dBm (5.0 mW)</option>
                <option value="10">10 dBm (10 mW)</option>
                <option value="14">14 dBm (25 mW)</option>
                <option value="17">17 dBm (50 mW - Estandar)</option>
                <option value="20">20 dBm (100 mW - Max)</option>
              </select>
              <div class="help">Potencia de emision en antena</div>
            </div>
            <div class="fg"><label>SyncWord LoRa</label>
              <select id="clsync">
                <option value="18">0x12 (Red Privada - Predeterminado)</option>
                <option value="52">0x34 (Red LoRaWAN Publica)</option>
              </select>
              <div class="help">Filtro de sincronismo de preambulo</div>
            </div>
          </div>
          <div class="actions"><button class="btn btn-primary" onclick="saveLora()">Aplicar Parametros PHY en Caliente</button></div>
        </div>
      </div>

      <div class="card">
        <div class="card-head">Punto de Acceso WiFi Local (Modo AP)</div>
        <div class="card-body">
          <div class="row2">
            <div class="fg"><label>Nombre de Red (SSID AP)</label><input id="caps" maxlength="31" placeholder="IoT-Node-AP"><div class="help">Nombre de la red inalambrica local</div></div>
            <div class="fg"><label>Contrasena WPA2-PSK</label><input id="capp" type="password" maxlength="63" placeholder="Dejar vacio para no cambiar"><div class="help">Minimo 8 caracteres</div></div>
          </div>
          <div class="row2">
            <div class="fg"><label>Canal WiFi (1 - 13)</label><input id="capc" type="number" min="1" max="13" value="1"><div class="help">Canal 2.4 GHz de operacion</div></div>
            <div class="fg"><label>Clientes Concurrentes Maximos</label><input id="capm" type="number" min="1" max="8" value="4"><div class="help">Capacidad maxima de estaciones</div></div>
          </div>
          <div class="actions"><button class="btn btn-primary" onclick="saveAp()">Guardar Parametros AP</button></div>
        </div>
      </div>

      <!-- AAA OPERATOR CREDENTIALS CARD -->
      <div class="card">
        <div class="card-head">Seguridad AAA de Consola Web (Credenciales de Operador)</div>
        <div class="card-body">
          <div class="row2">
            <div class="fg"><label>Usuario Administrador (PRIV-15)</label><input id="cadu" placeholder="Luis" maxlength="30"><div class="help">Usuario requerido para acceso HTTP y API REST</div></div>
            <div class="fg"><label>Nueva Contrasena AAA</label><input id="cadp" type="password" placeholder="Dejar vacio para conservar actual (130798UNSA)"><div class="help">Protege la consola web y la actualizacion inalambrica OTA</div></div>
          </div>
          <div class="actions"><button class="btn btn-primary" onclick="saveAdmin()">Actualizar Credenciales AAA</button></div>
        </div>
      </div>
    </div>

    <!-- TOOLS & OTA PAGE -->
    <div id="tools" class="page">
      <div class="card">
        <div class="card-head">Actualizacion Inalambrica de Firmware (OTA)</div>
        <div class="card-body">
          <p style="font-size:12px;color:var(--muted);margin-bottom:14px">Seleccione una imagen binaria compilada (<b>.bin</b>) para actualizar la memoria Flash del ESP32 a traves de HTTP sin cables:</p>
          <div class="fg">
            <label>Imagen de Firmware (.bin)</label>
            <input id="otaFile" type="file" accept=".bin" style="padding:6px">
          </div>
          <div id="otaProgWrap" style="display:none;margin:14px 0">
            <div style="display:flex;justify-content:space-between;font-size:11.5px;font-weight:700;margin-bottom:4px;font-family:Consolas,monospace">
              <span id="otaStatus">Subiendo firmware...</span><span id="otaPct">0%</span>
            </div>
            <div style="background:#e2e8f0;height:12px;overflow:hidden">
              <div id="otaBar" style="height:100%;width:0%;background:var(--cisco);transition:width .2s"></div>
            </div>
          </div>
          <div class="actions">
            <button class="btn btn-primary" id="btnOta" onclick="uploadOTA()">Cargar y Grabar Firmware</button>
          </div>
        </div>
      </div>

      <div class="card">
        <div class="card-head">Operaciones de Sistema y Mantenimiento</div>
        <div class="card-body">
          <p style="font-size:12px;color:var(--muted);margin-bottom:14px">Acciones administrativas sobre el microcontrolador ESP32 y el almacenamiento NVS:</p>
          <div class="actions" style="margin-top:0">
            <button class="btn btn-primary" onclick="doReboot()">Reiniciar Nodo</button>
            <button class="btn btn-danger" onclick="doReset()">Restaurar NVS de Fabrica</button>
            <button class="btn btn-outline" onclick="doExitAP()">Cerrar Modo AP</button>
          </div>
        </div>
      </div>

      <div class="card">
        <div class="card-head">Especificaciones del Sistema y Firmware</div>
        <div class="card-body" style="padding:0">
          <table class="tbl">
            <tr><td style="width:40%">Revision de Firmware</td><td class="mono">v2.1-INDUSTRIAL (Node AP + AAA Security + OTA)</td></tr>
            <tr><td>Arquitectura MCU</td><td class="mono">Espressif ESP32 Xtensa Dual-Core 240MHz</td></tr>
            <tr><td>Memoria SRAM Libre</td><td class="mono" id="th">--</td></tr>
            <tr><td>Tiempo de Actividad Continua</td><td class="mono" id="tu">--</td></tr>
            <tr><td>Transceptor LoRa</td><td class="mono" id="tf">Semtech SX1278 @ 433 MHz</td></tr>
            <tr><td>Sensores Habilitados</td><td class="mono" id="tsa">--</td></tr>
          </table>
        </div>
      </div>
    </div>

  </div>
</div>

<script>
var $=function(id){return document.getElementById(id)};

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

window.addEventListener('keydown', function(e){
  if(e.key === 'Escape'){
    if(!$('confirmModal').classList.contains('hide')) closeConfirm(false);
  }
  if((e.altKey || e.metaKey) && e.key >= '1' && e.key <= '5'){
    var pages = ['panel','sensores','lora','config','tools'];
    var idx = parseInt(e.key) - 1;
    if(pages[idx]){
      e.preventDefault();
      go(pages[idx]);
    }
  }
});

var authToken=localStorage.getItem('node_token')||sessionStorage.getItem('node_token')||'';
var authUser=localStorage.getItem('node_user')||sessionStorage.getItem('node_user')||'Luis';
if($('loginUser')&&authUser)$('loginUser').value=authUser;

function _fetch(url,opts){
  opts=opts||{};
  opts.headers=opts.headers||{};
  if(authToken){
    opts.headers['X-Auth-Token']=authToken;
    var sep=url.indexOf('?')>=0?'&':'?';
    url=url+sep+'token='+encodeURIComponent(authToken);
  }
  return fetch(url,opts).then(function(r){
    if(r.status===401){
      authToken='';
      localStorage.removeItem('node_token');
      sessionStorage.removeItem('node_token');
      var ov=$('authOverlay');if(ov)ov.classList.remove('hide');
    }
    return r;
  });
}

async function doLogin(){
  var u=$('loginUser').value.trim();
  var p=$('loginPass').value;
  var err=$('authErr');
  err.style.display='none';
  if(!u||!p){
    err.textContent='Ingrese usuario y contrasena';
    err.style.display='block';
    return;
  }
  $('btnLogin').disabled=true;
  try{
    var r=await fetch('/api/login',{
      method:'POST',
      headers:{'Content-Type':'application/json'},
      body:JSON.stringify({user:u,pass:p})
    });
    var d=await r.json();
    $('btnLogin').disabled=false;
    if(r.ok&&d.ok&&d.token){
      authToken=d.token;
      authUser=d.user||u;
      localStorage.setItem('node_token',authToken);
      localStorage.setItem('node_user',authUser);
      sessionStorage.setItem('node_token',authToken);
      sessionStorage.setItem('node_user',authUser);
      if($('top_user'))$('top_user').textContent=authUser;
      if($('cadu'))$('cadu').value=authUser;
      $('loginPass').value='';
      $('authOverlay').classList.add('hide');
      poll();pollSensors();pollRadio();loadCfg();
    }else{
      err.textContent=d.error||'Credenciales AAA invalidas';
      err.style.display='block';
    }
  }catch(e){
    $('btnLogin').disabled=false;
    err.textContent='Error de comunicacion con el nodo';
    err.style.display='block';
  }
}

function doLogout(){
  _fetch('/api/logout',{method:'POST'}).catch(function(){});
  authToken='';
  localStorage.removeItem('node_token');
  sessionStorage.removeItem('node_token');
  $('authOverlay').classList.remove('hide');
  $('loginPass').value='';
}

async function saveAdmin(){
  var u=$('cadu').value.trim(),p=$('cadp').value;
  if(!u){alert('El usuario administrador no puede estar vacio');return}
  if(p.length>0&&p.length<6){alert('La nueva contrasena AAA debe tener al menos 6 caracteres');return}
  var c={admin_user:u,admin_pass:p};
  try{
    var r=await _fetch('/api/config',{
      method:'POST',
      headers:{'Content-Type':'application/json'},
      body:JSON.stringify(c)
    });
    var d=await r.json();
    if(r.ok&&d.ok){
      authUser=u;
      sessionStorage.setItem('node_user',u);
      if($('top_user'))$('top_user').textContent=u;
      $('cadp').value='';
      toast('Credenciales AAA actualizadas en NVS.','success');
    }else toast(d.error||'Error al actualizar credenciales AAA','error');
  }catch(e){toast('Error de red al actualizar credenciales','error');}
}

var T={panel:'Resumen del Sistema',sensores:'Telemetria de Sensores',lora:'Radioenlace LoRa',config:'Ajustes de Nodo',tools:'Herramientas & OTA'};
function go(p, skipHash){
  if(!p || !$(p)) p='panel';
  document.querySelectorAll('.page').forEach(function(x){x.classList.remove('on')});
  document.querySelectorAll('#nv a, nav a').forEach(function(x){x.classList.remove('on')});
  var el=$(p);if(el)el.classList.add('on');
  var navEl=document.querySelector('[data-p="'+p+'"]');if(navEl)navEl.classList.add('on');
  if($('pt'))$('pt').textContent=T[p]||p;
  var sb=$('sidebar');if(sb)sb.classList.remove('open');
  localStorage.setItem('node_tab', p);
  if(!skipHash && window.location.hash !== '#'+p){
    try{ history.replaceState(null,'','#'+p); }catch(e){}
  }
  requestAnimationFrame(function(){ drawNodeCharts(); drawLoraSpectrum(); });
}
window.addEventListener('hashchange',function(){var h=window.location.hash?window.location.hash.substring(1):'';if(h)go(h,true);});
function fmt(s){
  if(s<60)return s+'s';
  if(s<3600)return Math.floor(s/60)+'m '+s%60+'s';
  return Math.floor(s/3600)+'h '+Math.floor((s%3600)/60)+'m';
}

var MAX_PTS=45;
var nhist={soc:[],cur:[],ultra:[],tof:[],mq:[],rssi:[],noise:[]};
function pushNH(a,v){a.push(v);if(a.length>MAX_PTS)a.shift()}

var curLora={lora_ready:true,freq:433,bw:125,sf:7,cr:5,tx_power:17,rssi:0,snr:0,noise:-105,tx_count:0,rx_count:0,quality:'--'};

// CISCO LIGHT THEME PLOTS
function drawNPlot(cid,yMin,yMax,unit,series){
  var cv=$(cid);if(!cv||!cv.offsetWidth)return;
  var dpr=window.devicePixelRatio||1;
  var w=cv.clientWidth,h=cv.clientHeight||190;
  if(cv.width!==w*dpr||cv.height!==h*dpr){cv.width=w*dpr;cv.height=h*dpr}
  var ctx=cv.getContext('2d');
  ctx.save();ctx.scale(dpr,dpr);
  ctx.fillStyle='#ffffff';ctx.fillRect(0,0,w,h);
  var padL=46,padR=16,padT=14,padB=24;
  var pw=w-padL-padR,ph=h-padT-padB;
  ctx.fillStyle='#fafbfc';ctx.fillRect(padL,padT,pw,ph);
  ctx.strokeStyle='#f1f5f9';ctx.lineWidth=1;
  ctx.fillStyle='#64748b';ctx.font='10px Consolas,monospace';ctx.textAlign='right';
  for(var i=0;i<=4;i++){
    var y=Math.round(padT+(ph*i/4))+0.5;
    var val=yMax-((yMax-yMin)*i/4);
    ctx.beginPath();ctx.moveTo(padL,y);ctx.lineTo(w-padR,y);ctx.stroke();
    ctx.fillText(val.toFixed(0)+(unit?' '+unit:''),padL-6,y+3.5);
  }
  ctx.textAlign='center';
  for(var j=0;j<=4;j++){
    var x=Math.round(padL+(pw*j/4))+0.5;
    ctx.beginPath();ctx.moveTo(x,padT);ctx.lineTo(x,padT+ph);ctx.stroke();
    var sec=Math.round((4-j)*22.5);
    ctx.fillText(sec===0?'Ahora':'-'+sec+'s',x,padT+ph+15);
  }
  ctx.strokeStyle='#e2e8f0';ctx.strokeRect(padL+0.5,padT+0.5,pw-1,ph-1);
  series.forEach(function(s){
    var d=s.data;if(!d||!d.length)return;
    ctx.strokeStyle=s.color;ctx.lineWidth=1.8;
    ctx.beginPath();
    for(var k=0;k<d.length;k++){
      var px=padL+(pw*(k/Math.max(1,MAX_PTS-1)));
      var v=Math.max(yMin,Math.min(yMax,d[k]));
      var py=padT+ph-((v-yMin)/(yMax-yMin))*ph;
      if(k===0)ctx.moveTo(px,py);else ctx.lineTo(px,py);
    }
    ctx.stroke();
    var lastIdx=d.length-1;
    var lx=padL+(pw*(lastIdx/Math.max(1,MAX_PTS-1)));
    var lv=Math.max(yMin,Math.min(yMax,d[lastIdx]));
    var ly=padT+ph-((lv-yMin)/(yMax-yMin))*ph;
    ctx.fillStyle=s.color;ctx.beginPath();ctx.arc(lx,ly,3,0,Math.PI*2);ctx.fill();
  });
  ctx.restore();
}

function drawNodeCharts(){
  drawNPlot('cvNodeBat',0,120,'%',[
    {data:nhist.soc,color:'#15803d'},
    {data:nhist.cur,color:'#005073'}
  ]);
  drawNPlot('cvNodeSens',0,250,'cm',[
    {data:nhist.ultra,color:'#005073'},
    {data:nhist.tof,color:'#b45309'},
    {data:nhist.mq,color:'#64748b'}
  ]);
  drawNPlot('cvNodeRf',-140,-20,'dBm',[
    {data:nhist.rssi,color:'#005073'},
    {data:nhist.noise,color:'#64748b'}
  ]);
}

function drawLoraSpectrum(){
  var cv=$('cvLoraSpectrum');if(!cv||!cv.offsetWidth)return;
  var dpr=window.devicePixelRatio||1;
  var w=cv.clientWidth,h=cv.clientHeight||155;
  if(cv.width!==w*dpr||cv.height!==h*dpr){cv.width=w*dpr;cv.height=h*dpr}
  var ctx=cv.getContext('2d');
  ctx.save();ctx.scale(dpr,dpr);
  ctx.fillStyle='#ffffff';ctx.fillRect(0,0,w,h);
  var padL=36,padR=12,padT=10,padB=22;
  var pw=w-padL-padR,ph=h-padT-padB;
  ctx.strokeStyle='#f1f5f9';ctx.lineWidth=1;
  ctx.fillStyle='#94a3b8';ctx.font='9.5px Consolas,monospace';ctx.textAlign='right';
  var dbmLabs=[-20,-50,-80,-110,-140];
  for(var i=0;i<dbmLabs.length;i++){
    var y=Math.round(padT+(ph*i/4))+0.5;
    ctx.beginPath();ctx.moveTo(padL,y);ctx.lineTo(w-padR,y);ctx.stroke();
    ctx.fillText(dbmLabs[i],padL-5,y+3);
  }
  var st=curLora;
  var bwHz=(st.bw===62?62500:st.bw*1000);
  var snrLim={7:-7.5,8:-10.0,9:-12.5,10:-15.0,11:-17.5,12:-20.0}[st.sf]||-7.5;
  var sens=-174+10*Math.log10(bwHz)+6.0+snrLim;
  function dbmToY(dbm){return padT+ph-((Math.max(-140,Math.min(-20,dbm))+140)/120)*ph}
  var ySens=dbmToY(sens);
  ctx.strokeStyle='#b91c1c';ctx.lineWidth=1.2;ctx.setLineDash([4,3]);
  ctx.beginPath();ctx.moveTo(padL,ySens);ctx.lineTo(w-padR,ySens);ctx.stroke();
  ctx.setLineDash([]);
  var yNoise=dbmToY(st.noise);
  ctx.fillStyle='rgba(100,116,139,0.12)';
  ctx.fillRect(padL,yNoise,pw,padT+ph-yNoise);
  ctx.strokeStyle='#64748b';ctx.lineWidth=1;
  ctx.beginPath();ctx.moveTo(padL,yNoise);ctx.lineTo(w-padR,yNoise);ctx.stroke();
  var peakRssi=(st.rssi&&st.rssi!==-127&&st.rssi!==0)?st.rssi:(st.noise+15);
  var yPeak=dbmToY(peakRssi);
  var cx=padL+pw*0.5;
  var spanX=pw*0.38;
  ctx.strokeStyle='#0284c7';ctx.lineWidth=1;ctx.globalAlpha=0.6;
  var chirpCount=Math.min(10,st.sf);
  for(var c=0;c<chirpCount;c++){
    var frac=c/(chirpCount-1);
    var x1=cx-spanX+frac*(spanX*1.8);
    var x2=x1+spanX*0.25;
    ctx.beginPath();ctx.moveTo(x1,yNoise);ctx.lineTo(x2,yPeak+(1-frac)*15);ctx.stroke();
  }
  ctx.globalAlpha=1.0;
  ctx.strokeStyle='#005073';ctx.lineWidth=2;
  ctx.beginPath();
  for(var step=0;step<=pw;step++){
    var px=padL+step;
    var dist=Math.abs(px-cx)/spanX;
    var atten=Math.exp(-2.2*dist*dist);
    var wave=Math.sin((px-padL)*0.25)*2.5;
    var valDbm=st.noise+(peakRssi-st.noise)*atten+wave;
    var py=dbmToY(valDbm);
    if(step===0)ctx.moveTo(px,py);else ctx.lineTo(px,py);
  }
  ctx.stroke();
  ctx.restore();
}

function renderNodeRfBox(){
  var st=curLora;
  var bwHz=(st.bw===62?62500:st.bw*1000);
  var snrLim={7:-7.5,8:-10.0,9:-12.5,10:-15.0,11:-17.5,12:-20.0}[st.sf]||-7.5;
  var sens=-174+10*Math.log10(bwHz)+6.0+snrLim;
  var lb=st.tx_power-sens;
  var rb=st.sf*(bwHz/Math.pow(2,st.sf))*(4.0/st.cr);
  var tsym=(Math.pow(2,st.sf)/bwHz)*1000.0;
  var de=(tsym>=16.0)?1:0;
  var nPld=8+Math.max(Math.ceil((8*32-4*st.sf+44)/(4*(st.sf-2*de)))*st.cr,0);
  var toa=(8+4.25+nPld)*tsym;
  var rssiCur=(st.rssi&&st.rssi!==-127)?st.rssi:st.noise;
  var margin=rssiCur-sens;
  var mw=Math.round(Math.pow(10,st.tx_power/10));

  function toPct(dbm){return Math.max(0,Math.min(100,((dbm+140)/120)*100));}
  var pSens=toPct(sens);
  var pNoise=toPct(st.noise);
  var pRssi=toPct(rssiCur);
  var barLeft=Math.min(pSens,pRssi);
  var barWidth=Math.max(2,pRssi-pSens);

  var qTxt=(st.rx_count===0&&st.rssi===0)?'Sin enlace activo':(margin>=30?'Enlace optimo':(margin>=12?'Enlace estable':'Margen critico'));
  var qCls=(st.rx_count===0&&st.rssi===0)?'off':(margin>=12?'on':'off');

  var h='<div class="rf-chain">';
  h+='<div class="rf-step"><div class="rf-step-hdr"><span>1. Transmisor SX1278</span><span class="node-badge '+(st.lora_ready?'on':'off')+'">'+(st.lora_ready?'Activo':'Fallo')+'</span></div>';
  h+='<div class="rf-step-val">'+st.freq+'.000 MHz</div>';
  h+='<div class="rf-step-sub">Potencia TX: <b>'+st.tx_power+' dBm</b> (~'+mw+' mW) · Portadora ISM</div></div>';

  h+='<div class="rf-step"><div class="rf-step-hdr"><span>2. Modulacion LoRa CSS</span><span>Banda ISM</span></div>';
  h+='<div class="rf-step-val">SF'+st.sf+' / '+st.bw+' kHz</div>';
  h+='<div class="rf-step-sub">'+Math.pow(2,st.sf)+' chips/simb · FEC <b>CR 4/'+st.cr+'</b> · Lim SNR <b>'+snrLim+' dB</b></div></div>';

  h+='<div class="rf-step"><div class="rf-step-hdr"><span>3. Capacidad del Canal</span><span>Payload 32 B</span></div>';
  h+='<div class="rf-step-val">'+Math.round(rb)+' bps</div>';
  h+='<div class="rf-step-sub">Tiempo en aire (ToA): <b>'+toa.toFixed(1)+' ms</b> · Link Budget: <b>'+lb.toFixed(1)+' dB</b></div></div>';

  h+='<div class="rf-step"><div class="rf-step-hdr"><span>4. Recepcion y Margen</span><span class="node-badge '+qCls+'">'+qTxt+'</span></div>';
  h+='<div class="rf-step-val">'+(st.rssi!==0?(st.rssi.toFixed(0)+' dBm'):'En espera')+'</div>';
  h+='<div class="rf-step-sub">'+(st.rssi!==0?('SNR: <b>'+(st.snr>=0?'+':'')+st.snr.toFixed(1)+' dB</b> · Margen: <b>+'+margin.toFixed(1)+' dB</b>'):('Sensibilidad: <b>'+sens.toFixed(1)+' dBm</b>'))+'</div></div>';
  h+='</div>';

  h+='<div class="rf-meter-box">';
  h+='<div class="rf-meter-top"><span><b>Escala Lineal de Potencia en Recepcion (-140 dBm a -20 dBm)</b> — Margen sobre sensibilidad y piso termico</span>';
  h+='<span>Sensibilidad RX: <b>'+sens.toFixed(1)+' dBm</b> · Piso Ruido: <b>'+st.noise.toFixed(0)+' dBm</b></span></div>';
  h+='<div class="rf-track">';
  h+='<div class="rf-zone-cut" style="width:'+pSens.toFixed(1)+'%" title="Bajo umbral de sensibilidad"></div>';
  h+='<div class="rf-zone-noise" style="left:'+pSens.toFixed(1)+'%;width:'+Math.max(0,pNoise-pSens).toFixed(1)+'%" title="Piso de ruido"></div>';
  if(st.rssi!==0)h+='<div class="rf-bar-rssi" style="left:'+barLeft.toFixed(1)+'%;width:'+barWidth.toFixed(1)+'%"></div>';
  h+='</div>';
  h+='<div class="rf-scale"><span>-140 dBm (Corte)</span><span>-120 dBm</span><span>-100 dBm</span><span>-80 dBm</span><span>-60 dBm</span><span>-40 dBm</span><span>-20 dBm (Fuerte)</span></div>';
  h+='<div class="rf-markers">';
  h+='<span>Sensibilidad SF'+st.sf+': <b>'+sens.toFixed(1)+' dBm</b></span>';
  h+='<span>Piso de Ruido: <b>'+st.noise.toFixed(0)+' dBm</b></span>';
  h+='<span>Margen de Enlace: <b>'+(st.rssi!==0?('+'+margin.toFixed(1)+' dB'):'--')+'</b></span>';
  h+='<span>Calidad Link: <b>'+st.quality+'</b></span>';
  h+='</div></div>';

  if($('ndRfBox'))$('ndRfBox').innerHTML=h;
  if($('ndRfChainBox'))$('ndRfChainBox').innerHTML=h;

  if($('rf_sum_bar'))$('rf_sum_bar').textContent='Portadora: '+st.freq+'.000 MHz | SF'+st.sf+' · BW '+st.bw+' kHz · CR 4/'+st.cr+' · TX '+st.tx_power+' dBm | Sensib: '+sens.toFixed(1)+' dBm | Link Budget: '+lb.toFixed(1)+' dB';
  if($('sp_freq'))$('sp_freq').textContent=st.freq+'.0';
  if($('sp_fc'))$('sp_fc').textContent=st.freq+'.000 MHz';
  var halfBw=st.bw===62?'31.2k':(st.bw/2)+'k';
  if($('sp_bw_l'))$('sp_bw_l').textContent='-'+halfBw;
  if($('sp_bw_r'))$('sp_bw_r').textContent='+'+halfBw;

  if($('lb_txp'))$('lb_txp').textContent=st.tx_power+' dBm';
  if($('lb_rssi'))$('lb_rssi').textContent=st.rssi!==0?(st.rssi.toFixed(1)+' dBm'):'-- dBm';
  if($('lb_noise'))$('lb_noise').textContent=st.noise.toFixed(1)+' dBm';
  if($('lb_sflbl'))$('lb_sflbl').textContent='SF'+st.sf;
  if($('lb_sens'))$('lb_sens').textContent=sens.toFixed(1)+' dBm';
  if($('lb_margin')){
    $('lb_margin').textContent=st.rssi!==0?((margin>=0?'+':'')+margin.toFixed(1)+' dB'):'--';
    $('lb_margin').style.color=margin>=20?'#15803d':margin>=10?'#b45309':'#b91c1c';
  }

  if($('bar_rssi'))$('bar_rssi').style.width=pRssi.toFixed(1)+'%';
  if($('bar_noise'))$('bar_noise').style.width=pNoise.toFixed(1)+'%';
  if($('bar_sens'))$('bar_sens').style.width=pSens.toFixed(1)+'%';
  if($('bar_margin'))$('bar_margin').style.width=Math.min(100,Math.max(5,(margin/70)*100)).toFixed(1)+'%';

  if($('ap_chip'))$('ap_chip').textContent='SX1278 · 0x12';
  if($('ap_fec'))$('ap_fec').textContent='SF'+st.sf+' ('+Math.pow(2,st.sf)+' chips) · CR 4/'+st.cr;
  if($('ap_bw'))$('ap_bw').textContent=st.bw+' kHz · Lim SNR '+snrLim+' dB';
  if($('ap_rb'))$('ap_rb').textContent=Math.round(rb)+' bps';
  if($('ap_toa'))$('ap_toa').textContent=toa.toFixed(1)+' ms (trama 32B)';
  if($('ap_lb'))$('ap_lb').textContent=lb.toFixed(1)+' dB (TX '+st.tx_power+' dBm)';
  if($('ap_traf'))$('ap_traf').textContent='RX: '+st.rx_count+' · TX: '+st.tx_count+' · Calidad: '+st.quality;
}

function upd(d){
  var l=d.lora_ready;
  if($('badge')){$('badge').textContent='Modo AP';$('badge').className='status-badge on';}
  if($('top_nid'))$('top_nid').textContent=d.node_id||'N4';
  if($('top_ip'))$('top_ip').textContent=d.ip||'192.168.4.1';
  if($('top_freq'))$('top_freq').textContent=(d.lora_freq||433)+' MHz';

  if($('vl'))$('vl').textContent=l?'Online':'Offline';
  if($('ldot'))$('ldot').className='status-dot '+(l?'ok':'er');
  if($('tl'))$('tl').textContent=(d.lora_freq||433)+' MHz';
  var sc=d.sensors_ok||0;
  if($('vs'))$('vs').textContent=sc+'/'+(d.sensors_enabled||6);
  if($('ts'))$('ts').textContent=(d.sensors_enabled||6)+' sensores habilitados';
  if($('sdot'))$('sdot').className='status-dot '+(sc>=(d.sensors_enabled||6)?'ok':sc>=2?'warn':'er');
  if($('vd'))$('vd').textContent=d.deep_sleep?'Activado':'Desactivado';
  if($('td'))$('td').textContent=d.deep_sleep?'Ahorro de energia':'Siempre activo';
  if($('ddot'))$('ddot').className='status-dot '+(d.deep_sleep?'ok':'warn');
  if($('vu'))$('vu').textContent=fmt(d.uptime||0);
  if($('vh'))$('vh').textContent=d.heap?Math.round(d.heap/1024)+' KB':'--';
  if($('vt'))$('vt').textContent=d.batt_voltage!=null?d.batt_voltage.toFixed(2)+' V':'--';
  if($('vu2'))$('vu2').textContent=d.batt_soc_percent!=null?d.batt_soc_percent.toFixed(1)+'%':'--';

  if($('vid'))$('vid').textContent=d.node_id||'--';
  if($('vap'))$('vap').textContent='192.168.4.1 / '+(d.ap_ssid||'IoT-Node-AP')+' (CH '+(d.ap_ch||1)+')';
  if($('vlf'))$('vlf').textContent=(d.lora_freq||433)+' MHz';
  if($('vsi'))$('vsi').textContent=(d.send_interval||30000)+' ms';
  if($('vsa'))$('vsa').textContent=sc+' de '+(d.sensors_enabled||6);

  if($('lf'))$('lf').textContent=(d.lora_freq||433)+' MHz';
  if($('ls'))$('ls').textContent=l?'Online':'Offline';
  if($('th'))$('th').textContent=d.heap?Math.round(d.heap/1024)+' KB':'--';
  if($('tu'))$('tu').textContent=fmt(d.uptime||0);
  if($('tf'))$('tf').textContent=(d.lora_freq||433)+' MHz';
  if($('tsa'))$('tsa').textContent=(d.sensors_enabled||6)+' de 6';

  if(d.sensor_mask!=null){
    for(var i=0;i<6;i++){var sw=$('sw'+i);if(sw)sw.checked=!!(d.sensor_mask&(1<<i));}
  }

  if($('nd_lora_st')){
    $('nd_lora_st').className='node-badge '+(l?'on':'off');
    $('nd_lora_st').textContent=l?'OK':'FALLO';
    $('nd_lora_msg').textContent=l?('SX1278 sincronizado @ '+(d.lora_freq||433)+' MHz'):'Transceptor no responde en SPI';
  }
  if($('nd_sens_st')){
    var en=d.sensors_enabled||6;
    $('nd_sens_st').className='node-badge '+(sc>=en?'on':'off');
    $('nd_sens_st').textContent=sc>=en?'OK':'ALERTA';
    $('nd_sens_msg').textContent=sc+' de '+en+' sensores respondiendo';
  }
  if($('nd_bat_st')){
    $('nd_bat_st').className='node-badge '+(d.batt_critical?'off':d.batt_low?'off':'on');
    $('nd_bat_st').textContent=d.batt_critical?'CRITICO':d.batt_low?'BAJA':'OK';
    $('nd_bat_msg').textContent=(d.batt_voltage!=null?d.batt_voltage.toFixed(2)+' V':'--')+' (SoC '+(d.batt_soc_percent!=null?d.batt_soc_percent.toFixed(1)+'%':'--')+')';
  }
}

function upds(d){
  if(!d)return;
  function sv(id,v,u){var el=$(id);if(el)el.innerHTML=v+(u?'<span class="sensor-unit"> '+u+'</span>':'');}
  sv('s_bat_v',d.batt_voltage!=null?d.batt_voltage.toFixed(2):'--','V');
  sv('s_bat_c',d.batt_current_ma!=null?d.batt_current_ma.toFixed(1):'--','mA');
  sv('s_bat_p',d.batt_power_mw!=null?d.batt_power_mw.toFixed(0):'--','mW');
  if(d.batt_soc_percent!=null){
    var pct=d.batt_soc_percent;
    if($('s_bat_soc'))$('s_bat_soc').textContent=pct.toFixed(1)+'%';
    if($('s_bat_bar')){
      $('s_bat_bar').style.width=pct+'%';
      $('s_bat_bar').style.background=pct<15?'#dc2626':pct<25?'#d97706':'#16a34a';
    }
    sv('s_bat_rem',d.batt_remaining_mah!=null?d.batt_remaining_mah.toFixed(0):'--','mAh');
    sv('s_bat_cons',d.batt_consumed_mah!=null?d.batt_consumed_mah.toFixed(1):'--','mAh');
    sv('s_bat_run',d.batt_runtime_min!=null?(d.batt_runtime_min>999?'Inf':d.batt_runtime_min.toFixed(0)):'--','min');
    sv('s_bat_ew',d.batt_energy_remaining_mwh!=null?d.batt_energy_remaining_mwh.toFixed(0):'--','mWh');
    sv('s_bat_et',d.batt_energy_total_mwh!=null?d.batt_energy_total_mwh.toFixed(0):'--','mWh');
    sv('s_bat_ec',d.batt_energy_consumed_mwh!=null?d.batt_energy_consumed_mwh.toFixed(1):'--','mWh');
    pushNH(nhist.soc,pct);
    if(d.batt_current_ma!=null)pushNH(nhist.cur,Math.abs(d.batt_current_ma));
    if($('nch1_val'))$('nch1_val').innerHTML='SoC: <b>'+pct.toFixed(1)+'%</b> · Corriente: <b>'+(d.batt_current_ma!=null?d.batt_current_ma.toFixed(1):'--')+' mA</b>';
  }

  sv('s_aq',d.air_quality!=null?d.air_quality:'--','ppm');
  if(d.air_quality!=null)pushNH(nhist.mq,d.air_quality);
  sv('s_dist',d.ultrasonic_cm!=null?d.ultrasonic_cm.toFixed(1):'--','cm');
  if(d.ultrasonic_cm!=null)pushNH(nhist.ultra,d.ultrasonic_cm);
  sv('s_ir',d.ir_obstacle!=null?(d.ir_obstacle?'Detectado':'Libre'):'--','');
  sv('s_tof',d.tof_cm!=null?d.tof_cm.toFixed(1):'--','cm');
  if(d.tof_cm!=null)pushNH(nhist.tof,d.tof_cm);

  if($('nch2_val'))$('nch2_val').innerHTML='Ultrasonido: <b>'+(d.ultrasonic_cm!=null?d.ultrasonic_cm.toFixed(1):'--')+' cm</b> · ToF: <b>'+(d.tof_cm!=null?d.tof_cm.toFixed(1):'--')+' cm</b>';

  sv('s_gps_lat',d.gps_valid?(d.lat!=null?d.lat.toFixed(6):'Sin fix'):'Sin GPS','');
  sv('s_gps_lon',d.gps_valid?(d.lng!=null?d.lng.toFixed(6):'--'):'--','');
  sv('s_gps_sats',d.satellites!=null?d.satellites:'--','');

  function hc(id,ok){var el=$(id);if(el)el.className='sensor-icon '+(ok?'ok':'er');}
  function ec(id,en){var el=$(id);if(el){el.style.color=en?'#15803d':'#94a3b8';el.style.fontWeight=en?'700':'400';}}
  if(d.sensor_health){for(var h=0;h<6;h++)hc('sh'+h,d.sensor_health[h]);}
  if(d.sensor_enabled_arr){for(var e=0;e<6;e++)ec('se'+e,d.sensor_enabled_arr[e]);}

  drawNodeCharts();
}

function updLora(d){
  if(!d)return;
  curLora.lora_ready=!!d.lora_ready;
  if(d.freq)curLora.freq=d.freq;
  if(d.bw)curLora.bw=d.bw;
  if(d.sf)curLora.sf=d.sf;
  if(d.cr){var crNum=parseInt(String(d.cr).replace('4/',''))||5;curLora.cr=crNum;}
  if(d.tx_power!=null)curLora.tx_power=d.tx_power;
  if(d.rssi!=null)curLora.rssi=d.rssi;
  if(d.snr!=null)curLora.snr=d.snr;
  if(d.noise!=null)curLora.noise=d.noise;
  if(d.tx_count!=null)curLora.tx_count=d.tx_count;
  if(d.rx_count!=null)curLora.rx_count=d.rx_count;
  if(d.quality)curLora.quality=d.quality;

  if($('lr_rssi'))$('lr_rssi').textContent=curLora.rssi!==0?(curLora.rssi.toFixed(1)+' dBm'):'-- dBm';
  if($('lr_snr'))$('lr_snr').textContent=(curLora.snr>=0?'+':'')+curLora.snr.toFixed(1)+' dB';
  if($('lr_noise'))$('lr_noise').textContent=curLora.noise.toFixed(1)+' dBm';
  if($('lr_tx'))$('lr_tx').textContent=curLora.tx_count;
  if($('lr_rx'))$('lr_rx').textContent=curLora.rx_count;
  if($('lr_qual'))$('lr_qual').textContent=curLora.quality;

  if(curLora.rssi!==0)pushNH(nhist.rssi,curLora.rssi);
  if(curLora.noise)pushNH(nhist.noise,curLora.noise);
  if($('nch3_val'))$('nch3_val').innerHTML='RSSI: <b>'+(curLora.rssi!==0?(curLora.rssi.toFixed(1)+' dBm'):'--')+'</b> · Ruido: <b>'+curLora.noise.toFixed(1)+' dBm</b>';

  renderNodeRfBox();
  drawLoraSpectrum();
  drawNodeCharts();
}

function poll(){_fetch('/api/status').then(function(r){return r.json()}).then(upd).catch(function(){});}
function pollSensors(){_fetch('/api/sensors').then(function(r){return r.json()}).then(upds).catch(function(){});}
function pollRadio(){_fetch('/api/lora_radio').then(function(r){return r.json()}).then(updLora).catch(function(){});}

async function loadCfg(){
  try{
    var r=await _fetch('/api/config');
    var d=await r.json();
    if($('cnid'))$('cnid').value=d.node_id||'';
    if($('csi'))$('csi').value=d.send_interval||30000;
    if($('cds'))$('cds').value=d.deep_sleep?1:0;
    if($('clf'))$('clf').value=d.lora_freq||433;
    if($('clsf'))$('clsf').value=d.lora_sf||7;
    if($('clbw'))$('clbw').value=Math.round(d.lora_bw/1000)||125;
    if($('clcr'))$('clcr').value=d.lora_cr||5;
    if($('cltxp'))$('cltxp').value=d.lora_txp||17;
    if($('clsync'))$('clsync').value=d.lora_sync||18;
    if($('caps'))$('caps').value=d.ap_ssid||'';
    if($('capc'))$('capc').value=d.ap_ch||1;
    if($('capm'))$('capm').value=d.ap_max||4;
    if($('cadu')&&d.admin_user)$('cadu').value=d.admin_user;
  }catch(e){}
}

async function saveNodeId(){
  var nid=$('cnid').value.trim();
  if(!nid){alert('El ID de nodo no puede estar vacio');return}
  try{
    var r=await _fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({node_id:nid})});
    var d=await r.json();
    if(d.ok){alert('ID de nodo guardado correctamente.');loadCfg();poll();}else alert(d.error||'Error');
  }catch(e){alert('Error al guardar ID');}
}

async function saveInterval(){
  var c={send_interval:parseInt($('csi').value)||30000};
  try{
    var r=await _fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(c)});
    var d=await r.json();
    if(d.ok)alert('Intervalo de transmision guardado.');else alert(d.error||'Error');
  }catch(e){alert('Error al guardar intervalo');}
}

async function saveDs(){
  var c={deep_sleep:parseInt($('cds').value)||0};
  try{
    var r=await _fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(c)});
    var d=await r.json();
    if(d.ok)alert('Modo Deep Sleep guardado.');else alert(d.error||'Error');
  }catch(e){alert('Error al guardar Deep Sleep');}
}

async function saveAp(){
  var p=$('capp').value;
  if(p.length>0&&p.length<8){alert('La contrasena WiFi del AP debe tener al menos 8 caracteres');return}
  var c={ap_ssid:$('caps').value.trim()||'IoT-Node-AP',ap_pass:p,ap_ch:parseInt($('capc').value)||1,ap_max:parseInt($('capm').value)||4};
  try{
    var r=await _fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(c)});
    var d=await r.json();
    if(d.ok){alert('Parametros del punto de acceso AP guardados en NVS.');$('capp').value='';poll();}else alert(d.error||'Error');
  }catch(e){alert('Error al guardar parametros AP');}
}

function runNodeFix(act){
  if($('ndFixStatus'))$('ndFixStatus').textContent='Ejecutando accion correctiva ['+act.toUpperCase()+']...';
  _fetch('/api/fix',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({action:act})})
  .then(function(r){return r.json()}).then(function(d){
    if($('ndFixStatus'))$('ndFixStatus').textContent=d.ok?('OK: '+d.msg):('ERROR: '+(d.error||'Fallo'));
    poll();pollSensors();pollRadio();
  }).catch(function(){if($('ndFixStatus'))$('ndFixStatus').textContent='Error de comunicacion HTTP';});
}

async function saveLora(){
  var c={
    lora_freq:parseInt($('clf').value)||433,
    lora_sf:parseInt($('clsf').value)||7,
    lora_bw:parseInt($('clbw').value)||125,
    lora_cr:parseInt($('clcr').value)||5,
    lora_txp:parseInt($('cltxp').value)||17,
    lora_sync:parseInt($('clsync').value)||18
  };
  try{
    var r=await _fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(c)});
    var d=await r.json();
    if(d.ok){alert('Parametros PHY LoRa aplicados en caliente al SX1278 y guardados en NVS.');poll();pollRadio();}else alert(d.error||'Error');
  }catch(e){alert('Error al aplicar parametros LoRa');}
}

async function toggleSensor(idx,en){
  var c={sensor_mask:0};
  for(var i=0;i<6;i++){c.sensor_mask|=(($('sw'+i).checked||(i===idx&&en))?1:0)<<i;}
  try{
    var r=await _fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(c)});
    var d=await r.json();
    if(!d.ok)alert(d.error||'Error');
  }catch(e){alert('Error al cambiar mascara de sensores');}
}

function doReboot(){if(confirm('Reiniciar el microcontrolador del nodo?'))_fetch('/api/reboot',{method:'POST'}).then(function(){alert('Reiniciando nodo...')});}
function doReset(){if(confirm('Restablecer configuracion de fabrica en NVS?'))_fetch('/api/reset',{method:'POST'}).then(function(){alert('Parametros restaurados de fabrica.');loadCfg();poll();});}
function doExitAP(){if(confirm('Cerrar modo AP y volver al ciclo normal de medicion?'))_fetch('/api/exit_ap',{method:'POST'}).then(function(){alert('Cerrando modo AP...');});}

function uploadOTA(){
  var f=$('otaFile').files[0];
  if(!f){alert('Seleccione un archivo binario .bin primero');return}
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
    }
  };
  xhr.onload=function(){
    $('btnOta').disabled=false;
    try{
      var d=JSON.parse(xhr.responseText);
      if(xhr.status===200&&d.ok){
        $('otaBar').style.background='var(--ok)';
        $('otaStatus').textContent='Actualizacion completada! Reiniciando nodo...';
        setTimeout(function(){location.reload()},8000);
      }else{
        $('otaBar').style.background='var(--err)';
        $('otaStatus').textContent='Error: '+(d.error||'Fallo la actualizacion');
      }
    }catch(e){$('otaBar').style.background='var(--err)';$('otaStatus').textContent='Error de respuesta';}
  };
  xhr.onerror=function(){
    $('btnOta').disabled=false;
    $('otaBar').style.background='var(--err)';
    $('otaStatus').textContent='Error de red durante la subida OTA';
  };
  xhr.open('POST','/api/ota',true);
  if(authToken)xhr.setRequestHeader('X-Auth-Token',authToken);
  xhr.send(fd);
}

var savedTab=(window.location.hash?window.location.hash.substring(1):'')||localStorage.getItem('node_tab')||'panel';
go(savedTab,true);
if(!authToken){
  var ov=$('authOverlay');if(ov)ov.classList.remove('hide');
  setTimeout(function(){
    if($('loginUser')&&$('loginUser').value&&$('loginPass'))$('loginPass').focus();
    else if($('loginUser'))$('loginUser').focus();
  },150);
}else{
  if($('top_user'))$('top_user').textContent=authUser;
  if($('cadu'))$('cadu').value=authUser;
  poll();pollSensors();pollRadio();loadCfg();
}

setInterval(function(){if(authToken)poll();},2000);
setInterval(function(){if(authToken)pollSensors();},2000);
setInterval(function(){if(authToken)pollRadio();},1000);
window.addEventListener('resize',function(){drawNodeCharts();drawLoraSpectrum();});
</script>
</body></html>
)rawliteral";

// ===================== HANDLERS =====================

static void handle_index() {
  server.send_P(200, "text/html", INDEX_HTML);
}

static void handle_status() {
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
  json += ",\"admin_user\":\"" + String(cfg_admin_user) + "\"";
  json += "}";
  server.send(200, "application/json", json);
}

static int extract_int(const String& body, const char* key) {
  int idx = body.indexOf(key);
  if (idx < 0) return -1;
  int start = body.indexOf(':', idx) + 1;
  String numStr = "";
  while (start < (int)body.length() && (isDigit(body[start]) || body[start] == '-')) {
    numStr += body[start++];
  }
  return numStr.length() > 0 ? numStr.toInt() : -1;
}

static String extract_str(const String& body, const char* key) {
  int idx = body.indexOf(key);
  if (idx < 0) return "";
  int start = body.indexOf(':', idx) + 1;
  int q1 = body.indexOf('"', start) + 1;
  int q2 = body.indexOf('"', q1);
  if (q2 > q1) return body.substring(q1, q2);
  return "";
}

static void generate_session_token() {
  uint32_t r1 = esp_random();
  uint32_t r2 = esp_random();
  snprintf(active_token, sizeof(active_token), "%08X%08X", r1, r2);
}

static bool check_auth() {
  if (active_token[0] != '\0') {
    if ((millis() - last_auth_ms) < NODE_SESSION_TIMEOUT_MS) {
      String hdr = server.header("X-Auth-Token");
      String qtk = server.arg("token");
      if ((hdr.length() > 0 && hdr == String(active_token)) ||
          (qtk.length() > 0 && qtk == String(active_token))) {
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
  if (lockout_until_ms > now) {
    unsigned long rem = (lockout_until_ms - now) / 1000UL + 1UL;
    server.send(429, "application/json",
      "{\"ok\":false,\"error\":\"Bloqueo temporal AAA activo por intentos fallidos. Espere " + String(rem) + "s.\"}");
    return;
  }
  String body = server.arg("plain");
  String usr = extract_str(body, "user");
  String psw = extract_str(body, "pass");

  if (usr == String(cfg_admin_user) && psw == String(cfg_admin_pass)) {
    login_fails = 0;
    lockout_until_ms = 0;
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
      lockout_until_ms = now + NODE_LOCKOUT_MS;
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
  if (id == nullptr) return false;
  size_t len = strlen(id);
  if (len == 0 || len > NODE_ID_MAX_LEN) return false;
  for (size_t i = 0; i < len; i++) {
    char c = id[i];
    if (c == ',' || c == '|' || c == '/' || c == '+' || c == '#' ||
        c == ' ' || c == '\t' || c == '\r' || c == '\n') return false;
  }
  return true;
}

static void handle_config_post() {
  if (!require_auth()) return;
  String body = server.arg("plain");

  String adu = extract_str(body, "admin_user");
  String adp = extract_str(body, "admin_pass");
  if (adu.length() > 0) {
    strncpy(cfg_admin_user, adu.c_str(), sizeof(cfg_admin_user) - 1);
  }
  if (adp.length() >= 6) {
    strncpy(cfg_admin_pass, adp.c_str(), sizeof(cfg_admin_pass) - 1);
    ArduinoOTA.setPassword(cfg_admin_pass);
  }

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
  if (ds >= 0) cfg_deep_sleep = ds;

  int sm = extract_int(body, "sensor_mask");
  if (sm >= 0 && sm <= 63) {
    cfg_sensor_mask = (uint8_t)sm;
    sensor_set_mask(cfg_sensor_mask);
  }

  node_config_save();
  if (lora_changed) {
    lora_reconfigure((float)cfg_lora_freq * 1000000.0f, cfg_lora_sf, cfg_lora_bw, cfg_lora_cr, cfg_lora_txp, (uint8_t)cfg_lora_sync);
  }
  server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Configuracion guardada.\"}");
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
  sensor_set_mask(cfg_sensor_mask);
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
    if (!Update.hasError()) {
      if (Update.write(upload.buf, upload.currentSize) != upload.currentSize) {
        ota_error_msg = Update.errorString();
        Serial.printf("[OTA] Error de escritura: %s\n", ota_error_msg.c_str());
      }
    }
  } else if (upload.status == UPLOAD_FILE_END) {
    if (Update.end(true)) {
      ota_success = true;
      Serial.printf("[OTA] Exito: %u bytes escritos. Reiniciando...\n", upload.totalSize);
    } else {
      ota_error_msg = Update.errorString();
      Serial.printf("[OTA] Error al finalizar: %s\n", ota_error_msg.c_str());
    }
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    Update.end();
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
  cfg_sensor_mask = cfg_prefs.getUChar("s_mask", DEFAULT_SENSOR_MASK);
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

int node_config_get_lora_freq() {
  return cfg_lora_freq;
}

int node_config_get_deep_sleep() {
  return cfg_deep_sleep;
}

uint8_t node_config_get_sensor_mask() {
  return cfg_sensor_mask;
}

int node_config_get_wifi_mode() {
  return 1;
}

void node_config_set_ap_request() {
  cfg_prefs.begin("node", false);
  cfg_prefs.putBool("ap_request", true);
  cfg_prefs.end();
}
