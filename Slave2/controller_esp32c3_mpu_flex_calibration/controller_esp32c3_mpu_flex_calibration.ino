#include <Arduino.h>
#include <Wire.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <MPU6050.h>

constexpr int PIN_I2C_SDA = 4;
constexpr int PIN_I2C_SCL = 5;
constexpr int PIN_FLEX = 0;

constexpr uint8_t ESPNOW_CHANNEL = 1;
constexpr uint32_t POSE_MAGIC = 0x4C414332;   // "LAC2"
constexpr uint32_t CALIB_MAGIC = 0x4C414343;  // "LACC"

static const uint8_t SLAVE2_MAC[6] = {0x34, 0x5F, 0x45, 0xA7, 0xE9, 0xE4};

struct PosePacket {
  uint32_t magic;
  float pitchDeg;
  float rollDeg;
  uint16_t flexRaw;
  uint32_t seq;
};

struct CalibPacket {
  uint32_t magic;
  float pitchOffsetDeg;
  float rollOffsetDeg;
  uint16_t flexMin;
  uint16_t flexMax;
  uint32_t seq;
};

MPU6050 mpu;
bool mpuReady = false;
bool calibrated = false;

float pitchOffset = 0.0f;
float rollOffset = 0.0f;
int flexMin = 900;
int flexMax = 2600;

float pitchSmooth = 0.0f;
float rollSmooth = 0.0f;
int flexSmooth = 0;
uint32_t seqNo = 0;
uint32_t calibSeq = 0;

bool initMpu() {
  mpu.initialize();
  Wire.beginTransmission(0x68);
  if (Wire.endTransmission() != 0) return false;
  return mpu.testConnection();
}

void readAngles(float& pitch, float& roll) {
  int16_t ax = 0, ay = 0, az = 0;
  mpu.getAcceleration(&ax, &ay, &az);
  const float axf = (float)ax;
  const float ayf = (float)ay;
  const float azf = (float)az;
  pitch = atan2f(ayf, sqrtf(axf * axf + azf * azf)) * 57.2958f;
  roll = atan2f(-axf, azf) * 57.2958f;
}

void setupEspNow() {
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.disconnect(false, false);
  esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
  delay(80);

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init failed");
    return;
  }

  esp_now_peer_info_t peer{};
  memcpy(peer.peer_addr, SLAVE2_MAC, 6);
  peer.channel = ESPNOW_CHANNEL;
  peer.encrypt = false;
  peer.ifidx = WIFI_IF_STA;
  const esp_err_t rc = esp_now_add_peer(&peer);
  if (rc != ESP_OK && rc != ESP_ERR_ESPNOW_EXIST) {
    Serial.printf("Add peer failed rc=%d\n", (int)rc);
  }
}

void sendCalibrationPacket() {
  CalibPacket pkt{};
  pkt.magic = CALIB_MAGIC;
  pkt.pitchOffsetDeg = pitchOffset;
  pkt.rollOffsetDeg = rollOffset;
  pkt.flexMin = (uint16_t)constrain(flexMin, 0, 4095);
  pkt.flexMax = (uint16_t)constrain(flexMax, 0, 4095);
  pkt.seq = ++calibSeq;
  esp_now_send(SLAVE2_MAC, reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt));
}

void runCalibration() {
  Serial.println("CAL STEP 1/2: Keep controller level/neutral for 3 seconds...");
  unsigned long t0 = millis();
  float pitchSum = 0.0f;
  float rollSum = 0.0f;
  int n = 0;
  while (millis() - t0 < 3000) {
    float p = 0.0f, r = 0.0f;
    readAngles(p, r);
    pitchSum += p;
    rollSum += r;
    ++n;
    delay(20);
  }
  if (n > 0) {
    pitchOffset = pitchSum / (float)n;
    rollOffset = rollSum / (float)n;
  }

  Serial.println("CAL STEP 2/2: Move flex sensor min<->max for 5 seconds...");
  t0 = millis();
  flexMin = 4095;
  flexMax = 0;
  while (millis() - t0 < 5000) {
    const int v = analogRead(PIN_FLEX);
    if (v < flexMin) flexMin = v;
    if (v > flexMax) flexMax = v;
    delay(10);
  }

  if (flexMax - flexMin < 100) {
    flexMin = 900;
    flexMax = 2600;
    Serial.println("Flex range too small. Using default 900..2600");
  }

  calibrated = true;
  sendCalibrationPacket();
  sendCalibrationPacket();

  Serial.printf("CAL DONE pitchOff=%.2f rollOff=%.2f flex=%d..%d\n",
                pitchOffset, rollOffset, flexMin, flexMax);
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_FLEX, INPUT);
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
  Wire.setClock(400000);

  mpuReady = initMpu();
  Serial.println(mpuReady ? "MPU6050 ready" : "MPU6050 init failed");

  setupEspNow();
  runCalibration();

  uint8_t mac[6] = {0};
  esp_wifi_get_mac(WIFI_IF_STA, mac);
  Serial.printf("Controller STA MAC: %02X:%02X:%02X:%02X:%02X:%02X\n",
                mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  Serial.printf("Target Slave2 MAC: %02X:%02X:%02X:%02X:%02X:%02X\n",
                SLAVE2_MAC[0], SLAVE2_MAC[1], SLAVE2_MAC[2],
                SLAVE2_MAC[3], SLAVE2_MAC[4], SLAVE2_MAC[5]);
  Serial.printf("ESP-NOW channel: %u\n", ESPNOW_CHANNEL);
  Serial.println("Type CAL in Serial Monitor to recalibrate anytime.");
}

void loop() {
  if (!mpuReady) {
    delay(200);
    return;
  }

  if (Serial.available()) {
    String cmd = Serial.readStringUntil('\n');
    cmd.trim();
    cmd.toUpperCase();
    if (cmd == "CAL" || cmd == "OK") {
      runCalibration();
    }
  }

  float pitch = 0.0f;
  float roll = 0.0f;
  readAngles(pitch, roll);
  const int flexRaw = analogRead(PIN_FLEX);

  pitchSmooth = pitchSmooth * 0.8f + pitch * 0.2f;
  rollSmooth = rollSmooth * 0.8f + roll * 0.2f;
  flexSmooth = (flexSmooth * 8 + flexRaw * 2) / 10;

  PosePacket pkt{};
  pkt.magic = POSE_MAGIC;
  pkt.pitchDeg = pitchSmooth;
  pkt.rollDeg = rollSmooth;
  pkt.flexRaw = (uint16_t)constrain(flexSmooth, 0, 4095);
  pkt.seq = ++seqNo;
  esp_now_send(SLAVE2_MAC, reinterpret_cast<const uint8_t*>(&pkt), sizeof(pkt));

  static unsigned long lastCalSendMs = 0;
  static unsigned long lastLogMs = 0;
  const unsigned long now = millis();

  if (calibrated && now - lastCalSendMs >= 1000) {
    lastCalSendMs = now;
    sendCalibrationPacket();
  }

  if (now - lastLogMs >= 250) {
    lastLogMs = now;
    Serial.print("seq=");
    Serial.print(pkt.seq);
    Serial.print(" pitch=");
    Serial.print(pkt.pitchDeg, 1);
    Serial.print(" roll=");
    Serial.print(pkt.rollDeg, 1);
    Serial.print(" flex=");
    Serial.print(pkt.flexRaw);
    Serial.print(" off=");
    Serial.print(pitchOffset, 1);
    Serial.print(",");
    Serial.print(rollOffset, 1);
    Serial.print(" map=");
    Serial.print(flexMin);
    Serial.print("..");
    Serial.println(flexMax);
  }

  delay(20);
}
