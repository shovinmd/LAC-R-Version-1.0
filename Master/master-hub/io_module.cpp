#include "io_module.h"

#include <esp_arduino_version.h>

#include "app_config.h"

namespace {
#if ESP_ARDUINO_VERSION_MAJOR < 3
constexpr uint8_t CH_R = 0;
constexpr uint8_t CH_G = 1;
constexpr uint8_t CH_B = 2;
constexpr uint8_t CH_IND_1 = 3;
constexpr uint8_t CH_IND_2 = 4;
constexpr uint8_t CH_IND_3 = 5;
constexpr uint8_t CH_IND_4 = 6;
constexpr uint8_t CH_FLASH_1 = 7;
constexpr uint8_t CH_FLASH_2 = 8;
#endif
unsigned long eventPulseOffMs = 0;
unsigned long breathTickMs = 0;
uint16_t breathPhase = 0;   // 0..511 triangle phase
int16_t breathDelta = 4;    // phase step per tick
bool breathFast = true;
bool flashEnabled = false;
unsigned long flashForceUntilMs = 0;
unsigned long flashTickMs = 0;
uint16_t flashPhase = 0;    // 0..511 triangle phase
unsigned long ringBlinkTickMs = 0;
bool ringBlinkOn = false;
unsigned long rgbBlueBlinkUntilMs = 0;
unsigned long rgbBlueBlinkTickMs = 0;
bool rgbBlueBlinkOn = false;
IOPattern activePattern = IO_PATTERN_BOOT;
bool rfidAccessGranted = false;
unsigned long rfidUnlockTimeMs = 0;
unsigned long rfidLastValidMs = 0;
unsigned long rfidDeniedBlinkUntilMs = 0;
unsigned long rfidBlinkTickMs = 0;
bool rfidBlinkOn = false;
unsigned long rfidBreathTickMs = 0;
uint16_t rfidBreathPhase = 0;
constexpr unsigned long RFID_SUCCESS_BLINK_MS = 3000UL;
constexpr unsigned long RFID_VALID_WINDOW_MS = 60000UL;
constexpr unsigned long RFID_FAST_BLINK_STEP_MS = 120UL;
constexpr unsigned long RFID_BREATH_STEP_MS = 12UL;

void writeIndicator(bool l1, bool l2, bool l3, bool l4) {
  digitalWrite(PIN_IND_LED_1, l1 ? HIGH : LOW);
  digitalWrite(PIN_IND_LED_2, l2 ? HIGH : LOW);
  digitalWrite(PIN_IND_LED_3, l3 ? HIGH : LOW);
  digitalWrite(PIN_IND_LED_4, l4 ? HIGH : LOW);
}

void writeIndicatorPwm(uint8_t v1, uint8_t v2, uint8_t v3, uint8_t v4) {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcWrite(PIN_IND_LED_1, v1);
  ledcWrite(PIN_IND_LED_2, v2);
  ledcWrite(PIN_IND_LED_3, v3);
  ledcWrite(PIN_IND_LED_4, v4);
#else
  ledcWrite(CH_IND_1, v1);
  ledcWrite(CH_IND_2, v2);
  ledcWrite(CH_IND_3, v3);
  ledcWrite(CH_IND_4, v4);
#endif
}

void writeFlashPwm(uint8_t level) {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcWrite(PIN_STATUS_LED, level);
  ledcWrite(PIN_FLASH_LED_2, level);
#else
  ledcWrite(CH_FLASH_1, level);
  ledcWrite(CH_FLASH_2, level);
#endif
}

bool flashShouldBreathe() {
  // Keep a visible baseline on flash LEDs for all normal patterns.
  // Ring alert is overridden later with fast blink.
  const bool patternBreath =
      (activePattern == IO_PATTERN_BOOT) ||
      (activePattern == IO_PATTERN_IDLE) ||
      (activePattern == IO_PATTERN_WIFI_ONLINE) ||
      (activePattern == IO_PATTERN_RING_ALERT);
  if (patternBreath) {
    return true;
  }
  if (flashEnabled) {
    return true;
  }
  if (flashForceUntilMs == 0) {
    return false;
  }
  return static_cast<long>(flashForceUntilMs - millis()) > 0;
}

void updateFlashBreathing() {
  const unsigned long now = millis();
  if (!flashShouldBreathe()) {
    writeFlashPwm(0);
    return;
  }

  const unsigned long stepMs = 10; // smooth, steady breathing
  if (flashTickMs != 0 && now - flashTickMs < stepMs) {
    return;
  }
  flashTickMs = now;

  flashPhase = static_cast<uint16_t>((flashPhase + 3) & 0x1FF); // 0..511 loop

  const uint16_t tri = (flashPhase <= 255) ? flashPhase : (511 - flashPhase);
  const uint16_t eased = (tri * tri + 255) / 255; // quadratic ease-in/out
  const uint8_t level = static_cast<uint8_t>(10 + ((eased * 220) / 255));
  writeFlashPwm(level);
}

void updateBreathingPattern() {
  const unsigned long now = millis();
  const bool ringMode = (activePattern == IO_PATTERN_RING_ALERT);
  const unsigned long stepMs = ringMode ? 4 : 8;
  if (breathTickMs != 0 && now - breathTickMs < stepMs) {
    return;
  }
  breathTickMs = now;

  const uint16_t step = ringMode ? 7 : 4;
  breathPhase = static_cast<uint16_t>((breathPhase + step) & 0x1FF); // 0..511 loop

  // Triangle wave -> eased curve for smoother breathing.
  const uint16_t tri = (breathPhase <= 255) ? breathPhase : (511 - breathPhase);
  const uint16_t eased = (tri * tri + 255) / 255;
  const uint8_t level = static_cast<uint8_t>(6 + ((eased * 210) / 255));
  writeIndicatorPwm(level, level, level, level);
}

void updateRingBlinkPattern() {
  const unsigned long now = millis();
  constexpr unsigned long RING_BLINK_STEP_MS = 120UL;
  if (ringBlinkTickMs == 0 || now - ringBlinkTickMs >= RING_BLINK_STEP_MS) {
    ringBlinkTickMs = now;
    ringBlinkOn = !ringBlinkOn;
  }
  const uint8_t level = ringBlinkOn ? 255 : 0;
  writeIndicatorPwm(level, level, level, level);
  writeFlashPwm(level);
}

bool updateRfidLedPattern() {
  const unsigned long now = millis();

  if (rfidAccessGranted && (now - rfidLastValidMs > RFID_VALID_WINDOW_MS)) {
    rfidAccessGranted = false;
    rfidUnlockTimeMs = 0;
  }

  const bool deniedActive = (!rfidAccessGranted) && (rfidDeniedBlinkUntilMs != 0) &&
                            (static_cast<long>(rfidDeniedBlinkUntilMs - now) > 0);
  if (!rfidAccessGranted && !deniedActive) {
    if (rfidDeniedBlinkUntilMs != 0 && static_cast<long>(rfidDeniedBlinkUntilMs - now) <= 0) {
      rfidDeniedBlinkUntilMs = 0;
      rfidBlinkOn = false;
      rfidBlinkTickMs = 0;
    }
    return false;
  }

  auto writeAll = [](uint8_t level) {
    writeIndicatorPwm(level, level, level, level);
    writeFlashPwm(level);
  };

  if (deniedActive) {
    if (rfidBlinkTickMs == 0 || now - rfidBlinkTickMs >= RFID_FAST_BLINK_STEP_MS) {
      rfidBlinkTickMs = now;
      rfidBlinkOn = !rfidBlinkOn;
    }
    writeAll(rfidBlinkOn ? 255 : 0);
    return true;
  }

  const unsigned long elapsed = now - rfidUnlockTimeMs;
  if (elapsed < RFID_SUCCESS_BLINK_MS) {
    if (rfidBlinkTickMs == 0 || now - rfidBlinkTickMs >= RFID_FAST_BLINK_STEP_MS) {
      rfidBlinkTickMs = now;
      rfidBlinkOn = !rfidBlinkOn;
    }
    writeAll(rfidBlinkOn ? 255 : 0);
    return true;
  }

  // After RFID success blink window, fall back to the current system breathing
  // pattern (WiFi/idle/ring) instead of overriding it with a separate RFID breath.
  return false;
}
}

void ioInit() {
  pinMode(PIN_STATUS_LED, OUTPUT);
  pinMode(PIN_FLASH_LED_2, OUTPUT);
  pinMode(PIN_IND_LED_1, OUTPUT);
  pinMode(PIN_IND_LED_2, OUTPUT);
  pinMode(PIN_IND_LED_3, OUTPUT);
  pinMode(PIN_IND_LED_4, OUTPUT);

  digitalWrite(PIN_STATUS_LED, LOW);
  digitalWrite(PIN_FLASH_LED_2, LOW);
  writeIndicator(false, false, false, false);

#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcAttach(PIN_LED_R, 5000, 8);
  if (PIN_LED_G >= 0) {
    ledcAttach(PIN_LED_G, 5000, 8);
  }
  ledcAttach(PIN_LED_B, 5000, 8);
  ledcAttach(PIN_STATUS_LED, 1000, 8);
  ledcAttach(PIN_FLASH_LED_2, 1000, 8);
  ledcAttach(PIN_IND_LED_1, 1200, 8);
  ledcAttach(PIN_IND_LED_2, 1200, 8);
  ledcAttach(PIN_IND_LED_3, 1200, 8);
  ledcAttach(PIN_IND_LED_4, 1200, 8);
#else
  ledcSetup(CH_R, 5000, 8);
  ledcSetup(CH_G, 5000, 8);
  ledcSetup(CH_B, 5000, 8);
  ledcSetup(CH_IND_1, 1200, 8);
  ledcSetup(CH_IND_2, 1200, 8);
  ledcSetup(CH_IND_3, 1200, 8);
  ledcSetup(CH_IND_4, 1200, 8);
  ledcSetup(CH_FLASH_1, 1000, 8);
  ledcSetup(CH_FLASH_2, 1000, 8);
  ledcAttachPin(PIN_LED_R, CH_R);
  if (PIN_LED_G >= 0) {
    ledcAttachPin(PIN_LED_G, CH_G);
  }
  ledcAttachPin(PIN_LED_B, CH_B);
  ledcAttachPin(PIN_STATUS_LED, CH_FLASH_1);
  ledcAttachPin(PIN_FLASH_LED_2, CH_FLASH_2);
  ledcAttachPin(PIN_IND_LED_1, CH_IND_1);
  ledcAttachPin(PIN_IND_LED_2, CH_IND_2);
  ledcAttachPin(PIN_IND_LED_3, CH_IND_3);
  ledcAttachPin(PIN_IND_LED_4, CH_IND_4);
#endif
  ioSetRgb(0, 0, 0);
  ioFlashSet(false);
  ioSetPattern(IO_PATTERN_BOOT);
}

void ioSetRgb(uint8_t r, uint8_t g, uint8_t b) {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcWrite(PIN_LED_R, r);
  if (PIN_LED_G >= 0) {
    ledcWrite(PIN_LED_G, g);
  }
  ledcWrite(PIN_LED_B, b);
#else
  ledcWrite(CH_R, r);
  if (PIN_LED_G >= 0) {
    ledcWrite(CH_G, g);
  }
  ledcWrite(CH_B, b);
#endif
}

void ioRfidBlueBlink(uint32_t ms) {
  if (ms == 0) {
    return;
  }
  rgbBlueBlinkUntilMs = millis() + ms;
  rgbBlueBlinkTickMs = 0;
  rgbBlueBlinkOn = false;
  ioSetRgb(0, 0, 0);
}

void ioRfidNotifyValid() {
  const unsigned long now = millis();
  if (!rfidAccessGranted) {
    rfidUnlockTimeMs = now;
    rfidBreathPhase = 0;
    rfidBreathTickMs = 0;
  }
  rfidAccessGranted = true;
  rfidLastValidMs = now;
  rfidDeniedBlinkUntilMs = 0;
  rfidBlinkTickMs = 0;
  rfidBlinkOn = false;
}

void ioRfidNotifyDenied() {
  if (rfidAccessGranted) return;
  const unsigned long now = millis();
  rfidDeniedBlinkUntilMs = now + 1200UL;
  rfidBlinkTickMs = 0;
  rfidBlinkOn = false;
}

void ioFlashSet(bool on) {
  flashEnabled = on;
  if (!flashShouldBreathe()) {
    writeFlashPwm(0);
  }
}

void ioFlashBreathFor(uint32_t ms) {
  if (ms == 0) {
    return;
  }
  flashForceUntilMs = millis() + ms;
  flashTickMs = 0;
}

void ioSetPattern(IOPattern pattern) {
  if (activePattern == pattern) {
    return;
  }

  activePattern = pattern;
  breathTickMs = 0;
  breathPhase = 0;
  breathDelta = 6;
  breathFast = true;
  ringBlinkTickMs = 0;
  ringBlinkOn = false;
}

void ioSignalEvent(uint16_t ms) {
  writeIndicatorPwm(255, 255, 255, 255);
  eventPulseOffMs = millis() + ms;
}

void ioUpdate() {
  if (rgbBlueBlinkUntilMs != 0) {
    const unsigned long now = millis();
    if (static_cast<long>(rgbBlueBlinkUntilMs - now) > 0) {
      if (rgbBlueBlinkTickMs == 0 || now - rgbBlueBlinkTickMs >= 180) {
        rgbBlueBlinkTickMs = now;
        rgbBlueBlinkOn = !rgbBlueBlinkOn;
        ioSetRgb(0, 0, rgbBlueBlinkOn ? 180 : 0);
      }
    } else {
      rgbBlueBlinkUntilMs = 0;
      rgbBlueBlinkTickMs = 0;
      rgbBlueBlinkOn = false;
      ioSetRgb(0, 0, 0);
    }
  }

  updateFlashBreathing();

  if (eventPulseOffMs != 0) {
    if (millis() < eventPulseOffMs) {
      return;
    }
    eventPulseOffMs = 0;
  }

  if (updateRfidLedPattern()) {
    return;
  }

  if (activePattern == IO_PATTERN_RING_ALERT) {
    updateRingBlinkPattern();
    return;
  }

  switch (activePattern) {
    case IO_PATTERN_BOOT:
      updateBreathingPattern();
      break;
    case IO_PATTERN_IDLE:
      updateBreathingPattern();
      break;
    case IO_PATTERN_WIFI_ONLINE:
      updateBreathingPattern();
      break;
    default:
      // Safe fallback: never go dark unexpectedly.
      updateBreathingPattern();
      break;
  }
}
