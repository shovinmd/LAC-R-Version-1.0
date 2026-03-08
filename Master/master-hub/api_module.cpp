#include "api_module.h"

#include <WebServer.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <Preferences.h>

#include "app_config.h"
#include "app_context.h"
#include "app_types.h"
#include "comms_module.h"
#include "sim800_module.h"
#include "vc02_module.h"

namespace {
WebServer server(80);
Preferences sysPrefs;
bool sysPrefsReady = false;
bool sysVersionLoaded = false;
String sysVersionTag = "v1.0.0";

constexpr const char* SYS_PREF_NAMESPACE = "syscfg";
constexpr const char* SYS_PREF_KEY_VER = "ver";

void ensureSystemPrefsLoaded() {
  if (sysVersionLoaded) return;
  if (!sysPrefsReady) {
    sysPrefsReady = sysPrefs.begin(SYS_PREF_NAMESPACE, false);
  }
  if (sysPrefsReady) {
    const String saved = sysPrefs.getString(SYS_PREF_KEY_VER, "");
    if (saved.length() > 0) {
      sysVersionTag = saved;
    }
  }
  sysVersionLoaded = true;
}

const char INDEX_PAGE[] PROGMEM = R"HTML(
<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8" />
<meta name="viewport" content="width=device-width, initial-scale=1" />
<title>LAC-R Master Dashboard</title>
<style>
:root{
  --bg:#eef6ff;
  --panel:#ffffff;
  --line:#cfe2ff;
  --ink:#0b2b59;
  --muted:#3f5f87;
  --ok:#1570ef;
  --bad:#d92d20;
}
*{box-sizing:border-box}
body{
  margin:0;
  font-family:"Segoe UI",Tahoma,sans-serif;
  color:var(--ink);
  background:linear-gradient(140deg,#dceeff 0%,#eff7ff 40%,#d4e9ff 100%);
}
.wrap{max-width:1080px;margin:0 auto;padding:20px 14px 24px}
.head{display:flex;justify-content:space-between;align-items:center;gap:12px;flex-wrap:wrap;margin-bottom:14px}
.title{font-size:24px;font-weight:700;letter-spacing:.2px}
.stamp{font-size:13px;color:var(--muted)}
.grid{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:12px}
@media(max-width:840px){.grid{grid-template-columns:1fr}}
.card{
  background:var(--panel);
  border:1px solid var(--line);
  border-radius:14px;
  box-shadow:0 8px 22px rgba(11,43,89,.08);
  padding:14px;
}
.card h3{margin:0 0 10px;font-size:15px}
.mode{font-size:30px;font-weight:800;color:var(--ok);line-height:1}
.chips{display:flex;flex-wrap:wrap;gap:8px}
.chip{
  padding:7px 10px;border-radius:999px;border:1px solid var(--line);
  background:#f7fbff;font-size:12px;color:#28507f;
}
.chip b{margin-left:6px}
.kvs{display:grid;grid-template-columns:140px 1fr;row-gap:8px;column-gap:10px;font-size:14px}
.k{color:var(--muted)}
.v{font-weight:600;word-break:break-word}
.status{
  display:flex;justify-content:space-between;align-items:center;
  border:1px solid var(--line);border-radius:10px;padding:8px 10px;background:#f8fbff;font-size:14px
}
.dot{width:10px;height:10px;border-radius:50%;display:inline-block;margin-right:7px}
.ok .dot{background:var(--ok)} .bad .dot{background:var(--bad)}
.mono{font-family:Consolas,monospace}
.small{font-size:12px;color:var(--muted)}
</style>
</head>
<body>
<div class="wrap">
  <div class="head">
    <div>
      <div class="title">LAC-R Master System Status</div>
    </div>
    <div class="chips"></div>
    <div class="stamp" id="stamp">Waiting for data...</div>
  </div>

  <div class="grid">
    <section class="card">
      <h3>Active Mode</h3>
      <div class="mode" id="activeMode">UNKNOWN</div>
      <div class="small">Current operating mode selected by master routing.</div>
      <div class="chips" style="margin-top:10px" id="modeBtns">
        <button class="chip" onclick="setMode('AUTO')">AUTO</button>
        <button class="chip" onclick="setMode('LINE')">LINE</button>
        <button class="chip" onclick="setMode('MANUAL')">MANUAL</button>
        <button class="chip" onclick="setMode('GESTURE')">GESTURE</button>
        <button class="chip" onclick="setMode('HEALTH')">HEALTH</button>
        <button class="chip" onclick="setMode('LOCATION')">LOCATION</button>
      </div>
    </section>

    <section class="card">
      <h3>Network</h3>
      <div class="kvs">
        <div class="k">STA Connected</div><div class="v mono" id="staConnected">-</div>
        <div class="k">STA IP</div><div class="v mono" id="staIp">-</div>
        <div class="k">AP IP</div><div class="v mono" id="apIp">-</div>
        <div class="k">Master mDNS</div><div class="v mono" id="masterMdns">-</div>
        <div class="k">Master mDNS IP</div><div class="v mono" id="masterMdnsIp">-</div>
        <div class="k">CAM IP</div><div class="v mono" id="camIp">-</div>
        <div class="k">CAM URL</div><div class="v mono" id="camUrl">-</div>
        <div class="k">S1 IP</div><div class="v mono" id="s1Ip">-</div>
        <div class="k">S2 IP</div><div class="v mono" id="s2Ip">-</div>
        <div class="k">S4 IP</div><div class="v mono" id="s4Ip">-</div>
      </div>
    </section>

    <section class="card">
      <h3>Communication Health</h3>
      <div id="links" class="chips"></div>
    </section>

    <section class="card">
      <h3>Health Monitor</h3>
      <div class="kvs">
        <div class="k">Status</div><div class="v mono" id="healthState">INACTIVE</div>
      </div>
      <div class="chips" style="margin-top:10px">
        <button class="chip" onclick="setMode('HEALTH')">Start Health</button>
        <button class="chip" onclick="setMode('AUTO')">Stop Health</button>
      </div>
      <div class="small" style="margin-top:8px">Stopping health mode sends final reading SMS to selected saved number.</div>
    </section>

    <section class="card">
      <h3>Events</h3>
      <div class="kvs">
        <div class="k">Last VC Command</div><div class="v mono" id="vcCmd">-</div>
        <div class="k">Event Counter</div><div class="v mono" id="eventCounter">-</div>
        <div class="k">Last Event Age</div><div class="v mono" id="eventAge">-</div>
      </div>
      <div class="small" style="margin-top:8px">Last Event:</div>
      <div class="v mono" id="lastEvent">-</div>
    </section>

    <section class="card">
      <h3>Live Flags</h3>
      <div id="flags"></div>
    </section>

    <section class="card">
      <h3>Core</h3>
      <div class="kvs">
        <div class="k">Device</div><div class="v mono" id="device">-</div>
        <div class="k">Uptime</div><div class="v mono" id="uptime">-</div>
        <div class="k">Last RFID</div><div class="v mono" id="lastRfid">-</div>
      </div>
    </section>
  </div>
</div>

<script>
const linksEl=document.getElementById('links');
const flagsEl=document.getElementById('flags');
const stampEl=document.getElementById('stamp');
const modeBtnsEl=document.getElementById('modeBtns');

function boolChip(name,val){
  return `<span class="chip">${name}<b>${val?'ON':'OFF'}</b></span>`;
}
function statusRow(name,val){
  const cls=val?'ok':'bad';
  return `<div class="status ${cls}"><span><span class="dot"></span>${name}</span><span>${val?'OK':'DOWN'}</span></div>`;
}
function fmtMs(ms){
  if(ms<0) return 'N/A';
  if(ms<1000) return `${ms} ms`;
  const s=Math.floor(ms/1000);
  if(s<60) return `${s}s`;
  const m=Math.floor(s/60), r=s%60;
  if(m<60) return `${m}m ${r}s`;
  const h=Math.floor(m/60), rm=m%60;
  return `${h}h ${rm}m`;
}
function validIp(v){
  if(!v) return false;
  const s=String(v).trim();
  if(!s || s==='0.0.0.0') return false;
  return /^(\d{1,3}\.){3}\d{1,3}$/.test(s);
}
function updateModeButtons(mode){
  const m=(mode||'').toUpperCase();
  const buttons=modeBtnsEl.querySelectorAll('button');
  buttons.forEach((b)=>{
    const on=b.textContent.trim().toUpperCase()===m;
    b.style.background=on?'#1570ef':'#f7fbff';
    b.style.color=on?'#fff':'#28507f';
    b.style.border=on?'1px solid #1570ef':'1px solid #cfe2ff';
  });
}
async function setMode(mode){
  try{
    const r=await fetch('/api/mode/set',{
      method:'POST',
      headers:{'Content-Type':'application/json'},
      body:JSON.stringify({mode})
    });
    if(!r.ok){ throw new Error('mode_set_failed'); }
    await refresh();
  }catch(_){}
}
async function refresh(){
  try{
    const r=await fetch('/api/status',{cache:'no-store'});
    if(!r.ok) throw new Error('status fetch failed');
    const j=await r.json();
    document.getElementById('device').textContent=j.device||'-';
    document.getElementById('uptime').textContent=fmtMs(j.uptime_ms||0);
    document.getElementById('activeMode').textContent=j.active_mode||'UNKNOWN';
    updateModeButtons(j.active_mode||'');
    document.getElementById('healthState').textContent=((j.active_mode||'').toUpperCase()==='HEALTH')?'ACTIVE':'INACTIVE';
    document.getElementById('staConnected').textContent=j.sta_connected?'YES':'NO';
    document.getElementById('staIp').textContent=j.sta_ip||'-';
    document.getElementById('apIp').textContent=j.ap_ip||'-';
    document.getElementById('masterMdns').textContent=j.master_mdns||'-';
    document.getElementById('masterMdnsIp').textContent=j.master_mdns_ip||'-';
    const camDirect=validIp(j.camera_ip)?j.camera_ip:'';
    const camMdnsIp=validIp(j.cam_mdns_ip)?j.cam_mdns_ip:'';
    const camAddr=camDirect||camMdnsIp;
    document.getElementById('camIp').textContent=camAddr||'-';
    document.getElementById('camUrl').innerHTML=(camAddr&&camAddr.length>0)?`<a href="http://${camAddr}/" target="_blank" rel="noopener">http://${camAddr}/</a>`:'-';
    document.getElementById('s1Ip').textContent=j.slave1_ip||j.slave1_mdns_ip||'-';
    const s2Direct=validIp(j.slave2_ip)?j.slave2_ip:'';
    const s2MdnsIp=validIp(j.slave2_mdns_ip)?j.slave2_mdns_ip:'';
    document.getElementById('s2Ip').textContent=s2Direct||s2MdnsIp||'-';
    const s4Direct=validIp(j.slave4_ip)?j.slave4_ip:'';
    const s4MdnsIp=validIp(j.slave4_mdns_ip)?j.slave4_mdns_ip:'';
    document.getElementById('s4Ip').textContent=s4Direct||s4MdnsIp||'-';
    document.getElementById('vcCmd').textContent=`${j.last_vc_name||'Unknown'} (0x${(j.last_vc_cmd||0).toString(16).toUpperCase().padStart(2,'0')})`;
    document.getElementById('eventCounter').textContent=(j.event_counter??'-').toString();
    document.getElementById('eventAge').textContent=fmtMs(j.last_event_age_ms??-1);
    document.getElementById('lastEvent').textContent=j.last_event||'-';
    document.getElementById('lastRfid').textContent=j.last_rfid||'-';
    linksEl.innerHTML=
      boolChip('WiFi',!!j.sta_connected)+
      boolChip('ESP-NOW',!!j.espnow_ready)+
      boolChip('UART',!!j.uart_ready)+
      boolChip('UNO',!!j.uno_ready)+
      boolChip('SIM',!!j.sim_ready)+
      boolChip('SMS',!!j.sms_recent)+
      boolChip('RING',!!j.ring_active);
    flagsEl.innerHTML=[
      statusRow('STA Link',!!j.sta_connected),
      statusRow('ESP-NOW Bus',!!j.espnow_ready),
      statusRow('VC/UNO UART',!!j.uart_ready),
      statusRow('UNO Ready',!!j.uno_ready),
      statusRow('SIM800 Ready',!!j.sim_ready),
      statusRow('Incoming Ring',!!j.ring_active)
    ].join('');
    stampEl.textContent='Updated: '+new Date().toLocaleTimeString();
  }catch(e){
    stampEl.textContent='Dashboard disconnected from /api/status';
  }
}
setInterval(refresh,1000);
refresh();
</script>
</body>
</html>
)HTML";

const char SETTINGS_PAGE[] PROGMEM = R"HTML(
<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8" />
<meta name="viewport" content="width=device-width, initial-scale=1" />
<title>LAC-R Master Settings</title>
<style>
body{margin:0;font-family:"Segoe UI",Tahoma,sans-serif;background:#eef6ff;color:#0b2b59}
.wrap{max-width:980px;margin:0 auto;padding:16px}
.head{display:flex;justify-content:space-between;align-items:center;gap:8px;flex-wrap:wrap}
.link{display:inline-block;text-decoration:none;padding:8px 12px;border-radius:999px;border:1px solid #cfe2ff;background:#fff;color:#28507f;font-size:12px}
.grid{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:12px;margin-top:12px}
@media(max-width:900px){.grid{grid-template-columns:1fr}}
.card{background:#fff;border:1px solid #cfe2ff;border-radius:12px;padding:12px}
.kvs{display:grid;grid-template-columns:140px 1fr;gap:6px 8px}
.k{color:#3f5f87}.v{font-weight:600;word-break:break-word}.mono{font-family:Consolas,monospace}
button{border:1px solid #cfe2ff;background:#f7fbff;color:#28507f;border-radius:10px;padding:8px 10px;cursor:pointer}
input{width:100%;padding:8px;border:1px solid #cfe2ff;border-radius:8px}
pre{background:#f8fbff;border:1px solid #cfe2ff;border-radius:8px;padding:10px;white-space:pre-wrap}
</style>
</head>
<body>
<div class="wrap">
  <div class="head">
    <h2 style="margin:0">Master Settings</h2>
    <a class="link" href="/">Back Dashboard</a>
  </div>
  <div class="grid">
    <section class="card">
      <h3 style="margin-top:0">Wi-Fi</h3>
      <div style="display:flex;gap:8px;flex-wrap:wrap;margin-bottom:8px">
        <button onclick="scanWifi()">Scan</button>
        <button onclick="connectWifi()">Connect Saved</button>
      </div>
      <div class="kvs">
        <div class="k">Configured SSID</div><div class="v mono" id="cfgSsid">-</div>
        <div class="k">Connected</div><div class="v mono" id="wifiConn">-</div>
        <div class="k">STA IP</div><div class="v mono" id="wifiIp">-</div>
      </div>
      <div style="margin-top:10px">
        <input id="ssid" placeholder="SSID" />
      </div>
      <div style="margin-top:8px">
        <input id="pass" placeholder="Password" type="password" />
      </div>
      <div style="margin-top:8px">
        <button onclick="saveWifi()">Save Wi-Fi</button>
      </div>
      <pre id="wifiScan" style="margin-top:10px">No scan yet.</pre>
    </section>
    <section class="card">
      <h3 style="margin-top:0">System Version</h3>
      <div class="kvs">
        <div class="k">Firmware Build</div><div class="v mono" id="fwBuild">-</div>
        <div class="k">Saved Version</div><div class="v mono" id="savedVer">-</div>
      </div>
      <div style="margin-top:10px">
        <input id="verIn" placeholder="Set version (e.g. v1.2.3-emby)" />
      </div>
      <div style="margin-top:8px">
        <button onclick="saveVersion()">Save Version</button>
      </div>
      <pre id="sysOut" style="margin-top:10px">Ready.</pre>
    </section>
  </div>
</div>
<script>
async function loadWifi(){
  try{
    const r=await fetch('/api/wifi/status',{cache:'no-store'});
    const j=await r.json();
    document.getElementById('cfgSsid').textContent=j.configured_ssid||'-';
    document.getElementById('wifiConn').textContent=j.connected?'YES':'NO';
    document.getElementById('wifiIp').textContent=j.sta_ip||'-';
  }catch(_){
    document.getElementById('wifiScan').textContent='Wi-Fi status read failed.';
  }
}
async function scanWifi(){
  const out=document.getElementById('wifiScan');
  out.textContent='Scanning...';
  try{
    const r=await fetch('/api/wifi/scan',{cache:'no-store'});
    const j=await r.json();
    const lines=(j.networks||[]).map(n=>`${n.ssid}  RSSI=${n.rssi} ${n.open?'OPEN':'SECURED'}`);
    out.textContent=lines.length?lines.join('\\n'):'No networks found';
  }catch(_){
    out.textContent='Scan failed.';
  }
}
async function saveWifi(){
  const ssid=document.getElementById('ssid').value.trim();
  const password=document.getElementById('pass').value;
  const out=document.getElementById('wifiScan');
  try{
    const r=await fetch('/api/wifi/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({ssid,password})});
    out.textContent=await r.text();
    await loadWifi();
  }catch(_){
    out.textContent='Save Wi-Fi failed.';
  }
}
async function connectWifi(){
  const out=document.getElementById('wifiScan');
  out.textContent='Connecting...';
  try{
    const r=await fetch('/api/wifi/connect',{method:'POST'});
    out.textContent=await r.text();
    await loadWifi();
  }catch(_){
    out.textContent='Connect failed.';
  }
}
async function loadVersion(){
  try{
    const r=await fetch('/api/system/version',{cache:'no-store'}); const j=await r.json();
    document.getElementById('fwBuild').textContent=j.firmware_build||'-';
    document.getElementById('savedVer').textContent=j.saved_version||'-';
  }catch(_){
    document.getElementById('sysOut').textContent='Version read failed.';
  }
}
async function saveVersion(){
  const version=document.getElementById('verIn').value.trim();
  try{
    const r=await fetch('/api/system/version',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({version})});
    document.getElementById('sysOut').textContent=await r.text();
    await loadVersion();
  }catch(_){
    document.getElementById('sysOut').textContent='Save version failed.';
  }
}
loadWifi(); loadVersion();
</script>
</body>
</html>
)HTML";

String jsonEscape(String value) {
  value.replace("\\", "\\\\");
  value.replace("\"", "\\\"");
  value.replace("\n", "\\n");
  value.replace("\r", "\\r");
  return value;
}

String readBodyField(const String& key) {
  if (server.hasArg(key)) {
    return server.arg(key);
  }
  if (!server.hasArg("plain")) {
    return "";
  }

  const String body = server.arg("plain");
  const String marker = "\"" + key + "\"";
  const int keyPos = body.indexOf(marker);
  if (keyPos < 0) {
    return "";
  }

  const int colonPos = body.indexOf(':', keyPos + marker.length());
  if (colonPos < 0) {
    return "";
  }

  int firstQuote = body.indexOf('"', colonPos + 1);
  if (firstQuote < 0) {
    return "";
  }
  ++firstQuote;

  String out = "";
  bool escaped = false;
  for (int i = firstQuote; i < body.length(); ++i) {
    const char ch = body[i];
    if (escaped) {
      out += ch;
      escaped = false;
      continue;
    }
    if (ch == '\\') {
      escaped = true;
      continue;
    }
    if (ch == '"') {
      break;
    }
    out += ch;
  }

  return out;
}

void sendJson(int code, const String& payload) {
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.sendHeader("Access-Control-Allow-Headers", "Content-Type");
  server.sendHeader("Access-Control-Allow-Methods", "GET,POST,OPTIONS");
  server.send(code, "application/json", payload);
}

void handleOptions() {
  sendJson(204, "");
}

void handlePing() {
  sendJson(200, "{\"ok\":true}");
}

void handleRoot() {
  server.send_P(200, "text/html", INDEX_PAGE);
}

void handleSettingsPage() {
  server.send_P(200, "text/html", SETTINGS_PAGE);
}

void handleStatus() {
  ensureSystemPrefsLoaded();
  const long eventAgeMs = (g_lastEventMs == 0) ? -1L : static_cast<long>(millis() - g_lastEventMs);
  const String masterMdns = String(MASTER_MDNS_HOST) + ".local";
  const String camMdns = String(CAM_MDNS_HOST) + ".local";
  const String s1Mdns = String(SLAVE1_MDNS_HOST) + ".local";
  const String s2Mdns = String(SLAVE2_MDNS_HOST) + ".local";
  const String s3Mdns = String(SLAVE3_MDNS_HOST) + ".local";
  const String s4Mdns = String(SLAVE4_MDNS_HOST) + ".local";
  const String autoMdns = String(AUTO_SLAVE_MDNS_HOST) + ".local";

  const String masterMdnsIp = commsResolveHostCached(masterMdns, false);
  const String camMdnsIp = commsResolveHostCached(camMdns, false);
  const String s1MdnsIp = commsResolveHostCached(s1Mdns, false);
  const String s2MdnsIp = commsResolveHostCached(s2Mdns, false);
  const String s3MdnsIp = commsResolveHostCached(s3Mdns, false);
  const String s4MdnsIp = commsResolveHostCached(s4Mdns, false);
  const String autoMdnsIp = commsResolveHostCached(autoMdns, false);

  String payload = "{";
  payload += "\"device\":\"LACR-Master\",";
  payload += "\"uptime_ms\":" + String(millis()) + ",";
  payload += "\"sta_connected\":" + String(commsIsStaConnected() ? "true" : "false") + ",";
  payload += "\"espnow_ready\":" + String(commsIsEspNowReady() ? "true" : "false") + ",";
  payload += "\"sim_ready\":" + String(simIsReady() ? "true" : "false") + ",";
  payload += "\"sms_recent\":" + String(simHasRecentSms() ? "true" : "false") + ",";
  payload += "\"system_version\":\"" + jsonEscape(sysVersionTag) + "\",";
  payload += "\"sta_ip\":\"" + WiFi.localIP().toString() + "\",";
  payload += "\"ap_ip\":\"" + WiFi.softAPIP().toString() + "\",";
  payload += "\"master_mdns\":\"" + jsonEscape(masterMdns) + "\",";
  payload += "\"master_mdns_ip\":\"" + jsonEscape(masterMdnsIp) + "\",";
  payload += "\"cam_mdns\":\"" + jsonEscape(camMdns) + "\",";
  payload += "\"cam_mdns_ip\":\"" + jsonEscape(camMdnsIp) + "\",";
  payload += "\"slave1_mdns\":\"" + jsonEscape(s1Mdns) + "\",";
  payload += "\"slave1_mdns_ip\":\"" + jsonEscape(s1MdnsIp) + "\",";
  payload += "\"slave1_ip\":\"" + jsonEscape(g_slave1Ip) + "\",";
  payload += "\"slave1_seen\":" + String(g_slave1LastSeenMs > 0 ? "true" : "false") + ",";
  payload += "\"slave1_last_seen_ms\":" + String(g_slave1LastSeenMs) + ",";
  payload += "\"slave2_mdns\":\"" + jsonEscape(s2Mdns) + "\",";
  payload += "\"slave2_mdns_ip\":\"" + jsonEscape(s2MdnsIp) + "\",";
  payload += "\"slave2_ip\":\"" + jsonEscape(g_slave2Ip) + "\",";
  payload += "\"slave2_seen\":" + String(g_slave2LastSeenMs > 0 ? "true" : "false") + ",";
  payload += "\"slave2_last_seen_ms\":" + String(g_slave2LastSeenMs) + ",";
  payload += "\"slave3_mdns\":\"" + jsonEscape(s3Mdns) + "\",";
  payload += "\"slave3_mdns_ip\":\"" + jsonEscape(s3MdnsIp) + "\",";
  payload += "\"slave3_ip\":\"" + jsonEscape(g_slave3Ip) + "\",";
  payload += "\"slave3_seen\":" + String(g_slave3LastSeenMs > 0 ? "true" : "false") + ",";
  payload += "\"slave3_last_seen_ms\":" + String(g_slave3LastSeenMs) + ",";
  payload += "\"slave4_mdns\":\"" + jsonEscape(s4Mdns) + "\",";
  payload += "\"slave4_mdns_ip\":\"" + jsonEscape(s4MdnsIp) + "\",";
  payload += "\"slave4_ip\":\"" + jsonEscape(g_slave4Ip) + "\",";
  payload += "\"slave4_seen\":" + String(g_slave4LastSeenMs > 0 ? "true" : "false") + ",";
  payload += "\"slave4_last_seen_ms\":" + String(g_slave4LastSeenMs) + ",";
  payload += "\"auto_mdns\":\"" + jsonEscape(autoMdns) + "\",";
  payload += "\"auto_mdns_ip\":\"" + jsonEscape(autoMdnsIp) + "\",";
  payload += "\"camera_ip\":\"" + jsonEscape(g_camIp) + "\",";
  payload += "\"camera_seen\":" + String(g_camLastSeenMs > 0 ? "true" : "false") + ",";
  payload += "\"camera_last_seen_ms\":" + String(g_camLastSeenMs) + ",";
  payload += "\"ring_active\":" + String(g_ringActive ? "true" : "false") + ",";
  payload += "\"uart_ready\":" + String(g_uartReady ? "true" : "false") + ",";
  payload += "\"uno_ready\":" + String(g_unoReady ? "true" : "false") + ",";
  payload += "\"active_mode\":\"" + jsonEscape(g_activeMode) + "\",";
  payload += "\"last_rfid\":\"" + jsonEscape(g_lastRfidUid) + "\",";
  payload += "\"last_vc_cmd\":" + String(g_lastVcCmd) + ",";
  payload += "\"last_vc_name\":\"" + jsonEscape(g_lastVcName) + "\",";
  payload += "\"last_event\":\"" + jsonEscape(g_lastEventText) + "\",";
  payload += "\"last_event_ms\":" + String(g_lastEventMs) + ",";
  payload += "\"last_event_age_ms\":" + String(eventAgeMs) + ",";
  payload += "\"event_counter\":" + String(g_eventCounter);
  payload += "}";

  sendJson(200, payload);
}

void handleWifiStatus() {
  String payload = "{";
  payload += "\"has_credentials\":" + String(commsHasStaCredentials() ? "true" : "false") + ",";
  payload += "\"configured_ssid\":\"" + jsonEscape(commsGetStaSsid()) + "\",";
  payload += "\"connected\":" + String(commsIsStaConnected() ? "true" : "false") + ",";
  payload += "\"connected_ssid\":\"" + jsonEscape(WiFi.SSID()) + "\",";
  payload += "\"sta_ip\":\"" + WiFi.localIP().toString() + "\",";
  payload += "\"ap_ssid\":\"" + jsonEscape(String(WIFI_AP_SSID)) + "\",";
  payload += "\"ap_ip\":\"" + WiFi.softAPIP().toString() + "\"";
  payload += "}";

  sendJson(200, payload);
}

void handleSystemVersionGet() {
  ensureSystemPrefsLoaded();
  String payload = "{";
  payload += "\"saved_version\":\"" + jsonEscape(sysVersionTag) + "\",";
  payload += "\"firmware_build\":\"" + jsonEscape(String(__DATE__) + " " + String(__TIME__)) + "\"";
  payload += "}";
  sendJson(200, payload);
}

void handleSystemVersionSet() {
  ensureSystemPrefsLoaded();
  const String version = readBodyField("version");
  if (version.length() == 0) {
    sendJson(400, "{\"ok\":false,\"error\":\"version_required\"}");
    return;
  }
  sysVersionTag = version;
  if (sysPrefsReady) {
    sysPrefs.putString(SYS_PREF_KEY_VER, sysVersionTag);
  }
  String payload = "{";
  payload += "\"ok\":true,";
  payload += "\"saved_version\":\"" + jsonEscape(sysVersionTag) + "\"";
  payload += "}";
  sendJson(200, payload);
}

void handleWifiScan() {
  const int count = commsScanNetworks();
  String payload = "{";
  payload += "\"count\":" + String(count) + ",";
  payload += "\"networks\":[";

  const int safeCount = (count < 0) ? 0 : count;
  const int maxItems = (safeCount > 12) ? 12 : safeCount;
  for (int i = 0; i < maxItems; ++i) {
    if (i > 0) {
      payload += ",";
    }
    payload += "{";
    payload += "\"ssid\":\"" + jsonEscape(commsGetScanSsid(i)) + "\",";
    payload += "\"rssi\":" + String(commsGetScanRssi(i)) + ",";
    payload += "\"open\":" + String(commsGetScanOpen(i) ? "true" : "false");
    payload += "}";
  }

  payload += "]";
  payload += "}";
  sendJson(200, payload);
}

void handleWifiConfig() {
  const String ssid = readBodyField("ssid");
  const String password = readBodyField("password");

  if (ssid.length() == 0) {
    sendJson(400, "{\"ok\":false,\"error\":\"ssid_required\"}");
    return;
  }

  commsSetStaCredentials(ssid, password);
  String payload = "{\"ok\":true,\"configured_ssid\":\"" + jsonEscape(commsGetStaSsid()) + "\"}";
  sendJson(200, payload);
}

void handleWifiConnect() {
  if (!commsHasStaCredentials()) {
    sendJson(400, "{\"ok\":false,\"error\":\"missing_credentials\"}");
    return;
  }

  const bool connected = commsConnectSta(15000);
  String payload = "{";
  payload += "\"ok\":" + String(connected ? "true" : "false") + ",";
  payload += "\"connected\":" + String(commsIsStaConnected() ? "true" : "false") + ",";
  payload += "\"connected_ssid\":\"" + jsonEscape(WiFi.SSID()) + "\",";
  payload += "\"sta_ip\":\"" + WiFi.localIP().toString() + "\"";
  payload += "}";
  sendJson(200, payload);
}

void handleCameraStatus() {
  String payload = "{";
  payload += "\"host\":\"" + jsonEscape(commsGetCameraHost()) + "\",";
  payload += "\"port\":" + String(commsGetCameraPort()) + ",";
  payload += "\"sta_connected\":" + String(commsIsStaConnected() ? "true" : "false");
  payload += "}";
  sendJson(200, payload);
}

void handleCameraConfig() {
  const String host = readBodyField("host");
  const String portText = readBodyField("port");
  const uint16_t port = static_cast<uint16_t>(portText.toInt());

  if (host.length() == 0 || port == 0) {
    sendJson(400, "{\"ok\":false,\"error\":\"host_or_port_invalid\"}");
    return;
  }

  commsSetCameraEndpoint(host, port);
  String payload = "{";
  payload += "\"ok\":true,";
  payload += "\"host\":\"" + jsonEscape(commsGetCameraHost()) + "\",";
  payload += "\"port\":" + String(commsGetCameraPort());
  payload += "}";
  sendJson(200, payload);
}

void handleCameraControl() {
  const String command = readBodyField("command");
  const String cmd = command.length() > 0 ? command : readBodyField("cmd");
  if (cmd.length() == 0) {
    sendJson(400, "{\"ok\":false,\"error\":\"command_required\"}");
    return;
  }

  const bool ok = commsSendCameraCommand(cmd, 0);
  String payload = "{";
  payload += "\"ok\":" + String(ok ? "true" : "false") + ",";
  payload += "\"command\":\"" + jsonEscape(cmd) + "\"";
  payload += "}";
  sendJson(ok ? 200 : 503, payload);
}

String normalizeModeText(const String& input) {
  String upper = input;
  upper.trim();
  upper.toUpperCase();
  if (upper == "AUTO" || upper == "MODE:AUTO") return "MODE:AUTO";
  if (upper == "LINE" || upper == "MODE:LINE") return "MODE:LINE";
  if (upper == "MANUAL" || upper == "MODE:MANUAL") return "MODE:MANUAL";
  if (upper == "GESTURE" || upper == "MODE:GESTURE") return "MODE:GESTURE";
  if (upper == "HEALTH" || upper == "MODE:HEALTH") return "MODE:HEALTH";
  if (upper == "LOCATION" || upper == "MODE:LOCATION") return "MODE:LOCATION";
  if (upper == "MAP" || upper == "MODE:MAP") return "MODE:MAP";
  if (upper == "EMERGENCY" || upper == "MODE:EMERGENCY") return "MODE:EMERGENCY";
  return "";
}

void applyModeSelection(const String& canonicalMode) {
  const String prevMode = g_activeMode;
  setActiveMode(canonicalMode);
  const bool isHealth = canonicalMode == "MODE:HEALTH";
  commsSetHealthModeFlag(isHealth);
  if (!isHealth && prevMode == "HEALTH") {
    commsNotifyHealthStopped();
  }
  // Broadcast mode so Slave4 and listeners update immediately.
  // Send twice for reliability on busy ESP-NOW links.
  publishNow(MSG_EVENT, 0x30, canonicalMode);
  delay(20);
  publishNow(MSG_EVENT, 0x30, canonicalMode);
  // Keep UNO/Slave2 UART path in sync.
  if (canonicalMode == "MODE:GESTURE") {
    vcForwardModeOverride("MODE:MANUAL");
  } else {
    vcForwardModeOverride(canonicalMode);
  }
  publishNow(MSG_EVENT, 0x30, "ACK:" + canonicalMode);
  logEvent("WEB MODE SET: " + canonicalMode);
}

void handleModeSet() {
  const String modeIn = readBodyField("mode");
  const String canonicalMode = normalizeModeText(modeIn);
  if (canonicalMode.length() == 0) {
    sendJson(400, "{\"ok\":false,\"error\":\"mode_invalid\"}");
    return;
  }

  applyModeSelection(canonicalMode);
  String payload = "{";
  payload += "\"ok\":true,";
  payload += "\"mode\":\"" + jsonEscape(g_activeMode) + "\"";
  payload += "}";
  sendJson(200, payload);
}

void handleContactsStatus() {
  String payload = "{";
  payload += "\"selected_index\":" + String(simGetSelectedContactIndex()) + ",";
  payload += "\"last_called\":\"" + jsonEscape(simGetLastCalledNumber()) + "\",";
  payload += "\"contacts\":[";

  for (int i = 0; i < SIM_CONTACT_MAX; ++i) {
    if (i > 0) {
      payload += ",";
    }
    payload += "{";
    payload += "\"index\":" + String(i) + ",";
    payload += "\"number\":\"" + jsonEscape(simGetContact(i)) + "\"";
    payload += "}";
  }
  payload += "]";
  payload += "}";
  sendJson(200, payload);
}

void handleContactsSet() {
  const int index = readBodyField("index").toInt();
  const String number = readBodyField("number");
  if (index < 0 || index >= SIM_CONTACT_MAX) {
    sendJson(400, "{\"ok\":false,\"error\":\"index_invalid\"}");
    return;
  }

  if (!simSetContact(index, number)) {
    sendJson(500, "{\"ok\":false}");
    return;
  }

  String payload = "{";
  payload += "\"ok\":true,";
  payload += "\"index\":" + String(index) + ",";
  payload += "\"number\":\"" + jsonEscape(simGetContact(index)) + "\"";
  payload += "}";
  sendJson(200, payload);
}

void handleContactsSelect() {
  const int index = readBodyField("index").toInt();
  if (!simSetSelectedContactIndex(index)) {
    sendJson(400, "{\"ok\":false,\"error\":\"index_invalid\"}");
    return;
  }

  String payload = "{";
  payload += "\"ok\":true,";
  payload += "\"selected_index\":" + String(simGetSelectedContactIndex()) + ",";
  payload += "\"selected_number\":\"" + jsonEscape(simGetContact(simGetSelectedContactIndex())) + "\"";
  payload += "}";
  sendJson(200, payload);
}

void handleContactsDialSelected() {
  const bool ok = simMakeCallSelected();
  String payload = "{";
  payload += "\"ok\":" + String(ok ? "true" : "false");
  payload += "}";
  sendJson(ok ? 200 : 400, payload);
}

void handleContactsDialLast() {
  const bool ok = simMakeCallLast();
  String payload = "{";
  payload += "\"ok\":" + String(ok ? "true" : "false");
  payload += "}";
  sendJson(ok ? 200 : 400, payload);
}

bool forwardVisionPayloadToSlave(const String& body, uint16_t port) {
  HTTPClient http;
  WiFiClient client;
  const String url = "http://" + String(VISION_SLAVE_HOST) + ":" + String(port) + "/api/vision/frame";
  if (!http.begin(client, url)) {
    return false;
  }
  http.setConnectTimeout(1800);
  http.setTimeout(8000);
  http.addHeader("Content-Type", "application/json");
  const int rc = http.POST(body);
  const String resp = http.getString();
  http.end();

  Serial.printf("Vision relay -> %s:%u rc=%d\n", VISION_SLAVE_HOST, port, rc);
  if (resp.length() > 0) {
    Serial.println(resp);
  }
  return rc >= 200 && rc < 300;
}

void handleVisionRelay() {
  if (!server.hasArg("plain")) {
    sendJson(400, "{\"ok\":false,\"error\":\"missing_json_body\"}");
    return;
  }
  const String body = server.arg("plain");
  if (body.indexOf("\"image_b64\"") < 0) {
    sendJson(400, "{\"ok\":false,\"error\":\"image_b64_required\"}");
    return;
  }

  bool ok = forwardVisionPayloadToSlave(body, VISION_SLAVE_PORT);
  if (!ok && VISION_SLAVE_PORT != 80) {
    ok = forwardVisionPayloadToSlave(body, 80);
  }

  String payload = "{";
  payload += "\"ok\":" + String(ok ? "true" : "false") + ",";
  payload += "\"target\":\"" + String(VISION_SLAVE_HOST) + "\"";
  payload += "}";
  sendJson(ok ? 200 : 503, payload);
}

void handleNotFound() {
  sendJson(404, "{\"error\":\"not_found\"}");
}
}

void apiInit() {
  server.on("/", HTTP_GET, handleRoot);
  server.on("/index.html", HTTP_GET, handleRoot);
  server.on("/settings", HTTP_GET, handleSettingsPage);
  server.on("/settings.html", HTTP_GET, handleSettingsPage);
  server.on("/api/ping", HTTP_OPTIONS, handleOptions);
  server.on("/api/ping", HTTP_GET, handlePing);
  server.on("/api/status", HTTP_OPTIONS, handleOptions);
  server.on("/api/status", HTTP_GET, handleStatus);
  server.on("/api/system/version", HTTP_OPTIONS, handleOptions);
  server.on("/api/system/version", HTTP_GET, handleSystemVersionGet);
  server.on("/api/system/version", HTTP_POST, handleSystemVersionSet);
  server.on("/api/wifi/status", HTTP_OPTIONS, handleOptions);
  server.on("/api/wifi/status", HTTP_GET, handleWifiStatus);
  server.on("/api/wifi/scan", HTTP_OPTIONS, handleOptions);
  server.on("/api/wifi/scan", HTTP_GET, handleWifiScan);
  server.on("/api/wifi/config", HTTP_OPTIONS, handleOptions);
  server.on("/api/wifi/config", HTTP_POST, handleWifiConfig);
  server.on("/api/wifi/connect", HTTP_OPTIONS, handleOptions);
  server.on("/api/wifi/connect", HTTP_POST, handleWifiConnect);
  server.on("/api/camera/status", HTTP_OPTIONS, handleOptions);
  server.on("/api/camera/status", HTTP_GET, handleCameraStatus);
  server.on("/api/camera/config", HTTP_OPTIONS, handleOptions);
  server.on("/api/camera/config", HTTP_POST, handleCameraConfig);
  server.on("/api/camera/control", HTTP_OPTIONS, handleOptions);
  server.on("/api/camera/control", HTTP_POST, handleCameraControl);
  server.on("/api/mode/set", HTTP_OPTIONS, handleOptions);
  server.on("/api/mode/set", HTTP_POST, handleModeSet);
  server.on("/api/contacts/status", HTTP_OPTIONS, handleOptions);
  server.on("/api/contacts/status", HTTP_GET, handleContactsStatus);
  server.on("/api/contacts/set", HTTP_OPTIONS, handleOptions);
  server.on("/api/contacts/set", HTTP_POST, handleContactsSet);
  server.on("/api/contacts/select", HTTP_OPTIONS, handleOptions);
  server.on("/api/contacts/select", HTTP_POST, handleContactsSelect);
  server.on("/api/contacts/dial_selected", HTTP_OPTIONS, handleOptions);
  server.on("/api/contacts/dial_selected", HTTP_POST, handleContactsDialSelected);
  server.on("/api/contacts/dial_last", HTTP_OPTIONS, handleOptions);
  server.on("/api/contacts/dial_last", HTTP_POST, handleContactsDialLast);
  server.on("/api/vision/relay", HTTP_OPTIONS, handleOptions);
  server.on("/api/vision/relay", HTTP_POST, handleVisionRelay);
  server.onNotFound(handleNotFound);
  server.begin();
  Serial.println("HTTP API ready on port 80");
}

void apiHandle() {
  server.handleClient();
}
