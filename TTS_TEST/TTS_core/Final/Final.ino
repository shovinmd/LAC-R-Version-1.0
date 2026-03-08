#include <WiFi.h>
#include <driver/i2s.h>

#define WIFI_SSID "YOUR_WIFI_SSID"
#define WIFI_PASS "YOUR_WIFI_PASSWORD"

#define HOST "10.246.60.167"
#define PORT 6000
#define PATH "/tts"

#define I2S_BCLK 27
#define I2S_LRC  26
#define I2S_DOUT 25

#define SAMPLE_RATE 22050
#define BUFFER_SIZE 4096

// ================= I2S SETUP =================
void setupI2S() {

  i2s_config_t config = {
    .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX),
    .sample_rate = SAMPLE_RATE,
    .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
    .channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT,
    .communication_format = I2S_COMM_FORMAT_STAND_I2S,
    .intr_alloc_flags = 0,
    .dma_buf_count = 16,
    .dma_buf_len = 1024,
    .use_apll = true,
    .tx_desc_auto_clear = true,
    .fixed_mclk = 0
  };

  i2s_pin_config_t pins = {
    .bck_io_num = I2S_BCLK,
    .ws_io_num = I2S_LRC,
    .data_out_num = I2S_DOUT,
    .data_in_num = I2S_PIN_NO_CHANGE
  };

  i2s_driver_install(I2S_NUM_0, &config, 0, NULL);
  i2s_set_pin(I2S_NUM_0, &pins);

  Serial.println("✅ I2S Ready");
}

// ================= SPEAK FUNCTION =================
void speak(String text) {

  WiFiClient client;

  Serial.println("Connecting to server...");

  if (!client.connect(HOST, PORT)) {
    Serial.println("❌ Connection failed");
    return;
  }

  client.println("POST " + String(PATH) + " HTTP/1.1");
  client.println("Host: " + String(HOST));
  client.println("Content-Type: text/plain");
  client.println("Content-Length: " + String(text.length()));
  client.println("Connection: close");
  client.println();
  client.print(text);

  while (!client.available()) delay(5);

  // Skip HTTP headers
  while (client.readStringUntil('\n') != "\r");

  uint8_t buffer[BUFFER_SIZE];

  while (client.connected()) {

    int len = client.readBytes(buffer, BUFFER_SIZE);

    if (len > 0) {

      int16_t *mono = (int16_t*)buffer;
      int samples = len / 2;

      static int16_t stereo_buffer[BUFFER_SIZE];

      for (int i = 0; i < samples; i++) {
        stereo_buffer[2*i]     = mono[i];
        stereo_buffer[2*i + 1] = mono[i];
      }

      size_t written;
      i2s_write(I2S_NUM_0,
                stereo_buffer,
                samples * 4,
                &written,
                portMAX_DELAY);
    }
  }

  // 🔥 Flush small silence to remove pop
  int16_t silence[512] = {0};
  size_t written;
  i2s_write(I2S_NUM_0, silence, sizeof(silence), &written, portMAX_DELAY);
  delay(10);

  client.stop();
  Serial.println("Speech complete.");
}

// ================= SETUP =================
void setup() {

  Serial.begin(115200);
  delay(1000);

  WiFi.begin(WIFI_SSID, WIFI_PASS);

  while (WiFi.status() != WL_CONNECTED) {
    delay(300);
    Serial.print(".");
  }

  Serial.println();
  Serial.println("✅ WiFi Connected");
  Serial.println("Ready. Type text:");
  setupI2S();
}

// ================= LOOP =================
void loop() {

  if (Serial.available()) {
    String text = Serial.readStringUntil('\n');
    text.trim();

    if (text.length() > 0) {
      speak(text);
    }
  }
}