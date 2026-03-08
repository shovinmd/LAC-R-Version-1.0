#include <Arduino.h>
#include <driver/i2s.h>

// Same speaker pins used in STT_Gemini_TTS.ino
#define SPK_BCLK 27
#define SPK_LRC  26
#define SPK_DOUT 25

#define I2S_PORT I2S_NUM_0
#define SAMPLE_RATE 22050

void speakerTestSetupI2S() {
  i2s_driver_uninstall(I2S_PORT);

  i2s_config_t cfg = {
    .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX),
    .sample_rate = SAMPLE_RATE,
    .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
    .channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT,
    .communication_format = I2S_COMM_FORMAT_STAND_I2S,
    .intr_alloc_flags = 0,
    .dma_buf_count = 8,
    .dma_buf_len = 512,
    // Keep MCLK/APLL disabled for wider ESP32 board compatibility.
    .use_apll = false,
    .tx_desc_auto_clear = true,
    .fixed_mclk = 0
  };

  i2s_pin_config_t pins = {
    .bck_io_num = SPK_BCLK,
    .ws_io_num = SPK_LRC,
    .data_out_num = SPK_DOUT,
    .data_in_num = I2S_PIN_NO_CHANGE
  };

  esp_err_t e = i2s_driver_install(I2S_PORT, &cfg, 0, NULL);
  if (e != ESP_OK) {
    Serial.printf("I2S install failed: %d\n", (int)e);
    return;
  }
  e = i2s_set_pin(I2S_PORT, &pins);
  if (e != ESP_OK) {
    Serial.printf("I2S pin set failed: %d\n", (int)e);
    return;
  }
  e = i2s_set_clk(I2S_PORT, SAMPLE_RATE, I2S_BITS_PER_SAMPLE_16BIT, I2S_CHANNEL_STEREO);
  if (e != ESP_OK) {
    Serial.printf("I2S clk set failed: %d\n", (int)e);
  }
}

void speakerTestTone(float freqHz, uint32_t durationMs, int16_t amp = 8000) {
  const uint32_t samples = (SAMPLE_RATE * durationMs) / 1000;
  const float w = 2.0f * 3.14159265f * freqHz / (float)SAMPLE_RATE;
  size_t written = 0;

  for (uint32_t n = 0; n < samples; n++) {
    int16_t s = (int16_t)(sin(w * n) * amp);
    int16_t stereo[2] = {s, s};
    i2s_write(I2S_PORT, stereo, sizeof(stereo), &written, portMAX_DELAY);
  }

  int16_t silence[2] = {0, 0};
  for (int i = 0; i < 200; i++) {
    i2s_write(I2S_PORT, silence, sizeof(silence), &written, portMAX_DELAY);
  }
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("Speaker test start");
  Serial.printf("BCLK=%d LRC=%d DOUT=%d\n", SPK_BCLK, SPK_LRC, SPK_DOUT);
  speakerTestSetupI2S();
  Serial.println("Type: test");
}

void loop() {
  if (Serial.available()) {
    String cmd = Serial.readStringUntil('\n');
    cmd.trim();
    cmd.toLowerCase();
    if (cmd == "test") {
      Serial.println("Playing test tones...");
      speakerTestTone(440.0f, 350);
      delay(120);
      speakerTestTone(880.0f, 350);
      delay(120);
      speakerTestTone(1200.0f, 350);
      Serial.println("Done");
    }
  }
}
