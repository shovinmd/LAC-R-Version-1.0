#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>

#include "src/display/display.h"
#include "src/display/screen_home.h"
#include "src/display/screen_menu.h"
#include "src/display/screen_mode.h"
#include "src/display/screen_camera.h"
#include "src/display/screen_settings.h"
#include "src/display/screen_connection.h"
#include "src/display/screen_corecheck.h"
#include "src/display/screen_locked.h"

#if defined(ESP32)
  #include <WiFi.h>
  #include <esp_now.h>
  #include <WebServer.h>
#elif defined(ESP8266)
  #include <ESP8266WiFi.h>
  #include <ESP8266WebServer.h>
  extern "C" {
    #include <espnow.h>
  }
#endif

#define TFT_CS   D2
#define TFT_DC   D1
#define TFT_MOSI D7
#define TFT_SCK  D5
#define TFT_RST  D3

Adafruit_ST7735 tft(TFT_CS, TFT_DC, TFT_MOSI, TFT_SCK, TFT_RST);

#define TOUCH_UP_PIN     D0
#define TOUCH_DOWN_PIN   D6
#define TOUCH_SELECT_PIN D4
// External status LED on D8 per user wiring.
#define PIN_STATUS_LED   D8
#define STATUS_LED_ACTIVE_LOW false
#define STATUS_LED_BREATH_PERIOD_MS 2200
#define STATUS_LED_FAST_BLINK_MS 140
#define NODE_STA_SSID "LAC-R"
#define NODE_STA_PASS "YOUR_WIFI_PASSWORD"

struct MasterMsg {
  uint8_t type;
  uint8_t code;
  char text[64];
};

enum MsgType : uint8_t {
  MSG_EVENT = 1,
  MSG_VC02 = 2,
  MSG_RFID = 3,
  MSG_GSM = 4
};

enum ModeIndex : uint8_t {
  MODE_AUTO = 0,
  MODE_LINE = 1,
  MODE_MANUAL = 2,
  MODE_EMERGENCY = 3
};

enum UiState : uint8_t {
  UI_HOME = 0,
  UI_MENU = 1,
  UI_MODE = 2,
  UI_CAMERA = 3,
  UI_SETTINGS = 4,
  UI_LOCKED = 5
};

struct LinkStatus {
  bool wifi = false;
  bool espnow = false;
  bool uart = false;
  bool sim = false;
  bool sms = false;
  bool ring = false;
  bool esp = true;
  bool uno = true;
  bool vc02 = true;
};

const char* MODE_LABELS[] = {"AUTO", "LINE", "MANUAL", "EMERGENCY"};
const char* MODE_COMMANDS[] = {"AUTO", "LINE", "MANUAL", "EMERGENCY"};
const uint8_t MODE_CODES[] = {0x14, 0x30, 0x31, 0xEE};
const uint8_t MODE_COUNT = 4;
const char* CAMERA_LABELS[] = {"STREAM ON", "STREAM OFF", "CAPTURE"};
const char* CAMERA_COMMANDS[] = {"CAMERA:ON", "CAMERA:OFF", "CAMERA:CAPTURE"};
const uint8_t CAMERA_CODES[] = {0x1B, 0x1C, 0x1D};
const uint8_t CAMERA_COUNT = 3;

UiState uiState = UI_HOME;
uint8_t selectedMode = MODE_AUTO;
uint8_t menuIndex = 0;
uint8_t cameraIndex = 0;
uint8_t settingsIndex = 0;
LinkStatus status;
volatile bool authGranted = false;
bool uiReadyForLiveRefresh = false;
bool callActive = false;
bool cameraStreamOn = false;
bool masterLinked = false;
unsigned long lastMasterRxMs = 0;
String lastRxLogText = "";
unsigned long lastRxLogMs = 0;
bool smsSessionActive = false;
String smsSessionNumber = "";
uint8_t masterStatusRxCount = 0;
bool allowStatusAutoAuth = true;
bool didStartupFlow = false;
unsigned long touchEnableAfterMs = 0;
unsigned long touchReleasedSinceMs = 0;
bool touchWaitRelease = true;
unsigned long lastIpReportMs = 0;
String masterStaIp = "-";
String nodeVersionTag = "s3-ui-1.0.0";
unsigned long lastHomeRedrawMs = 0;
volatile bool rxQueued = false;
volatile uint8_t rxQueuedType = 0;
volatile uint8_t rxQueuedCode = 0;
char rxQueuedText[64] = {0};

#if defined(ESP32)
WebServer nodeWeb(80);
#elif defined(ESP8266)
ESP8266WebServer nodeWeb(80);
#endif

// Forward declarations for handlers used before their definitions.
void sendSlave3IpReport(bool force);
void queueRxMessage(uint8_t type, uint8_t code, const char* text);
void processQueuedRxMessage();

#if defined(ESP32)
uint8_t masterMac[] = {0xD4, 0xE9, 0xF4, 0xF9, 0xEB, 0xE4};
#elif defined(ESP8266)
uint8_t masterMac[] = {0xD4, 0xE9, 0xF4, 0xF9, 0xEB, 0xE4};
#endif

void writeStatusLed(uint16_t brightness) {
#if defined(ESP8266)
  if (brightness > 1023) brightness = 1023;
  uint16_t out = brightness;
  if (STATUS_LED_ACTIVE_LOW) {
    out = 1023 - out;
  }
  analogWrite(PIN_STATUS_LED, out);
#else
  uint8_t out = (brightness > 255) ? 255 : (uint8_t)brightness;
  if (STATUS_LED_ACTIVE_LOW) {
    out = 255 - out;
  }
  analogWrite(PIN_STATUS_LED, out);
#endif
}

void updateStatusLed() {
  // Match Slave1/Slave4 style: blink until core links are ready, then breathe.
  const bool ready = status.espnow && status.wifi;
  if (!ready) {
    const bool on = ((millis() / STATUS_LED_FAST_BLINK_MS) % 2) == 0;
#if defined(ESP8266)
    writeStatusLed(on ? 1023 : 0);
#else
    writeStatusLed(on ? 255 : 0);
#endif
    return;
  }

  const uint32_t p = STATUS_LED_BREATH_PERIOD_MS;
  const uint32_t half = p / 2;
  const uint32_t phase = millis() % p;
#if defined(ESP8266)
  uint16_t b = 0;
  if (phase < half) {
    b = (uint16_t)((phase * 1023UL) / half);
  } else {
    b = (uint16_t)(((p - phase) * 1023UL) / half);
  }
#else
  uint16_t b = 0;
  if (phase < half) {
    b = (uint16_t)((phase * 255UL) / half);
  } else {
    b = (uint16_t)(((p - phase) * 255UL) / half);
  }
#endif
  writeStatusLed(b);
}

bool readPressed(uint8_t pin) {
  static unsigned long lastPressMsUp = 0;
  static unsigned long lastPressMsDown = 0;
  static unsigned long lastPressMsSel = 0;
  static uint8_t prevUp = HIGH;
  static uint8_t prevDown = HIGH;
  static uint8_t prevSel = HIGH;

  unsigned long* stamp = nullptr;
  uint8_t* prevState = nullptr;
  if (pin == TOUCH_UP_PIN) stamp = &lastPressMsUp;
  else if (pin == TOUCH_DOWN_PIN) stamp = &lastPressMsDown;
  else stamp = &lastPressMsSel;

  if (pin == TOUCH_UP_PIN) prevState = &prevUp;
  else if (pin == TOUCH_DOWN_PIN) prevState = &prevDown;
  else prevState = &prevSel;

  const uint8_t nowState = digitalRead(pin);
  const bool fallingEdge = (*prevState == HIGH && nowState == LOW);
  *prevState = nowState;

  if (fallingEdge) {
    const unsigned long now = millis();
    if (now - *stamp > 180) {
      *stamp = now;
      return true;
    }
  }
  return false;
}

bool allTouchReleased() {
  return digitalRead(TOUCH_UP_PIN) == HIGH &&
         digitalRead(TOUCH_DOWN_PIN) == HIGH &&
         digitalRead(TOUCH_SELECT_PIN) == HIGH;
}

void drawActiveScreen() {
  static char camText[44];
  snprintf(camText, sizeof(camText), "%s",
           cameraStreamOn ? "STREAM ON" : "OFF");
  const String s3Ip = status.wifi ? WiFi.localIP().toString() : "-";
  switch (uiState) {
    case UI_HOME:
      drawHomeScreen(MODE_LABELS[selectedMode], camText, "", status.wifi, status.uart, status.vc02, masterStaIp.c_str(), s3Ip.c_str());
      break;
    case UI_MENU:
      drawMenuScreen(menuIndex);
      break;
    case UI_MODE:
      drawModeScreen(selectedMode);
      break;
    case UI_CAMERA:
      drawCameraScreen(cameraIndex);
      break;
    case UI_SETTINGS:
      drawSettingsScreen(status.wifi, settingsIndex);
      break;
    case UI_LOCKED:
      tft.fillScreen(ST77XX_BLACK);
      drawLockedScreen();
      break;
  }
}

void applyModeFromText(const String& text) {
  String upper = text;
  upper.trim();
  upper.toUpperCase();
  if (upper.startsWith("ACK:")) upper = upper.substring(4);

  if (upper == "AUTO" || upper == "MODE:AUTO") selectedMode = MODE_AUTO;
  else if (upper == "LINE" || upper == "MODE:LINE") selectedMode = MODE_LINE;
  else if (upper == "MANUAL" || upper == "MODE:MANUAL") selectedMode = MODE_MANUAL;
  else if (upper == "EMERGENCY" || upper == "MODE:EMERGENCY") selectedMode = MODE_EMERGENCY;
}

void applyStatusFromText(const String& text) {
  String upper = text;
  upper.trim();
  upper.toUpperCase();

  if (!upper.startsWith("STATUS")) return;

  status.wifi = upper.indexOf("WIFI=1") >= 0;
  status.espnow = upper.indexOf("ESPNOW=1") >= 0;
  status.uart = upper.indexOf("UART=1") >= 0;
  status.sim = upper.indexOf("SIM=1") >= 0;
  if (status.sim) {
    // SIM online implies UART path is alive for UI check icon flow.
    status.uart = true;
  }
  status.sms = upper.indexOf("SMS=1") >= 0;
  status.ring = upper.indexOf("RING=1") >= 0;
  // Reflect real ESP/UNO status from master status text.
  status.esp = upper.indexOf("ESP=1") >= 0;
  status.uno = upper.indexOf("UNO=1") >= 0;
  // VC02 is expected online by default; keep true unless master explicitly reports 0.
  status.vc02 = (upper.indexOf("VC02=0") < 0);
}

void applyCameraFromText(const String& text) {
  String upper = text;
  upper.trim();
  upper.toUpperCase();
  if (upper.startsWith("ACK:")) upper = upper.substring(4);

  if (upper == "CAMERA:ON") cameraStreamOn = true;
  else if (upper == "CAMERA:OFF") cameraStreamOn = false;
}

void sendCallCommandToMaster(const char* text, uint8_t code) {
  MasterMsg msg{};
  msg.type = MSG_GSM;
  msg.code = code;
  String(text).toCharArray(msg.text, sizeof(msg.text));
  esp_now_send(masterMac, reinterpret_cast<uint8_t*>(&msg), sizeof(msg));
  Serial.print("TX:");
  Serial.println(text);
}

void sendCameraCommandToMaster(uint8_t index) {
  MasterMsg msg{};
  msg.type = MSG_EVENT;
  msg.code = CAMERA_CODES[index];
  String(CAMERA_COMMANDS[index]).toCharArray(msg.text, sizeof(msg.text));
  esp_now_send(masterMac, reinterpret_cast<uint8_t*>(&msg), sizeof(msg));
  Serial.print("TX:");
  Serial.println(CAMERA_COMMANDS[index]);
}

void sendMapModeToMaster() {
  MasterMsg msg{};
  msg.type = MSG_EVENT;
  msg.code = 0x52;
  String("MODE:MAP").toCharArray(msg.text, sizeof(msg.text));
  esp_now_send(masterMac, reinterpret_cast<uint8_t*>(&msg), sizeof(msg));
  Serial.println("TX:MODE:MAP");
}

String jsonEscape(const String& in) {
  String out;
  out.reserve(in.length() + 8);
  for (size_t i = 0; i < in.length(); ++i) {
    const char c = in[i];
    switch (c) {
      case '\\': out += "\\\\"; break;
      case '\"': out += "\\\""; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if ((uint8_t)c < 0x20) out += ' ';
        else out += c;
        break;
    }
  }
  return out;
}

void applyMasterInfoFromText(const String& text) {
  String up = text;
  up.toUpperCase();
  const int ipPos = up.indexOf("MASTER:IP=");
  if (ipPos >= 0) {
    int start = ipPos + 10;
    int end = text.indexOf(' ', start);
    if (end < 0) end = text.length();
    String ip = text.substring(start, end);
    ip.trim();
    if (ip.length() > 0) {
      masterStaIp = ip;
    }
  }
}

const char NODE_INDEX_PAGE[] PROGMEM = R"HTML(
<!doctype html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>
<title>Slave3 Settings</title>
<style>
body{font-family:Segoe UI,Arial,sans-serif;background:#eaf5ff;color:#123f67;margin:0;padding:14px}
.card{background:#fff;border:1px solid #cde4f6;border-radius:12px;padding:12px;margin-bottom:10px}
button,input{border:1px solid #cde4f6;border-radius:8px;padding:8px}
button{background:#e7f2ff;cursor:pointer} .mono{font-family:Consolas,monospace;white-space:pre-wrap}
.scanlist{margin-top:8px;border:1px solid #cde4f6;border-radius:8px;background:#f8fbff;overflow:hidden}
.scanrow{display:grid;grid-template-columns:minmax(0,1fr) 70px 90px;gap:8px;padding:7px 10px;border-bottom:1px solid #e3efff;font-family:Consolas,monospace;font-size:12px}
.scanrow:last-child{border-bottom:none}
.scanhead{background:#edf5ff;font-weight:700;color:#28507f}
.scanmuted{padding:10px;color:#4a668c;font-family:Consolas,monospace;font-size:12px}
</style></head><body>
<div class='card'><h3>Slave3 NodeMCU</h3><div id='live' class='mono'>loading...</div></div>
<div class='card'><button onclick='scan()'>Scan WiFi</button><div id='scan' class='scanlist'><div class='scanmuted'>No scan yet</div></div></div>
<div class='card'>
  <input id='ssid' placeholder='WiFi SSID' />
  <input id='pass' placeholder='WiFi Password' type='password' />
  <button onclick='connectWifi()'>Connect</button>
  <div id='conn' class='mono'></div>
</div>
<div class='card'><button onclick='reboot()'>Reboot NodeMCU</button></div>
<script>
async function live(){try{const r=await fetch('/api/live',{cache:'no-store'});const j=await r.json();
document.getElementById('live').textContent='Version: '+j.version+'\\nMode: '+j.mode+'\\nMaster IP: '+j.master_ip+'\\nSTA: '+j.sta_ip+'\\nWiFi: '+(j.wifi?'ON':'OFF')+'\\nMaster Link: '+(j.master_link?'ON':'OFF');
}catch(e){document.getElementById('live').textContent='live error';}}
function esc(v){return String(v==null?'':v).replace(/[&<>\"']/g,s=>({"&":"&amp;","<":"&lt;",">":"&gt;","\"":"&quot;","'":"&#39;"}[s]));}
function renderScan(nets){
  const el=document.getElementById('scan');
  const list=(nets||[]).filter(n=>n&&n.ssid&&String(n.ssid).length>0);
  if(!list.length){ el.innerHTML=\"<div class='scanmuted'>No networks found</div>\"; return; }
  list.sort((a,b)=>(Number(b.rssi)||-999)-(Number(a.rssi)||-999));
  const rows=list.map(n=>`<div class='scanrow'><div>${esc(n.ssid)}</div><div>${esc(n.rssi)}</div><div>${n.open?'OPEN':'SECURED'}</div></div>`).join('');
  el.innerHTML=\"<div class='scanrow scanhead'><div>SSID</div><div>RSSI</div><div>SECURITY</div></div>\"+rows;
}
async function scan(){const el=document.getElementById('scan');el.innerHTML=\"<div class='scanmuted'>Scanning...</div>\";try{const r=await fetch('/api/wifi/scan');const j=await r.json();renderScan(j.nets||[]);}catch(_e){el.innerHTML=\"<div class='scanmuted'>Scan failed</div>\";}}
async function connectWifi(){const ssid=document.getElementById('ssid').value;const pass=document.getElementById('pass').value;
const r=await fetch('/api/wifi/connect?ssid='+encodeURIComponent(ssid)+'&pass='+encodeURIComponent(pass),{method:'POST'});document.getElementById('conn').textContent=await r.text();setTimeout(live,1000);}
async function reboot(){await fetch('/api/reboot',{method:'POST'});}
setInterval(live,1500);live();
</script></body></html>
)HTML";

void handleNodeRoot() {
  nodeWeb.send(200, "text/html", NODE_INDEX_PAGE);
}

void handleNodeApiLive() {
  String payload = "{";
  payload += "\"version\":\"" + jsonEscape(nodeVersionTag) + "\",";
  payload += "\"mode\":\"" + String(MODE_LABELS[selectedMode]) + "\",";
  payload += "\"master_ip\":\"" + jsonEscape(masterStaIp) + "\",";
  payload += "\"sta_ip\":\"" + WiFi.localIP().toString() + "\",";
  payload += "\"wifi\":" + String(status.wifi ? "true" : "false") + ",";
  payload += "\"master_link\":" + String(masterLinked ? "true" : "false");
  payload += "}";
  nodeWeb.send(200, "application/json", payload);
}

void handleNodeWifiScan() {
  const int n = WiFi.scanNetworks();
  String payload = "{\"nets\":[";
  for (int i = 0; i < n; ++i) {
    if (i) payload += ",";
#if defined(ESP8266)
    const bool isOpen = (WiFi.encryptionType(i) == ENC_TYPE_NONE);
#else
    const bool isOpen = (WiFi.encryptionType(i) == WIFI_AUTH_OPEN);
#endif
    payload += "{\"ssid\":\"" + jsonEscape(WiFi.SSID(i)) + "\",\"rssi\":" + String(WiFi.RSSI(i)) +
               ",\"open\":" + String(isOpen ? "true" : "false") + "}";
  }
  payload += "]}";
  nodeWeb.send(200, "application/json", payload);
}

void handleNodeWifiConnect() {
  const String ssid = nodeWeb.arg("ssid");
  const String pass = nodeWeb.arg("pass");
  if (ssid.length() == 0) {
    nodeWeb.send(400, "application/json", "{\"ok\":false,\"error\":\"ssid_required\"}");
    return;
  }
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid.c_str(), pass.c_str());
  const unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - start) < 10000UL) {
    delay(150);
    yield();
  }
  status.wifi = (WiFi.status() == WL_CONNECTED);
  if (status.wifi) {
    sendSlave3IpReport(true);
  }
  String payload = "{\"ok\":" + String(status.wifi ? "true" : "false") + ",\"ip\":\"" + WiFi.localIP().toString() + "\"}";
  nodeWeb.send(200, "application/json", payload);
}

void handleNodeReboot() {
  const String confirm = nodeWeb.arg("confirm");
  if (confirm != "YES") {
    nodeWeb.send(400, "application/json", "{\"ok\":false,\"error\":\"confirm_required\"}");
    return;
  }
  nodeWeb.send(200, "application/json", "{\"ok\":true,\"rebooting\":true}");
  delay(120);
  ESP.restart();
}

void initNodeWeb() {
  nodeWeb.on("/", HTTP_GET, handleNodeRoot);
  nodeWeb.on("/index.html", HTTP_GET, handleNodeRoot);
  nodeWeb.on("/api/live", HTTP_GET, handleNodeApiLive);
  nodeWeb.on("/api/wifi/scan", HTTP_GET, handleNodeWifiScan);
  nodeWeb.on("/api/wifi/connect", HTTP_POST, handleNodeWifiConnect);
  nodeWeb.on("/api/reboot", HTTP_POST, handleNodeReboot);
  nodeWeb.begin();
  Serial.println("Slave3 web ready");
}

void sendSlave3IpReport(bool force = false) {
  if (WiFi.status() != WL_CONNECTED) return;
  const unsigned long now = millis();
  if (!force && (now - lastIpReportMs < 5000UL)) return;
  lastIpReportMs = now;

  MasterMsg msg{};
  msg.type = MSG_EVENT;
  msg.code = 0x53;
  const String payload = "S3:IP=" + WiFi.localIP().toString();
  payload.substring(0, sizeof(msg.text) - 1).toCharArray(msg.text, sizeof(msg.text));
  esp_now_send(masterMac, reinterpret_cast<uint8_t*>(&msg), sizeof(msg));
  // Fallback raw text packet for compatibility with alternate parsers.
  uint8_t rawBuf[96] = {0};
  int rawLen = payload.length();
  if (rawLen > 95) rawLen = 95;
  memcpy(rawBuf, payload.c_str(), rawLen);
  rawBuf[rawLen] = '\0';
  esp_now_send(masterMac, rawBuf, rawLen + 1);
}

void onRxMessage(uint8_t msgType, uint8_t msgCode, const char* text) {
  const bool wasLinked = masterLinked;
  lastMasterRxMs = millis();
  masterLinked = true;
  if (!wasLinked) {
    Serial.println("MASTER LINK: CONNECTED");
  }

  const String payload = String(text);
  String upperPayload = payload;
  upperPayload.trim();
  upperPayload.toUpperCase();

  bool noisyBootLine = (upperPayload == "SYSTEM READY." || upperPayload == "TYPE: GEMINI LISTEN");
  bool dupLine = (payload == lastRxLogText && (millis() - lastRxLogMs) < 2000);
  if (!noisyBootLine && !dupLine) {
    Serial.print("RX:");
    Serial.println(payload);
    lastRxLogText = payload;
    lastRxLogMs = millis();
  }

  String sessionUpper = payload;
  sessionUpper.trim();
  sessionUpper.toUpperCase();
  if (sessionUpper.startsWith("SMS:SESSION_ACTIVE:")) {
    smsSessionActive = true;
    const int idx = payload.indexOf("SMS:SESSION_ACTIVE:");
    smsSessionNumber = payload.substring(idx + 19);
    smsSessionNumber.trim();
  } else if (sessionUpper == "SMS:SESSION_CLOSED") {
    smsSessionActive = false;
    smsSessionNumber = "";
  }

  if (msgType == MSG_RFID && payload.length() > 0) {
    String rf = payload;
    rf.trim();
    rf.toUpperCase();
    const bool rfidFail = (rf.indexOf("FAIL") >= 0 || rf.indexOf("DENIED") >= 0 || rf.indexOf("INVALID") >= 0);
    if (rfidFail && !didStartupFlow) {
      authGranted = false;
      uiState = UI_LOCKED;
      if (uiReadyForLiveRefresh) {
        drawActiveScreen();
      }
    } else {
      authGranted = true;
      if (uiReadyForLiveRefresh && uiState == UI_LOCKED) {
        uiState = UI_HOME;
        drawActiveScreen();
      }
    }
  } else if (msgType == MSG_GSM) {
    if (msgCode == 0x17) {
      callActive = true;
      status.ring = false;
    } else if (msgCode == 0x18) {
      callActive = false;
      status.ring = false;
    }
  } else if (msgType == MSG_VC02) {
    if (msgCode == 0x1B) cameraStreamOn = true;
    else if (msgCode == 0x1C) cameraStreamOn = false;
  }

  applyStatusFromText(payload);
  applyModeFromText(payload);
  applyCameraFromText(payload);
  applyMasterInfoFromText(payload);

  // Do not block UI forever on RFID screen if master STATUS frames are already flowing.
  if (upperPayload.startsWith("STATUS")) {
    if (masterStatusRxCount < 255) masterStatusRxCount++;
    if (allowStatusAutoAuth && !authGranted && masterStatusRxCount >= 1) {
      authGranted = true;
      Serial.println("AUTH BY MASTER STATUS");
    }
  }

  if (uiReadyForLiveRefresh && uiState == UI_HOME) {
    drawActiveScreen();
  }
}

void queueRxMessage(uint8_t type, uint8_t code, const char* text) {
  noInterrupts();
  rxQueuedType = type;
  rxQueuedCode = code;
  if (text) {
    strncpy(rxQueuedText, text, sizeof(rxQueuedText) - 1);
    rxQueuedText[sizeof(rxQueuedText) - 1] = '\0';
  } else {
    rxQueuedText[0] = '\0';
  }
  rxQueued = true;
  interrupts();
}

void processQueuedRxMessage() {
  if (!rxQueued) return;

  uint8_t t = 0;
  uint8_t c = 0;
  char localText[64] = {0};
  noInterrupts();
  t = rxQueuedType;
  c = rxQueuedCode;
  strncpy(localText, rxQueuedText, sizeof(localText) - 1);
  localText[sizeof(localText) - 1] = '\0';
  rxQueued = false;
  interrupts();

  onRxMessage(t, c, localText);
}

#if defined(ESP32)
void onEspNowRecv(const esp_now_recv_info_t* info, const uint8_t* data, int len) {
  (void)info;
  MasterMsg msg{};
  if (len < 2) return;
  const int copyLen = (len < (int)sizeof(msg)) ? len : (int)sizeof(msg);
  memcpy(&msg, data, copyLen);
  msg.text[sizeof(msg.text) - 1] = '\0';
  queueRxMessage(msg.type, msg.code, msg.text);
}

void initEspNow() {
  WiFi.mode(WIFI_STA);
  WiFi.disconnect(false);

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init failed");
    return;
  }

  esp_now_register_recv_cb(onEspNowRecv);

  esp_now_peer_info_t peer{};
  memcpy(peer.peer_addr, masterMac, 6);
  peer.channel = 0;
  peer.encrypt = false;
  if (!esp_now_is_peer_exist(masterMac)) {
    esp_now_add_peer(&peer);
  }

  status.espnow = true;
}

void sendModeToMaster(uint8_t index) {
  MasterMsg msg{};
  msg.type = 1;
  msg.code = MODE_CODES[index];
  String(MODE_COMMANDS[index]).toCharArray(msg.text, sizeof(msg.text));
  esp_now_send(masterMac, reinterpret_cast<uint8_t*>(&msg), sizeof(msg));
  Serial.print("TX:");
  Serial.println(MODE_COMMANDS[index]);
}
#elif defined(ESP8266)
void onEspNowRecv(uint8_t* mac, uint8_t* data, uint8_t len) {
  if (len < 2) return;

  bool fromMaster = true;
  for (uint8_t i = 0; i < 6; ++i) {
    if (mac[i] != masterMac[i]) {
      fromMaster = false;
      break;
    }
  }
  if (!fromMaster) return;

  MasterMsg msg{};
  const uint8_t copyLen = (len < sizeof(msg)) ? len : sizeof(msg);
  memcpy(&msg, data, copyLen);
  msg.text[sizeof(msg.text) - 1] = '\0';
  queueRxMessage(msg.type, msg.code, msg.text);
}

void initEspNow() {
  WiFi.mode(WIFI_STA);
  WiFi.disconnect(false);
  if (esp_now_init() != 0) {
    Serial.println("ESP-NOW init failed");
    return;
  }
  esp_now_set_self_role(ESP_NOW_ROLE_COMBO);
  esp_now_add_peer(masterMac, ESP_NOW_ROLE_COMBO, 0, NULL, 0);
  esp_now_register_recv_cb(onEspNowRecv);
  status.espnow = true;
}

void sendModeToMaster(uint8_t index) {
  MasterMsg msg{};
  msg.type = 1;
  msg.code = MODE_CODES[index];
  String(MODE_COMMANDS[index]).toCharArray(msg.text, sizeof(msg.text));
  esp_now_send(masterMac, reinterpret_cast<uint8_t*>(&msg), sizeof(msg));
  Serial.print("TX:");
  Serial.println(MODE_COMMANDS[index]);
}
#else
void initEspNow() {}
void sendModeToMaster(uint8_t index) {
  Serial.print("TX:");
  Serial.println(MODE_COMMANDS[index]);
}
#endif

bool connectionReady() {
  return status.wifi && status.espnow && status.uart && status.sim;
}

bool coreReady() {
  return status.esp && status.uno && status.vc02;
}

void updateMasterLinkState() {
  if (!masterLinked) return;
  if (millis() - lastMasterRxMs <= 5000) return;

  masterLinked = false;
  Serial.println("MASTER LINK: LOST");
  if (uiReadyForLiveRefresh && uiState == UI_HOME) {
    drawActiveScreen();
  }
}

void runStartupFlow() {
  if (didStartupFlow) {
    return; // startup screens must run only once after boot
  }
  // Deterministic one-pass startup visuals: no wait loops, then HOME.
  allowStatusAutoAuth = false;
  masterStatusRxCount = 0;
  uiReadyForLiveRefresh = false;
  drawScreen(SCREEN_BOOT);
  delay(550);
  drawScreen(SCREEN_AUTH);
  delay(350);
  drawConnectionScreen(status.wifi, status.espnow, status.uart, status.sim);
  delay(350);
  drawCoreCheckScreen(true, true, status.vc02);
  delay(350);
  authGranted = true;
  uiState = UI_HOME;
  uiReadyForLiveRefresh = true;
  didStartupFlow = true;
  drawActiveScreen();
}

void setup() {
  Serial.begin(115200);
  delay(200);
#if defined(ESP8266)
  Serial.printf("Reset reason: %s\n", ESP.getResetReason().c_str());
  Serial.printf("Reset info: %s\n", ESP.getResetInfo().c_str());
#endif
  Serial.printf("NodeMCU MAC: %s\n", WiFi.macAddress().c_str());
  Serial.printf("Master MAC cfg: %02X:%02X:%02X:%02X:%02X:%02X\n",
                masterMac[0], masterMac[1], masterMac[2],
                masterMac[3], masterMac[4], masterMac[5]);
  Serial.printf("MasterMsg size=%u\n", (unsigned)sizeof(MasterMsg));

  pinMode(PIN_STATUS_LED, OUTPUT);
  writeStatusLed(0);
  pinMode(TOUCH_UP_PIN, INPUT_PULLUP);
  pinMode(TOUCH_DOWN_PIN, INPUT_PULLUP);
  pinMode(TOUCH_SELECT_PIN, INPUT_PULLUP);
  touchEnableAfterMs = millis() + 1500;
  touchReleasedSinceMs = 0;
  touchWaitRelease = true;

  displayInit();
  initEspNow();
  WiFi.begin(NODE_STA_SSID, NODE_STA_PASS);
  const unsigned long wifiStart = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - wifiStart) < 8000UL) {
    delay(150);
  }
  if (WiFi.status() == WL_CONNECTED) {
    status.wifi = true;
    Serial.print("Slave3 STA IP: ");
    Serial.println(WiFi.localIP());
    sendSlave3IpReport(true);
  } else {
    status.wifi = false;
    Serial.println("Slave3 STA not connected (IP report pending)");
  }
  initNodeWeb();
  runStartupFlow();
  Serial.println("NodeMCU UI ready");
}

void loop() {
  nodeWeb.handleClient();
  processQueuedRxMessage();
  status.wifi = (WiFi.status() == WL_CONNECTED);
  sendSlave3IpReport(false);
  updateMasterLinkState();
  updateStatusLed();
  if (uiReadyForLiveRefresh && uiState == UI_HOME && millis() - lastHomeRedrawMs > 2000UL) {
    lastHomeRedrawMs = millis();
    drawActiveScreen();
  }

  // Post-boot behavior: never re-enter boot/auth flow; unlock always returns to HOME.
  if (didStartupFlow && uiState == UI_LOCKED && authGranted) {
    uiState = UI_HOME;
    drawActiveScreen();
  }

  if (millis() < touchEnableAfterMs) {
    delay(5);
    return;
  }

  if (touchWaitRelease) {
    if (allTouchReleased()) {
      if (touchReleasedSinceMs == 0) touchReleasedSinceMs = millis();
      if (millis() - touchReleasedSinceMs >= 80) {
        touchWaitRelease = false;
      } else {
        delay(5);
        return;
      }
    } else {
      touchReleasedSinceMs = 0;
      delay(5);
      return;
    }
  }

  const bool upPressed = readPressed(TOUCH_UP_PIN);
  const bool downPressed = readPressed(TOUCH_DOWN_PIN);
  const bool selectPressed = readPressed(TOUCH_SELECT_PIN);
  if (upPressed || downPressed || selectPressed) {
    touchWaitRelease = true;
    touchReleasedSinceMs = 0;
  }

  if (uiState == UI_HOME && selectPressed && (status.ring || callActive)) {
    if (status.ring && !callActive) {
      sendCallCommandToMaster("PICKCALL", 0x17);
    } else {
      sendCallCommandToMaster("ENDCALL", 0x18);
    }
    return;
  }

  // Keep HOME sticky after startup; ignore accidental touch transitions.
  // Menu/settings are managed via web page for stability.
  if (uiState == UI_HOME && (upPressed || downPressed || selectPressed)) {
    yield();
    return;
  }

  if (upPressed) {
    if (uiState == UI_MENU) {
      const uint8_t prev = menuIndex;
      menuIndex = (menuIndex == 0) ? 3 : (menuIndex - 1);
      updateMenuSelection(prev, menuIndex);
    } else if (uiState == UI_MODE) {
      const uint8_t prev = selectedMode;
      selectedMode = (selectedMode == 0) ? (MODE_COUNT - 1) : (selectedMode - 1);
      updateModeSelection(prev, selectedMode);
    } else if (uiState == UI_CAMERA) {
      const uint8_t prev = cameraIndex;
      cameraIndex = (cameraIndex == 0) ? (CAMERA_COUNT - 1) : (cameraIndex - 1);
      updateCameraSelection(prev, cameraIndex);
    } else if (uiState == UI_SETTINGS) {
      settingsIndex = (settingsIndex == 0) ? 2 : (settingsIndex - 1);
      drawActiveScreen();
    }
  }

  if (downPressed) {
    if (uiState == UI_MENU) {
      const uint8_t prev = menuIndex;
      menuIndex = (menuIndex + 1) % 4;
      updateMenuSelection(prev, menuIndex);
    } else if (uiState == UI_MODE) {
      const uint8_t prev = selectedMode;
      selectedMode = (selectedMode + 1) % MODE_COUNT;
      updateModeSelection(prev, selectedMode);
    } else if (uiState == UI_CAMERA) {
      const uint8_t prev = cameraIndex;
      cameraIndex = (cameraIndex + 1) % CAMERA_COUNT;
      updateCameraSelection(prev, cameraIndex);
    } else if (uiState == UI_SETTINGS) {
      settingsIndex = (settingsIndex + 1) % 3;
      drawActiveScreen();
    }
  }

  if (selectPressed) {
    if (uiState == UI_MENU) {
      if (menuIndex == 0) uiState = UI_MODE;
      else if (menuIndex == 1) uiState = UI_CAMERA;
      else if (menuIndex == 2) {
        sendMapModeToMaster();
        uiState = UI_HOME;
      } else uiState = UI_SETTINGS;
    } else if (uiState == UI_MODE) {
      sendModeToMaster(selectedMode);
      uiState = UI_HOME;
    } else if (uiState == UI_CAMERA) {
      sendCameraCommandToMaster(cameraIndex);
      if (cameraIndex == 0) cameraStreamOn = true;
      if (cameraIndex == 1) cameraStreamOn = false;
      uiState = UI_HOME;
    } else if (uiState == UI_SETTINGS) {
      if (settingsIndex == 1) {
        uiState = UI_LOCKED; // logout
        authGranted = false;
      } else if (settingsIndex == 2) {
        uiState = UI_HOME;   // back
      }
    } else if (uiState == UI_LOCKED) {
      // stay locked until RFID auth message arrives from master
    }
    drawActiveScreen();
  }

  yield();
}
