#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>

#define WIFI_SSID "YOUR_WIFI_SSID"
#define WIFI_PASS "YOUR_WIFI_PASSWORD"

#define GEMINI_API_KEY "YOUR_GEMINI_API_KEY"

const char* HOST = "generativelanguage.googleapis.com";
const int HTTPS_PORT = 443;

void setup() {
  Serial.begin(115200);
  delay(1000);

  Serial.println("Connecting WiFi...");
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }

  Serial.println("\n✅ WiFi Connected");
  Serial.println("Gemini Ready. Type your prompt:");
}

void callGemini(String prompt) {

  WiFiClientSecure client;
  client.setInsecure();

  Serial.println("Connecting to Gemini...");

  if (!client.connect(HOST, HTTPS_PORT)) {
    Serial.println("❌ Connection failed!");
    return;
  }

  String url = "/v1beta/models/gemini-2.5-flash:generateContent?key=" + String(GEMINI_API_KEY);

  StaticJsonDocument<2048> requestDoc;

  // 🔥 Smart instruction (not restrictive)
  String fullPrompt =
    "You have up to 800 tokens available for the response. "
    "Answer according to the question's complexity and provide the appropriate level of detail. "
    + prompt;

  requestDoc["contents"][0]["parts"][0]["text"] = fullPrompt;

  requestDoc["generationConfig"]["maxOutputTokens"] = 800;
  requestDoc["generationConfig"]["temperature"] = 0.8;

  String body;
  serializeJson(requestDoc, body);

  client.println("POST " + url + " HTTP/1.1");
  client.println("Host: " + String(HOST));
  client.println("Content-Type: application/json");
  client.println("Content-Length: " + String(body.length()));
  client.println("Connection: close");
  client.println();
  client.println(body);

  Serial.println("Waiting response...");

  String statusLine = client.readStringUntil('\n');
  Serial.println(statusLine);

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
  DeserializationError error = deserializeJson(responseDoc, cleanJson);

  if (error) {
    Serial.println("❌ JSON Parse Failed");
    return;
  }

  String reply =
    responseDoc["candidates"][0]["content"]["parts"][0]["text"].as<String>();

  // ===== CLEAN TEXT FOR TTS =====
  reply.replace("**", "");
  reply.replace("*", "");
  reply.replace("_", "");
  reply.replace("#", "");
  reply.replace("`", "");
  reply.replace("\n", " ");
  reply.replace(":", ". ");
  reply.replace("  ", " ");
  reply.trim();

  Serial.println("\n======================");
  Serial.println("Gemini Reply:");
  Serial.println(reply);
  Serial.println("======================\n");
}

void loop() {

  if (Serial.available()) {
    String prompt = Serial.readStringUntil('\n');
    prompt.trim();

    if (prompt.length() > 0) {
      callGemini(prompt);
    }
  }
}