#include <Arduino.h>

// Touch pins (active LOW modules)
#define TOUCH_UP_PIN     D0
#define TOUCH_DOWN_PIN   D6
#define TOUCH_SELECT_PIN D4

bool readPressed(uint8_t pin) {
  static unsigned long lastPressMsUp = 0;
  static unsigned long lastPressMsDown = 0;
  static unsigned long lastPressMsSel = 0;

  unsigned long* stamp = nullptr;
  if (pin == TOUCH_UP_PIN) stamp = &lastPressMsUp;
  else if (pin == TOUCH_DOWN_PIN) stamp = &lastPressMsDown;
  else stamp = &lastPressMsSel;

  if (digitalRead(pin) == LOW) {
    unsigned long now = millis();
    if (now - *stamp > 180) {
      *stamp = now;
      return true;
    }
  }
  return false;
}

void setup() {
  Serial.begin(115200);
  delay(200);

  pinMode(TOUCH_UP_PIN, INPUT_PULLUP);
  pinMode(TOUCH_DOWN_PIN, INPUT_PULLUP);
  pinMode(TOUCH_SELECT_PIN, INPUT_PULLUP);
  Serial.println("Touch-only test ready");
}

void loop() {
  if (readPressed(TOUCH_UP_PIN)) {
    Serial.println("TOUCH: UP");
  }

  if (readPressed(TOUCH_DOWN_PIN)) {
    Serial.println("TOUCH: DOWN");
  }

  if (readPressed(TOUCH_SELECT_PIN)) {
    Serial.println("TOUCH: SELECT");
  }
}
