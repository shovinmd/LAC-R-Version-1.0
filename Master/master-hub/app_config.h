#include <esp32cam.h>

#include <esp32cam.h>

#pragma once

#include <Arduino.h>

// UART1 - SIM800
constexpr int PIN_SIM800_RX = 16;
constexpr int PIN_SIM800_TX = 17;
constexpr int PIN_SIM800_RING = 27;

// UART2 - VC-02
constexpr int PIN_VC02_RX = 25;
constexpr int PIN_VC02_TX = 26;

// RGB LED
constexpr int PIN_LED_R = 14;
constexpr int PIN_LED_G = -1; // disabled to avoid GPIO12 boot-strap issues
constexpr int PIN_LED_B = 13;

// Flash LED + RFID indicator LEDs
constexpr int PIN_STATUS_LED = 32;
constexpr int PIN_FLASH_LED_2 = 33;
constexpr int PIN_IND_LED_1 = 21;
constexpr int PIN_IND_LED_2 = 22;
constexpr int PIN_IND_LED_3 = 2;
constexpr int PIN_IND_LED_4 = 15;

// RFID MFRC522 (VSPI)
constexpr int PIN_RFID_SS = 5;
constexpr int PIN_RFID_SCK = 18;
constexpr int PIN_RFID_MISO = 19;
constexpr int PIN_RFID_MOSI = 23;
constexpr int PIN_RFID_RST = 4;

// WiFi / ESP-NOW
constexpr const char* WIFI_STA_SSID = "LAC-R";
constexpr const char* WIFI_STA_PASS = "YOUR_WIFI_PASSWORD";
constexpr const char* WIFI_AP_SSID = "LACR_MASTER";
constexpr const char* WIFI_AP_PASS = "12345678";
constexpr uint8_t WIFI_CHANNEL = 1;
constexpr uint8_t SLAVE1_STT_MAC[6] = {0x10, 0x06, 0x1C, 0x82, 0x58, 0x24};
constexpr uint8_t SLAVE4_MAC[6] = {0xC4, 0xD8, 0xD5, 0xBE, 0x00, 0xF4};
constexpr uint8_t AUTOMATION_SLAVE_MAC[6] = {0xE4, 0x65, 0xB8, 0xE7, 0x1D, 0xB4};

// Vision relay target (STT/Gemini/TTS slave)
constexpr const char* VISION_SLAVE_HOST = "10.246.60.48";
constexpr uint16_t VISION_SLAVE_PORT = 5001;

// OTA (Master)
constexpr const char* OTA_HOSTNAME = "LACR-Master";
constexpr uint16_t OTA_PORT = 3232;
constexpr const char* OTA_PASSWORD = "1219";

// mDNS hostnames (without .local)
constexpr const char* MASTER_MDNS_HOST = "lac-master";
constexpr const char* CAM_MDNS_HOST = "lac-cam";
constexpr const char* SLAVE1_MDNS_HOST = "lac-slave1";
constexpr const char* SLAVE2_MDNS_HOST = "lac-slave2";
constexpr const char* SLAVE3_MDNS_HOST = "lac-slave3";
constexpr const char* SLAVE4_MDNS_HOST = "lac-slave4";
constexpr const char* AUTO_SLAVE_MDNS_HOST = "lac-auto";
