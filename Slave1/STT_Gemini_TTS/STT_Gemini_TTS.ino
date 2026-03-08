#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <driver/i2s.h>
#include <esp_now.h>
#include <WebServer.h>
#include <Preferences.h>

#define WIFI_SSID "YOUR_WIFI_SSID"
#define WIFI_PASS "YOUR_WIFI_PASSWORD"
#define GEMINI_API_KEY_DEFAULT "YOUR_GEMINI_API_KEY"

#define AI_EDGE_HOST "10.29.130.167"
#define WHISPER_HOST AI_EDGE_HOST
#define WHISPER_PORT 5000
#define WHISPER_PATH "/transcribe"

#define TTS_HOST AI_EDGE_HOST
#define TTS_PORT 6000
#define TTS_PATH "/tts"

#define GEMINI_HOST "generativelanguage.googleapis.com"
#define GEMINI_PORT 443

// ===== MIC I2S =====
#define MIC_BCLK 18
#define MIC_LRC  17
#define MIC_DIN  15

// ===== SPEAKER I2S =====
#define SPK_BCLK 27
#define SPK_LRC  26
#define SPK_DOUT 25

#define SAMPLE_RATE 16000
#define TTS_SAMPLE_RATE 22050
#define RECORD_SECONDS 6
#define MIC_BUFFER_SIZE 2048
#define TTS_BUFFER_SIZE 4096
#define WAV_HEADER_SIZE 44
#define AUDIO_I2S_PORT I2S_NUM_0
#define PIN_STATUS_LED 2
#define STATUS_LED_ACTIVE_LOW false
#define STATUS_LED_BREATH_PERIOD_MS 2200
#define STATUS_LED_FAST_BLINK_MS 140

struct MasterMsg {
  uint8_t type;
  uint8_t code;
  char text[64];
};

enum MsgType : uint8_t {
  MSG_EVENT = 1,
  MSG_VC02 = 2
};

static const uint8_t BROADCAST_MAC[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

uint8_t wavHeader[44];
int16_t audioBuffer[MIC_BUFFER_SIZE / 2];
volatile bool g_espNowListenRequested = false;
volatile unsigned long g_lastEspNowTriggerMs = 0;
bool g_flowRunning = false;
bool g_espNowReady = false;
unsigned long g_lastIpReportMs = 0;
WebServer web(80);
Preferences gPrefs;
bool gPrefsReady = false;
String gAiHost = AI_EDGE_HOST;
uint16_t gWhisperPort = WHISPER_PORT;
uint16_t gTtsPort = TTS_PORT;
String gGeminiApiKey = GEMINI_API_KEY_DEFAULT;
String gGeminiModel = "gemini-2.5-flash";

constexpr const char* PREF_NS = "s1net";
constexpr const char* PREF_KEY_HOST = "ai_host";
constexpr const char* PREF_KEY_WPORT = "wport";
constexpr const char* PREF_KEY_TPORT = "tport";
constexpr const char* PREF_KEY_GKEY = "gkey";
constexpr const char* PREF_KEY_GMODEL = "gmodel";

void sendEspNowAck(uint8_t code, const String& text) {
  if (!g_espNowReady) return;
  MasterMsg out{};
  out.type = MSG_EVENT;
  out.code = code;
  text.substring(0, sizeof(out.text) - 1).toCharArray(out.text, sizeof(out.text));
  esp_now_send(BROADCAST_MAC, reinterpret_cast<uint8_t*>(&out), sizeof(out));
}

void sendIpReportToMaster(bool force = false) {
  if (!g_espNowReady || WiFi.status() != WL_CONNECTED) return;
  const unsigned long now = millis();
  if (!force && (now - g_lastIpReportMs < 30000UL)) return;
  g_lastIpReportMs = now;
  sendEspNowAck(0x22, "S1:IP=" + WiFi.localIP().toString());
}

void writeStatusLed(uint8_t brightness) {
  uint8_t out = brightness;
  if (STATUS_LED_ACTIVE_LOW) {
    out = 255 - out;
  }
  analogWrite(PIN_STATUS_LED, out);
}

void updateStatusLed() {
  const bool ready = (WiFi.status() == WL_CONNECTED) && g_espNowReady;
  if (!ready) {
    const bool on = ((millis() / STATUS_LED_FAST_BLINK_MS) % 2) == 0;
    writeStatusLed(on ? 255 : 0);
    return;
  }

  const uint32_t p = STATUS_LED_BREATH_PERIOD_MS;
  const uint32_t half = p / 2;
  const uint32_t phase = millis() % p;
  uint8_t b = 0;
  if (phase < half) {
    b = (uint8_t)((phase * 255UL) / half);
  } else {
    b = (uint8_t)(((p - phase) * 255UL) / half);
  }
  writeStatusLed(b);
}

String jsonEscape(String value) {
  value.replace("\\", "\\\\");
  value.replace("\"", "\\\"");
  value.replace("\n", "\\n");
  value.replace("\r", "\\r");
  return value;
}

bool isValidHostText(const String& in) {
  if (in.length() < 3 || in.length() > 63) return false;
  for (size_t i = 0; i < in.length(); ++i) {
    const char c = in[i];
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_';
    if (!ok) return false;
  }
  return true;
}

void loadNetConfig() {
  gPrefsReady = gPrefs.begin(PREF_NS, true);
  if (!gPrefsReady) return;
  const String host = gPrefs.getString(PREF_KEY_HOST, gAiHost);
  const uint16_t w = (uint16_t)gPrefs.getUInt(PREF_KEY_WPORT, WHISPER_PORT);
  const uint16_t t = (uint16_t)gPrefs.getUInt(PREF_KEY_TPORT, TTS_PORT);
  const String gk = gPrefs.getString(PREF_KEY_GKEY, gGeminiApiKey);
  const String gm = gPrefs.getString(PREF_KEY_GMODEL, gGeminiModel);
  gPrefs.end();
  gPrefsReady = false;

  if (isValidHostText(host)) gAiHost = host;
  if (w > 0) gWhisperPort = w;
  if (t > 0) gTtsPort = t;
  if (gk.length() > 8) gGeminiApiKey = gk;
  if (gm.length() > 2) gGeminiModel = gm;
}

void saveNetConfig() {
  gPrefsReady = gPrefs.begin(PREF_NS, false);
  if (!gPrefsReady) return;
  gPrefs.putString(PREF_KEY_HOST, gAiHost);
  gPrefs.putUInt(PREF_KEY_WPORT, gWhisperPort);
  gPrefs.putUInt(PREF_KEY_TPORT, gTtsPort);
  gPrefs.putString(PREF_KEY_GKEY, gGeminiApiKey);
  gPrefs.putString(PREF_KEY_GMODEL, gGeminiModel);
  gPrefs.end();
  gPrefsReady = false;
}

const char WEB_PAGE[] PROGMEM = R"HTML(
<!doctype html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>
<title>Slave1 STT/Gem Config</title>
<style>
:root{--bg:#eef6ff;--card:#fff;--ink:#0b2b59;--muted:#3f5f87;--line:#cfe2ff;--ok:#1570ef;--bad:#d92d20}
*{box-sizing:border-box}body{margin:0;font-family:Segoe UI,Tahoma,sans-serif;color:var(--ink);background:linear-gradient(140deg,#dceeff,#eff7ff,#d4e9ff)}
.wrap{max-width:900px;margin:0 auto;padding:16px}.grid{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:12px}
@media(max-width:760px){.grid{grid-template-columns:1fr}}.card{background:var(--card);border:1px solid var(--line);border-radius:14px;padding:14px}
h2{margin:4px 0 8px}.k{font-size:12px;color:var(--muted)}input{width:100%;padding:10px;border:1px solid var(--line);border-radius:10px}
button{padding:10px 14px;border:1px solid var(--ok);border-radius:10px;background:var(--ok);color:#fff;cursor:pointer}
.ghost{background:#fff;color:var(--ink)}.mono{font-family:Consolas,monospace}.ok{color:var(--ok)}.bad{color:var(--bad)}
</style></head><body><div class='wrap'>
<h2>Slave1 STT/Gemini Network Config</h2>
<div class='grid'>
<div class='card'><div class='k'>Slave1 IP</div><div id='ip' class='mono'>-</div><div class='k'>Whisper Path</div><div class='mono'>/transcribe</div><div class='k'>TTS Path</div><div class='mono'>/tts</div></div>
<div class='card'><div class='k'>AI Host (Whisper + Piper/TTS)</div><input id='host' placeholder='10.29.130.167'><div class='k' style='margin-top:8px'>Whisper Port</div><input id='wport' type='number' min='1' max='65535'><div class='k' style='margin-top:8px'>TTS Port</div><input id='tport' type='number' min='1' max='65535'><div class='k' style='margin-top:8px'>Gemini API Key</div><input id='gkey' placeholder='AIza...'><div class='k' style='margin-top:8px'>Gemini Model/Version</div><input id='gmodel' placeholder='gemini-2.5-flash'><div style='margin-top:10px;display:flex;gap:8px'><button onclick='saveCfg()'>Save</button><button class='ghost' onclick='loadCfg()'>Refresh</button></div></div>
</div><div id='msg' class='k' style='margin-top:10px'>-</div></div>
<script>
function setMsg(t,bad=false){const m=document.getElementById('msg');m.textContent=t;m.className=bad?'k bad':'k ok'}
async function loadCfg(){try{const r=await fetch('/api/config',{cache:'no-store'});const j=await r.json();document.getElementById('ip').textContent=j.ip||'-';document.getElementById('host').value=j.ai_host||'';document.getElementById('wport').value=j.whisper_port||5000;document.getElementById('tport').value=j.tts_port||6000;document.getElementById('gkey').value=j.gemini_api_key||'';document.getElementById('gmodel').value=j.gemini_model||'';setMsg('Loaded');}catch(e){setMsg('Load failed',true)}}
async function saveCfg(){const body={ai_host:document.getElementById('host').value.trim(),whisper_port:parseInt(document.getElementById('wport').value||'0',10),tts_port:parseInt(document.getElementById('tport').value||'0',10),gemini_api_key:document.getElementById('gkey').value.trim(),gemini_model:document.getElementById('gmodel').value.trim()};try{const r=await fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)});if(!r.ok)throw new Error();await loadCfg();setMsg('Saved');}catch(e){setMsg('Save failed',true)}}
loadCfg();
</script></body></html>
)HTML";

void handleWebRoot() {
  web.send(200, "text/html", WEB_PAGE);
}

void handleApiConfigGet() {
  String payload = "{";
  payload += "\"ip\":\"" + WiFi.localIP().toString() + "\",";
  payload += "\"ai_host\":\"" + jsonEscape(gAiHost) + "\",";
  payload += "\"whisper_port\":" + String(gWhisperPort) + ",";
  payload += "\"tts_port\":" + String(gTtsPort) + ",";
  payload += "\"gemini_api_key\":\"" + jsonEscape(gGeminiApiKey) + "\",";
  payload += "\"gemini_model\":\"" + jsonEscape(gGeminiModel) + "\"";
  payload += "}";
  web.send(200, "application/json", payload);
}

void handleApiConfigPost() {
  if (!web.hasArg("plain")) {
    web.send(400, "application/json", "{\"ok\":false,\"error\":\"missing_body\"}");
    return;
  }
  StaticJsonDocument<256> doc;
  DeserializationError err = deserializeJson(doc, web.arg("plain"));
  if (err) {
    web.send(400, "application/json", "{\"ok\":false,\"error\":\"bad_json\"}");
    return;
  }

  const String host = String((const char*)(doc["ai_host"] | ""));
  const uint16_t w = (uint16_t)(doc["whisper_port"] | (int)gWhisperPort);
  const uint16_t t = (uint16_t)(doc["tts_port"] | (int)gTtsPort);
  const String gk = String((const char*)(doc["gemini_api_key"] | gGeminiApiKey.c_str()));
  const String gm = String((const char*)(doc["gemini_model"] | gGeminiModel.c_str()));
  if (!isValidHostText(host) || w == 0 || t == 0 || gk.length() < 8 || gm.length() < 3) {
    web.send(400, "application/json", "{\"ok\":false,\"error\":\"invalid_config\"}");
    return;
  }

  gAiHost = host;
  gWhisperPort = w;
  gTtsPort = t;
  gGeminiApiKey = gk;
  gGeminiModel = gm;
  saveNetConfig();
  sendEspNowAck(0x22, "S1:NETCFG:UPDATED");
  web.send(200, "application/json", "{\"ok\":true}");
}

void initWebServer() {
  web.on("/", HTTP_GET, handleWebRoot);
  web.on("/index.html", HTTP_GET, handleWebRoot);
  web.on("/api/config", HTTP_GET, handleApiConfigGet);
  web.on("/api/config", HTTP_POST, handleApiConfigPost);
  web.begin();
}

// ================= WAV HEADER =================
void writeWavHeader(uint32_t dataSize) {
  uint32_t fileSize = dataSize + 36;

  memcpy(wavHeader, "RIFF", 4);
  wavHeader[4] = fileSize & 0xFF;
  wavHeader[5] = (fileSize >> 8) & 0xFF;
  wavHeader[6] = (fileSize >> 16) & 0xFF;
  wavHeader[7] = (fileSize >> 24) & 0xFF;

  memcpy(wavHeader + 8, "WAVEfmt ", 8);

  wavHeader[16] = 16;
  wavHeader[20] = 1;
  wavHeader[22] = 1;

  wavHeader[24] = SAMPLE_RATE & 0xFF;
  wavHeader[25] = (SAMPLE_RATE >> 8) & 0xFF;
  wavHeader[26] = (SAMPLE_RATE >> 16) & 0xFF;
  wavHeader[27] = (SAMPLE_RATE >> 24) & 0xFF;

  uint32_t byteRate = SAMPLE_RATE * 2;
  wavHeader[28] = byteRate & 0xFF;
  wavHeader[29] = (byteRate >> 8) & 0xFF;
  wavHeader[30] = (byteRate >> 16) & 0xFF;
  wavHeader[31] = (byteRate >> 24) & 0xFF;

  wavHeader[32] = 2;
  wavHeader[34] = 16;

  memcpy(wavHeader + 36, "data", 4);

  wavHeader[40] = dataSize & 0xFF;
  wavHeader[41] = (dataSize >> 8) & 0xFF;
  wavHeader[42] = (dataSize >> 16) & 0xFF;
  wavHeader[43] = (dataSize >> 24) & 0xFF;
}

bool isGeminiListenCommand(const char* text) {
  if (text == nullptr) return false;

  char norm[80];
  size_t j = 0;
  for (size_t i = 0; text[i] != '\0' && j < sizeof(norm) - 1; i++) {
    char c = text[i];
    if (c >= 'A' && c <= 'Z') c = (char)(c + ('a' - 'A'));
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
      norm[j++] = c;
    }
  }
  norm[j] = '\0';

  if (strcmp(norm, "geminilisten") == 0) return true;
  if (strcmp(norm, "geminisystemlisten") == 0) return true;
  if (strcmp(norm, "geminisystemlist") == 0) return true;
  if (strcmp(norm, "gemniistemlist") == 0) return true;
  if (strcmp(norm, "gemniistemlisten") == 0) return true;
  if (strcmp(norm, "gemnilistnen") == 0) return true;
  if (strcmp(norm, "gemnilisten") == 0) return true;
  if (strcmp(norm, "ailisten") == 0) return true;
  if (strcmp(norm, "listen") == 0) return true;
  if (strcmp(norm, "systemlisten") == 0) return true;
  if (strcmp(norm, "systemlist") == 0) return true;
  if (strcmp(norm, "startlisten") == 0) return true;
  if (strstr(norm, "gemini") != nullptr && strstr(norm, "listen") != nullptr) return true;
  if (strstr(norm, "gemini") != nullptr && strstr(norm, "system") != nullptr && strstr(norm, "list") != nullptr) return true;
  if (strstr(norm, "gemni") != nullptr && strstr(norm, "istem") != nullptr && strstr(norm, "list") != nullptr) return true;
  if (strstr(norm, "gemni") != nullptr && strstr(norm, "listn") != nullptr) return true;
  if (strstr(norm, "ai") != nullptr && strstr(norm, "listen") != nullptr) return true;
  return false;
}

void onEspNowRecv(const esp_now_recv_info_t* recvInfo, const uint8_t* data, int len) {
  const uint8_t* mac = recvInfo->src_addr;
  if (len < 2 || data == nullptr) return;

  MasterMsg msg{};
  const int copyLen = (len < (int)sizeof(msg)) ? len : (int)sizeof(msg);
  memcpy(&msg, data, copyLen);
  msg.text[sizeof(msg.text) - 1] = '\0';

  const bool isListenTrigger = (msg.code == 0x21 || isGeminiListenCommand(msg.text));
  if (isListenTrigger) {
    const unsigned long now = millis();
    // Prevent duplicate retriggers from repeated/broadcast frames.
    if (!g_flowRunning && (now - g_lastEspNowTriggerMs > 4000)) {
      g_espNowListenRequested = true;
      g_lastEspNowTriggerMs = now;
      Serial.println("ESP-NOW listen trigger accepted");
      sendEspNowAck(0x21, "SLAVE1:AI_LISTEN:ACCEPTED");
    } else if (g_flowRunning) {
      sendEspNowAck(0x21, "SLAVE1:AI_LISTEN:IGNORED_BUSY");
    } else {
      Serial.println("ESP-NOW listen trigger ignored: cooldown");
      sendEspNowAck(0x21, "SLAVE1:AI_LISTEN:IGNORED_COOLDOWN");
    }
    return;
  }

  String text = String(msg.text);
  text.trim();
  text.toUpperCase();
  if (text == "S1:IP?" || text == "SLAVE1:IP?" || text == "IP?") {
    sendIpReportToMaster(true);
  }
}

void setupEspNow() {
  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init failed");
    g_espNowReady = false;
    return;
  }
  esp_now_peer_info_t peer{};
  memcpy(peer.peer_addr, BROADCAST_MAC, 6);
  peer.channel = 0;
  peer.encrypt = false;
  peer.ifidx = WIFI_IF_STA;
  if (!esp_now_is_peer_exist(BROADCAST_MAC)) {
    esp_now_add_peer(&peer);
  }
  esp_now_register_recv_cb(onEspNowRecv);
  Serial.println("ESP-NOW ready");
  g_espNowReady = true;
}

// ================= MIC SETUP =================
void setupMic() {
  i2s_driver_uninstall(AUDIO_I2S_PORT);

  i2s_config_t config = {
    .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX),
    .sample_rate = SAMPLE_RATE,
    .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
    .channel_format = I2S_CHANNEL_FMT_ONLY_LEFT,
    .communication_format = I2S_COMM_FORMAT_I2S,
    .dma_buf_count = 4,
    .dma_buf_len = 512
  };

  i2s_pin_config_t pins = {
    .bck_io_num = MIC_BCLK,
    .ws_io_num = MIC_LRC,
    .data_out_num = I2S_PIN_NO_CHANGE,
    .data_in_num = MIC_DIN
  };

  i2s_driver_install(AUDIO_I2S_PORT, &config, 0, NULL);
  i2s_set_pin(AUDIO_I2S_PORT, &pins);
}

// ================= SPEAKER SETUP =================
void setupSpeaker() {
  i2s_driver_uninstall(AUDIO_I2S_PORT);

  i2s_config_t config = {
    .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX),
    .sample_rate = TTS_SAMPLE_RATE,
    .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
    .channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT,
    .communication_format = I2S_COMM_FORMAT_STAND_I2S,
    .intr_alloc_flags = 0,
    .dma_buf_count = 16,
    .dma_buf_len = 1024,
    .use_apll = true,
    .tx_desc_auto_clear = true,
    .fixed_mclk = 0
  };

  i2s_pin_config_t pins = {
    .bck_io_num = SPK_BCLK,
    .ws_io_num = SPK_LRC,
    .data_out_num = SPK_DOUT,
    .data_in_num = I2S_PIN_NO_CHANGE
  };

  esp_err_t err = i2s_driver_install(AUDIO_I2S_PORT, &config, 0, NULL);
  if (err != ESP_OK) {
    Serial.printf("I2S speaker driver install failed: %d\n", (int)err);
    return;
  }

  err = i2s_set_pin(AUDIO_I2S_PORT, &pins);
  if (err != ESP_OK) {
    Serial.printf("I2S speaker pin set failed: %d\n", (int)err);
    return;
  }

  err = i2s_set_clk(AUDIO_I2S_PORT, TTS_SAMPLE_RATE, I2S_BITS_PER_SAMPLE_16BIT, I2S_CHANNEL_STEREO);
  if (err != ESP_OK) {
    Serial.printf("I2S speaker clock set failed: %d\n", (int)err);
    return;
  }
}

// ================= TTS =================
void speak(String text) {
  setupSpeaker();

  WiFiClient client;
  if (!client.connect(gAiHost.c_str(), gTtsPort)) {
    Serial.println("TTS connect failed");
    return;
  }

  client.println("POST " + String(TTS_PATH) + " HTTP/1.1");
  client.println("Host: " + gAiHost);
  client.println("Content-Type: text/plain");
  client.println("Content-Length: " + String(text.length()));
  client.println("Connection: close");
  client.println();
  client.print(text);
  client.setTimeout(15000);

  unsigned long waitStart = millis();
  while (!client.available() && client.connected() && (millis() - waitStart < 15000)) {
    delay(5);
  }

  if (!client.available()) {
    Serial.println("TTS response timeout");
    client.stop();
    return;
  }

  String statusLine = client.readStringUntil('\n');
  statusLine.trim();
  if (statusLine.indexOf("200") == -1) {
    Serial.println("TTS HTTP error: " + statusLine);
    client.stop();
    return;
  }

  while (client.connected()) {
    String line = client.readStringUntil('\n');
    if (line == "\r" || line.length() == 0) break;
  }

  uint8_t buffer[TTS_BUFFER_SIZE];
  static int16_t stereoBuffer[TTS_BUFFER_SIZE];
  bool played = false;
  size_t totalAudioBytes = 0;

  i2s_zero_dma_buffer(AUDIO_I2S_PORT);

  while (client.connected() || client.available()) {
    int len = client.read(buffer, TTS_BUFFER_SIZE);
    if (len > 0) {
      int16_t *mono = (int16_t*)buffer;
      int samples = len / 2;

      for (int i = 0; i < samples; i++) {
        stereoBuffer[2 * i] = mono[i];
        stereoBuffer[2 * i + 1] = mono[i];
      }

      size_t written;
      i2s_write(AUDIO_I2S_PORT, stereoBuffer, samples * 4, &written, portMAX_DELAY);
      played = true;
      totalAudioBytes += len;
    } else {
      if (!client.connected()) break;
      delay(2);
    }
  }

  if (!played) {
    Serial.println("No TTS audio bytes received.");
  } else {
    Serial.printf("TTS audio bytes received: %u\n", (unsigned int)totalAudioBytes);
  }

  int16_t silence[512] = {0};
  size_t written;
  i2s_write(AUDIO_I2S_PORT, silence, sizeof(silence), &written, portMAX_DELAY);
  delay(10);

  client.stop();
}

// ================= GEMINI =================
String callGemini(String prompt) {

  WiFiClientSecure client;
  client.setInsecure();

  if (!client.connect(GEMINI_HOST, GEMINI_PORT))
    return "";

  String url = "/v1beta/models/" + gGeminiModel + ":generateContent?key=" + gGeminiApiKey;

  StaticJsonDocument<2048> req;
  String guidedPrompt = "Answer the user's request in exactly 2 complete sentences with clear detail. "
                        "Do not use bullet points or headings.\nUser request: " + prompt;
  req["contents"][0]["parts"][0]["text"] = guidedPrompt;

  String body;
  serializeJson(req, body);

  client.println("POST " + url + " HTTP/1.1");
  client.println("Host: " + String(GEMINI_HOST));
  client.println("Content-Type: application/json");
  client.println("Content-Length: " + String(body.length()));
  client.println();
  client.println(body);

  while (client.connected()) {
    String line = client.readStringUntil('\n');
    if (line == "\r") break;
  }

  String response = "";
  while (client.available())
    response += client.readString();

  client.stop();

  int start = response.indexOf('{');
  int end = response.lastIndexOf('}');
  if (start == -1) return "";

  StaticJsonDocument<16384> doc;
  deserializeJson(doc, response.substring(start, end + 1));

  return doc["candidates"][0]["content"]["parts"][0]["text"].as<String>();
}


String keepFirstSentences(String text, int maxSentences) {
  text.replace("\r", "");
  text.replace("\n", " ");
  text.trim();
  if (maxSentences <= 0 || text.length() == 0) return "";

  String out = "";
  int sentenceCount = 0;
  int lastCut = 0;

  for (int i = 0; i < text.length() && sentenceCount < maxSentences; i++) {
    char c = text.charAt(i);
    if (c == '.' || c == '!' || c == '?') {
      String piece = text.substring(lastCut, i + 1);
      piece.trim();
      if (piece.length() > 0) {
        if (out.length() > 0) out += " ";
        out += piece;
        sentenceCount++;
        lastCut = i + 1;
      }
    }
  }

  if (out.length() == 0) {
    out = text;
  }

  return out;
}

// ================= STT =================
String recordAndTranscribe() {
  setupMic();

  Serial.println("Recording 6 seconds...");

  WiFiClient client;
  if (!client.connect(gAiHost.c_str(), gWhisperPort)) {
    Serial.println("Whisper connect failed");
    return "";
  }

  uint32_t totalBytes = SAMPLE_RATE * RECORD_SECONDS * 2;
  writeWavHeader(totalBytes);

  client.println("POST " + String(WHISPER_PATH) + " HTTP/1.1");
  client.println("Host: " + gAiHost);
  client.println("Content-Type: audio/wav");
  client.println("Content-Length: " + String(totalBytes + WAV_HEADER_SIZE));
  client.println("Connection: close");
  client.println();
  client.write(wavHeader, WAV_HEADER_SIZE);
  client.setTimeout(15000);

  i2s_zero_dma_buffer(AUDIO_I2S_PORT);

  uint32_t sent = 0;
  while (sent < totalBytes) {
    size_t bytesRead;
    i2s_read(AUDIO_I2S_PORT, audioBuffer, MIC_BUFFER_SIZE, &bytesRead, portMAX_DELAY);
    client.write((uint8_t*)audioBuffer, bytesRead);
    sent += bytesRead;
  }

  unsigned long waitStart = millis();
  while (!client.available() && client.connected() && (millis() - waitStart < 15000)) {
    delay(10);
  }

  if (!client.available()) {
    client.stop();
    return "";
  }

  String statusLine = client.readStringUntil('\n');
  statusLine.trim();
  if (statusLine.indexOf("200") == -1) {
    while (client.connected() || client.available()) {
      if (client.available()) client.read();
      else delay(5);
    }
    client.stop();
    return "";
  }

  while (client.connected()) {
    String line = client.readStringUntil('\n');
    if (line == "\r" || line.length() == 0) break;
  }

  String response = "";
  unsigned long bodyStart = millis();
  while (client.connected() || client.available()) {
    while (client.available()) {
      response += (char)client.read();
      bodyStart = millis();
    }
    if (millis() - bodyStart > 2000) break;
    delay(5);
  }

  client.stop();

  int start = response.indexOf('{');
  int end = response.lastIndexOf('}');
  if (start == -1 || end == -1 || end < start) return "";

  StaticJsonDocument<1024> doc;
  DeserializationError err = deserializeJson(doc, response.substring(start, end + 1));
  if (err) return "";

  return doc["text"].as<String>();
}

void runGeminiListenFlow(const char* sourceTag) {
  if (g_flowRunning) return;
  g_flowRunning = true;

  Serial.printf("Trigger: %s\n", sourceTag);
  sendEspNowAck(0x21, String("SLAVE1:AI_LISTEN:RUN:") + sourceTag);
  speak("I am ready, speak now.");

  String userText = recordAndTranscribe();
  Serial.println("User said:");
  Serial.println(userText);

  if (userText.length() > 0) {
    String reply = callGemini(userText);
    reply = keepFirstSentences(reply, 2);
    Serial.println("Gemini reply:");
    Serial.println(reply);
    speak(reply);
  }

  Serial.println("Ready again...");
  sendEspNowAck(0x21, "SLAVE1:AI_LISTEN:DONE");
  g_flowRunning = false;
}


// ================= SETUP =================
void setup() {
  Serial.begin(115200);
  pinMode(PIN_STATUS_LED, OUTPUT);
  writeStatusLed(0);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  while (WiFi.status() != WL_CONNECTED) {
    updateStatusLed();
    delay(500);
  }

  Serial.print("STT slave IP: ");
  Serial.println(WiFi.localIP());
  loadNetConfig();

  setupEspNow();
  sendIpReportToMaster(true);
  initWebServer();
  setupMic();

  Serial.println("System Ready.");
  Serial.print("Config UI: http://");
  Serial.print(WiFi.localIP());
  Serial.println("/");
  Serial.println("Type: gemini listen");
}

// ================= LOOP =================
void loop() {
  updateStatusLed();
  web.handleClient();
  sendIpReportToMaster(false);

  if (g_espNowListenRequested) {
    g_espNowListenRequested = false;
    runGeminiListenFlow("ESP-NOW");
  }

  if (Serial.available()) {
    String cmd = Serial.readStringUntil('\n');
    cmd.trim();

    if (isGeminiListenCommand(cmd.c_str())) {
      runGeminiListenFlow("Serial");
    }
  }
}
