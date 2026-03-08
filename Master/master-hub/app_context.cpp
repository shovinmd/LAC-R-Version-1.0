#include "app_context.h"

#include <esp_now.h>
#include <WiFi.h>

#include "app_types.h"

HardwareSerial sim800(1);
HardwareSerial vcSerial(2);
MFRC522 rfid(PIN_RFID_SS, PIN_RFID_RST);
uint8_t BROADCAST_MAC[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
String g_lastEventText = "boot";
String g_lastRfidUid = "";
uint8_t g_lastVcCmd = 0;
String g_lastVcName = "";
bool g_ringActive = false;
bool g_uartReady = false;
bool g_unoReady = false;
uint32_t g_eventCounter = 0;
unsigned long g_lastEventMs = 0;
unsigned long g_uartLastRxMs = 0;
unsigned long g_unoLastReadyMs = 0;
String g_activeMode = "AUTO";
String g_camIp = "";
unsigned long g_camLastSeenMs = 0;
String g_slave1Ip = "";
unsigned long g_slave1LastSeenMs = 0;
String g_slave2Ip = "";
unsigned long g_slave2LastSeenMs = 0;
String g_slave3Ip = "";
unsigned long g_slave3LastSeenMs = 0;
String g_slave4Ip = "";
unsigned long g_slave4LastSeenMs = 0;

void publishNow(uint8_t type, uint8_t code, const String& text) {
  MasterMsg msg{};
  msg.type = type;
  msg.code = code;
  text.substring(0, sizeof(msg.text) - 1).toCharArray(msg.text, sizeof(msg.text));
  esp_now_send(BROADCAST_MAC, reinterpret_cast<uint8_t*>(&msg), sizeof(msg));
}

void publishTo(const uint8_t* peerMac, uint8_t type, uint8_t code, const String& text) {
  if (peerMac == nullptr) return;
  MasterMsg msg{};
  msg.type = type;
  msg.code = code;
  text.substring(0, sizeof(msg.text) - 1).toCharArray(msg.text, sizeof(msg.text));
  esp_now_send(peerMac, reinterpret_cast<uint8_t*>(&msg), sizeof(msg));
}

void logEvent(const String& eventText) {
  g_lastEventText = eventText;
  g_lastEventMs = millis();
  ++g_eventCounter;
  Serial.println(eventText);
  publishNow(MSG_EVENT, 0, eventText);
}

void setActiveMode(const String& modeText) {
  const String prev = g_activeMode;
  String mode = modeText;
  mode.trim();
  mode.toUpperCase();
  if (mode == "MODE:AUTO" || mode == "AUTO") g_activeMode = "AUTO";
  else if (mode == "MODE:LINE" || mode == "LINE") g_activeMode = "LINE";
  else if (mode == "MODE:MANUAL" || mode == "MANUAL") g_activeMode = "MANUAL";
  else if (mode == "MODE:GESTURE" || mode == "GESTURE") g_activeMode = "GESTURE";
  else if (mode == "MODE:HEALTH" || mode == "HEALTH") g_activeMode = "HEALTH";
  else if (mode == "MODE:LOCATION" || mode == "LOCATION") g_activeMode = "LOCATION";
  else if (mode == "MODE:MAP" || mode == "MAP") g_activeMode = "MAP";
  else if (mode == "MODE:EMERGENCY" || mode == "EMERGENCY") g_activeMode = "EMERGENCY";

  if (g_activeMode != prev) {
    Serial.print("NODEMCU DISPLAY MODE=");
    Serial.print(g_activeMode);
    Serial.print(" IP=");
    Serial.println(WiFi.localIP().toString());
  }
}
