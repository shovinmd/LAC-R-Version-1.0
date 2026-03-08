#include <WiFi.h>
#include <ArduinoOTA.h>

#define WIFI_SSID     "YOUR_WIFI_SSID"
#define WIFI_PASS     "YOUR_WIFI_PASSWORD"

#define DEVICE_NAME   "ESP32-S2"
#define FW_VERSION    "v1.0"

bool otaMode = true;

void setup() {
  Serial.begin(115200);
  delay(500);

  Serial.println("\nBooting...");
  Serial.println("Firmware Version: " FW_VERSION);

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  Serial.print("Connecting WiFi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }

  WiFi.setSleep(false);   // 🔥 IMPORTANT: keep OTA stable

  Serial.println("\nWiFi connected");
  Serial.print("IP Address: ");
  Serial.println(WiFi.localIP());

  ArduinoOTA.setHostname(DEVICE_NAME);
  ArduinoOTA.setPassword("S21219");   // 🔐 OTA PASSWORD

  ArduinoOTA.onStart([]() {
    Serial.println("OTA Start");
  });

  ArduinoOTA.onEnd([]() {
    Serial.println("\nOTA End");
  });

  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
    Serial.printf("OTA Progress: %u%%\r", (progress * 100) / total);
  });

  ArduinoOTA.onError([](ota_error_t error) {
    Serial.printf("OTA Error[%u]\n", error);
  });

  delay(1000);            // let network settle
  ArduinoOTA.begin();

  Serial.println("OTA Ready");
}

void loop() {
  if (otaMode) {
    ArduinoOTA.handle();
  }

  // Master logic will come here later
}
