#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <driver/i2s.h>

#define WIFI_SSID "YOUR_WIFI_SSID"
#define WIFI_PASS "YOUR_WIFI_PASSWORD"

#define GEMINI_API_KEY "YOUR_GEMINI_API_KEY"

#define GEMINI_HOST "generativelanguage.googleapis.com"
#define GEMINI_PORT 443

#define TTS_HOST "10.246.60.167"
#define TTS_PORT 6000
#define TTS_PATH "/tts"

#define I2S_BCLK 27
#define I2S_LRC  26
#define I2S_DOUT 25

#define SAMPLE_RATE 22050
#define BUFFER_SIZE 2048

// ================= I2S SETUP =================
void setupI2S() {

  i2s_config_t config = {
    .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX),
    .sample_rate = SAMPLE_RATE,
    .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
    .channel_format = I2S_CHANNEL_FMT_ONLY_LEFT,
    .communication_format = I2S_COMM_FORMAT_STAND_I2S,
    .intr_alloc_flags = 0,
    .dma_buf_count = 8,
    .dma_buf_len = 512,
    .use_apll = false,
    .tx_desc_auto_clear = true,
    .fixed_mclk = 0
  };

  i2s_pin_config_t pins = {
    .bck_io_num = I2S_BCLK,
    .ws_io_num = I2S_LRC,
    .data_out_num = I2S_DOUT,
    .data_in_num = I2S_PIN_NO_CHANGE
  };

  i2s_driver_install(I2S_NUM_0, &config, 0, NULL);
  i2s_set_pin(I2S_NUM_0, &pins);

  Serial.println("I2S initialized.");
}

// ================= TTS FUNCTION =================
void speak(String text) {

  WiFiClient client;

  if (!client.connect(TTS_HOST, TTS_PORT)) {
    Serial.println("❌ TTS server connection failed!");
    return;
  }

  client.println("POST " + String(TTS_PATH) + " HTTP/1.1");
  client.println("Host: " + String(TTS_HOST));
  client.println("Content-Type: text/plain");
  client.println("Content-Length: " + String(text.length()));
  client.println("Connection: close");
  client.println();
  client.print(text);

  // Skip headers
  while (client.connected()) {
    String line = client.readStringUntil('\n');
    if (line == "\r") break;
  }

  uint8_t buffer[BUFFER_SIZE];

  while (client.connected()) {
    int len = client.read(buffer, BUFFER_SIZE);
    if (len > 0) {
      size_t written;
      i2s_write(I2S_NUM_0, buffer, len, &written, portMAX_DELAY);
    }
  }

  client.stop();
}

// ================= GEMINI FUNCTION =================
void callGemini(String prompt) {

  WiFiClientSecure client;
  client.setInsecure();

  if (!client.connect(GEMINI_HOST, GEMINI_PORT)) {
    Serial.println("❌ Gemini connection failed!");
    return;
  }

  String url = "/v1beta/models/gemini-2.5-flash:generateContent?key=" + String(GEMINI_API_KEY);

  StaticJsonDocument<2048> requestDoc;

  String fullPrompt =
    "You have up to 800 tokens available for the response. "
    "Answer according to the question's complexity and provide appropriate detail. "
    + prompt;

  requestDoc["contents"][0]["parts"][0]["text"] = fullPrompt;
  requestDoc["generationConfig"]["maxOutputTokens"] = 800;
  requestDoc["generationConfig"]["temperature"] = 0.8;

  String body;
  serializeJson(requestDoc, body);

  client.println("POST " + url + " HTTP/1.1");
  client.println("Host: " + String(GEMINI_HOST));
  client.println("Content-Type: application/json");
  client.println("Content-Length: " + String(body.length()));
  client.println("Connection: close");
  client.println();
  client.println(body);

  // Skip headers
  while (client.connected()) {
    String line = client.readStringUntil('\n');
    if (line == "\r") break;
  }

  String response = "";
  while (client.available()) {
    response += client.readString();
  }

  client.stop();

  int start = response.indexOf('{');
  int end = response.lastIndexOf('}');

  if (start == -1 || end == -1) {
    Serial.println("❌ JSON not found!");
    return;
  }

  String cleanJson = response.substring(start, end + 1);

  StaticJsonDocument<16384> responseDoc;
  if (deserializeJson(responseDoc, cleanJson)) {
    Serial.println("❌ JSON parse failed!");
    return;
  }

  String reply =
    responseDoc["candidates"][0]["content"]["parts"][0]["text"].as<String>();

  // ===== CLEAN FOR TTS =====
  reply.replace("**", "");
  reply.replace("*", "");
  reply.replace("_", "");
  reply.replace("#", "");
  reply.replace("`", "");
  reply.replace("\n", " ");
  reply.replace(":", ". ");
  reply.trim();

  Serial.println("\nGemini Reply:");
  Serial.println(reply);

  speak(reply);   // 🔥 AUTOMATIC TTS CALL
}

// ================= SETUP =================
void setup() {

  Serial.begin(115200);
  delay(1000);

  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.println("Connecting WiFi...");

  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }

  Serial.println("\n✅ WiFi Connected");
  setupI2S();

  Serial.println("Type prompt and press ENTER.");
}

// ================= LOOP =================
void loop() {

  if (Serial.available()) {
    String prompt = Serial.readStringUntil('\n');
    prompt.trim();

    if (prompt.length() > 0) {
      callGemini(prompt);
    }
  }
}