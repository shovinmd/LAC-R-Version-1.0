#include <Arduino.h>

#define BUZZER_PIN D8

void beep(uint16_t onMs, uint16_t offMs) {
  digitalWrite(BUZZER_PIN, HIGH);
  delay(onMs);
  digitalWrite(BUZZER_PIN, LOW);
  delay(offMs);
}

void setup() {
  Serial.begin(115200);
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);
  Serial.println("Buzzer only test started");
}

void loop() {
  // 3 short beeps
  beep(80, 120);
  beep(80, 120);
  beep(80, 400);

  // 1 long beep
  beep(300, 900);
}
