#include <Wire.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <MPU6050.h>

#define SDA_PIN 4
#define SCL_PIN 5
#define BLUE_LED_PIN 8
#define GREEN_LED_PIN 7
static const char* WIFI_SSID = "LAC-R";
static const char* WIFI_PASS = "YOUR_WIFI_PASSWORD";

MPU6050 mpu;

// Slave4 ESP32 target MAC: C4:D8:D5:BE:00:F4
uint8_t receiverMac[] = {0xC4, 0xD8, 0xD5, 0xBE, 0x00, 0xF4};
uint8_t broadcastMac[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

typedef struct {
  uint8_t command;
} Message;

struct MasterMsg {
  uint8_t type;
  uint8_t code;
  char text[64];
};

Message data;
uint8_t lastSent = 255;
bool slaveReady = false;
bool mpuReady = false;
bool calibrated = false;
unsigned long lastBlinkMs = 0;
unsigned long lastTxMs = 0;
unsigned long stopSinceMs = 0;
unsigned long slaveReadySinceMs = 0;
bool ledState = false;
int32_t axBase = 0;
int32_t ayBase = 0;
uint8_t restStableHits = 0;
uint32_t sendFailCount = 0;
bool manualArmedBySlave = true;
char lastMotionCmd = 'S';
unsigned long lastMotionMs = 0;
unsigned long lastTxSuccessMs = 0;
unsigned long lastProbeMs = 0;
uint8_t probeChannel = 1;
unsigned long lastDbgMs = 0;
uint8_t currentCmd = 0;  // 0=S,1=F,2=B,3=R,4=L
unsigned long currentCmdSinceMs = 0;
unsigned long lastSendMs = 0;

void sendMoveFourPaths(char moveChar, uint8_t moveCode) {
  // Path 1: unicast compact 1-byte move to Slave4.
  Message compact{};
  compact.command = moveCode;
  esp_now_send(receiverMac, (uint8_t*)&compact, sizeof(compact));

  // Path 2: broadcast compact 1-byte move.
  esp_now_send(broadcastMac, (uint8_t*)&compact, sizeof(compact));

  // Path 3 + 4: send text format used by Master/Slave parser.
  MasterMsg txt{};
  txt.type = 1;
  txt.code = 0;
  snprintf(txt.text, sizeof(txt.text), "MOVE:%c", moveChar);
  esp_now_send(receiverMac, (uint8_t*)&txt, sizeof(txt));
  esp_now_send(broadcastMac, (uint8_t*)&txt, sizeof(txt));
}

String staMacString() {
  uint8_t mac[6] = {0};
  esp_wifi_get_mac(WIFI_IF_STA, mac);
  char buf[18];
  snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  return String(buf);
}

void updateLinkLed() {
  // After first successful sync, hold GREEN for 5 seconds.
  if (slaveReady && slaveReadySinceMs > 0 && (millis() - slaveReadySinceMs < 5000)) {
    digitalWrite(GREEN_LED_PIN, HIGH);
    digitalWrite(BLUE_LED_PIN, LOW);
    return;
  }

  // Rest/stop indicator: show GREEN first, then BLUE after 2s.
  if (lastSent == 0 && stopSinceMs > 0) {
    if (millis() - stopSinceMs < 2000) {
      digitalWrite(GREEN_LED_PIN, HIGH);
      digitalWrite(BLUE_LED_PIN, LOW);
      return;
    }
    digitalWrite(GREEN_LED_PIN, LOW);
    digitalWrite(BLUE_LED_PIN, HIGH);
    return;
  }

  // Moving: blue blinks (fast before link, slow after link).
  digitalWrite(GREEN_LED_PIN, LOW);
  const unsigned long now = millis();
  const unsigned long blinkMs = slaveReady ? 600 : 180;
  if (now - lastBlinkMs < blinkMs) return;
  lastBlinkMs = now;
  ledState = !ledState;
  digitalWrite(BLUE_LED_PIN, ledState ? HIGH : LOW);
}

void onSent(const wifi_tx_info_t* tx_info, esp_now_send_status_t status) {
  (void)tx_info;
  if (status == ESP_NOW_SEND_SUCCESS) {
    lastTxSuccessMs = millis();
    if (!slaveReady) {
      slaveReadySinceMs = millis();
      Serial.println("SYNC OK: hold GREEN for 5s");
    }
    slaveReady = true;
  } else {
    sendFailCount++;
    if (sendFailCount % 20 == 0) {
      Serial.printf("ESP-NOW send fail count=%lu\n", (unsigned long)sendFailCount);
    }
  }
}

void onRecv(const esp_now_recv_info_t* info, const uint8_t* dataIn, int len) {
  (void)info;
  (void)dataIn;
  (void)len;
}

void maybeProbeChannel() {}

// Numeric protocol: 0=S, 1=F, 2=B, 3=R, 4=L
uint8_t encodeMove(char c) {
  switch (c) {
    case 'F': return 1;
    case 'B': return 2;
    case 'R': return 3;
    case 'L': return 4;
    default: return 0;
  }
}

char decodeMove(uint8_t m) {
  switch (m) {
    case 1: return 'F';
    case 2: return 'B';
    case 3: return 'R';
    case 4: return 'L';
    default: return 'S';
  }
}

void sampleBaseline(int32_t& bx, int32_t& by, int samples = 30) {
  int64_t sumX = 0;
  int64_t sumY = 0;
  int got = 0;
  for (int i = 0; i < samples; ++i) {
    int16_t ax = 0, ay = 0, az = 0;
    mpu.getAcceleration(&ax, &ay, &az);
    sumX += ax;
    sumY += ay;
    ++got;
    delay(20);
  }
  bx = (got > 0) ? (int32_t)(sumX / got) : 0;
  by = (got > 0) ? (int32_t)(sumY / got) : 0;
}

void calibrateMpu() {
  Serial.println("Cal step 1/2: keep controller at rest...");
  int32_t ax1 = 0, ay1 = 0;
  sampleBaseline(ax1, ay1, 30);
  delay(250);
  Serial.println("Cal step 2/2: keep controller at rest...");
  int32_t ax2 = 0, ay2 = 0;
  sampleBaseline(ax2, ay2, 30);

  axBase = (ax1 + ax2) / 2;
  ayBase = (ay1 + ay2) / 2;
  calibrated = true;
  restStableHits = 0;
  Serial.printf("Calibrated(2-step) axBase=%ld ayBase=%ld\n", (long)axBase, (long)ayBase);
}

void tryInitMpu() {
  mpu.initialize();
  // Accept either library test or raw I2C presence at 0x68 (your scanner result).
  Wire.beginTransmission(0x68);
  bool hasI2C = (Wire.endTransmission() == 0);
  mpuReady = mpu.testConnection() || hasI2C;

  if (mpuReady) {
    Serial.println("MPU6050 ready");
    if (!calibrated) calibrateMpu();
  } else {
    Serial.println("MPU6050 init failed");
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(BLUE_LED_PIN, OUTPUT);
  pinMode(GREEN_LED_PIN, OUTPUT);
  digitalWrite(BLUE_LED_PIN, LOW);
  digitalWrite(GREEN_LED_PIN, HIGH);
  stopSinceMs = millis();

  Wire.begin(SDA_PIN, SCL_PIN);
  tryInitMpu();

  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  const unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - start) < 6000) {
    delay(120);
  }
  if (WiFi.status() == WL_CONNECTED) {
    probeChannel = WiFi.channel();
    Serial.print("Controller STA IP: ");
    Serial.println(WiFi.localIP());
    Serial.printf("Controller linked channel: %u\n", probeChannel);
  } else {
    WiFi.disconnect(false, false);
    delay(120);
    probeChannel = 1;
    Serial.println("Controller STA timeout, fallback channel 1");
  }

  // Keep ESP-NOW on current home channel.
  esp_wifi_set_channel(probeChannel, WIFI_SECOND_CHAN_NONE);

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW Init Failed");
    return;
  }

  esp_now_register_send_cb(onSent);
  esp_now_register_recv_cb(onRecv);

  esp_now_peer_info_t bcast = {};
  memcpy(bcast.peer_addr, broadcastMac, 6);
  bcast.channel = probeChannel;
  bcast.encrypt = false;
  bcast.ifidx = WIFI_IF_STA;
  esp_err_t bcastRc = esp_now_add_peer(&bcast);
  if (bcastRc != ESP_OK && bcastRc != ESP_ERR_ESPNOW_EXIST) {
    Serial.printf("Add broadcast peer failed rc=%d\n", (int)bcastRc);
  }

  esp_now_peer_info_t uni = {};
  memcpy(uni.peer_addr, receiverMac, 6);
  uni.channel = probeChannel;
  uni.encrypt = false;
  uni.ifidx = WIFI_IF_STA;
  esp_err_t uniRc = esp_now_add_peer(&uni);
  if (uniRc != ESP_OK && uniRc != ESP_ERR_ESPNOW_EXIST) {
    Serial.printf("Add unicast peer failed rc=%d\n", (int)uniRc);
  }

  Serial.print("Controller MAC: ");
  Serial.println(staMacString());
  uint8_t pri = 0;
  wifi_second_chan_t sec = WIFI_SECOND_CHAN_NONE;
  esp_wifi_get_channel(&pri, &sec);
  Serial.printf("Controller WiFi channel: %u\n", pri);
  Serial.print("Target MAC: ");
  Serial.printf("%02X:%02X:%02X:%02X:%02X:%02X\n",
                receiverMac[0], receiverMac[1], receiverMac[2],
                receiverMac[3], receiverMac[4], receiverMac[5]);
  Serial.println("Controller Ready");
  lastTxSuccessMs = millis();
}

void loop() {
  updateLinkLed();
  maybeProbeChannel();

  if (!mpuReady) {
    static unsigned long lastRetryMs = 0;
    if (millis() - lastRetryMs > 2000) {
      lastRetryMs = millis();
      tryInitMpu();
    }
    delay(120);
    return;
  }

  int16_t ax = 0, ay = 0, az = 0;
  mpu.getAcceleration(&ax, &ay, &az);

  const int32_t dx = (int32_t)ax - axBase;
  const int32_t dy = (int32_t)ay - ayBase;
  // More sensitive thresholds to avoid staying in STOP.
  const int32_t dead = 350;
  const int32_t tilt = 800;

  uint8_t desiredCmd = currentCmd;

  if (dy < -tilt) {
    desiredCmd = encodeMove('F');
    lastMotionCmd = 'F';
    lastMotionMs = millis();
    restStableHits = 0;
  } else if (dy > tilt) {
    desiredCmd = encodeMove('B');
    lastMotionCmd = 'B';
    lastMotionMs = millis();
    restStableHits = 0;
  } else if (dx > tilt) {
    desiredCmd = encodeMove('L');   // swapped as requested
    lastMotionCmd = 'L';
    lastMotionMs = millis();
    restStableHits = 0;
  } else if (dx < -tilt) {
    desiredCmd = encodeMove('R');  // swapped as requested
    lastMotionCmd = 'R';
    lastMotionMs = millis();
    restStableHits = 0;
  } else if (abs(dx) < dead && abs(dy) < dead) {
    // Keep last motion briefly to avoid immediate stop jitter.
    if (millis() - lastMotionMs < 1200 && lastMotionCmd != 'S') {
      desiredCmd = encodeMove(lastMotionCmd);
    } else {
      if (restStableHits < 16) restStableHits++;
      desiredCmd = (restStableHits >= 16) ? encodeMove('S') : currentCmd;
      if (desiredCmd == encodeMove('S')) {
        lastMotionCmd = 'S';
      }
    }
  } else {
    restStableHits = 0;
    desiredCmd = currentCmd;
  }

  // Keep directional command for minimum time before allowing STOP.
  if (desiredCmd == encodeMove('S') && currentCmd != encodeMove('S')) {
    if (millis() - currentCmdSinceMs < 1500) {
      desiredCmd = currentCmd;
    }
  }
  if (desiredCmd != currentCmd) {
    currentCmd = desiredCmd;
    currentCmdSinceMs = millis();
  }
  data.command = currentCmd;

  if (millis() - lastTxMs >= 120) {
    lastTxMs = millis();
    const bool changed = (data.command != lastSent);
    const bool movingKeepAlive = (data.command != encodeMove('S') && (millis() - lastSendMs >= 250));
    const bool stopKeepAlive = (data.command == encodeMove('S') && (millis() - lastSendMs >= 900));
    if (changed || movingKeepAlive || stopKeepAlive) {
      sendMoveFourPaths(decodeMove(data.command), data.command);
      lastSendMs = millis();
    }
    if (data.command != lastSent) {
      if (data.command == encodeMove('S')) {
        stopSinceMs = millis();
      } else {
        stopSinceMs = 0;
      }
      lastSent = data.command;
      Serial.print("Sent: ");
      Serial.println(decodeMove(data.command));
    }
  }

  if (millis() - lastDbgMs >= 350) {
    lastDbgMs = millis();
    Serial.printf("AX=%d AY=%d DX=%ld DY=%ld CMD=%c REST=%u\n",
                  (int)ax, (int)ay, (long)dx, (long)dy, decodeMove(data.command),
                  (unsigned)restStableHits);
  }

  delay(30);
}
