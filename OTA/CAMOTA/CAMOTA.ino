#include <WiFi.h>
#include <ArduinoOTA.h>
#include "esp_camera.h"

// ---------- WiFi ----------
#define WIFI_SSID     "YOUR_WIFI_SSID"
#define WIFI_PASS     "YOUR_WIFI_PASSWORD"

// ---------- Device ----------
#define DEVICE_NAME   "ESP32-CAM"
#define FW_VERSION    "v1.0"

bool otaMode = true;

// ---------- Camera config (AI Thinker) ----------
camera_config_t config = {
  .pin_pwdn  = 32,
  .pin_reset = -1,
  .pin_xclk = 0,
  .pin_sscb_sda = 26,
  .pin_sscb_scl = 27,

  .pin_d7 = 35,
  .pin_d6 = 34,
  .pin_d5 = 39,
  .pin_d4 = 36,
  .pin_d3 = 21,
  .pin_d2 = 19,
  .pin_d1 = 18,
  .pin_d0 = 5,
  .pin_vsync = 25,
  .pin_href = 23,
  .pin_pclk = 22,

  .xclk_freq_hz = 20000000,
  .ledc_timer = LEDC_TIMER_0,
  .ledc_channel = LEDC_CHANNEL_0,
  .pixel_format = PIXFORMAT_JPEG,
  .frame_size = FRAMESIZE_QVGA,
  .jpeg_quality = 12,
  .fb_count = 1
};

void startCamera() {
  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    Serial.printf("Camera init failed: 0x%x\n", err);
  } else {
    Serial.println("Camera started");
  }
}

void stopCamera() {
  esp_camera_deinit();
  Serial.println("Camera stopped");
}

void setup() {
  Serial.begin(115200);
  delay(500);

  Serial.println("\nBooting ESP32-CAM...");
  Serial.println("Firmware Version: " FW_VERSION);

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  Serial.print("Connecting WiFi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }

  WiFi.setSleep(false);   // 🔥 IMPORTANT for OTA stability

  Serial.println("\nWiFi connected");
  Serial.print("IP Address: ");
  Serial.println(WiFi.localIP());

  ArduinoOTA.setHostname(DEVICE_NAME);
  ArduinoOTA.setPassword("cam1219");   // 🔐 OTA PASSWORD

  ArduinoOTA.onStart([]() {
    Serial.println("OTA Start → stopping camera");
    stopCamera();   // 🔥 MUST stop camera during OTA
  });

  ArduinoOTA.onEnd([]() {
    Serial.println("\nOTA End → rebooting");
  });

  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
    Serial.printf("OTA Progress: %u%%\r", (progress * 100) / total);
  });

  ArduinoOTA.onError([](ota_error_t error) {
    Serial.printf("OTA Error[%u]\n", error);
  });

  delay(1000);
  ArduinoOTA.begin();
  Serial.println("OTA Ready");

  // Start camera AFTER OTA is ready
  startCamera();
}

void loop() {
  if (otaMode) {
    ArduinoOTA.handle();
  }

  // Camera / streaming / vision code later
}
