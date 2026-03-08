#include <Arduino.h>
#include <Wire.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <MPU6050.h>

constexpr int PIN_I2C_SDA = 4;
constexpr int PIN_I2C_SCL = 5;
constexpr int PIN_FLEX = 0;

constexpr uint32_t POSE_MAGIC = 0x4C414332;  // "LAC2"
constexpr uint8_t ESPNOW_CHANNEL = 1;        // same as master/slave2

// Slave2 ESP32 target MAC: 34:5F:45:A7:E9:E4
static const uint8_t SLAVE2_MAC[6] = {0x34, 0x5F, 0x45, 0xA7, 0xE9, 0xE4};

struct PosePacket {
  uint32_t magic;
  float pitchDeg;
  float rollDeg;
  uint16_t flexRaw;
  uint32_t seq;
};

MPU6050 mpu;
bool mpuReady = false;
uint32_t seqNo = 0;
float pitchSmooth = 0.0f;
float rollSmooth = 0.0f;
int flexSmooth = 0;

bool initMpu() {
  mpu.initialize();
  Wire.beginTransmission(0x68);
  if (Wire.endTransmission() != 0) return false;
  return mpu.testConnection();
}

bool readAngles(float& pitch, float& roll) {
  int16_t ax = 0, ay = 0, az = 0;
  mpu.getAcceleration(&ax, &ay, &az);

  const float axf = (float)ax;
  const float ayf = (float)ay;
  const float azf = (float)az;

  pitch = atan2f(ayf, sqrtf(axf * axf + azf * azf)) * 57.2958f;
  roll = atan2f(-axf, azf) * 57.2958f;
  return true;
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
  esp_err_t rc = esp_now_add_peer(&peer);
  if (rc != ESP_OK && rc != ESP_ERR_ESPNOW_EXIST) {
    Serial.printf("Add peer failed rc=%d\n", (int)rc);
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_FLEX, INPUT);
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
  Wire.setClock(400000);

  mpuReady = initMpu();
  Serial.println(mpuReady ? "MPU6050 ready" : "MPU6050 init failed");

  setupEspNow();

  uint8_t mac[6] = {0};
  esp_wifi_get_mac(WIFI_IF_STA, mac);
  Serial.printf("Controller STA MAC: %02X:%02X:%02X:%02X:%02X:%02X\n",
                mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  Serial.printf("Target Slave2 MAC: %02X:%02X:%02X:%02X:%02X:%02X\n",
                SLAVE2_MAC[0], SLAVE2_MAC[1], SLAVE2_MAC[2],
                SLAVE2_MAC[3], SLAVE2_MAC[4], SLAVE2_MAC[5]);
  Serial.printf("ESP-NOW channel: %u\n", ESPNOW_CHANNEL);
}

void loop() {
  if (!mpuReady) {
    delay(200);
    return;
  }

  float pitch = 0.0f;
  float roll = 0.0f;
  readAngles(pitch, roll);
  int flexRaw = analogRead(PIN_FLEX);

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

  static unsigned long lastLog = 0;
  const unsigned long now = millis();
  if (now - lastLog > 250) {
    lastLog = now;
    Serial.print("seq=");
    Serial.print(pkt.seq);
    Serial.print(" pitch=");
    Serial.print(pkt.pitchDeg, 1);
    Serial.print(" roll=");
    Serial.print(pkt.rollDeg, 1);
    Serial.print(" flex=");
    Serial.println(pkt.flexRaw);
  }

  delay(20);
}
