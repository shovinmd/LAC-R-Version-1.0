#pragma once

#include <Arduino.h>

enum IOPattern : uint8_t {
  IO_PATTERN_BOOT = 0,
  IO_PATTERN_IDLE = 1,
  IO_PATTERN_WIFI_ONLINE = 2,
  IO_PATTERN_RING_ALERT = 3
};

void ioInit();
void ioSetRgb(uint8_t r, uint8_t g, uint8_t b);
void ioRfidBlueBlink(uint32_t ms);
void ioRfidNotifyValid();
void ioRfidNotifyDenied();
void ioFlashSet(bool on);
void ioFlashBreathFor(uint32_t ms);
void ioSetPattern(IOPattern pattern);
void ioSignalEvent(uint16_t ms);
void ioUpdate();
