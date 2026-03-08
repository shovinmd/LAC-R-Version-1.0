#pragma once

#include <Arduino.h>
#include <HardwareSerial.h>
#include <MFRC522.h>

#include "app_config.h"

extern HardwareSerial sim800;
extern HardwareSerial vcSerial;
extern MFRC522 rfid;
extern uint8_t BROADCAST_MAC[6];
extern String g_lastEventText;
extern String g_lastRfidUid;
extern uint8_t g_lastVcCmd;
extern String g_lastVcName;
extern bool g_ringActive;
extern bool g_uartReady;
extern bool g_unoReady;
extern uint32_t g_eventCounter;
extern unsigned long g_lastEventMs;
extern unsigned long g_uartLastRxMs;
extern unsigned long g_unoLastReadyMs;
extern String g_activeMode;
extern String g_camIp;
extern unsigned long g_camLastSeenMs;
extern String g_slave1Ip;
extern unsigned long g_slave1LastSeenMs;
extern String g_slave2Ip;
extern unsigned long g_slave2LastSeenMs;
extern String g_slave3Ip;
extern unsigned long g_slave3LastSeenMs;
extern String g_slave4Ip;
extern unsigned long g_slave4LastSeenMs;

void publishNow(uint8_t type, uint8_t code, const String& text);
void publishTo(const uint8_t* peerMac, uint8_t type, uint8_t code, const String& text);
void logEvent(const String& eventText);
void setActiveMode(const String& modeText);
