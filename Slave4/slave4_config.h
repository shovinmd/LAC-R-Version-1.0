#pragma once

// Slave-4 ESP32 GPIO configuration
static const int PIN_GPS_RX = 16;
static const int PIN_GPS_TX = 17;

static const int PIN_VL53_SDA = 21;
static const int PIN_VL53_SCL = 22;

static const int PIN_DHT_DATA = 4;

static const int PIN_HEART_SENSOR = 34;   // ADC input
static const int PIN_HEART_CTRL = 19;     // Heart sensor power/control

static const int PIN_UNO_RX = 27;
static const int PIN_UNO_TX = 26;
static const int PIN_STATUS_LED = 2;  // Change if your board uses a different LED pin
static const bool STATUS_LED_ACTIVE_LOW = false;

static const uint32_t SERIAL_BAUD_MONITOR = 115200;
static const uint32_t SERIAL_BAUD_GPS = 9600;
static const uint32_t SERIAL_BAUD_UNO = 9600;

static const uint8_t VL53_I2C_ADDR = 0x29;

// Heart monitoring tuning
static const int HEART_ADC_THRESHOLD = 1800;
static const int HEART_BPM_MIN = 40;
static const int HEART_BPM_MAX = 140;

// Periodic reporting
static const uint32_t STATUS_REPORT_INTERVAL_MS = 2000;
static const uint32_t PERIODIC_TEMP_GPS_INTERVAL_MS = 2000;
static const uint32_t HEART_SAMPLE_INTERVAL_MS = 25;
static const uint32_t DHT_READ_MIN_INTERVAL_MS = 2000;
static const uint32_t VL53_READ_INTERVAL_MS = 120;
static const uint32_t STATUS_LED_BREATH_PERIOD_MS = 2200;
static const uint32_t STATUS_LED_FAST_BLINK_MS = 140;

// Local time offset from UTC (India/Kolkata = +05:30)
static const int GPS_TIME_OFFSET_MINUTES = 330;

// WiFi AP for live dashboard
static constexpr const char* SLAVE4_AP_SSID = "LACR-Slave4";
static constexpr const char* SLAVE4_AP_PASS = "12345678";
static constexpr const char* SLAVE4_STA_SSID = "LAC-R";
static constexpr const char* SLAVE4_STA_PASS = "YOUR_WIFI_PASSWORD";

// Remote controller MAC that sends MOVE commands to Slave4 in MANUAL mode.
// Slave4 own controller MAC: 10:20:BA:AA:F4:C0
static const uint8_t SLAVE4_REMOTE_CTRL_MAC[6] = {0x10, 0x20, 0xBA, 0xAA, 0xF4, 0xC0};
