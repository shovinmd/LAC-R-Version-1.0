#include <AFMotor.h>
#include <Servo.h>

/* ================= DEBUG ================= */
#define DEBUG 1
#if DEBUG
  #define LOG(x) Serial.println(x)
#else
  #define LOG(x)
#endif

/* ================= PINS ================= */

// Line sensors (front)
#define LINE_L A0
#define LINE_R A1

// Rear IR safety
#define IR_BL A2
#define IR_BR A3

// Ultrasonic (AUTO)
#define US1_TRIG A4
#define US1_ECHO A5

// Ultrasonic (MANUAL safety)
#define US2_TRIG 8
#define US2_ECHO 10

// Servo
#define SERVO_PIN 9

/* ================= MOTORS ================= */
// Wiring map (as requested):
// Right side  -> M1, M2
// Left side   -> M3, M4
AF_DCMotor mR1(1);
AF_DCMotor mR2(2);
AF_DCMotor mL1(3);
AF_DCMotor mL2(4);

/* ================= GLOBALS ================= */

Servo scanServo;
int servoPosDeg = 90;
String manualCmd = "MOVE:S";
bool espReadyLogged = false;
bool manualMoveActive = false;
unsigned long manualCmdMs = 0;

enum Mode { MODE_LINE, MODE_AUTO, MODE_MANUAL };
Mode currentMode = MODE_AUTO;
boolean goesForward = false;

const char* modeName(Mode m) {
  switch (m) {
    case MODE_LINE: return "LINE";
    case MODE_MANUAL: return "MANUAL";
    default: return "AUTO";
  }
}

void setModeLocked(Mode m, const char* ackText) {
  currentMode = m;                 // sticky: stays until next explicit MODE command
  manualMoveActive = false;
  manualCmd = "MOVE:S";
  goesForward = false;             // force AUTO mode to restart motor drive logic cleanly
  stopMotors();
  Serial.println(ackText);
  Serial.print("MODE_LOCKED:");
  Serial.println(modeName(currentMode));
}

const int SAFE_DIST_CM = 25;
const int SERVO_CENTER_DEG = 90;
const int SERVO_RIGHT_DEG = 60;
const int SERVO_LEFT_DEG = 120;
const uint8_t SERVO_STEP_DEG = 2;
const uint16_t SERVO_STEP_DELAY_MS = 20;
const uint16_t SERVO_SETTLE_MS = 120;
const uint16_t AUTO_TURN_MS = 220;
const bool ENABLE_REAR_IR_SAFETY = true;
const bool ENABLE_US1_SAFETY_IN_AUTO = false;
const bool ENABLE_US2_SAFETY_IN_MANUAL = false;
const int LINE_FWD_SPEED  = 150;
const int LINE_TURN_SPEED = 200;

#define MAX_DISTANCE 200
#define MAX_SPEED 255 // tuned max motor speed
#define MAX_SPEED_OFFSET 20

const int PIVOT_SPEED = MAX_SPEED;
const unsigned long AUTO_MANUAL_HOLD_MS = 450;

int distance = 100;

unsigned long lastSensorLogMs = 0;
const unsigned long SENSOR_LOG_INTERVAL_MS = 200;

/* ================= SETUP ================= */

void setup() {
  Serial.begin(9600);
  Serial.setTimeout(20);
  LOG("BOOT: AUTO");
  Serial.println("READY:UNO");

  pinMode(LINE_L, INPUT);
  pinMode(LINE_R, INPUT);

  pinMode(IR_BL, INPUT);
  pinMode(IR_BR, INPUT);

  pinMode(US1_TRIG, OUTPUT);
  pinMode(US1_ECHO, INPUT);
  pinMode(US2_TRIG, OUTPUT);
  pinMode(US2_ECHO, INPUT);

  scanServo.attach(SERVO_PIN);
  scanServo.write(SERVO_CENTER_DEG);
  servoPosDeg = SERVO_CENTER_DEG;
  delay(2000);
  distance = readPing();
  delay(20);
  distance = readPing();
  delay(20);
  distance = readPing();
  delay(20);
  distance = readPing();
  delay(20);

  stopMotors();
}

/* ================= LOOP ================= */

void loop() {
  readESP32();
  logSensors();

  if (currentMode == MODE_LINE) lineFollowMode();
  else if (currentMode == MODE_AUTO) autoObstacleMode();
  else manualOnlyMode();
}

/* ================= ESP32 ================= */

void readESP32() {
  if (!Serial.available()) return;

  if (!espReadyLogged) {
    Serial.println("READY:ESP");
    espReadyLogged = true;
  }

  String cmd = Serial.readStringUntil('\n');
  cmd.trim();
  cmd.toUpperCase();
  if (cmd.length() == 0) return;

  if (cmd == "MODE:LINE" || cmd == "LINE" || cmd == "MODE LINE" || cmd == "LINEMODE" || cmd == "LINE MODE") {
    setModeLocked(MODE_LINE, "ACK:MODE:LINE");
    return;
  }

  if (cmd == "PING") {
    Serial.println("ACK:PONG");
    return;
  }

  if (cmd == "MODE:AUTO" || cmd == "AUTO" || cmd == "MODE AUTO" || cmd == "AUTOMODE" || cmd == "AUTO MODE") {
    setModeLocked(MODE_AUTO, "ACK:MODE:AUTO");
    return;
  }

  if (cmd == "MODE:MANUAL" || cmd == "MANUAL" || cmd == "MANUL" || cmd == "MODE MANUAL" || cmd == "MANUALMODE" || cmd == "MANUAL MODE") {
    setModeLocked(MODE_MANUAL, "ACK:MODE:MANUAL");
    return;
  }

  // Non-UNO feature modes are handled in Slave4 only.
  if (cmd == "MODE:HEALTH" || cmd == "HEALTH" ||
      cmd == "MODE:LOCATION" || cmd == "LOCATION" ||
      cmd == "MODE:GESTURE" || cmd == "GESTURE" ||
      cmd == "EMERGENCY" || cmd == "SENSOR:TEMP" ||
      cmd == "CHECK:TEMP" || cmd == "GPS:SEND_LOCATION") {
    Serial.println("ACK:IGNORED");
    return;
  }

  // Accept both "MOVE:F" and direct words like "FORWARD", "BACK", etc.
  String token = cmd;
  if (token.startsWith("MOVE:")) token = token.substring(5);
  if (token.startsWith("GESTURE:")) token = token.substring(8);
  if (token.startsWith("DIR:")) token = token.substring(4);
  if (token.startsWith("CMD:")) token = token.substring(4);
  token.trim();

  if (token == "F" || token == "FORWARD" || token == "FWD") {
    manualCmd = "MOVE:F";
  } else if (token == "B" || token == "BACK" || token == "BACKWARD" || token == "REV") {
    manualCmd = "MOVE:B";
  } else if (token == "L" || token == "LEFT") {
    manualCmd = "MOVE:L";
  } else if (token == "R" || token == "RIGHT") {
    manualCmd = "MOVE:R";
  } else if (token == "S" || token == "STOP" || token == "BRAKE") {
    manualCmd = "MOVE:S";
  } else {
    return;
  }

  manualMoveActive = true;
  manualCmdMs = millis();
  Serial.print("ACK:");
  Serial.println(manualCmd);
}

bool isManualMoveCmd() {
  return manualMoveActive && manualCmd.startsWith("MOVE:");
}

void logSensors() {
  unsigned long now = millis();
  if (now - lastSensorLogMs < SENSOR_LOG_INTERVAL_MS) return;
  lastSensorLogMs = now;

  Serial.print("LINE:");
  Serial.print(digitalRead(LINE_L)); Serial.print(",");
  Serial.print(digitalRead(LINE_R)); Serial.print(" ");

  Serial.print("REAR_IR:");
  Serial.print(analogRead(IR_BL)); Serial.print(",");
  Serial.print(analogRead(IR_BR)); Serial.print(" ");

  Serial.print("US1:");
  Serial.print(readUS1()); Serial.print(" ");

  Serial.print("US2:");
  Serial.println(readUS2());  // sent to Slave4 over UART
}

/* ================= LINE FOLLOW MODE ================= */

void lineFollowMode() {
  int left  = digitalRead(LINE_L);
  int right = digitalRead(LINE_R);

  if (left == 0 && right == 0) {
    setAllSpeed(LINE_FWD_SPEED);
    forward();
  } else if (left == 0 && right == 1) {
    setAllSpeed(LINE_TURN_SPEED);
    turnLeft();
  } else if (left == 1 && right == 0) {
    setAllSpeed(LINE_TURN_SPEED);
    turnRight();
  } else {
    stopMotors();
  }
}

/* ================= AUTO OBSTACLE MODE ================= */

void autoObstacleMode() {
  // rear IR safety (AUTO)
  if (ENABLE_REAR_IR_SAFETY && (analogRead(IR_BL) < 500 || analogRead(IR_BR) < 500)) {
    stopMotors();
    return;
  }

  // manual override (stay in AUTO)
  if (isManualMoveCmd()) {
    if (millis() - manualCmdMs > AUTO_MANUAL_HOLD_MS) {
      manualMoveActive = false;
      manualCmd = "MOVE:S";
      stopMotors();
      return;
    }

    long us1 = readUS1();
    if (ENABLE_US1_SAFETY_IN_AUTO && us1 < SAFE_DIST_CM) {
      stopMotors();
      return;
    }

    executeManualMove();
    if (manualCmd == "MOVE:S") {
      manualMoveActive = false;
    }
    return;
  }

  int distanceR = 0;
  int distanceL = 0;
  delay(10);

  if (distance <= SAFE_DIST_CM) {
    moveStop();
    delay(20);
    moveBackward();
    delay(90);
    moveStop();
    delay(20);
    distanceR = lookRight();
    delay(20);
    distanceL = lookLeft();
    delay(20);

    if (distanceR >= distanceL) {
      turnRight();
      delay(AUTO_TURN_MS);
      moveStop();
    } else {
      turnLeft();
      delay(AUTO_TURN_MS);
      moveStop();
    }
  } else {
    moveForward();
  }

  distance = readPing();
}

void sweepServoTo(int targetDeg) {
  targetDeg = constrain(targetDeg, 0, 180);
  if (servoPosDeg == targetDeg) {
    delay(SERVO_SETTLE_MS);
    return;
  }
  const int step = (targetDeg > servoPosDeg) ? SERVO_STEP_DEG : -SERVO_STEP_DEG;
  while (servoPosDeg != targetDeg) {
    servoPosDeg += step;
    if ((step > 0 && servoPosDeg > targetDeg) || (step < 0 && servoPosDeg < targetDeg)) {
      servoPosDeg = targetDeg;
    }
    scanServo.write(servoPosDeg);
    delay(SERVO_STEP_DELAY_MS);
  }
  delay(SERVO_SETTLE_MS);
}

int lookRight() {
  sweepServoTo(SERVO_RIGHT_DEG);
  int d = readPing();
  delay(20);
  sweepServoTo(SERVO_CENTER_DEG);
  return d;
}

int lookLeft() {
  sweepServoTo(SERVO_LEFT_DEG);
  int d = readPing();
  delay(20);
  sweepServoTo(SERVO_CENTER_DEG);
  return d;
}

int readPing() {
  delay(20);
  int cm = readUS1();
  // treat no-echo as far so the car keeps moving forward
  if (cm <= 0 || cm >= 900) cm = 250;
  return cm;
}

void moveStop() {
  stopMotors();
}

void moveForward() {
  if (!goesForward) {
    goesForward = true;
    forward();
    rampUpToMax();
  }
}

void moveBackward() {
  goesForward = false;
  backward();
  rampUpToMax();
}

/* ================= MANUAL MODE ================= */

void manualOnlyMode() {
  // rear IR safety
  if (ENABLE_REAR_IR_SAFETY && (analogRead(IR_BL) < 500 || analogRead(IR_BR) < 500)) {
    stopMotors();
    return;
  }

  // US2 safety (MANUAL ONLY)
  long us2 = readUS2();
  if (ENABLE_US2_SAFETY_IN_MANUAL && us2 < SAFE_DIST_CM) {
    stopMotors();
    return;
  }

  if (!isManualMoveCmd()) {
    stopMotors();
    return;
  }

  executeManualMove();
}

/* ================= ULTRASONIC ================= */

long readUS1() { return readUS(US1_TRIG, US1_ECHO); }
long readUS2() { return readUS(US2_TRIG, US2_ECHO); }

long readUS(int trig, int echo) {
  long best = 999;
  for (int i = 0; i < 3; i++) {
    digitalWrite(trig, LOW);
    delayMicroseconds(2);
    digitalWrite(trig, HIGH);
    delayMicroseconds(10);
    digitalWrite(trig, LOW);

    long d = pulseIn(echo, HIGH, 25000); // 25ms timeout
    if (d > 0) {
      long cm = d * 0.034 / 2;
      if (cm > 0 && cm < best) best = cm;
    }
    delay(5);
  }
  return best;
}

/* ================= MANUAL MOVE ================= */

void executeManualMove() {
  if (manualCmd == "MOVE:F") forward();
  else if (manualCmd == "MOVE:B") backward();
  else if (manualCmd == "MOVE:L") turnLeft();
  else if (manualCmd == "MOVE:R") turnRight();
  else if (manualCmd == "MOVE:S" || manualCmd == "MOVE:STOP") stopMotors();
  else stopMotors();
}

/* ================= MOTOR CONTROL ================= */

void setAllSpeed(int speedVal) {
  mR1.setSpeed(speedVal);
  mR2.setSpeed(speedVal);
  mL1.setSpeed(speedVal);
  mL2.setSpeed(speedVal);
}

void rampUpToMax() {
  for (int sp = 120; sp <= MAX_SPEED; sp += 15) {
    setAllSpeed(sp);
    delay(40);
  }
}

void forward() {
  mR1.run(FORWARD);
  mR2.run(FORWARD);
  mL1.run(FORWARD);
  mL2.run(FORWARD);
}

void backward() {
  mR1.run(BACKWARD);
  mR2.run(BACKWARD);
  mL1.run(BACKWARD);
  mL2.run(BACKWARD);
}

void turnLeft() {
  // Stable pivot left: right side drives, left side released.
  mR1.run(FORWARD);
  mR2.run(FORWARD);
  mL1.run(RELEASE);
  mL2.run(RELEASE);
  mR1.setSpeed(PIVOT_SPEED);
  mR2.setSpeed(PIVOT_SPEED);
}

void turnRight() {
  // Stable pivot right: left side drives, right side released.
  mR1.run(RELEASE);
  mR2.run(RELEASE);
  mL1.run(FORWARD);
  mL2.run(FORWARD);
  mL1.setSpeed(PIVOT_SPEED);
  mL2.setSpeed(PIVOT_SPEED);
}

void stopMotors() {
  goesForward = false;
  mR1.run(RELEASE);
  mR2.run(RELEASE);
  mL1.run(RELEASE);
  mL2.run(RELEASE);
}

