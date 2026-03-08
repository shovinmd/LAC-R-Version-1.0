#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <ESP32Servo.h>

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

// Automation ESP32 MAC (for reference): E4:65:B8:E7:1D:B4
static const uint8_t MASTER_MAC[6] = {0xD4, 0xE9, 0xF4, 0xF9, 0xEB, 0xE4};
static const uint8_t BROADCAST_MAC[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static const char* WIFI_SSID = "LAC-R";
static const char* WIFI_PASS = "YOUR_WIFI_PASSWORD";

// Hardware map requested by user.
static const int PIN_SERVO_DOOR = 18;
static const int PIN_ROOM_LED = 26;
static const int PIN_LIVE_LED = 4;
static const int PIN_BUZZER = 27;
static const bool OUTPUT_ACTIVE_LOW = false;  // set false if your loads are active-high

Servo doorServo;

bool strictMasterMac = true;
bool roomLightOn = false;
bool livingLightOn = false;
bool doorBusy = false;
bool pendingDoorOpen = false;
unsigned long lastStatusMs = 0;
String lastCmdSig = "";
unsigned long lastCmdMs = 0;
static const bool ENABLE_PERIODIC_STATUS = false;

enum DoorState : uint8_t {
  DOOR_IDLE = 0,
  DOOR_OPENING = 1,
  DOOR_HOLD = 2,
  DOOR_CLOSING = 3
};

DoorState doorState = DOOR_IDLE;
int doorPos = 115;
unsigned long doorStepMs = 0;
unsigned long doorHoldUntilMs = 0;

void writeLoad(int pin, bool on) {
  digitalWrite(pin, OUTPUT_ACTIVE_LOW ? (on ? LOW : HIGH) : (on ? HIGH : LOW));
}

bool macEquals(const uint8_t* a, const uint8_t* b) {
  for (int i = 0; i < 6; ++i) {
    if (a[i] != b[i]) return false;
  }
  return true;
}

void setRoomLight(bool on) {
  roomLightOn = on;
  writeLoad(PIN_ROOM_LED, roomLightOn);
}

void setLivingLight(bool on) {
  livingLightOn = on;
  writeLoad(PIN_LIVE_LED, livingLightOn);
}

void setAllLights(bool on) {
  setRoomLight(on);
  setLivingLight(on);
}

bool startDoorSequence() {
  if (doorBusy) return false;
  doorBusy = true;
  doorState = DOOR_OPENING;
  doorPos = 115;
  doorServo.write(doorPos);
  doorStepMs = millis();
  return true;
}

void tickDoorSequence() {
  const unsigned long now = millis();
  switch (doorState) {
    case DOOR_IDLE:
      return;
    case DOOR_OPENING:
      if (now - doorStepMs < 20) return;
      doorStepMs = now;
      if (doorPos > 0) {
        doorPos--;
        doorServo.write(doorPos);
      } else {
        doorState = DOOR_HOLD;
        doorHoldUntilMs = now + 25000UL;
      }
      return;
    case DOOR_HOLD:
      if ((long)(now - doorHoldUntilMs) >= 0) {
        doorState = DOOR_CLOSING;
        tone(PIN_BUZZER, 1000, 180);
      }
      return;
    case DOOR_CLOSING:
      if (now - doorStepMs < 20) return;
      doorStepMs = now;
      if (doorPos < 115) {
        doorPos++;
        doorServo.write(doorPos);
      } else {
        noTone(PIN_BUZZER);
        doorState = DOOR_IDLE;
        doorBusy = false;
        if (pendingDoorOpen) {
          pendingDoorOpen = false;
          startDoorSequence();
          publishNow(MSG_EVENT, 0x12, "AUTO:MAIN_DOOR:OPEN_QUEUED");
        }
      }
      return;
    default:
      doorState = DOOR_IDLE;
      doorBusy = false;
      noTone(PIN_BUZZER);
      return;
  }
}

bool isDuplicateCommand(uint8_t type, uint8_t code, const String& text) {
  String sig = String(type) + "|" + String(code) + "|" + text;
  const unsigned long now = millis();
  if (sig == lastCmdSig && (now - lastCmdMs) < 800) {
    return true;
  }
  lastCmdSig = sig;
  lastCmdMs = now;
  return false;
}

void publishNow(uint8_t type, uint8_t code, const String& text) {
  MasterMsg msg{};
  msg.type = type;
  msg.code = code;
  text.substring(0, sizeof(msg.text) - 1).toCharArray(msg.text, sizeof(msg.text));
  esp_now_send(BROADCAST_MAC, reinterpret_cast<uint8_t*>(&msg), sizeof(msg));
}

String staMacString() {
  uint8_t mac[6] = {0};
  esp_wifi_get_mac(WIFI_IF_STA, mac);
  char buf[18];
  snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  return String(buf);
}

void sendRelayStatus(uint8_t code = 0) {
  String s = "AUTO:STATUS ";
  s += String("ROOM=") + (roomLightOn ? "1 " : "0 ");
  s += String("LIVING=") + (livingLightOn ? "1 " : "0 ");
  s += String("DOOR=") + (doorBusy ? "BUSY" : "IDLE");
  publishNow(MSG_EVENT, code, s);
  Serial.println(s);
}

void handleVc02Code(uint8_t code) {
  switch (code) {
    case 0x0E:  // LightOn (all home lights)
      setAllLights(true);
      publishNow(MSG_EVENT, code, "AUTO:LIGHT:ON");
      break;
    case 0x0F:  // LightOff (all home lights)
      setAllLights(false);
      publishNow(MSG_EVENT, code, "AUTO:LIGHT:OFF");
      break;
    case 0x10:  // HomeRoomLight (toggle)
      setRoomLight(!roomLightOn);
      publishNow(MSG_EVENT, code, String("AUTO:ROOM_LIGHT:") + (roomLightOn ? "ON" : "OFF"));
      break;
    case 0x11:  // HomeLivingLight (toggle)
      setLivingLight(!livingLightOn);
      publishNow(MSG_EVENT, code, String("AUTO:LIVING_LIGHT:") + (livingLightOn ? "ON" : "OFF"));
      break;
    case 0x12:  // OpenMainDoor
      if (doorBusy) {
        pendingDoorOpen = true;
        publishNow(MSG_EVENT, code, "AUTO:MAIN_DOOR:QUEUED");
        break;
      }
      startDoorSequence();
      publishNow(MSG_EVENT, code, "AUTO:MAIN_DOOR:OPEN_30S");
      break;
    default:
      break;
  }
}

void handleTextCommand(String cmd, uint8_t code = 0) {
  cmd.trim();
  cmd.toUpperCase();
  if (cmd.length() == 0) return;

  if (cmd == "LIGHT:ON") {
    setAllLights(true);
    publishNow(MSG_EVENT, code, "AUTO:LIGHT:ON");
    return;
  }
  if (cmd == "LIGHT:OFF") {
    setAllLights(false);
    publishNow(MSG_EVENT, code, "AUTO:LIGHT:OFF");
    return;
  }
  if (cmd == "HOME:ROOM_LIGHT") {
    setRoomLight(!roomLightOn);
    publishNow(MSG_EVENT, code, String("AUTO:ROOM_LIGHT:") + (roomLightOn ? "ON" : "OFF"));
    return;
  }
  if (cmd == "HOME:LIVING_LIGHT") {
    setLivingLight(!livingLightOn);
    publishNow(MSG_EVENT, code, String("AUTO:LIVING_LIGHT:") + (livingLightOn ? "ON" : "OFF"));
    return;
  }
  if (cmd == "HOME:OPEN_MAIN_DOOR") {
    if (doorBusy) {
      pendingDoorOpen = true;
      publishNow(MSG_EVENT, code, "AUTO:MAIN_DOOR:QUEUED");
      return;
    }
    startDoorSequence();
    publishNow(MSG_EVENT, code, "AUTO:MAIN_DOOR:OPEN_30S");
    return;
  }
  if (cmd == "HOME:ROOM_LIGHT_OFF") {
    setRoomLight(false);
    publishNow(MSG_EVENT, code, "AUTO:ROOM_LIGHT:OFF");
    return;
  }
  if (cmd == "HOME:LIVING_LIGHT_OFF") {
    setLivingLight(false);
    publishNow(MSG_EVENT, code, "AUTO:LIVING_LIGHT:OFF");
    return;
  }
  if (cmd == "AUTO:STATUS" || cmd == "STATUS") {
    sendRelayStatus(code);
    return;
  }
}

void onEspNowRecv(const esp_now_recv_info_t* recvInfo, const uint8_t* data, int len) {
  const uint8_t* mac = recvInfo->src_addr;
  if (strictMasterMac && !macEquals(mac, MASTER_MAC)) {
    return;
  }
  if (len != sizeof(MasterMsg)) return;

  MasterMsg msg{};
  memcpy(&msg, data, sizeof(msg));
  msg.text[sizeof(msg.text) - 1] = '\0';
  const String text = String(msg.text);
  if (isDuplicateCommand(msg.type, msg.code, text)) {
    return;
  }

  if (msg.type == MSG_VC02) {
    handleVc02Code(msg.code);
  }

  if (text.length() > 0) {
    handleTextCommand(text, msg.code);
  }
}

void onEspNowSent(const wifi_tx_info_t* txInfo, esp_now_send_status_t status) {
  (void)txInfo;
  (void)status;
}

void initOutputs() {
  pinMode(PIN_ROOM_LED, OUTPUT);
  pinMode(PIN_LIVE_LED, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);

  writeLoad(PIN_ROOM_LED, false);
  writeLoad(PIN_LIVE_LED, false);
  digitalWrite(PIN_BUZZER, LOW);

  doorServo.attach(PIN_SERVO_DOOR);
  doorServo.write(115);
}

void initEspNow() {
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  const unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - start) < 6000) {
    delay(150);
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("WiFi linked IP: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("WiFi link timeout, continuing ESP-NOW");
  }

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init failed");
    return;
  }

  esp_now_register_recv_cb(onEspNowRecv);
  esp_now_register_send_cb(onEspNowSent);

  esp_now_peer_info_t peer{};
  memcpy(peer.peer_addr, BROADCAST_MAC, 6);
  peer.channel = 0;
  peer.encrypt = false;
  peer.ifidx = WIFI_IF_STA;
  if (!esp_now_is_peer_exist(BROADCAST_MAC)) {
    esp_now_add_peer(&peer);
  }

  Serial.println("ESP-NOW ready");
}

void setup() {
  Serial.begin(115200);
  delay(200);

  initOutputs();
  initEspNow();

  Serial.print("Automation STA MAC: ");
  Serial.println(staMacString());
  uint8_t pri = 0;
  wifi_second_chan_t sec = WIFI_SECOND_CHAN_NONE;
  esp_wifi_get_channel(&pri, &sec);
  Serial.printf("Automation WiFi channel: %u\n", pri);
  Serial.printf("Expected Master MAC: %02X:%02X:%02X:%02X:%02X:%02X\n",
                MASTER_MAC[0], MASTER_MAC[1], MASTER_MAC[2],
                MASTER_MAC[3], MASTER_MAC[4], MASTER_MAC[5]);
  Serial.printf("Output mode: %s\n", OUTPUT_ACTIVE_LOW ? "ACTIVE_LOW" : "ACTIVE_HIGH");
  // Keep false for bring-up if master src MAC differs; set true once confirmed.
  strictMasterMac = false;

  publishNow(MSG_EVENT, 0xA0, "AUTO:READY");
  sendRelayStatus(0xA0);
}

void loop() {
  tickDoorSequence();

  if (ENABLE_PERIODIC_STATUS && (millis() - lastStatusMs > 10000UL)) {
    lastStatusMs = millis();
    sendRelayStatus(0);
  }

  if (Serial.available()) {
    String cmd = Serial.readStringUntil('\n');
    cmd.trim();
    String lower = cmd;
    lower.toLowerCase();
    if (lower == "status") {
      sendRelayStatus(0);
    } else if (lower == "door") {
      if (doorBusy) {
        pendingDoorOpen = true;
        publishNow(MSG_EVENT, 0x12, "AUTO:MAIN_DOOR:QUEUED");
      } else {
        startDoorSequence();
        publishNow(MSG_EVENT, 0x12, "AUTO:MAIN_DOOR:OPEN_30S");
      }
    } else {
      handleTextCommand(cmd, 0);
    }
  }

  delay(10);
}
