#include <esp32cam.h>

#include <WiFi.h>
#include <WebServer.h>
#include <esp_camera.h>
#include <esp_now.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <ESPmDNS.h>
#include <Preferences.h>

constexpr const char* WIFI_SSID = "LAC-R";
constexpr const char* WIFI_PASS = "YOUR_WIFI_PASSWORD";
constexpr uint16_t HTTP_PORT = 80;
constexpr const char* CAM_HOSTNAME = "lac-cam";
constexpr bool WIFI_USE_STATIC_IP = false;
IPAddress WIFI_STATIC_IP(10, 246, 60, 60);
IPAddress WIFI_GATEWAY(10, 246, 60, 1);
IPAddress WIFI_SUBNET(255, 255, 255, 0);
IPAddress WIFI_DNS1(8, 8, 8, 8);
IPAddress WIFI_DNS2(1, 1, 1, 1);

constexpr const char* GEMINI_API_KEY_DEFAULT = "YOUR_GEMINI_API_KEY";

struct MasterMsg {
  uint8_t type;
  uint8_t code;
  char text[64];
};

enum CameraMode : uint8_t {
  MODE_STREAM = 1,
  MODE_VISION = 2
};

WebServer server(HTTP_PORT);
esp32cam::Resolution initialResolution;
CameraMode g_mode = MODE_STREAM;
bool g_streamEnabled = false;
unsigned long g_lastTriggerMs = 0;
String g_lastVisionImageB64 = "";
bool g_espNowReady = false;
uint8_t BROADCAST_MAC[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
uint8_t* g_lastCaptureJpeg = nullptr;
size_t g_lastCaptureJpegLen = 0;
Preferences gPrefs;
String gGeminiApiKey = GEMINI_API_KEY_DEFAULT;
String gGeminiModel = "gemini-2.0-flash";

constexpr const char* PREF_NS = "camcfg";
constexpr const char* PREF_KEY_GKEY = "gkey";
constexpr const char* PREF_KEY_GMODEL = "gmodel";

const char* base64Chars =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
    "abcdefghijklmnopqrstuvwxyz"
    "0123456789+/";

String encodeImageToBase64(uint8_t* data, size_t length) {
  String base64 = "";
  base64.reserve((length * 4 / 3) + 8);
  int i = 0;
  int j = 0;
  uint8_t a3[3];
  uint8_t a4[4];

  while (length--) {
    a3[i++] = *(data++);
    if (i == 3) {
      a4[0] = (a3[0] & 0xfc) >> 2;
      a4[1] = ((a3[0] & 0x03) << 4) + ((a3[1] & 0xf0) >> 4);
      a4[2] = ((a3[1] & 0x0f) << 2) + ((a3[2] & 0xc0) >> 6);
      a4[3] = a3[2] & 0x3f;
      for (i = 0; i < 4; i++) base64 += base64Chars[a4[i]];
      i = 0;
    }
  }

  if (i) {
    for (j = i; j < 3; j++) a3[j] = '\0';
    a4[0] = (a3[0] & 0xfc) >> 2;
    a4[1] = ((a3[0] & 0x03) << 4) + ((a3[1] & 0xf0) >> 4);
    a4[2] = ((a3[1] & 0x0f) << 2) + ((a3[2] & 0xc0) >> 6);
    for (j = 0; j < i + 1; j++) base64 += base64Chars[a4[j]];
    while (i++ < 3) base64 += '=';
  }

  return base64;
}

String jsonEscape(const String& s) {
  String out;
  out.reserve(s.length() + 24);
  for (size_t i = 0; i < s.length(); ++i) {
    const char c = s[i];
    if (c == '"' || c == '\\') out += '\\';
    out += c;
  }
  return out;
}

void loadGeminiConfig() {
  if (!gPrefs.begin(PREF_NS, true)) return;
  const String key = gPrefs.getString(PREF_KEY_GKEY, gGeminiApiKey);
  const String model = gPrefs.getString(PREF_KEY_GMODEL, gGeminiModel);
  gPrefs.end();
  if (key.length() > 8) gGeminiApiKey = key;
  if (model.length() > 2) gGeminiModel = model;
}

void saveGeminiConfig() {
  if (!gPrefs.begin(PREF_NS, false)) return;
  gPrefs.putString(PREF_KEY_GKEY, gGeminiApiKey);
  gPrefs.putString(PREF_KEY_GMODEL, gGeminiModel);
  gPrefs.end();
}

void cacheLastCapturedJpeg(const uint8_t* data, size_t len) {
  if (data == nullptr || len == 0) return;
  uint8_t* copy = reinterpret_cast<uint8_t*>(malloc(len));
  if (copy == nullptr) return;
  memcpy(copy, data, len);
  if (g_lastCaptureJpeg != nullptr) {
    free(g_lastCaptureJpeg);
  }
  g_lastCaptureJpeg = copy;
  g_lastCaptureJpegLen = len;
}

String readBodyField(const String& key) {
  if (server.hasArg(key)) return server.arg(key);
  if (!server.hasArg("plain")) return "";

  const String body = server.arg("plain");
  const String marker = "\"" + key + "\"";
  const int keyPos = body.indexOf(marker);
  if (keyPos < 0) return "";
  const int colonPos = body.indexOf(':', keyPos + marker.length());
  if (colonPos < 0) return "";
  int firstQuote = body.indexOf('"', colonPos + 1);
  if (firstQuote < 0) return "";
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
    if (ch == '"') break;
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

void publishNow(uint8_t type, uint8_t code, const String& text) {
  if (!g_espNowReady) return;
  MasterMsg msg{};
  msg.type = type;
  msg.code = code;
  text.substring(0, sizeof(msg.text) - 1).toCharArray(msg.text, sizeof(msg.text));
  esp_now_send(BROADCAST_MAC, reinterpret_cast<uint8_t*>(&msg), sizeof(msg));
}

void reportCameraIpEspNow() {
  const String ip = WiFi.localIP().toString();
  if (ip.length() == 0 || ip == "0.0.0.0") return;
  publishNow(1, 0x1E, "CAM:IP=" + ip);
}

bool initCamera() {
  using namespace esp32cam;
  initialResolution = Resolution::find(1024, 768);
  Config cfg;
  cfg.setPins(pins::AiThinker);
  cfg.setResolution(initialResolution);
  cfg.setJpeg(80);
  return Camera.begin(cfg);
}

String callGeminiVision(const String& prompt, const String& imageB64) {
  WiFiClientSecure client;
  client.setInsecure();
  if (!client.connect("generativelanguage.googleapis.com", 443)) {
    return "";
  }

  const size_t estimated = imageB64.length() + prompt.length() + 12288;
  if (estimated > 250000) {
    return "Image is too large. Please retake.";
  }

  DynamicJsonDocument req(estimated);
  JsonArray contents = req.createNestedArray("contents");
  JsonObject content = contents.createNestedObject();
  JsonArray parts = content.createNestedArray("parts");

  JsonObject textPart = parts.createNestedObject();
  textPart["text"] = prompt;

  JsonObject imagePart = parts.createNestedObject();
  JsonObject inlineData = imagePart.createNestedObject("inlineData");
  inlineData["mimeType"] = "image/jpeg";
  inlineData["data"] = imageB64;

  JsonObject gen = req.createNestedObject("generationConfig");
  gen["maxOutputTokens"] = 180;
  gen["temperature"] = 0.5;

  String body;
  serializeJson(req, body);
  Serial.printf("Gemini payload bytes=%u\n", (unsigned)body.length());

  const String url = "/v1beta/models/" + gGeminiModel + ":generateContent?key=" + gGeminiApiKey;
  client.println("POST " + url + " HTTP/1.1");
  client.println("Host: generativelanguage.googleapis.com");
  client.println("Content-Type: application/json");
  client.println("Content-Length: " + String(body.length()));
  client.println("Connection: close");
  client.println();
  client.println(body);

  while (client.connected()) {
    String line = client.readStringUntil('\n');
    if (line == "\r") break;
  }

  String response = "";
  while (client.available()) response += client.readString();
  client.stop();
  Serial.printf("Gemini raw response bytes=%u\n", (unsigned)response.length());

  const int start = response.indexOf('{');
  const int end = response.lastIndexOf('}');
  if (start < 0 || end < 0 || end < start) {
    Serial.println("Gemini raw response parse boundary failed");
    return "";
  }

  DynamicJsonDocument doc(32768);
  if (deserializeJson(doc, response.substring(start, end + 1)) != DeserializationError::Ok) {
    Serial.println("Gemini JSON parse failed");
    return "";
  }
  const String out = doc["candidates"][0]["content"]["parts"][0]["text"].as<String>();
  if (out.length() == 0) {
    Serial.println("Gemini response had empty text");
  }
  return out;
}
String captureAskVision(const String& prompt) {
  sensor_t* s = esp_camera_sensor_get();
  const framesize_t prevFs = s->status.framesize;
  const int prevQ = s->status.quality;
  s->set_framesize(s, FRAMESIZE_QVGA);
  s->set_quality(s, 14);
  delay(30);

  camera_fb_t* fb = esp_camera_fb_get();
  if (!fb) {
    s->set_framesize(s, prevFs);
    s->set_quality(s, prevQ);
    return "capture_failed";
  }

  Serial.printf("Captured JPEG bytes=%u mode=%s\n", (unsigned)fb->len, (g_mode == MODE_VISION) ? "VISION" : "STREAM");
  cacheLastCapturedJpeg(fb->buf, fb->len);
  String imageB64 = encodeImageToBase64(fb->buf, fb->len);
  esp_camera_fb_return(fb);
  s->set_framesize(s, prevFs);
  s->set_quality(s, prevQ);

  if (imageB64.length() == 0) return "encode_failed";
  g_lastVisionImageB64 = imageB64;
  String answer = callGeminiVision(prompt, imageB64);
  if (answer.length() == 0) return "gemini_failed";

  Serial.println("Gemini vision reply:");
  Serial.println(answer);
  return answer;
}

String captureVisionImageOnly() {
  sensor_t* s = esp_camera_sensor_get();
  const framesize_t prevFs = s->status.framesize;
  const int prevQ = s->status.quality;
  s->set_framesize(s, FRAMESIZE_QVGA);
  s->set_quality(s, 14);
  delay(30);

  camera_fb_t* fb = esp_camera_fb_get();
  if (!fb) {
    s->set_framesize(s, prevFs);
    s->set_quality(s, prevQ);
    return "capture_failed";
  }

  Serial.printf("Captured JPEG bytes=%u mode=%s\n", (unsigned)fb->len, (g_mode == MODE_VISION) ? "VISION" : "STREAM");
  cacheLastCapturedJpeg(fb->buf, fb->len);
  g_lastVisionImageB64 = encodeImageToBase64(fb->buf, fb->len);
  esp_camera_fb_return(fb);
  s->set_framesize(s, prevFs);
  s->set_quality(s, prevQ);

  if (g_lastVisionImageB64.length() == 0) return "encode_failed";
  return "ok";
}

void applyCameraCommand(const String& command) {
  String cmd = command;
  cmd.trim();
  cmd.toUpperCase();
  if (cmd.length() == 0) return;

  if (cmd == "CAMERA:ON") {
    g_mode = MODE_STREAM;
    g_streamEnabled = true;
    Serial.println("Camera stream ON");
    Serial.print("Stream URL: http://");
    Serial.print(WiFi.localIP());
    Serial.println("/stream");
    return;
  }
  if (cmd == "CAMERA:OFF") {
    g_streamEnabled = false;
    Serial.println("Camera stream OFF");
    Serial.print("Vision UI: http://");
    Serial.print(WiFi.localIP());
    Serial.println("/vision");
    return;
  }
  if (cmd == "MODE:STREAM") {
    g_mode = MODE_STREAM;
    Serial.println("Mode STREAM");
    return;
  }
  if (cmd == "MODE:VISION") {
    g_mode = MODE_VISION;
    Serial.println("Mode VISION");
    return;
  }
  if (cmd == "CAMERA:CAPTURE") {
    if (g_mode != MODE_VISION) {
      camera_fb_t* fb = esp_camera_fb_get();
      if (!fb) {
        Serial.println("Capture failed");
        return;
      }
      Serial.printf("Captured JPEG bytes=%u mode=STREAM\n", (unsigned)fb->len);
      esp_camera_fb_return(fb);
      Serial.println("Capture done in STREAM mode.");
      return;
    }

    const String ans = captureAskVision("Describe this image in 2 complete helpful sentences.");
    Serial.println(ans == "capture_failed" || ans == "encode_failed" || ans == "gemini_failed"
                     ? (String("Vision flow failed: ") + ans)
                     : "Vision reply generated");
  }
}

void handleOptions() {
  sendJson(204, "");
}

void handleStatus() {
  String payload = "{";
  payload += "\"ok\":true,";
  payload += "\"mode\":\"" + String((g_mode == MODE_VISION) ? "vision" : "stream") + "\",";
  payload += "\"stream_enabled\":" + String(g_streamEnabled ? "true" : "false") + ",";
  payload += "\"captured_ready\":" + String(g_lastVisionImageB64.length() > 0 ? "true" : "false") + ",";
  payload += "\"gemini_model\":\"" + jsonEscape(gGeminiModel) + "\",";
  payload += "\"ip\":\"" + WiFi.localIP().toString() + "\",";
  payload += "\"stream_url\":\"http://" + WiFi.localIP().toString() + ":" + String(HTTP_PORT) + "/stream\"";
  payload += "}";
  sendJson(200, payload);
}

void handleControl() {
  const String command = readBodyField("command");
  const String cmd = command.length() > 0 ? command : readBodyField("cmd");
  if (cmd.length() == 0) {
    sendJson(400, "{\"ok\":false,\"error\":\"command_required\"}");
    return;
  }
  applyCameraCommand(cmd);
  sendJson(200, "{\"ok\":true}");
}

void handleGeminiConfigGet() {
  String payload = "{";
  payload += "\"ok\":true,";
  payload += "\"gemini_api_key\":\"" + jsonEscape(gGeminiApiKey) + "\",";
  payload += "\"gemini_model\":\"" + jsonEscape(gGeminiModel) + "\"";
  payload += "}";
  sendJson(200, payload);
}

void handleGeminiConfigPost() {
  const String key = readBodyField("gemini_api_key");
  const String model = readBodyField("gemini_model");
  if (key.length() < 8 || model.length() < 3) {
    sendJson(400, "{\"ok\":false,\"error\":\"invalid_config\"}");
    return;
  }
  gGeminiApiKey = key;
  gGeminiModel = model;
  saveGeminiConfig();
  sendJson(200, "{\"ok\":true}");
}

const char INDEX_PAGE[] PROGMEM = R"HTML(
<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8" />
  <meta name="viewport" content="width=device-width, initial-scale=1" />
  <title>LAC-R ESP32-CAM Vision</title>
  <style>
    :root {
      --bg1: #e9f5ff;
      --bg2: #f7fbff;
      --card: #ffffff;
      --line: #c7e4ff;
      --ink: #0c3d66;
      --muted: #4a7396;
      --pri: #2b8fd6;
      --pri2: #1c73b4;
      --ok: #1376d5;
      --warn: #c06014;
    }
    * { box-sizing: border-box; }
    body {
      margin: 0;
      min-height: 100vh;
      font-family: "Segoe UI", Tahoma, Arial, sans-serif;
      color: var(--ink);
      background: linear-gradient(150deg, var(--bg1) 0%, var(--bg2) 45%, #e0f1ff 100%);
      display: grid;
      place-items: center;
      padding: 16px;
    }
    .card {
      width: min(960px, 100%);
      background: var(--card);
      border: 1px solid var(--line);
      border-radius: 16px;
      box-shadow: 0 14px 34px rgba(13, 72, 116, 0.14);
      padding: 16px;
    }
    h1 { margin: 0 0 6px; font-size: 24px; }
    .sub { margin: 0 0 14px; color: var(--muted); font-size: 13px; }
    .grid { display: grid; grid-template-columns: 1.2fr 1fr; gap: 12px; }
    @media (max-width: 860px) { .grid { grid-template-columns: 1fr; } }
    .panel { border: 1px solid var(--line); border-radius: 12px; background: #f8fcff; padding: 12px; }
    .row { display: flex; flex-wrap: wrap; gap: 8px; margin-bottom: 10px; }
    button {
      border: none; border-radius: 10px; padding: 10px 12px; color: #fff;
      background: var(--pri); font-weight: 600; cursor: pointer;
    }
    button:hover { background: var(--pri2); }
    button.alt { background: #5aaee5; }
    textarea, input {
      width: 100%; border: 1px solid #99cbef; border-radius: 10px; padding: 10px;
      color: var(--ink); background: #fff; resize: vertical;
    }
    pre {
      margin: 0; border: 1px solid var(--line); background: #fff; border-radius: 10px;
      min-height: 120px; padding: 10px; white-space: pre-wrap; word-break: break-word; color: #123a5b;
    }
    .warn {
      display: none; margin-bottom: 10px; color: var(--warn); background: #fff3e8;
      border: 1px solid #ffd7b3; border-radius: 8px; padding: 8px; font-size: 13px;
    }
    .kv { display: grid; grid-template-columns: 120px 1fr; gap: 6px 8px; font-size: 14px; }
    .k { color: var(--muted); }
    .v { font-weight: 600; word-break: break-word; }
    .mono { font-family: Consolas, monospace; }
    .stream {
      width: 100%; border: 1px solid var(--line); border-radius: 10px;
      background: #dff1ff; min-height: 220px; object-fit: contain;
    }
  </style>
</head>
<body>
  <main class="card">
    <h1>LAC-R ESP32-CAM Vision</h1>
    <p class="sub">Compatible with current ESP32Cam_Core API routes.</p>

    <div class="grid">
      <section class="panel">
        <div id="warn" class="warn">Stream is ON. Turn it OFF before Capture/Ask.</div>
        <div class="row">
          <button id="streamBtn" class="alt" onclick="toggleStream()">Stream ON</button>
          <button onclick="captureOnly()">Capture</button>
          <button id="askBtn" onclick="askOnly()" disabled>Ask</button>
        </div>
        <div class="row">
          <button class="alt" onclick="setPrompt('What can I see in this image?')">What can I see?</button>
          <button class="alt" onclick="setPrompt('Analyze this image and explain the key details clearly.')">Analyze image</button>
          <button class="alt" onclick="setPrompt('Tell me about this person if known, and describe visible features.')">About person</button>
        </div>
        <textarea id="prompt" rows="4">Describe this image in 2 complete helpful sentences.</textarea>
        <div style="margin-top:10px"><pre id="output">Ready.</pre></div>
      </section>

      <section class="panel">
        <div class="kv">
          <div class="k">Mode</div><div class="v" id="mode">-</div>
          <div class="k">Stream</div><div class="v" id="streamState">-</div>
          <div class="k">IP</div><div class="v mono" id="ip">-</div>
          <div class="k">Gemini Model</div><div class="v mono" id="gemModel">-</div>
          <div class="k">Stream URL</div><div class="v mono" id="streamUrl">-</div>
        </div>
        <hr style="border:none;border-top:1px solid var(--line);margin:10px 0">
        <img id="streamImg" class="stream" alt="Stream preview (when enabled)" />
        <hr style="border:none;border-top:1px solid var(--line);margin:10px 0">
        <div class="k">Gemini API Key</div>
        <input id="gApi" placeholder="AIza..." />
        <div class="k" style="margin-top:8px">Gemini Model/Version</div>
        <input id="gModel" placeholder="gemini-2.0-flash" />
        <div class="row" style="margin-top:8px">
          <button class="alt" onclick="saveGeminiCfg()">Save Gemini Config</button>
        </div>
      </section>
    </div>
  </main>

  <script>
    const warnEl = document.getElementById('warn');
    const outEl = document.getElementById('output');
    const streamBtn = document.getElementById('streamBtn');
    const askBtn = document.getElementById('askBtn');
    const streamImg = document.getElementById('streamImg');
    let captured = false;
    let streamOn = false;

    function setPrompt(v) { document.getElementById('prompt').value = v; }
    async function getStatus() {
      const r = await fetch('/api/status', { cache: 'no-store' });
      if (!r.ok) throw new Error('status_failed');
      return r.json();
    }
    async function refreshStatus() {
      try {
        const j = await getStatus();
        streamOn = !!j.stream_enabled;
        captured = !!j.captured_ready || captured;
        document.getElementById('mode').textContent = j.mode || '-';
        document.getElementById('streamState').textContent = streamOn ? 'ON' : 'OFF';
        document.getElementById('ip').textContent = j.ip || '-';
        document.getElementById('gemModel').textContent = j.gemini_model || '-';
        document.getElementById('streamUrl').textContent = j.stream_url || '-';
        streamBtn.textContent = streamOn ? 'Stream OFF' : 'Stream ON';
        warnEl.style.display = streamOn ? 'block' : 'none';
        askBtn.disabled = streamOn || !captured;
        if (streamOn) {
          if (streamImg.src.indexOf('/stream') < 0) {
            streamImg.src = '/stream?t=' + Date.now();
          }
        } else if (captured) {
          streamImg.src = '/api/vision/last.jpg?t=' + Date.now();
        } else {
          streamImg.src = '';
        }
      } catch (_) {
        outEl.textContent = 'Failed to load /api/status';
      }
    }
    async function toggleStream() {
      try {
        const cmd = streamOn ? 'CAMERA:OFF' : 'CAMERA:ON';
        if (streamOn) {
          // Close current MJPEG connection first so server can process OFF.
          streamImg.src = '';
          await new Promise((r) => setTimeout(r, 200));
        }
        await fetch('/api/control', {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ command: cmd })
        });
        await refreshStatus();
      } catch (_) {
        outEl.textContent = 'Stream toggle failed.';
      }
    }
    async function captureOnly() {
      try {
        const r = await fetch('/api/vision/capture', { method: 'POST' });
        const t = await r.text();
        outEl.textContent = t;
        captured = r.ok && t.indexOf('"ok":true') >= 0;
        if (captured) {
          streamImg.src = '/api/vision/last.jpg?t=' + Date.now();
        }
        await refreshStatus();
      } catch (_) {
        outEl.textContent = 'Capture failed.';
      }
    }
    async function askOnly() {
      if (!captured) { outEl.textContent = 'Please capture first.'; return; }
      try {
        const prompt = document.getElementById('prompt').value;
        const r = await fetch('/api/vision/ask', {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ prompt })
        });
        outEl.textContent = await r.text();
      } catch (_) {
        outEl.textContent = 'Ask failed.';
      }
    }
    async function loadGeminiCfg(){
      try{
        const r=await fetch('/api/gemini/config',{cache:'no-store'});
        if(!r.ok) return;
        const j=await r.json();
        document.getElementById('gApi').value=j.gemini_api_key||'';
        document.getElementById('gModel').value=j.gemini_model||'';
      }catch(_){}
    }
    async function saveGeminiCfg(){
      try{
        const body={
          gemini_api_key:document.getElementById('gApi').value.trim(),
          gemini_model:document.getElementById('gModel').value.trim()
        };
        const r=await fetch('/api/gemini/config',{
          method:'POST',
          headers:{'Content-Type':'application/json'},
          body:JSON.stringify(body)
        });
        outEl.textContent=r.ok?'Gemini config saved.':'Gemini config save failed.';
        await refreshStatus();
      }catch(_){
        outEl.textContent='Gemini config save failed.';
      }
    }
    loadGeminiCfg();
    refreshStatus();
    setInterval(() => {
      if (!streamOn) refreshStatus();
    }, 1500);
  </script>
</body>
</html>
)HTML";

void handleVisionPage() {
  server.send_P(200, "text/html", INDEX_PAGE);
}

void handleIndexPage() {
  // Keep existing UI behavior; expose it on root/index routes too.
  handleVisionPage();
}

void handleVisionCapture() {
  if (g_streamEnabled) {
    sendJson(409, "{\"ok\":false,\"error\":\"stream_active_turn_camera_off\"}");
    return;
  }
  const String res = captureVisionImageOnly();
  if (res != "ok") {
    sendJson(502, String("{\"ok\":false,\"error\":\"") + res + "\"}");
    return;
  }
  sendJson(200, "{\"ok\":true,\"captured\":true}");
}

void handleVisionAsk() {
  if (g_streamEnabled) {
    sendJson(409, "{\"ok\":false,\"error\":\"stream_active_turn_camera_off\"}");
    return;
  }
  if (g_lastVisionImageB64.length() == 0) {
    sendJson(400, "{\"ok\":false,\"error\":\"capture_required\"}");
    return;
  }
  String prompt = readBodyField("prompt");
  if (prompt.length() == 0) {
    prompt = "Describe this image in 2 complete helpful sentences.";
  }
  const String ans = callGeminiVision(prompt, g_lastVisionImageB64);
  if (ans.length() == 0) {
    sendJson(502, "{\"ok\":false,\"error\":\"gemini_failed\"}");
    return;
  }
  sendJson(200, "{\"ok\":true,\"answer\":\"" + jsonEscape(ans) + "\"}");
}

void handleCaptureJpg() {
  camera_fb_t* fb = esp_camera_fb_get();
  if (!fb) {
    server.send(500, "text/plain", "capture_failed");
    return;
  }
  server.sendHeader("Content-Type", "image/jpeg");
  server.sendHeader("Content-Length", String(fb->len));
  server.send(200);
  WiFiClient client = server.client();
  client.write(fb->buf, fb->len);
  esp_camera_fb_return(fb);
}

void handleLastCapturedJpg() {
  if (g_lastCaptureJpeg == nullptr || g_lastCaptureJpegLen == 0) {
    server.send(404, "text/plain", "no_capture");
    return;
  }
  server.sendHeader("Content-Type", "image/jpeg");
  server.sendHeader("Content-Length", String(g_lastCaptureJpegLen));
  server.send(200);
  WiFiClient client = server.client();
  client.write(g_lastCaptureJpeg, g_lastCaptureJpegLen);
}

void handleStream() {
  if (!g_streamEnabled) {
    sendJson(503, "{\"ok\":false,\"error\":\"stream_disabled\"}");
    return;
  }

  WiFiClient client = server.client();
  client.print("HTTP/1.1 200 OK\r\nContent-Type: multipart/x-mixed-replace; boundary=frame\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n");
  while (client.connected() && g_streamEnabled) {
    camera_fb_t* fb = esp_camera_fb_get();
    if (!fb) {
      delay(50);
      continue;
    }
    client.print("--frame\r\nContent-Type: image/jpeg\r\nContent-Length: ");
    client.print(fb->len);
    client.print("\r\n\r\n");
    client.write(fb->buf, fb->len);
    client.print("\r\n");
    esp_camera_fb_return(fb);
    delay(60);
  }
}

void onEspNowRecv(const esp_now_recv_info_t* recvInfo, const uint8_t* data, int len) {
  (void)recvInfo;
  if (len != (int)sizeof(MasterMsg)) return;

  MasterMsg msg{};
  memcpy(&msg, data, sizeof(msg));
  msg.text[sizeof(msg.text) - 1] = '\0';
  const String text = String(msg.text);

  String upper = text;
  upper.trim();
  upper.toUpperCase();
  if (upper == "CAMERA:IP?" || upper == "CAM:IP?" || msg.code == 0x1E) {
    reportCameraIpEspNow();
    return;
  }

  const unsigned long now = millis();
  if (now - g_lastTriggerMs < 350) return;
  g_lastTriggerMs = now;

  if (text.indexOf("CAMERA:") >= 0 || msg.code == 0x1B || msg.code == 0x1C || msg.code == 0x1D || text.indexOf("TakePhoto") >= 0) {
    if (msg.code == 0x1B) applyCameraCommand("CAMERA:ON");
    else if (msg.code == 0x1C) applyCameraCommand("CAMERA:OFF");
    else if (msg.code == 0x1D || text.indexOf("TakePhoto") >= 0) {
      g_mode = MODE_VISION;
      applyCameraCommand("CAMERA:CAPTURE");
    } else {
      applyCameraCommand(text);
    }
  }
}

void setupEspNow() {
  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init failed");
    g_espNowReady = false;
    return;
  }
  g_espNowReady = true;

  esp_now_peer_info_t peer{};
  memcpy(peer.peer_addr, BROADCAST_MAC, 6);
  peer.channel = 0;
  peer.encrypt = false;
  if (!esp_now_is_peer_exist(BROADCAST_MAC)) {
    esp_now_add_peer(&peer);
  }

  esp_now_register_recv_cb(onEspNowRecv);
  Serial.println("ESP-NOW ready");
  reportCameraIpEspNow();
}

void setupHttpApi() {
  server.on("/", handleIndexPage);
  server.on("/index.html", handleIndexPage);
  server.on("/api/status", HTTP_OPTIONS, handleOptions);
  server.on("/api/status", HTTP_GET, handleStatus);
  server.on("/api/gemini/config", HTTP_OPTIONS, handleOptions);
  server.on("/api/gemini/config", HTTP_GET, handleGeminiConfigGet);
  server.on("/api/gemini/config", HTTP_POST, handleGeminiConfigPost);
  server.on("/api/control", HTTP_OPTIONS, handleOptions);
  server.on("/api/control", HTTP_POST, handleControl);
  server.on("/vision", handleVisionPage);
  server.on("/api/vision/capture", HTTP_OPTIONS, handleOptions);
  server.on("/api/vision/capture", HTTP_POST, handleVisionCapture);
  server.on("/api/vision/ask", HTTP_OPTIONS, handleOptions);
  server.on("/api/vision/ask", HTTP_POST, handleVisionAsk);
  server.on("/api/vision/last.jpg", HTTP_GET, handleLastCapturedJpg);
  server.on("/capture.jpg", HTTP_GET, handleCaptureJpg);
  server.on("/frame.jpg", HTTP_GET, handleCaptureJpg);
  server.on("/stream", HTTP_GET, handleStream);
  // Fallback for typo/cached paths so UI still loads.
  server.onNotFound([]() {
    handleIndexPage();
  });
  server.begin();
}

void setup() {
  Serial.begin(115200);
  delay(500);
  loadGeminiConfig();

  if (!initCamera()) {
    Serial.println("Camera init failed");
    while (1) delay(1000);
  }

  WiFi.mode(WIFI_STA);
  WiFi.setHostname(CAM_HOSTNAME);
  if (WIFI_USE_STATIC_IP) {
    if (!WiFi.config(WIFI_STATIC_IP, WIFI_GATEWAY, WIFI_SUBNET, WIFI_DNS1, WIFI_DNS2)) {
      Serial.println("Static IP config failed; fallback to DHCP");
    }
  }
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  while (WiFi.status() != WL_CONNECTED) {
    delay(250);
    Serial.print('.');
  }

  Serial.println();
  Serial.print("CAM IP: ");
  Serial.println(WiFi.localIP());
  Serial.print("Stream URL: http://");
  Serial.print(WiFi.localIP());
  Serial.println("/stream");
  Serial.print("Vision UI: http://");
  Serial.print(WiFi.localIP());
  Serial.println("/vision");
  Serial.print("Index UI: http://");
  Serial.print(WiFi.localIP());
  Serial.println("/");
  Serial.print("Frame URL: http://");
  Serial.print(WiFi.localIP());
  Serial.println("/frame.jpg");

  if (MDNS.begin(CAM_HOSTNAME)) {
    MDNS.addService("http", "tcp", HTTP_PORT);
    Serial.print("Hostname URL: http://");
    Serial.print(CAM_HOSTNAME);
    Serial.println(".local/");
  } else {
    Serial.println("mDNS failed");
  }

  setupEspNow();
  setupHttpApi();
  Serial.println("Camera core ready");
}

void loop() {
  server.handleClient();
}
