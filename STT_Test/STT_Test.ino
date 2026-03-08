#include <WiFi.h>
#include "driver/i2s.h"

#define I2S_BCLK 18
#define I2S_LRC  17
#define I2S_DIN  15

const char* WIFI_SSID = "LAC-R";
const char* WIFI_PASS = "YOUR_WIFI_PASSWORD";

const char* HOST = "10.246.60.167";
const int   PORT = 5000;
const char* PATH = "/transcribe";

#define SAMPLE_RATE 16000
#define RECORD_TIME 3
#define TOTAL_BYTES (SAMPLE_RATE * RECORD_TIME * 2)
#define BUFFER_SIZE 2048
#define WAV_HEADER_SIZE 44

uint8_t wav_header[WAV_HEADER_SIZE];
int16_t audio_chunk[BUFFER_SIZE / 2];

void writeWavHeader(uint32_t dataSize) {
  uint32_t fileSize = dataSize + 36;

  memcpy(wav_header, "RIFF", 4);
  wav_header[4] = fileSize & 0xFF;
  wav_header[5] = (fileSize >> 8) & 0xFF;
  wav_header[6] = (fileSize >> 16) & 0xFF;
  wav_header[7] = (fileSize >> 24) & 0xFF;

  memcpy(wav_header + 8, "WAVEfmt ", 8);

  wav_header[16] = 16;
  wav_header[20] = 1;
  wav_header[22] = 1;

  wav_header[24] = SAMPLE_RATE & 0xFF;
  wav_header[25] = (SAMPLE_RATE >> 8) & 0xFF;
  wav_header[26] = (SAMPLE_RATE >> 16) & 0xFF;
  wav_header[27] = (SAMPLE_RATE >> 24) & 0xFF;

  uint32_t byteRate = SAMPLE_RATE * 2;
  wav_header[28] = byteRate & 0xFF;
  wav_header[29] = (byteRate >> 8) & 0xFF;
  wav_header[30] = (byteRate >> 16) & 0xFF;
  wav_header[31] = (byteRate >> 24) & 0xFF;

  wav_header[32] = 2;
  wav_header[34] = 16;

  memcpy(wav_header + 36, "data", 4);

  wav_header[40] = dataSize & 0xFF;
  wav_header[41] = (dataSize >> 8) & 0xFF;
  wav_header[42] = (dataSize >> 16) & 0xFF;
  wav_header[43] = (dataSize >> 24) & 0xFF;
}

void setupI2S() {
  i2s_config_t config = {
    .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX),
    .sample_rate = SAMPLE_RATE,
    .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
    .channel_format = I2S_CHANNEL_FMT_ONLY_LEFT,
    .communication_format = I2S_COMM_FORMAT_STAND_I2S,
    .dma_buf_count = 4,
    .dma_buf_len = 512
  };

  i2s_pin_config_t pins = {
    .bck_io_num = I2S_BCLK,
    .ws_io_num = I2S_LRC,
    .data_out_num = I2S_PIN_NO_CHANGE,
    .data_in_num = I2S_DIN
  };

  i2s_driver_install(I2S_NUM_0, &config, 0, NULL);
  i2s_set_pin(I2S_NUM_0, &pins);
}

void setup() {
  Serial.begin(115200);

  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.println("Connecting WiFi...");
  while (WiFi.status() != WL_CONNECTED) delay(500);

  Serial.println("WiFi Connected");
  Serial.println("Type 'rec' to record");
  setupI2S();
}

void recordAndSend() {

  Serial.println("Recording...");

  writeWavHeader(TOTAL_BYTES);

  WiFiClient client;

  if (!client.connect(HOST, PORT)) {
    Serial.println("Connection failed!");
    return;
  }

  client.println("POST " + String(PATH) + " HTTP/1.1");
  client.println("Host: " + String(HOST));
  client.println("Content-Type: audio/wav");
  client.println("Content-Length: " + String(WAV_HEADER_SIZE + TOTAL_BYTES));
  client.println("Connection: close");
  client.println();
  client.setTimeout(15000);

  client.write(wav_header, WAV_HEADER_SIZE);

  i2s_zero_dma_buffer(I2S_NUM_0);
  delay(100);
  Serial.println("Speak now...");

  size_t sent = 0;

  while (sent < TOTAL_BYTES) {
    size_t bytes_read = 0;
    i2s_read(I2S_NUM_0, audio_chunk, BUFFER_SIZE, &bytes_read, portMAX_DELAY);
    client.write((uint8_t*)audio_chunk, bytes_read);
    sent += bytes_read;
  }

  Serial.println("Audio sent. Waiting response...");

  unsigned long waitStart = millis();
  while (!client.available() && client.connected() && (millis() - waitStart < 15000)) {
    delay(10);
  }

  if (!client.available()) {
    Serial.println("No response from server (timeout).");
    client.stop();
    Serial.println("Type 'rec' to record again");
    return;
  }

  String statusLine = client.readStringUntil('\n');
  statusLine.trim();
  Serial.println(statusLine);

  while (client.connected()) {
    String header = client.readStringUntil('\n');
    if (header == "\r" || header.length() == 0) {
      break;
    }
  }

  String body = "";
  unsigned long bodyStart = millis();
  while (client.connected() || client.available()) {
    while (client.available()) {
      body += (char)client.read();
      bodyStart = millis();
    }
    if (millis() - bodyStart > 2000) {
      break;
    }
    delay(5);
  }

  body.trim();
  if (body.length() > 0) {
    Serial.println("Server response:");
    Serial.println(body);
  } else {
    Serial.println("Server response body is empty.");
  }

  client.stop();

  Serial.println("Done.");
  Serial.println("Type 'rec' to record again");
}

void loop() {

  if (Serial.available()) {
    String cmd = Serial.readStringUntil('\n');
    cmd.trim();

    if (cmd == "rec") {
      recordAndSend();
    }
  }
}
