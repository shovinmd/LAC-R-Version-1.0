#include <Arduino.h>
#include <Wire.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <WebServer.h>
#include <Adafruit_PWMServoDriver.h>

// Slave2 ESP32 pins
// PCA9685 servo driver is on I2C.
// Use safe GPIOs for classic ESP32 dev boards.
constexpr int PIN_I2C_SDA = 21;
constexpr int PIN_I2C_SCL = 22;
// Only onboard status LED is used (GPIO2).
constexpr int PIN_STATUS_LED = 2;
constexpr int PIN_RGB_R = -1;
constexpr int PIN_RGB_G = -1;
constexpr int PIN_RGB_B = PIN_STATUS_LED;
constexpr bool STATUS_LED_ACTIVE_LOW = false;
constexpr uint32_t STATUS_LED_BREATH_PERIOD_MS = 2200;
constexpr uint32_t STATUS_LED_FAST_BLINK_MS = 140;

// PCA9685 channels (6 servos total)
constexpr uint8_t CH_RIGHT_SHOULDER = 0;
constexpr uint8_t CH_RIGHT_ELBOW = 1;
constexpr uint8_t CH_RIGHT_GRIP = 2;
constexpr uint8_t CH_LEFT_SHOULDER = 3;
constexpr uint8_t CH_LEFT_ELBOW = 4;
constexpr uint8_t CH_LEFT_GRIP = 5;
constexpr bool ENABLE_SERVO_6_LEFT_GRIP = true;  // set true if 6th servo is connected

// Servo pulse range for SG90-like servos at 50Hz
constexpr uint16_t SERVO_MIN = 120;
constexpr uint16_t SERVO_MAX = 520;

// Motion limits
constexpr int MIN_ANGLE = 0;
constexpr int MAX_ANGLE = 180;

// Flex calibration (adjust after first test if needed)
constexpr int FLEX_RAW_MIN = 900;
constexpr int FLEX_RAW_MAX = 2600;
constexpr uint32_t POSE_MAGIC = 0x4C414332;  // "LAC2"
constexpr uint8_t ESPNOW_CHANNEL = 0;        // dynamic channel (match STA/AP runtime)
constexpr unsigned long SWEEP_AFTER_LINK_DELAY_MS = 1000;
constexpr const char* WEB_WIFI_SSID = "LAC-R";
constexpr const char* WEB_WIFI_PASS = "YOUR_WIFI_PASSWORD";

// Provided MAC addresses
// Controller ESP32-C3: 98:3D:AE:51:66:30
static const uint8_t CTRL_MAC[6] = {0x98, 0x3D, 0xAE, 0x51, 0x66, 0x30};
// Master ESP32 MAC
static const uint8_t MASTER_MAC[6] = {0xD4, 0xE9, 0xF4, 0xF9, 0xEB, 0xE4};
// Slave2 ESP32 expected STA MAC: 34:5F:45:A7:E9:E4
static const uint8_t SLAVE2_MAC_EXPECTED[6] = {0x34, 0x5F, 0x45, 0xA7, 0xE9, 0xE4};
static const uint8_t BROADCAST_MAC[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

Adafruit_PWMServoDriver pwm(0x40);
WebServer web(80);

struct PosePacket {
  uint32_t magic;
  float pitchDeg;
  float rollDeg;
  uint16_t flexRaw;
  uint32_t seq;
};

struct MasterMsg {
  uint8_t type;
  uint8_t code;
  char text[64];
};

volatile bool poseUpdated = false;
PosePacket latestPose{};
unsigned long lastRxMs = 0;

float smoothPitch = 0.0f;
float smoothRoll = 0.0f;
int smoothFlex = FLEX_RAW_MIN;
bool controllerLinked = false;
bool startupSweepDone = false;
bool espNowReady = false;

enum class ControlMode : uint8_t { GESTURE = 0, WEB_MANUAL = 1 };
ControlMode controlMode = ControlMode::GESTURE;
int webRightShoulder = 0;
int webRightElbow = 0;
int webRightGrip = 0;
int webLeftShoulder = 45;
int webLeftElbow = 0;
int webLeftGrip = 45;
String lastMasterLog = "boot";
unsigned long lastIpReportMs = 0;
unsigned long wifiBlinkUntilMs = 0;
bool wifiWasConnected = false;

enum class ArmOverride : uint8_t { NONE = 0, HAND_UP = 1, HAND_DOWN = 2 };
ArmOverride armOverride = ArmOverride::NONE;
unsigned long armOverrideUntilMs = 0;
constexpr unsigned long ARM_OVERRIDE_HOLD_MS = 2000;
void triggerArmOverride(ArmOverride mode);

char uartLine[64];
uint8_t uartLineLen = 0;
uint8_t vcState = 0;

void setRgb(bool r, bool g, bool b) {
  if (PIN_RGB_R >= 0) digitalWrite(PIN_RGB_R, r ? HIGH : LOW);
  if (PIN_RGB_G >= 0) digitalWrite(PIN_RGB_G, g ? HIGH : LOW);
  if (PIN_RGB_B >= 0) digitalWrite(PIN_RGB_B, b ? HIGH : LOW);
}

void writeStatusLed(uint8_t brightness) {
  uint8_t out = brightness;
  if (STATUS_LED_ACTIVE_LOW) out = 255 - out;
  analogWrite(PIN_STATUS_LED, out);
}

void updateStatusLedPattern() {
  const bool ready = espNowReady && (WiFi.status() == WL_CONNECTED);
  if (!ready) {
    const bool on = ((millis() / STATUS_LED_FAST_BLINK_MS) % 2) == 0;
    writeStatusLed(on ? 255 : 0);
    return;
  }

  const uint32_t p = STATUS_LED_BREATH_PERIOD_MS;
  const uint32_t half = p / 2;
  const uint32_t phase = millis() % p;
  uint8_t b = 0;
  if (phase < half) b = (uint8_t)((phase * 255UL) / half);
  else b = (uint8_t)(((p - phase) * 255UL) / half);
  writeStatusLed(b);
}

const char* modeText() {
  return controlMode == ControlMode::GESTURE ? "GESTURE" : "WEB_MANUAL";
}

String jsonEscape(const String& in) {
  String out;
  out.reserve(in.length() + 8);
  for (size_t i = 0; i < in.length(); ++i) {
    const char c = in[i];
    if (c == '\\' || c == '"') out += '\\';
    out += c;
  }
  return out;
}

void respondJson(const String& body) {
  web.sendHeader("Access-Control-Allow-Origin", "*");
  web.send(200, "application/json", body);
}

void publishSlave2Ip(bool force = false) {
  if (WiFi.status() != WL_CONNECTED) return;
  const unsigned long now = millis();
  if (!force && (now - lastIpReportMs < 5000UL)) return;
  lastIpReportMs = now;

  MasterMsg msg{};
  msg.type = 1;      // MSG_EVENT
  msg.code = 0x52;   // S2 IP report code
  const String text = "S2:IP=" + WiFi.localIP().toString();
  text.substring(0, sizeof(msg.text) - 1).toCharArray(msg.text, sizeof(msg.text));
  // Send to master directly first, then broadcast as fallback.
  esp_now_send(MASTER_MAC, reinterpret_cast<const uint8_t*>(&msg), sizeof(msg));
  esp_now_send(BROADCAST_MAC, reinterpret_cast<const uint8_t*>(&msg), sizeof(msg));

  // Raw fallback for receivers that parse short text packets.
  esp_now_send(MASTER_MAC, reinterpret_cast<const uint8_t*>(text.c_str()), text.length() + 1);
  esp_now_send(BROADCAST_MAC, reinterpret_cast<const uint8_t*>(text.c_str()), text.length() + 1);
}

void handleRoot() {
  const char* page = R"HTML(
<!doctype html>
<html>
<head>
  <meta name="viewport" content="width=device-width, initial-scale=1" />
  <title>Slave2 Hand Control</title>
  <style>
    :root { --bg:#f5f7fb; --card:#ffffff; --text:#111827; --muted:#6b7280; --line:#e5e7eb; --ok:#16a34a; --bad:#dc2626; --brand:#2563eb; }
    body{margin:0;background:linear-gradient(180deg,#ffffff,#eef3ff);font-family:Segoe UI,Arial,sans-serif;color:var(--text);}
    .wrap{max-width:680px;margin:0 auto;padding:16px;}
    .card{background:var(--card);border:1px solid var(--line);border-radius:14px;padding:14px;margin-bottom:12px;box-shadow:0 6px 20px rgba(15,23,42,.06);}
    h1{font-size:20px;margin:0 0 6px 0;}
    .row{display:flex;gap:10px;flex-wrap:wrap;align-items:center;}
    .pill{padding:6px 10px;border-radius:999px;border:1px solid var(--line);font-size:12px;}
    .ok{color:var(--ok);border-color:#bbf7d0;background:#f0fdf4;}
    .bad{color:var(--bad);border-color:#fecaca;background:#fef2f2;}
    button{border:1px solid #c7d2fe;background:#eef2ff;color:#1e3a8a;border-radius:10px;padding:10px 12px;font-weight:600;}
    button.primary{background:var(--brand);color:#fff;border-color:var(--brand);}
    label{display:block;font-size:13px;color:var(--muted);margin:8px 0 4px}
    input[type=range]{width:100%;}
    input[type=text]{width:100%;padding:10px;border:1px solid var(--line);border-radius:10px;box-sizing:border-box}
    video{width:100%;max-height:300px;background:#000;border-radius:10px}
    .mono{font-family:Consolas,monospace;font-size:12px;background:#f8fafc;border:1px solid var(--line);padding:10px;border-radius:8px;white-space:pre-wrap}
  </style>
</head>
<body>
<div class="wrap">
  <div class="card">
    <h1>Slave2 Hand Gesture Control</h1>
    <div class="row">
      <div id="gestureState" class="pill bad">Gesture: disconnected</div>
      <div id="modeState" class="pill">Mode: GESTURE</div>
    </div>
  </div>

  <div class="card">
    <div class="row">
      <button class="primary" onclick="setMode('GESTURE')">Gesture Mode</button>
      <button onclick="setMode('WEB')">Web Manual Mode</button>
      <button onclick="sendAction('HAND_UP')">Hand Up</button>
      <button onclick="sendAction('HAND_DOWN')">Hand Down</button>
    </div>
    <div class="row" style="margin-top:8px">
      <button onclick="nudge('shoulder',1)">Shoulder Up</button>
      <button onclick="nudge('shoulder',-1)">Shoulder Down</button>
      <button onclick="nudge('elbow',1)">Elbow Up</button>
      <button onclick="nudge('elbow',-1)">Elbow Down</button>
      <button onclick="setGrip(0)">Grip Open</button>
      <button onclick="setGrip(45)">Grip Close</button>
    </div>
    <label>Right Shoulder (0..45): <span id="sv1">0</span></label>
    <input id="shoulder" type="range" min="0" max="45" value="0" oninput="sync('sv1',this.value);sendManual()">
    <label>Right Elbow (0..45): <span id="sv2">0</span></label>
    <input id="elbow" type="range" min="0" max="45" value="0" oninput="sync('sv2',this.value);sendManual()">
    <label>Grip (0 open .. 45 close): <span id="sv3">0</span></label>
    <input id="grip" type="range" min="0" max="45" value="0" oninput="sync('sv3',this.value);sendManual()">

    <label>Left Shoulder (45 rest .. 0 up): <span id="lv1">45</span></label>
    <input id="lshoulder" type="range" min="0" max="45" value="45" disabled>
    <label>Left Elbow (auto mirror): <span id="lv2">0</span></label>
    <input id="lelbow" type="range" min="0" max="45" value="0" disabled>
    <label>Left Grip (45 open .. 0 close): <span id="lv3">45</span></label>
    <input id="lgrip" type="range" min="0" max="45" value="45" disabled>
  </div>

  <div class="card">
    <h1>Camera Stream</h1>
    <label>Stream URL</label>
    <input id="streamUrl" type="text" placeholder="10.29.130.60 or http://10.29.130.60/stream">
    <div class="row" style="margin-top:8px">
      <button onclick="connectStream()">Load Stream</button>
    </div>
    <div style="margin-top:10px">
      <img id="cam" alt="camera stream" style="width:100%;max-height:300px;background:#000;border-radius:10px;object-fit:contain" />
    </div>
    <div class="mono" id="recState">Stream: idle</div>
  </div>

  <div class="card">
    <div class="mono" id="log">Loading...</div>
  </div>
</div>
<script>
function sync(id,v){ document.getElementById(id).textContent=v; }
async function setMode(m){ await fetch('/api/mode?value='+encodeURIComponent(m),{method:'POST'}); }
async function sendAction(cmd){ await fetch('/api/action?cmd='+encodeURIComponent(cmd),{method:'POST'}); }
function clamp(v,min,max){ return Math.max(min,Math.min(max,v)); }
function normalizeStreamUrl(raw){
  let s=(raw||'').trim();
  if(!s) return '';
  if(!/^https?:\/\//i.test(s)) s='http://'+s;
  // If only host (or host/) provided, default to /stream like ESP32-CAM UI.
  try{
    const u=new URL(s);
    if(!u.pathname || u.pathname==='/' ) u.pathname='/stream';
    return u.toString();
  }catch(_e){
    return s;
  }
}

function nudge(id,step){
  const el=document.getElementById(id);
  const nv=clamp(parseInt(el.value,10)+step,0,45);
  el.value=nv;
  if(id==='shoulder') sync('sv1',nv);
  if(id==='elbow') sync('sv2',nv);
  sendManual();
}
function setGrip(v){
  const el=document.getElementById('grip');
  const nv=clamp(v,0,45);
  el.value=nv;
  sync('sv3',nv);
  sendManual();
}

function connectStream(){
  const urlEl=document.getElementById('streamUrl');
  const v=document.getElementById('cam');
  const state=document.getElementById('recState');
  const url=normalizeStreamUrl(urlEl.value);
  if(!url){ state.textContent='Stream: enter ESP32-CAM IP'; return; }
  urlEl.value=url;
  localStorage.setItem('lacr_stream_url',url);
  v.onerror=()=>{ state.textContent='Stream: failed to load'; };
  v.onload=()=>{ state.textContent='Stream: connected'; };
  // Cache-bust first request to avoid stale image caching.
  v.src=url + (url.includes('?') ? '&' : '?') + 't=' + Date.now();
  state.textContent='Stream: loading...';
}

let sendTimer=null;
function sendManual(){
  if(sendTimer) clearTimeout(sendTimer);
  sendTimer=setTimeout(async ()=>{
    const s=document.getElementById('shoulder').value;
    const e=document.getElementById('elbow').value;
    const g=document.getElementById('grip').value;
    const ls=(45-parseInt(s,10));
    const le=(45-parseInt(e,10));
    const lg=(45-parseInt(g,10));
    document.getElementById('lshoulder').value=ls;
    document.getElementById('lelbow').value=le;
    document.getElementById('lgrip').value=lg;
    sync('lv1',ls); sync('lv2',le); sync('lv3',lg);
    await fetch(`/api/manual?shoulder=${s}&elbow=${e}&grip=${g}&lshoulder=${ls}&lelbow=${le}&lgrip=${lg}`,{method:'POST'});
  },70);
}
async function refresh(){
  const r=await fetch('/api/status'); const j=await r.json();
  document.getElementById('gestureState').textContent='Gesture: '+(j.gestureConnected?'connected':'disconnected');
  document.getElementById('gestureState').className='pill '+(j.gestureConnected?'ok':'bad');
  document.getElementById('modeState').textContent='Mode: '+j.mode;
  document.getElementById('log').textContent=`rx_age_ms=${j.rxAgeMs}\nmode=${j.mode}\nright=${j.manualShoulder},${j.manualElbow},${j.manualGrip}\nleft=${j.manualLeftShoulder},${j.manualLeftElbow},${j.manualLeftGrip}\nmaster=${j.lastMaster}`;
}
const savedUrl=localStorage.getItem('lacr_stream_url');
if(savedUrl){
  document.getElementById('streamUrl').value=savedUrl;
}
setInterval(refresh,500); refresh();
</script>
</body>
</html>
)HTML";
  web.send(200, "text/html", page);
}

void handleStatus() {
  const unsigned long now = millis();
  const bool gestureConnected = (now - lastRxMs) <= 1200;
  String json = "{";
  json += "\"mode\":\"" + String(modeText()) + "\",";
  json += "\"gestureConnected\":" + String(gestureConnected ? "true" : "false") + ",";
  json += "\"rxAgeMs\":" + String(now - lastRxMs) + ",";
  json += "\"manualShoulder\":" + String(webRightShoulder) + ",";
  json += "\"manualElbow\":" + String(webRightElbow) + ",";
  json += "\"manualGrip\":" + String(webRightGrip) + ",";
  json += "\"manualLeftShoulder\":" + String(webLeftShoulder) + ",";
  json += "\"manualLeftElbow\":" + String(webLeftElbow) + ",";
  json += "\"manualLeftGrip\":" + String(webLeftGrip) + ",";
  json += "\"lastMaster\":\"" + jsonEscape(lastMasterLog) + "\"";
  json += "}";
  respondJson(json);
}

void handleSetMode() {
  String v = web.arg("value");
  v.trim();
  v.toUpperCase();
  if (v == "WEB" || v == "WEB_MANUAL" || v == "MANUAL") {
    controlMode = ControlMode::WEB_MANUAL;
    lastMasterLog = "WEB mode enabled";
  } else {
    controlMode = ControlMode::GESTURE;
    lastMasterLog = "GESTURE mode enabled";
  }
  respondJson("{\"ok\":true}");
}

void handleManual() {
  const int s = constrain(web.arg("shoulder").toInt(), 0, 45);
  const int e = constrain(web.arg("elbow").toInt(), 0, 45);
  const int g = constrain(web.arg("grip").toInt(), 0, 45);
  webRightShoulder = s;
  webRightElbow = e;
  webRightGrip = g;
  // Mirror sync: left side always follows right side mapping.
  webLeftShoulder = 45 - s;
  webLeftElbow = 45 - e;
  webLeftGrip = 45 - g;
  controlMode = ControlMode::WEB_MANUAL;
  respondJson("{\"ok\":true}");
}

void handleAction() {
  String cmd = web.arg("cmd");
  cmd.trim();
  cmd.toUpperCase();
  if (cmd == "HAND_UP") {
    triggerArmOverride(ArmOverride::HAND_UP);
    lastMasterLog = "WEB action: HAND_UP";
  } else if (cmd == "HAND_DOWN") {
    triggerArmOverride(ArmOverride::HAND_DOWN);
    lastMasterLog = "WEB action: HAND_DOWN";
  }
  respondJson("{\"ok\":true}");
}

void setupWeb() {
  WiFi.begin(WEB_WIFI_SSID, WEB_WIFI_PASS);
  Serial.printf("WiFi connect: %s\n", WEB_WIFI_SSID);
  const unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 12000) {
    delay(200);
    Serial.print('.');
  }
  Serial.println();
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("Slave2 Web URL: http://");
    Serial.println(WiFi.localIP());
    wifiBlinkUntilMs = millis() + 2500UL;
  } else {
    Serial.println("WiFi connect failed, web may be unavailable");
  }

  web.on("/", HTTP_GET, handleRoot);
  web.on("/api/status", HTTP_GET, handleStatus);
  web.on("/api/mode", HTTP_POST, handleSetMode);
  web.on("/api/manual", HTTP_POST, handleManual);
  web.on("/api/action", HTTP_POST, handleAction);
  web.begin();
}

int clampAngle(int deg) {
  if (deg < MIN_ANGLE) return MIN_ANGLE;
  if (deg > MAX_ANGLE) return MAX_ANGLE;
  return deg;
}

uint16_t angleToPulse(int deg) {
  const int c = clampAngle(deg);
  return map(c, 0, 180, SERVO_MIN, SERVO_MAX);
}

void writeServo(uint8_t channel, int deg) {
  pwm.setPWM(channel, 0, angleToPulse(deg));
}

void applyMappedPose45(int rightShoulder, int rightElbow, int rightGrip) {
  if (rightShoulder < 0) rightShoulder = 0;
  if (rightShoulder > 45) rightShoulder = 45;
  if (rightElbow < 0) rightElbow = 0;
  if (rightElbow > 45) rightElbow = 45;
  if (rightGrip < 0) rightGrip = 0;
  if (rightGrip > 45) rightGrip = 45;

  // Requested mapping:
  // CH0 right shoulder: 0 rest -> 45 up
  // CH1 right elbow:    0 rest -> 45 up
  // CH2 right grip:     0 open -> 45 close
  // CH3 left shoulder:  45 rest -> 0 up
  // CH4 left elbow:     mirrored to right elbow
  // CH5 left grip:      45 open -> 0 close
  const int leftShoulder = 45 - rightShoulder;
  const int leftElbow = 45 - rightElbow;
  const int leftGrip = 45 - rightGrip;

  writeServo(CH_RIGHT_SHOULDER, rightShoulder);
  writeServo(CH_RIGHT_ELBOW, rightElbow);
  writeServo(CH_RIGHT_GRIP, rightGrip);
  writeServo(CH_LEFT_SHOULDER, leftShoulder);
  writeServo(CH_LEFT_ELBOW, leftElbow);
  if (ENABLE_SERVO_6_LEFT_GRIP) {
    writeServo(CH_LEFT_GRIP, leftGrip);
  }
}

void applyWebManualPose45(int rightShoulder, int rightElbow, int rightGrip,
                          int leftShoulder, int leftElbow, int leftGrip) {
  rightShoulder = constrain(rightShoulder, 0, 45);
  rightElbow = constrain(rightElbow, 0, 45);
  rightGrip = constrain(rightGrip, 0, 45);
  leftShoulder = constrain(leftShoulder, 0, 45);
  leftElbow = constrain(leftElbow, 0, 45);
  leftGrip = constrain(leftGrip, 0, 45);

  writeServo(CH_RIGHT_SHOULDER, rightShoulder);
  writeServo(CH_RIGHT_ELBOW, rightElbow);
  writeServo(CH_RIGHT_GRIP, rightGrip);
  writeServo(CH_LEFT_SHOULDER, leftShoulder);
  writeServo(CH_LEFT_ELBOW, leftElbow);
  if (ENABLE_SERVO_6_LEFT_GRIP) {
    writeServo(CH_LEFT_GRIP, leftGrip);
  }
}

void runStartupSweep() {
  Serial.printf("Controller linked. Sweep in %lu ms...\n", SWEEP_AFTER_LINK_DELAY_MS);
  delay(SWEEP_AFTER_LINK_DELAY_MS);

  // Right shoulder/elbow 0->45->0 test; grip starts open (0).
  for (int d = 0; d <= 45; ++d) {
    applyMappedPose45(d, d, 0);
    delay(25);
  }
  for (int d = 45; d >= 0; --d) {
    applyMappedPose45(d, d, 0);
    delay(25);
  }
  Serial.println("Sweep done");
}

bool macEquals(const uint8_t* a, const uint8_t* b) {
  for (int i = 0; i < 6; ++i) {
    if (a[i] != b[i]) return false;
  }
  return true;
}

bool addPeer(const uint8_t* mac, uint8_t channel) {
  if (esp_now_is_peer_exist(mac)) return true;
  esp_now_peer_info_t peer{};
  memcpy(peer.peer_addr, mac, 6);
  peer.channel = channel;
  peer.encrypt = false;
  peer.ifidx = WIFI_IF_STA;
  const esp_err_t rc = esp_now_add_peer(&peer);
  return (rc == ESP_OK || rc == ESP_ERR_ESPNOW_EXIST);
}

void onEspNowRecv(const esp_now_recv_info_t* recvInfo, const uint8_t* data, int len) {
  if (!recvInfo || !data) return;

  const bool fromController = macEquals(recvInfo->src_addr, CTRL_MAC);

  if (len == (int)sizeof(PosePacket) && fromController) {
    PosePacket pkt{};
    memcpy(&pkt, data, sizeof(pkt));
    if (pkt.magic != POSE_MAGIC) return;

    latestPose = pkt;
    poseUpdated = true;
    controllerLinked = true;
    lastRxMs = millis();
    return;
  }

  // Accept only arm-related master control over ESP-NOW.
  if (len == (int)sizeof(MasterMsg)) {
    MasterMsg msg{};
    memcpy(&msg, data, sizeof(msg));
    msg.text[sizeof(msg.text) - 1] = '\0';

    String upper = String(msg.text);
    upper.trim();
    upper.toUpperCase();
    if (upper.length() > 0) {
      lastMasterLog = upper;
    }

    if (msg.code == 0x08 || upper == "ARM:UP" || upper == "HAND UP" || upper == "HANDUP" || upper == "RAISE HAND") {
      triggerArmOverride(ArmOverride::HAND_UP);
      return;
    }
    if (msg.code == 0x09 || upper == "ARM:DOWN" || upper == "HAND DOWN" || upper == "HANDDOWN" ||
        upper == "LOWER HAND") {
      triggerArmOverride(ArmOverride::HAND_DOWN);
      return;
    }
  }
}

void applyServoModel(float pitchDeg, float rollDeg, int flexRaw) {
  // Map IMU to right-arm 0..45 windows
  int rightShoulder = map((int)pitchDeg, -45, 45, 0, 45);
  int rightElbow = map((int)rollDeg, -45, 45, 0, 45);

  // Flex controls grip in the same 0..45 range
  int rightGrip = map(flexRaw, FLEX_RAW_MIN, FLEX_RAW_MAX, 0, 45);
  applyMappedPose45(rightShoulder, rightElbow, rightGrip);
}

void triggerArmOverride(ArmOverride mode) {
  armOverride = mode;
  armOverrideUntilMs = millis() + ARM_OVERRIDE_HOLD_MS;

  if (mode == ArmOverride::HAND_UP) {
    applyMappedPose45(45, 45, 45);
    lastMasterLog = "HAND_UP";
    Serial.println("ARM override: HAND UP (AA 55 01 08)");
  } else if (mode == ArmOverride::HAND_DOWN) {
    applyMappedPose45(0, 0, 0);
    lastMasterLog = "HAND_DOWN";
    Serial.println("ARM override: HAND DOWN (AA 55 01 09)");
  }
}

void handleUartLine(const char* line) {
  String upper = String(line);
  upper.trim();
  upper.toUpperCase();
  if (upper.length() == 0) return;

  if (upper.indexOf("ARM:UP") >= 0 || upper.indexOf("HAND UP") >= 0 || upper.indexOf("RAISE HAND") >= 0 ||
      upper.indexOf("HANDUP") >= 0) {
    lastMasterLog = upper;
    triggerArmOverride(ArmOverride::HAND_UP);
    return;
  }

  if (upper.indexOf("ARM:DOWN") >= 0 || upper.indexOf("HAND DOWN") >= 0 || upper.indexOf("LOWER HAND") >= 0 ||
      upper.indexOf("HANDDOWN") >= 0) {
    lastMasterLog = upper;
    triggerArmOverride(ArmOverride::HAND_DOWN);
    return;
  }
}

void handleMasterUart() {
  while (Serial.available()) {
    const uint8_t b = static_cast<uint8_t>(Serial.read());

    if (b == '\n' || b == '\r') {
      if (uartLineLen > 0) {
        uartLine[uartLineLen] = '\0';
        handleUartLine(uartLine);
        uartLineLen = 0;
      }
    } else if (b >= 32 && b <= 126) {
      if (uartLineLen < sizeof(uartLine) - 1) {
        uartLine[uartLineLen++] = static_cast<char>(b);
      } else {
        uartLineLen = 0;
      }
    }

    // VC02 frame passthrough from master: AA 55 01 08 / 09
    switch (vcState) {
      case 0:
        vcState = (b == 0xAA) ? 1 : 0;
        break;
      case 1:
        vcState = (b == 0x55) ? 2 : 0;
        break;
      case 2:
        vcState = (b == 0x01) ? 3 : 0;
        break;
      case 3:
        if (b == 0x08) triggerArmOverride(ArmOverride::HAND_UP);
        if (b == 0x09) triggerArmOverride(ArmOverride::HAND_DOWN);
        vcState = 0;
        break;
      default:
        vcState = 0;
        break;
    }
  }
}

void setup() {
  Serial.begin(115200);

  if (PIN_RGB_R >= 0) pinMode(PIN_RGB_R, OUTPUT);
  if (PIN_RGB_G >= 0) pinMode(PIN_RGB_G, OUTPUT);
  if (PIN_RGB_B >= 0) pinMode(PIN_RGB_B, OUTPUT);
  setRgb(true, false, false);  // booting

  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
  Wire.setClock(400000);

  pwm.begin();
  pwm.setPWMFreq(50);

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.disconnect(false, false);
  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init failed");
    espNowReady = false;
    setRgb(true, false, true);
  } else {
    esp_now_register_recv_cb(onEspNowRecv);
    addPeer(CTRL_MAC, ESPNOW_CHANNEL);
    addPeer(MASTER_MAC, ESPNOW_CHANNEL);
    addPeer(BROADCAST_MAC, ESPNOW_CHANNEL);
    espNowReady = true;
    setRgb(false, false, true);
  }
  setupWeb();

  // Neutral pose on startup based on requested rests.
  applyMappedPose45(0, 0, 0);
  delay(300);

  uint8_t staMac[6] = {0};
  esp_wifi_get_mac(WIFI_IF_STA, staMac);
  Serial.printf("Slave2 STA MAC: %02X:%02X:%02X:%02X:%02X:%02X\n",
                staMac[0], staMac[1], staMac[2], staMac[3], staMac[4], staMac[5]);
  Serial.printf("Expect  STA MAC: %02X:%02X:%02X:%02X:%02X:%02X\n",
                SLAVE2_MAC_EXPECTED[0], SLAVE2_MAC_EXPECTED[1], SLAVE2_MAC_EXPECTED[2],
                SLAVE2_MAC_EXPECTED[3], SLAVE2_MAC_EXPECTED[4], SLAVE2_MAC_EXPECTED[5]);
  Serial.printf("ESP-NOW channel: %u\n", ESPNOW_CHANNEL);
  if (!macEquals(staMac, SLAVE2_MAC_EXPECTED)) {
    Serial.println("Warning: STA MAC does not match expected Slave2 MAC");
  }

  publishSlave2Ip(true);
}

void loop() {
  web.handleClient();
  handleMasterUart();
  publishSlave2Ip(false);

  const unsigned long now = millis();
  const bool wifiNowConnected = (WiFi.status() == WL_CONNECTED);
  if (wifiNowConnected && !wifiWasConnected) {
    // Wi-Fi just became connected (including reconnect): show connect blink.
    wifiBlinkUntilMs = now + 2500UL;
  }
  wifiWasConnected = wifiNowConnected;
  const bool overrideActive = (armOverride != ArmOverride::NONE) && (now < armOverrideUntilMs);

  PosePacket pkt = latestPose;

  if (overrideActive) {
    if (armOverride == ArmOverride::HAND_UP) {
      applyMappedPose45(45, 45, 45);
    } else if (armOverride == ArmOverride::HAND_DOWN) {
      applyMappedPose45(0, 0, 0);
    }
    setRgb(false, true, true);  // VC02/master override active
  } else if (controlMode == ControlMode::WEB_MANUAL) {
    applyWebManualPose45(webRightShoulder, webRightElbow, webRightGrip,
                         webLeftShoulder, webLeftElbow, webLeftGrip);
    setRgb(true, true, false);  // web manual mode
  } else if (poseUpdated) {
    if (controllerLinked && !startupSweepDone) {
      runStartupSweep();
      startupSweepDone = true;
    }
    armOverride = ArmOverride::NONE;
    poseUpdated = false;
    smoothPitch = (smoothPitch * 0.8f) + (pkt.pitchDeg * 0.2f);
    smoothRoll = (smoothRoll * 0.8f) + (pkt.rollDeg * 0.2f);
    smoothFlex = (smoothFlex * 8 + (int)pkt.flexRaw * 2) / 10;
    applyServoModel(smoothPitch, smoothRoll, smoothFlex);
    setRgb(false, true, false);  // linked + active
  } else if (now - lastRxMs > 1200) {
    setRgb(true, false, false);  // no packet timeout
  }

  if (now < wifiBlinkUntilMs) {
    // Connection confirmation blink on status LED (GPIO2).
    const bool on = ((now / 120UL) % 2) == 0;
    setRgb(false, false, on);
  } else {
    updateStatusLedPattern();
  }

  static unsigned long lastLogMs = 0;
  const bool connectedNow = (now - lastRxMs) <= 1200;
  if (connectedNow && now - lastLogMs > 250) {
    lastLogMs = now;
    Serial.print("pitch=");
    Serial.print(smoothPitch, 1);
    Serial.print(" roll=");
    Serial.print(smoothRoll, 1);
    Serial.print(" flex=");
    Serial.print(smoothFlex);
    Serial.print(" rx_age_ms=");
    Serial.print(now - lastRxMs);
    Serial.print(" override=");
    Serial.println((int)armOverride);
  }

  delay(20);
}
