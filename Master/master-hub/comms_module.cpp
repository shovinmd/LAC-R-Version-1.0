#include "comms_module.h"

#include <WiFi.h>
#include <esp_now.h>
#include <ArduinoOTA.h>
#include <Preferences.h>
#include <HTTPClient.h>
#include <ESPmDNS.h>

#include "app_config.h"
#include "app_context.h"
#include "app_types.h"
#include "sim800_module.h"
#include "vc02_module.h"

namespace {
bool staConnected = false;
bool espNowReady = false;
unsigned long lastStatusBroadcastMs = 0;
String staSsid = "";
String staPass = "";
String cameraHost = "";
uint16_t cameraPort = 8080;
int lastScanCount = -1;
Preferences wifiPrefs;
bool prefsReady = false;
String latestSlaveTemp = "TEMP:NA";
String latestSlaveGps = "GPS:NA";
String latestSlaveHeart = "HEART:NA";
unsigned long lastEmergencyDialMs = 0;
unsigned long lastHealthSmsMs = 0;
unsigned long emergencyFollowupDueMs = 0;
bool emergencyFollowupPending = false;
bool tempSmsPending = false;
bool gpsSmsPending = false;
bool healthSmsEnabled = false;
String tempSmsTarget = "";
String gpsSmsTarget = "";
unsigned long lastCamIpRequestMs = 0;
bool mdnsReady = false;
bool lastStaState = false;
unsigned long lastMdnsSweepMs = 0;
uint8_t mdnsSweepIndex = 0;

struct MdnsCacheEntry {
  String host;
  IPAddress ip;
  unsigned long lastLookupMs = 0;
  bool valid = false;
};

constexpr size_t MDNS_CACHE_SIZE = 10;
MdnsCacheEntry mdnsCache[MDNS_CACHE_SIZE];

constexpr const char* WIFI_PREF_NAMESPACE = "wifi";
constexpr const char* WIFI_PREF_KEY_SSID = "ssid";
constexpr const char* WIFI_PREF_KEY_PASS = "pass";
constexpr const char* WIFI_PREF_KEY_CAM_HOST = "cam_host";
constexpr const char* WIFI_PREF_KEY_CAM_PORT = "cam_port";
constexpr const char* ALERT_SMS_NUMBER = "8898119698";

bool parseModeFromText(const char* text) {
  String upper = String(text);
  upper.trim();
  upper.toUpperCase();
  return upper == "AUTO" || upper == "LINE" || upper == "MANUAL" || upper == "EMERGENCY" ||
         upper == "GESTURE" || upper == "MODE:GESTURE" ||
         upper == "HEALTH" || upper == "MODE:HEALTH" ||
         upper == "LOCATION" || upper == "MODE:LOCATION" ||
         upper == "MAP" || upper == "MODE:MAP";
}

String canonicalModeText(const char* text) {
  String upper = String(text);
  upper.trim();
  upper.toUpperCase();

  if (upper == "AUTO" || upper == "MODE:AUTO") return "MODE:AUTO";
  if (upper == "LINE" || upper == "MODE:LINE") return "MODE:LINE";
  if (upper == "MANUAL" || upper == "MODE:MANUAL") return "MODE:MANUAL";
  if (upper == "GESTURE" || upper == "MODE:GESTURE") return "MODE:GESTURE";
  if (upper == "EMERGENCY" || upper == "MODE:EMERGENCY") return "MODE:EMERGENCY";
  if (upper == "HEALTH" || upper == "MODE:HEALTH") return "MODE:HEALTH";
  if (upper == "LOCATION" || upper == "MODE:LOCATION") return "MODE:LOCATION";
  if (upper == "MAP" || upper == "MODE:MAP") return "MODE:MAP";
  return upper;
}

bool parseCameraCmdFromText(const char* text, String& outCmd, uint8_t& outCode) {
  String upper = String(text);
  upper.trim();
  upper.toUpperCase();

  if (upper == "CAMERA:ON" || upper == "CAMERAON") {
    outCmd = "CAMERA:ON";
    outCode = 0x1B;
    return true;
  }
  if (upper == "CAMERA:OFF" || upper == "CAMERAOFF") {
    outCmd = "CAMERA:OFF";
    outCode = 0x1C;
    return true;
  }
  if (upper == "CAMERA:CAPTURE" || upper == "TAKEPHOTO") {
    outCmd = "CAMERA:CAPTURE";
    outCode = 0x1D;
    return true;
  }
  return false;
}

bool parseSensorCmdFromText(const char* text, String& outCmd, uint8_t& outCode) {
  String upper = String(text);
  upper.trim();
  upper.toUpperCase();

  if (upper == "SENSOR:TEMP" || upper == "CHECK:TEMP" || upper == "CHECK:TEMPERATURE" ||
      upper == "TEMP" || upper == "TEMPERATURE") {
    outCmd = "SENSOR:TEMP";
    outCode = 0x13;
    return true;
  }
  if (upper == "GPS:SEND_LOCATION" || upper == "GPS:LOCATION" || upper == "LOCATION" ||
      upper == "SENDLOCATION") {
    outCmd = "GPS:SEND_LOCATION";
    outCode = 0x1A;
    return true;
  }
  return false;
}

bool isPickCallCmd(const char* text) {
  String upper = String(text);
  upper.trim();
  upper.toUpperCase();
  return upper == "PICKCALL" || upper == "PICK_CALL" || upper == "ANSWER" || upper == "ATTEND";
}

bool isEndCallCmd(const char* text) {
  String upper = String(text);
  upper.trim();
  upper.toUpperCase();
  return upper == "ENDCALL" || upper == "END_CALL" || upper == "HANGUP" || upper == "HANG";
}

bool isPickCallCode(uint8_t code) {
  return code == 0x17;
}

bool isEndCallCode(uint8_t code) {
  return code == 0x18;
}

bool textStartsWith(const String& value, const char* prefix) {
  return value.startsWith(String(prefix));
}

void ensureMdnsStarted() {
  if (!commsIsStaConnected()) {
    if (mdnsReady) {
      MDNS.end();
    }
    mdnsReady = false;
    return;
  }
  if (mdnsReady) return;

  // Always reset responder before (re)starting to avoid stale state after reconnect.
  MDNS.end();
  if (MDNS.begin(MASTER_MDNS_HOST)) {
    MDNS.addService("http", "tcp", 80);
    mdnsReady = true;
    Serial.print("mDNS ready: http://");
    Serial.print(MASTER_MDNS_HOST);
    Serial.println(".local/");
  } else {
    Serial.println("mDNS start failed");
  }
}

MdnsCacheEntry* findMdnsCacheSlot(const String& host) {
  for (size_t i = 0; i < MDNS_CACHE_SIZE; ++i) {
    if (mdnsCache[i].host == host) {
      return &mdnsCache[i];
    }
  }
  for (size_t i = 0; i < MDNS_CACHE_SIZE; ++i) {
    if (mdnsCache[i].host.length() == 0) {
      mdnsCache[i].host = host;
      return &mdnsCache[i];
    }
  }
  mdnsCache[0].host = host;
  return &mdnsCache[0];
}

bool parseCamIpReport(const String& body, String& outIp) {
  if (!body.startsWith("CAM:IP=")) return false;
  String ip = body.substring(7);
  const int sep = ip.indexOf(';');
  if (sep >= 0) ip = ip.substring(0, sep);
  ip.trim();
  if (ip.length() == 0 || ip == "0.0.0.0") return false;
  outIp = ip;
  return true;
}

bool parseSlave1IpReport(const String& body, String& outIp) {
  if (!body.startsWith("S1:IP=")) return false;
  String ip = body.substring(6);
  const int sep = ip.indexOf(';');
  if (sep >= 0) ip = ip.substring(0, sep);
  ip.trim();
  if (ip.length() == 0) return false;
  outIp = ip;
  return true;
}

bool parseSlave2IpReport(const String& body, String& outIp) {
  if (!body.startsWith("S2:IP=")) return false;
  String ip = body.substring(6);
  const int sep = ip.indexOf(';');
  if (sep >= 0) ip = ip.substring(0, sep);
  ip.trim();
  if (ip.length() == 0 || ip == "0.0.0.0") return false;
  outIp = ip;
  return true;
}

bool parseSlave3IpReport(const String& body, String& outIp) {
  if (!body.startsWith("S3:IP=")) return false;
  String ip = body.substring(6);
  const int sep = ip.indexOf(';');
  if (sep >= 0) ip = ip.substring(0, sep);
  ip.trim();
  if (ip.length() == 0 || ip == "0.0.0.0") return false;
  outIp = ip;
  return true;
}

bool parseSlave4IpReport(const String& body, String& outIp) {
  if (!body.startsWith("S4:IP=")) return false;
  String ip = body.substring(6);
  const int sep = ip.indexOf(';');
  if (sep >= 0) ip = ip.substring(0, sep);
  ip.trim();
  if (ip.length() == 0 || ip == "0.0.0.0") return false;
  outIp = ip;
  return true;
}

void requestCameraIpIfNeeded(bool force = false) {
  const unsigned long now = millis();
  if (!force && (now - lastCamIpRequestMs < 10000UL)) return;
  lastCamIpRequestMs = now;
  publishNow(MSG_EVENT, 0x1E, "CAMERA:IP?");
}

void sendSlaveUartCommand(const String& cmd) {
  vcSerial.println(cmd);
  Serial.print("UART->SLAVE: ");
  Serial.println(cmd);
}

void sendSmsAlert(const String& message) {
  simSendSMS(String(ALERT_SMS_NUMBER), message);
}

void handleTempAndGpsSmsRequests(const String& body) {
  if (textStartsWith(body, "TEMP:")) {
    latestSlaveTemp = body;
    if (tempSmsPending) {
      tempSmsPending = false;
      const String target = tempSmsTarget.length() > 0 ? tempSmsTarget : String(ALERT_SMS_NUMBER);
      simSendSMS(target, "LAC-R Temp Update: " + latestSlaveTemp);
      tempSmsTarget = "";
      logEvent("Temp SMS sent");
    }
    return;
  }

  if (textStartsWith(body, "GPS:")) {
    latestSlaveGps = body;
    if (gpsSmsPending) {
      gpsSmsPending = false;
      const String target = gpsSmsTarget.length() > 0 ? gpsSmsTarget : String(ALERT_SMS_NUMBER);
      simSendSMS(target, "LAC-R Location Update: " + latestSlaveGps);
      gpsSmsTarget = "";
      logEvent("Location SMS sent");
    }
    return;
  }
}

void maybeSendHealthSms(const String& body) {
  if (!textStartsWith(body, "HEART:")) return;
  latestSlaveHeart = body;
  if (!healthSmsEnabled) return;

  const unsigned long now = millis();
  if (now - lastHealthSmsMs < 60000UL) return;
  lastHealthSmsMs = now;
  String sms = "LAC-R Health: ";
  sms += latestSlaveHeart;
  sms += " | ";
  sms += latestSlaveTemp;
  sms += " | ";
  sms += latestSlaveGps;
  sendSmsAlert(sms);
  logEvent("Health SMS sent");
}

void processPendingSmsActions() {
  String action;
  String sender;
  if (!simConsumeSmsAction(action, sender)) return;

  if (action == "SMSCMD:TEMP") {
    tempSmsPending = true;
    tempSmsTarget = sender;
    publishTo(SLAVE4_MAC, MSG_EVENT, 0x13, "SENSOR:TEMP");
    publishNow(MSG_EVENT, 0x13, "ACK:SENSOR:TEMP");
    logEvent("SMS command: TEMP");
    return;
  }

  if (action == "SMSCMD:LOCATION") {
    gpsSmsPending = true;
    gpsSmsTarget = sender;
    publishTo(SLAVE4_MAC, MSG_EVENT, 0x1A, "GPS:SEND_LOCATION");
    publishNow(MSG_EVENT, 0x1A, "ACK:GPS:SEND_LOCATION");
    logEvent("SMS command: LOCATION");
    return;
  }

  if (action == "SMSCMD:PULSE") {
    String sms = "LAC-R Pulse: ";
    sms += latestSlaveHeart;
    sms += " | ";
    sms += latestSlaveTemp;
    sms += " | ";
    sms += latestSlaveGps;
    simSendSMS(sender.length() > 0 ? sender : String(ALERT_SMS_NUMBER), sms);
    logEvent("SMS command: PULSE");
    return;
  }

  if (action == "SMSCMD:HOME_ROOM_LIGHT") {
    sendSlaveUartCommand("HOME:ROOM_LIGHT");
    publishTo(AUTOMATION_SLAVE_MAC, MSG_EVENT, 0x10, "HOME:ROOM_LIGHT");
    publishNow(MSG_EVENT, 0x10, "ACK:HOME:ROOM_LIGHT");
    simSendSMS(sender.length() > 0 ? sender : String(ALERT_SMS_NUMBER), "LAC-R SmartHome: Room light command sent.");
    logEvent("SMS command: HOME_ROOM_LIGHT");
    return;
  }

  if (action == "SMSCMD:HOME_LIVING_LIGHT") {
    sendSlaveUartCommand("HOME:LIVING_LIGHT");
    publishTo(AUTOMATION_SLAVE_MAC, MSG_EVENT, 0x11, "HOME:LIVING_LIGHT");
    publishNow(MSG_EVENT, 0x11, "ACK:HOME:LIVING_LIGHT");
    simSendSMS(sender.length() > 0 ? sender : String(ALERT_SMS_NUMBER), "LAC-R SmartHome: Living room light command sent.");
    logEvent("SMS command: HOME_LIVING_LIGHT");
    return;
  }

  if (action == "SMSCMD:HOME_OPEN_MAIN_DOOR") {
    sendSlaveUartCommand("HOME:OPEN_MAIN_DOOR");
    publishTo(AUTOMATION_SLAVE_MAC, MSG_EVENT, 0x12, "HOME:OPEN_MAIN_DOOR");
    publishNow(MSG_EVENT, 0x12, "ACK:HOME:OPEN_MAIN_DOOR");
    simSendSMS(sender.length() > 0 ? sender : String(ALERT_SMS_NUMBER), "LAC-R SmartHome: Main door command sent.");
    logEvent("SMS command: HOME_OPEN_MAIN_DOOR");
    return;
  }
}

void handleSlaveEmergencyEvent(const String& body) {
  latestSlaveTemp = latestSlaveTemp.length() > 0 ? latestSlaveTemp : "TEMP:NA";
  latestSlaveGps = latestSlaveGps.length() > 0 ? latestSlaveGps : "GPS:NA";
  latestSlaveHeart = latestSlaveHeart.length() > 0 ? latestSlaveHeart : "HEART:NA";

  String sms = "LAC-R Emergency: ";
  sms += body;
  sms += " | ";
  sms += latestSlaveTemp;
  sms += " | ";
  sms += latestSlaveGps;
  sms += " | ";
  sms += latestSlaveHeart;
  sendSmsAlert(sms);

  const unsigned long now = millis();
  if (now - lastEmergencyDialMs > 15000) {
    lastEmergencyDialMs = now;
    simMakeCall(String(ALERT_SMS_NUMBER));
  }

  emergencyFollowupPending = true;
  emergencyFollowupDueMs = now + 5000UL;
  logEvent("Emergency notified via SIM");
}

bool hasDefaultStaCredentials() {
  const String ssid = String(WIFI_STA_SSID);
  return ssid.length() > 0 && ssid != "YOUR_WIFI_SSID";
}

void initWifiPrefs() {
  if (prefsReady) {
    return;
  }
  prefsReady = wifiPrefs.begin(WIFI_PREF_NAMESPACE, false);
}

bool loadSavedStaCredentials() {
  if (!prefsReady) {
    return false;
  }

  const String savedSsid = wifiPrefs.getString(WIFI_PREF_KEY_SSID, "");
  if (savedSsid.length() == 0) {
    return false;
  }

  const String savedPass = wifiPrefs.getString(WIFI_PREF_KEY_PASS, "");
  staSsid = savedSsid;
  staPass = savedPass;
  staSsid.trim();
  return staSsid.length() > 0;
}

void loadSavedCameraEndpoint() {
  if (!prefsReady) {
    return;
  }

  const String savedHost = wifiPrefs.getString(WIFI_PREF_KEY_CAM_HOST, "");
  const uint16_t savedPort = static_cast<uint16_t>(wifiPrefs.getUInt(WIFI_PREF_KEY_CAM_PORT, 8080));
  if (savedHost.length() > 0) {
    cameraHost = savedHost;
    cameraHost.trim();
  }
  if (savedPort > 0) {
    cameraPort = savedPort;
  }
}

bool waitForStaConnected(unsigned long timeoutMs) {
  const unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < timeoutMs) {
    delay(200);
    Serial.print('.');
  }
  Serial.println();
  staConnected = (WiFi.status() == WL_CONNECTED);
  return staConnected;
}

void onEspNowSent(const wifi_tx_info_t* txInfo, esp_now_send_status_t status) {
  (void)txInfo;
  if (status != ESP_NOW_SEND_SUCCESS) {
    Serial.println("ESP-NOW send failed");
  }
}

void onEspNowRecv(const esp_now_recv_info_t* recvInfo, const uint8_t* data, int len) {
  const uint8_t* mac = recvInfo->src_addr;
  Serial.printf("ESP-NOW RX from %02X:%02X:%02X:%02X:%02X:%02X len=%d\n",
                mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], len);

  // Fallback parser for raw text packets (non-MasterMsg framing).
  if (len > 0 && len < (int)sizeof(MasterMsg)) {
    char raw[96] = {0};
    const int copyLen = (len < (int)sizeof(raw) - 1) ? len : (int)sizeof(raw) - 1;
    memcpy(raw, data, copyLen);
    String body = String(raw);
    body.trim();
    if (body.length() > 0) {
      String camIp = "";
      if (parseCamIpReport(body, camIp)) {
        g_camIp = camIp;
        g_camLastSeenMs = millis();
        Serial.println("CAM IP report(raw): " + g_camIp);
        return;
      }
      String slave2Ip = "";
      if (parseSlave2IpReport(body, slave2Ip)) {
        g_slave2Ip = slave2Ip;
        g_slave2LastSeenMs = millis();
        Serial.println("S2 IP report(raw): " + g_slave2Ip);
        return;
      }
      String slave3Ip = "";
      if (parseSlave3IpReport(body, slave3Ip)) {
        g_slave3Ip = slave3Ip;
        g_slave3LastSeenMs = millis();
        Serial.println("S3 IP report(raw): " + g_slave3Ip);
        return;
      }
      String slave4Ip = "";
      if (parseSlave4IpReport(body, slave4Ip)) {
        g_slave4Ip = slave4Ip;
        g_slave4LastSeenMs = millis();
        Serial.println("S4 IP report(raw): " + g_slave4Ip);
        return;
      }
    }
  }

  if (len == sizeof(MasterMsg)) {
    MasterMsg msg{};
    memcpy(&msg, data, sizeof(msg));
    msg.text[sizeof(msg.text) - 1] = '\0';
    Serial.printf("  type=%u code=%u text=%s\n", msg.type, msg.code, msg.text);
    String body = String(msg.text);

    if (body.length() > 0) {
      String camIp = "";
      if (parseCamIpReport(body, camIp)) {
        g_camIp = camIp;
        g_camLastSeenMs = millis();
        Serial.println("CAM IP report: " + g_camIp);
        return;
      }
      String slave1Ip = "";
      if (parseSlave1IpReport(body, slave1Ip)) {
        g_slave1Ip = slave1Ip;
        g_slave1LastSeenMs = millis();
        Serial.println("S1 IP report: " + g_slave1Ip);
        return;
      }
      String slave2Ip = "";
      if (parseSlave2IpReport(body, slave2Ip)) {
        g_slave2Ip = slave2Ip;
        g_slave2LastSeenMs = millis();
        Serial.println("S2 IP report: " + g_slave2Ip);
        return;
      }
      String slave3Ip = "";
      if (parseSlave3IpReport(body, slave3Ip)) {
        g_slave3Ip = slave3Ip;
        g_slave3LastSeenMs = millis();
        Serial.println("S3 IP report: " + g_slave3Ip);
        return;
      }
      String slave4Ip = "";
      if (parseSlave4IpReport(body, slave4Ip)) {
        g_slave4Ip = slave4Ip;
        g_slave4LastSeenMs = millis();
        Serial.println("S4 IP report: " + g_slave4Ip);
        return;
      }
      handleTempAndGpsSmsRequests(body);
      maybeSendHealthSms(body);
      if (textStartsWith(body, "EMERGENCY:")) {
        handleSlaveEmergencyEvent(body);
      }
    }

    if (parseModeFromText(msg.text)) {
      const String mode = canonicalModeText(msg.text);
      setActiveMode(mode);
      logEvent("MODE CMD RX: " + mode);
      // Forward to Slave4 (ESP-NOW) using canonical MODE:* text.
      publishNow(MSG_EVENT, msg.code, mode);

      // Keep UNO path only for mode families it supports.
      String upperMode = mode;
      upperMode.trim();
      upperMode.toUpperCase();
      if (upperMode != "MODE:MAP") {
        vcForwardModeOverride(mode);
      }
      publishNow(MSG_EVENT, msg.code, "ACK:" + mode);
      healthSmsEnabled = (upperMode == "HEALTH" || upperMode == "MODE:HEALTH");
    } else {
      String sensorCmd = "";
      uint8_t sensorCode = 0;
      if (msg.code == 0x13) {
        sensorCmd = "SENSOR:TEMP";
        sensorCode = 0x13;
      } else if (msg.code == 0x1A) {
        sensorCmd = "GPS:SEND_LOCATION";
        sensorCode = 0x1A;
      } else {
        parseSensorCmdFromText(msg.text, sensorCmd, sensorCode);
      }

      if (sensorCmd.length() > 0) {
        logEvent("SENSOR CMD RX: " + sensorCmd);
        if (sensorCode == 0x13) {
          commsRequestTempSmsOnNextReading();
        } else if (sensorCode == 0x1A) {
          commsRequestGpsSmsOnNextReading();
        }
        // Route sensor requests only to Slave4.
        publishTo(SLAVE4_MAC, MSG_EVENT, sensorCode, sensorCmd);
        publishNow(MSG_EVENT, sensorCode, "ACK:" + sensorCmd);
        return;
      }

      String cameraCmd = "";
      uint8_t cameraCode = 0;
      if (parseCameraCmdFromText(msg.text, cameraCmd, cameraCode)) {
        logEvent("CAM CMD RX: " + cameraCmd);
        const bool ok = commsSendCameraCommand(cameraCmd, cameraCode);
        publishNow(MSG_EVENT, cameraCode, String("ACK:") + cameraCmd);
        if (!ok) {
          Serial.println("Camera command forward failed");
        }
      } else if (isPickCallCode(msg.code) || isPickCallCmd(msg.text)) {
        logEvent("CALL CMD RX: PickCall");
        // Always send ATA for explicit PickCall command.
        simAnswerCall();
      } else if (isEndCallCode(msg.code) || isEndCallCmd(msg.text)) {
        logEvent("CALL CMD RX: EndCall");
        simHangUp();
      }
    }
  }
}
}  // namespace

void commsInitWiFiAndOta() {
  WiFi.mode(WIFI_AP_STA);
  WiFi.setHostname(MASTER_MDNS_HOST);
  WiFi.setSleep(false);
  WiFi.softAP(WIFI_AP_SSID, WIFI_AP_PASS, WIFI_CHANNEL);
  staConnected = false;
  staSsid = "";
  staPass = "";
  initWifiPrefs();
  loadSavedCameraEndpoint();

  if (!loadSavedStaCredentials() && hasDefaultStaCredentials()) {
    commsSetStaCredentials(String(WIFI_STA_SSID), String(WIFI_STA_PASS));
    commsConnectSta(12000);
  } else if (commsHasStaCredentials()) {
    commsConnectSta(12000);
  }

  Serial.print("AP IP: ");
  Serial.println(WiFi.softAPIP());
  Serial.print("STA IP: ");
  Serial.println(WiFi.localIP());
  Serial.print("Master AP URL: http://");
  Serial.print(WiFi.softAPIP());
  Serial.println("/");
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("Master STA URL: http://");
    Serial.print(WiFi.localIP());
    Serial.println("/");
  }
  Serial.print("Master mDNS URL: http://");
  Serial.print(MASTER_MDNS_HOST);
  Serial.println(".local/");
  ensureMdnsStarted();

  ArduinoOTA.setPort(OTA_PORT);
  ArduinoOTA.setHostname(OTA_HOSTNAME);
  if (OTA_PASSWORD[0] != '\0') {
    ArduinoOTA.setPassword(OTA_PASSWORD);
  }

  ArduinoOTA.onStart([]() {
    Serial.println("OTA start");
  });
  ArduinoOTA.onEnd([]() {
    Serial.println("\nOTA end");
  });
  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
    Serial.printf("OTA progress: %u%%\r", (progress * 100U) / total);
  });
  ArduinoOTA.onError([](ota_error_t error) {
    Serial.printf("OTA error[%u]\n", static_cast<unsigned>(error));
  });

  ArduinoOTA.begin();
  Serial.printf("OTA ready: %s.local:%u\n", OTA_HOSTNAME, OTA_PORT);
}

void commsInitEspNow() {
  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init failed");
    espNowReady = false;
    return;
  }

  espNowReady = true;

  esp_now_register_send_cb(onEspNowSent);
  esp_now_register_recv_cb(onEspNowRecv);

  esp_now_peer_info_t peer{};
  memcpy(peer.peer_addr, BROADCAST_MAC, 6);
  // Use current home channel (STA/AP) to avoid channel mismatch send failures.
  peer.channel = 0;
  peer.encrypt = false;

  if (!esp_now_is_peer_exist(BROADCAST_MAC)) {
    if (esp_now_add_peer(&peer) != ESP_OK) {
      Serial.println("Broadcast peer add failed");
    }
  }

  esp_now_peer_info_t slave1Peer{};
  memcpy(slave1Peer.peer_addr, SLAVE1_STT_MAC, 6);
  slave1Peer.channel = 0;
  slave1Peer.encrypt = false;
  if (!esp_now_is_peer_exist(SLAVE1_STT_MAC)) {
    if (esp_now_add_peer(&slave1Peer) != ESP_OK) {
      Serial.println("Slave1 peer add failed");
    } else {
      Serial.println("Slave1 peer ready");
    }
  }

  esp_now_peer_info_t automationPeer{};
  memcpy(automationPeer.peer_addr, AUTOMATION_SLAVE_MAC, 6);
  automationPeer.channel = 0;
  automationPeer.encrypt = false;
  if (!esp_now_is_peer_exist(AUTOMATION_SLAVE_MAC)) {
    if (esp_now_add_peer(&automationPeer) != ESP_OK) {
      Serial.println("Automation peer add failed");
    } else {
      Serial.println("Automation peer ready");
    }
  }

  requestCameraIpIfNeeded(true);
}

void commsHandleOta() {
  const bool staNow = commsIsStaConnected();
  if (staNow != lastStaState) {
    lastStaState = staNow;
    if (!staNow) {
      if (mdnsReady) {
        MDNS.end();
      }
      mdnsReady = false;
      Serial.println("STA disconnected, mDNS stopped");
    } else {
      Serial.println("STA connected, starting mDNS");
      ensureMdnsStarted();
    }
  }

  ensureMdnsStarted();
  ArduinoOTA.handle();
  processPendingSmsActions();

  if (mdnsReady && commsIsStaConnected()) {
    const unsigned long nowMdns = millis();
    if (nowMdns - lastMdnsSweepMs > 1200UL) {
      lastMdnsSweepMs = nowMdns;
      const String hosts[] = {
        String(CAM_MDNS_HOST) + ".local",
        String(SLAVE1_MDNS_HOST) + ".local",
        String(SLAVE2_MDNS_HOST) + ".local",
        String(SLAVE3_MDNS_HOST) + ".local",
        String(SLAVE4_MDNS_HOST) + ".local",
        String(AUTO_SLAVE_MDNS_HOST) + ".local"
      };
      const size_t count = sizeof(hosts) / sizeof(hosts[0]);
      commsResolveHostCached(hosts[mdnsSweepIndex % count], true);
      mdnsSweepIndex = (mdnsSweepIndex + 1) % count;
    }
  }

  if (!espNowReady) return;

  const unsigned long now = millis();
  if (now - lastStatusBroadcastMs < 1500) return;
  lastStatusBroadcastMs = now;

  // UART is considered ready if any data has been seen recently.
  if (g_uartReady && (now - g_uartLastRxMs > 30000)) {
    g_uartReady = false;
  }
  String statusText = "STATUS ";
  statusText += String("WIFI=") + (commsIsStaConnected() ? "1 " : "0 ");
  statusText += String("ESPNOW=") + (espNowReady ? "1 " : "0 ");
  statusText += String("UART=") + (g_uartReady ? "1 " : "0 ");
  statusText += String("SIM=") + (simIsReady() ? "1 " : "0 ");
  statusText += String("SMS=") + (simHasRecentSms() ? "1 " : "0 ");
  statusText += String("RING=") + (g_ringActive ? "1 " : "0 ");
  statusText += "ESP=1 ";
  statusText += String("UNO=") + (g_unoReady ? "1 " : "0 ");
  statusText += "VC02=1";

  publishNow(MSG_EVENT, 0, statusText);
  String masterInfo = "MASTER:IP=";
  masterInfo += commsIsStaConnected() ? WiFi.localIP().toString() : WiFi.softAPIP().toString();
  masterInfo += " MODE=" + g_activeMode;
  publishNow(MSG_EVENT, 0x6A, masterInfo);

  // Refresh camera IP occasionally if camera has not reported yet.
  if (g_camIp.length() == 0 || (millis() - g_camLastSeenMs > 60000UL)) {
    requestCameraIpIfNeeded(false);
  }

  if (emergencyFollowupPending && millis() >= emergencyFollowupDueMs) {
    emergencyFollowupPending = false;
    String followup = "LAC-R Emergency Follow-up: ";
    followup += latestSlaveHeart;
    followup += " | ";
    followup += latestSlaveTemp;
    followup += " | ";
    followup += latestSlaveGps;
    sendSmsAlert(followup);
    logEvent("Emergency follow-up SMS sent");
  }
}

bool commsIsStaConnected() {
  staConnected = (WiFi.status() == WL_CONNECTED);
  return staConnected;
}

bool commsIsEspNowReady() {
  return espNowReady;
}

bool commsHasStaCredentials() {
  return staSsid.length() > 0;
}

const String& commsGetStaSsid() {
  return staSsid;
}

void commsSetStaCredentials(const String& ssid, const String& pass) {
  initWifiPrefs();
  staSsid = ssid;
  staPass = pass;
  staSsid.trim();

  if (prefsReady && staSsid.length() > 0) {
    wifiPrefs.putString(WIFI_PREF_KEY_SSID, staSsid);
    wifiPrefs.putString(WIFI_PREF_KEY_PASS, staPass);
  }
}

bool commsConnectSta(unsigned long timeoutMs) {
  if (!commsHasStaCredentials()) {
    staConnected = false;
    return false;
  }

  WiFi.disconnect(true, false);
  delay(100);
  WiFi.setHostname(MASTER_MDNS_HOST);
  WiFi.begin(staSsid.c_str(), staPass.c_str());
  const bool ok = waitForStaConnected(timeoutMs);
  if (ok) {
    ensureMdnsStarted();
  }
  return ok;
}

int commsScanNetworks() {
  WiFi.scanDelete();
  // Use a longer scan window for more reliable results on busy channels.
  lastScanCount = WiFi.scanNetworks(false, true, false, 1000, 0);
  return lastScanCount;
}

int commsGetScanCount() {
  return lastScanCount;
}

String commsGetScanSsid(int index) {
  if (index < 0 || index >= lastScanCount) {
    return "";
  }
  return WiFi.SSID(index);
}

int32_t commsGetScanRssi(int index) {
  if (index < 0 || index >= lastScanCount) {
    return -127;
  }
  return WiFi.RSSI(index);
}

bool commsGetScanOpen(int index) {
  if (index < 0 || index >= lastScanCount) {
    return false;
  }
  return WiFi.encryptionType(index) == WIFI_AUTH_OPEN;
}

const String& commsGetCameraHost() {
  return cameraHost;
}

uint16_t commsGetCameraPort() {
  return cameraPort;
}

void commsSetCameraEndpoint(const String& host, uint16_t port) {
  cameraHost = host;
  cameraHost.trim();
  if (port > 0) {
    cameraPort = port;
  }

  initWifiPrefs();
  if (prefsReady) {
    wifiPrefs.putString(WIFI_PREF_KEY_CAM_HOST, cameraHost);
    wifiPrefs.putUInt(WIFI_PREF_KEY_CAM_PORT, cameraPort);
  }
}

void commsRequestTempSmsOnNextReading() {
  tempSmsPending = true;
}

void commsRequestGpsSmsOnNextReading() {
  gpsSmsPending = true;
}

void commsSetHealthModeFlag(bool enabled) {
  healthSmsEnabled = enabled;
}

void commsNotifyHealthStopped() {
  healthSmsEnabled = false;
  const int selected = simGetSelectedContactIndex();
  String target = simGetContact(selected);
  target.trim();
  if (target.length() == 0) {
    target = String(ALERT_SMS_NUMBER);
  }

  String sms = "LAC-R Health mode stopped. Last readings: ";
  sms += latestSlaveHeart;
  sms += " | ";
  sms += latestSlaveTemp;
  sms += " | ";
  sms += latestSlaveGps;
  simSendSMS(target, sms);
  logEvent("Health stop SMS sent to " + target);
}

String commsResolveHostCached(const String& host, bool allowLookup) {
  String h = host;
  h.trim();
  if (h.length() == 0 || !commsIsStaConnected()) return "";
  ensureMdnsStarted();

  MdnsCacheEntry* entry = findMdnsCacheSlot(h);
  const unsigned long now = millis();
  const unsigned long ttlMs = 10000UL;
  if (entry->lastLookupMs > 0 && (now - entry->lastLookupMs) < ttlMs) {
    return entry->valid ? entry->ip.toString() : "";
  }
  if (!allowLookup) {
    return entry->valid ? entry->ip.toString() : "";
  }

  IPAddress out;
  entry->lastLookupMs = now;
  entry->valid = WiFi.hostByName(h.c_str(), out);
  if (entry->valid) {
    entry->ip = out;
    return out.toString();
  }
  return "";
}

bool commsSendCameraCommand(const String& command, uint8_t code) {
  if (command.length() == 0) {
    return false;
  }

  // Primary path: ESP-NOW broadcast.
  if (espNowReady) {
    publishNow(MSG_EVENT, code, command);
  }

  // Safety backup path: direct WiFi HTTP command to ESP32-CAM.
  if (!commsIsStaConnected() || cameraHost.length() == 0 || cameraPort == 0) {
    return espNowReady;
  }

  HTTPClient http;
  WiFiClient client;
  const String url = "http://" + cameraHost + ":" + String(cameraPort) + "/api/control";
  http.setConnectTimeout(1200);
  http.setTimeout(1500);

  if (!http.begin(client, url)) {
    return espNowReady;
  }

  http.addHeader("Content-Type", "application/json");
  const String payload = "{\"command\":\"" + command + "\"}";
  const int rc = http.POST(payload);
  http.end();

  return (rc >= 200 && rc < 300) || espNowReady;
}
