#include <Arduino.h>
#include <Wire.h>
#include <TinyGPSPlus.h>
#include <WiFi.h>
#include <esp_now.h>
#include <DHT.h>
#include <WebServer.h>
#include <Adafruit_VL53L0X.h>
#include "slave4_config.h"

#define HAS_VL53_LIB 1

struct MasterMsg {
  uint8_t type;
  uint8_t code;
  char text[64];
};

enum MsgType : uint8_t {
  MSG_EVENT = 1,
  MSG_VC02 = 2,
  MSG_RFID = 3,
  MSG_GSM = 4
};

enum OperationMode : uint8_t {
  MODE_MANUAL = 0,
  MODE_AUTO = 1,
  MODE_LINE = 2,
  MODE_HEALTH = 3,
  MODE_GESTURE = 4,
  MODE_LOCATION = 5
};

HardwareSerial gpsSerial(2);
HardwareSerial unoSerial(1);
TinyGPSPlus gps;
DHT dht(PIN_DHT_DATA, DHT11);
WebServer web(80);

#if HAS_VL53_LIB
Adafruit_VL53L0X vl53;
#endif

uint8_t BROADCAST_MAC[] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

OperationMode g_mode = MODE_MANUAL;
bool pulseHigh = false;
int currentBpm = 0;
bool gpsNotDetectedReported = false;
bool vl53Ready = false;
bool espNowReady = false;
int vl53DistanceMm = -1;
int vl53LastGoodMm = -1;
unsigned long vl53LastGoodMs = 0;
int vl53LastRangeStatus = -1;
int unoUs2Cm = -1;
int lastHeartRaw = 0;
bool unoReady = false;
bool bothReadySent = false;
String unoRxLine = "";
bool manualControlArmed = false;
bool strictRemoteMac = false;
bool ignoreRemoteStopInManual = true;
String lastRemoteCmd = "NONE";
unsigned long lastRemoteRxMs = 0;
uint32_t remoteRxCount = 0;
uint32_t remoteAcceptedCount = 0;
uint32_t remoteUnknownCount = 0;
uint32_t anyRxCount = 0;
unsigned long lastAnyRxMs = 0;
int lastAnyRxLen = 0;
char lastAnyRxPreview[12] = {0};
uint8_t lastAnyRxMac[6] = {0};

float dhtTempC = NAN;
float dhtHumidity = NAN;
bool dhtValid = false;

unsigned long lastBeatMs = 0;
unsigned long lastStatusMs = 0;
unsigned long lastHeartSampleMs = 0;
unsigned long lastEmergencyMs = 0;
unsigned long lastDhtReadMs = 0;
unsigned long lastVl53ReadMs = 0;
unsigned long lastHeartReportMs = 0;
unsigned long lastLocationPushMs = 0;
unsigned long lastPeriodicTempGpsMs = 0;
bool autoModeRequestedAfterUnoReady = false;
unsigned long lastUnoPingMs = 0;
unsigned long lastUnoSeenMs = 0;
unsigned long lastIpReportMs = 0;

bool isLeapYear(int year);
int daysInMonth(int year, int month);
void utcToLocal(int& year, int& month, int& day, int& hour, int& minute, int offsetMinutes);

void writeStatusLed(uint8_t brightness) {
  if (PIN_STATUS_LED < 0) return;
  uint8_t out = brightness;
  if (STATUS_LED_ACTIVE_LOW) {
    out = 255 - out;
  }
  analogWrite(PIN_STATUS_LED, out);
}

void updateStatusLed() {
  if (PIN_STATUS_LED < 0) return;

  const bool ready = espNowReady && dhtValid;
  if (!ready) {
    const bool on = ((millis() / STATUS_LED_FAST_BLINK_MS) % 2) == 0;
    writeStatusLed(on ? 255 : 0);
    return;
  }

  const uint32_t p = STATUS_LED_BREATH_PERIOD_MS;
  const uint32_t half = p / 2;
  const uint32_t phase = millis() % p;
  uint8_t b = 0;
  if (phase < half) {
    b = (uint8_t)((phase * 255UL) / half);
  } else {
    b = (uint8_t)(((p - phase) * 255UL) / half);
  }
  writeStatusLed(b);
}

const char* modeName(OperationMode m) {
  switch (m) {
    case MODE_AUTO: return "AUTO";
    case MODE_LINE: return "LINE";
    case MODE_HEALTH: return "HEALTH";
    case MODE_GESTURE: return "GESTURE";
    case MODE_LOCATION: return "LOCATION";
    default: return "MANUAL";
  }
}

void publishNow(uint8_t type, uint8_t code, const String& text) {
  MasterMsg msg{};
  msg.type = type;
  msg.code = code;
  text.substring(0, sizeof(msg.text) - 1).toCharArray(msg.text, sizeof(msg.text));
  esp_now_send(BROADCAST_MAC, reinterpret_cast<uint8_t*>(&msg), sizeof(msg));
}

void reportIpToMaster(bool force = false) {
  if (!espNowReady) return;
  const unsigned long now = millis();
  if (!force && (now - lastIpReportMs < 30000UL)) return;
  lastIpReportMs = now;
  const String ip = (WiFi.status() == WL_CONNECTED) ? WiFi.localIP().toString() : WiFi.softAPIP().toString();
  publishNow(MSG_EVENT, 0x47, "S4:IP=" + ip);
}

String jsonEscape(const String& value) {
  String out;
  out.reserve(value.length() + 16);
  for (size_t i = 0; i < value.length(); ++i) {
    const char c = value[i];
    switch (c) {
      case '\\': out += "\\\\"; break;
      case '\"': out += "\\\""; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default: {
        const uint8_t uc = static_cast<uint8_t>(c);
        if (uc < 0x20) {
          char buf[7];
          snprintf(buf, sizeof(buf), "\\u%04X", uc);
          out += buf;
        } else {
          out += c;
        }
        break;
      }
    }
  }
  return out;
}

bool macEquals(const uint8_t* a, const uint8_t* b) {
  for (int i = 0; i < 6; ++i) {
    if (a[i] != b[i]) return false;
  }
  return true;
}

void sendUnoCommand(const String& cmd) {
  unoSerial.println(cmd);
  if (cmd != "PING") {
    Serial.print("UNO <= ");
    Serial.println(cmd);
  }
}

void handleUnoLine(const String& lineIn) {
  String line = lineIn;
  line.trim();
  if (line.length() == 0) return;

  lastUnoSeenMs = millis();
  if (!unoReady) {
    unoReady = true;
    publishNow(MSG_EVENT, 0x44, "UNO:READY");
  }

  Serial.print("UNO => ");
  Serial.println(line);

  String upper = line;
  upper.toUpperCase();
  if (upper.indexOf("READY:UNO") >= 0) {
    const bool wasReady = unoReady;
    unoReady = true;
    publishNow(MSG_EVENT, 0x44, "UNO:READY");
    if (!wasReady) {
      autoModeRequestedAfterUnoReady = true;
    }
  }
  if (upper.indexOf("ACK") >= 0 || upper.indexOf("OK") >= 0 || upper.indexOf("DONE") >= 0) {
    publishNow(MSG_EVENT, 0x32, "UNO:ACK " + line);
  }

  const int us2Pos = upper.indexOf("US2:");
  if (us2Pos >= 0) {
    String tail = line.substring(us2Pos + 4);
    tail.trim();
    const int sep = tail.indexOf(' ');
    if (sep >= 0) tail = tail.substring(0, sep);
    const int parsed = tail.toInt();
    if (parsed > 0 && parsed < 1000) {
      unoUs2Cm = parsed;
    }
  }
}

void processUnoHeartbeat() {
  const unsigned long now = millis();
  if (now - lastUnoPingMs >= 5000UL) {
    lastUnoPingMs = now;
    sendUnoCommand("PING");
  }

  if (unoReady && (now - lastUnoSeenMs > 15000UL)) {
    unoReady = false;
    publishNow(MSG_EVENT, 0x46, "UNO:LOST");
    Serial.println("UNO heartbeat timeout");
  }
}

void processUnoSerial() {
  while (unoSerial.available() > 0) {
    char c = (char)unoSerial.read();
    if (c == '\r' || c == '\n') {
      if (unoRxLine.length() > 0) {
        handleUnoLine(unoRxLine);
        unoRxLine = "";
      }
      continue;
    }
    if ((uint8_t)c >= 32 && (uint8_t)c <= 126) {
      if (unoRxLine.length() < 96) {
        unoRxLine += c;
      } else {
        unoRxLine = "";
      }
    }
  }
}

void maybeSendBothReady() {
  if (bothReadySent) return;
  if (!espNowReady || !unoReady) return;

  bothReadySent = true;
  publishNow(MSG_EVENT, 0x45, "I_AM_READY:SLAVE4+UNO");
  Serial.println("I_AM_READY:SLAVE4+UNO");
}

void setHeartSensorPower(bool on) {
  digitalWrite(PIN_HEART_CTRL, on ? HIGH : LOW);
}

void setMode(OperationMode m, bool notify = true, bool forceSync = false) {
  if (g_mode == m && !forceSync) {
    return;  // avoid repeating same mode command to UNO unless explicitly forced
  }
  const OperationMode prevMode = g_mode;
  g_mode = m;
  if (m != MODE_MANUAL) {
    manualControlArmed = false;
  }
  const bool heartActive = (m == MODE_HEALTH);
  setHeartSensorPower(heartActive);
  if (!heartActive) {
    // Keep sensor fully off outside HEALTH.
    pulseHigh = false;
    // If we are leaving HEALTH, keep last BPM visible as final reading and report it once.
    if (prevMode == MODE_HEALTH) {
      publishNow(MSG_EVENT, 0xE2, "HEART:FINAL RAW=" + String(lastHeartRaw) + ",BPM=" + String(currentBpm));
    }
  }
  String cmd = "MODE:" + String(modeName(m));
  sendUnoCommand(cmd);
  delay(15);
  sendUnoCommand(cmd);  // resend for reliability on noisy UART links
  Serial.println("UNO mode sync -> " + cmd);
  if (notify) {
    publishNow(MSG_EVENT, 0x30, "S4 " + cmd);
  }
}

bool isI2CDevicePresent(uint8_t address) {
  Wire.beginTransmission(address);
  return Wire.endTransmission() == 0;
}

bool readDhtCached(float& outTempC, float& outHumidity, bool force = false) {
  const unsigned long now = millis();
  if (!force && (now - lastDhtReadMs < DHT_READ_MIN_INTERVAL_MS)) {
    outTempC = dhtTempC;
    outHumidity = dhtHumidity;
    return dhtValid;
  }

  lastDhtReadMs = now;
  float h = dht.readHumidity();
  float t = dht.readTemperature();

  if (isnan(h) || isnan(t)) {
    delay(20);
    h = dht.readHumidity();
    t = dht.readTemperature();
  }

  dhtValid = !isnan(h) && !isnan(t);
  if (dhtValid) {
    dhtHumidity = h;
    dhtTempC = t;
  }

  outTempC = dhtTempC;
  outHumidity = dhtHumidity;
  return dhtValid;
}

void updateVl53() {
  if (!vl53Ready) return;
  const unsigned long now = millis();
  if (now - lastVl53ReadMs < VL53_READ_INTERVAL_MS) return;
  lastVl53ReadMs = now;

#if HAS_VL53_LIB
  VL53L0X_RangingMeasurementData_t measure;
  int mm = -1;
  bool ok = false;
  for (int i = 0; i < 3 && !ok; ++i) {
    vl53.rangingTest(&measure, false);
    vl53LastRangeStatus = (int)measure.RangeStatus;
    if (measure.RangeStatus != 4) {
      mm = (int)measure.RangeMilliMeter;
      ok = (mm > 0);
    } else {
      ok = false;
    }
    if (!ok) delay(8);
  }

  if (ok) {
    if (mm > 4000) mm = 4000;
    vl53DistanceMm = mm;
    vl53LastGoodMm = mm;
    vl53LastGoodMs = now;
  } else if (vl53LastGoodMm > 0 && (now - vl53LastGoodMs) < 15000UL) {
    // Keep last valid sample for a short time to avoid random -1 flicker.
    vl53DistanceMm = vl53LastGoodMm;
  } else {
    vl53DistanceMm = -1;
  }
#endif
}

bool checkGpsData(uint32_t timeoutMs = 1500) {
  uint32_t start = millis();
  bool decoded = false;
  while (millis() - start < timeoutMs) {
    while (gpsSerial.available() > 0) {
      if (gps.encode(gpsSerial.read())) {
        decoded = true;
      }
    }
    delay(5);
  }
  return decoded;
}

bool checkUnoData(uint32_t timeoutMs = 500) {
  uint32_t start = millis();
  while (millis() - start < timeoutMs) {
    if (unoSerial.available() > 0) return true;
    delay(5);
  }
  return false;
}

String buildGpsFullText() {
  if (!gps.location.isValid()) {
    return "GPS:INVALID";
  }

  const char latDir = gps.location.rawLat().negative ? 'S' : 'N';
  const char lonDir = gps.location.rawLng().negative ? 'W' : 'E';

  String s = "GPS:LAT=" + String(gps.location.lat(), 6) + latDir;
  s += ",LON=" + String(gps.location.lng(), 6) + lonDir;
  s += ",FIX=" + String(gps.location.isValid() ? "1" : "0");
  s += ",SAT=" + String(gps.satellites.value());
  s += ",ALT=" + String(gps.altitude.meters(), 1);
  s += ",SPD=" + String(gps.speed.kmph(), 1);
  s += ",CRS=" + String(gps.course.deg(), 1);
  return s;
}

void sendTemperatureEvent() {
  float tempC = 0.0f;
  float humidity = 0.0f;
  if (!readDhtCached(tempC, humidity, true)) {
    publishNow(MSG_EVENT, 0x13, "TEMP:READ_FAIL");
    Serial.println("TEMP:READ_FAIL");
    return;
  }

  String text = "TEMP:C=" + String(tempC, 1) + ",H=" + String(humidity, 1);
  publishNow(MSG_EVENT, 0x13, text);
  Serial.println(text);
}

void sendDistanceEvent() {
  updateVl53();
  String text = "DIST:MM=" + String(vl53DistanceMm);
  publishNow(MSG_EVENT, 0x23, text);
  Serial.println(text);
}

void sendLocationEvent() {
  const String gpsText = buildGpsFullText();
  publishNow(MSG_EVENT, 0x1A, gpsText);
  Serial.println(gpsText);

  String dt = "GPS:DATE=";
  if (gps.date.isValid()) {
    char dbuf[24];
    snprintf(dbuf, sizeof(dbuf), "%02d/%02d/%04d", gps.date.day(), gps.date.month(), gps.date.year());
    dt += dbuf;
  } else {
    dt += "INVALID";
  }

  dt += ",UTC=";
  if (gps.time.isValid()) {
    char ubuf[16];
    snprintf(ubuf, sizeof(ubuf), "%02d:%02d:%02d", gps.time.hour(), gps.time.minute(), gps.time.second());
    dt += ubuf;
  } else {
    dt += "INVALID";
  }

  dt += ",LOCAL=";
  if (gps.time.isValid() && gps.date.isValid()) {
    int y = gps.date.year();
    int m = gps.date.month();
    int d = gps.date.day();
    int hh = gps.time.hour();
    int mm = gps.time.minute();
    utcToLocal(y, m, d, hh, mm, GPS_TIME_OFFSET_MINUTES);
    char lbuf[24];
    snprintf(lbuf, sizeof(lbuf), "%02d/%02d/%04d %02d:%02d:%02d", d, m, y, hh, mm, gps.time.second());
    dt += lbuf;
  } else {
    dt += "INVALID";
  }

  publishNow(MSG_EVENT, 0x1A, dt);
  Serial.println(dt);
}

bool isLeapYear(int year) {
  return ((year % 4 == 0) && (year % 100 != 0)) || (year % 400 == 0);
}

int daysInMonth(int year, int month) {
  static const int mdays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (month == 2 && isLeapYear(year)) return 29;
  if (month < 1 || month > 12) return 30;
  return mdays[month - 1];
}

void utcToLocal(int& year, int& month, int& day, int& hour, int& minute, int offsetMinutes) {
  int total = hour * 60 + minute + offsetMinutes;

  while (total < 0) {
    total += 1440;
    --day;
    if (day < 1) {
      --month;
      if (month < 1) {
        month = 12;
        --year;
      }
      day = daysInMonth(year, month);
    }
  }

  while (total >= 1440) {
    total -= 1440;
    ++day;
    const int dim = daysInMonth(year, month);
    if (day > dim) {
      day = 1;
      ++month;
      if (month > 12) {
        month = 1;
        ++year;
      }
    }
  }

  hour = total / 60;
  minute = total % 60;
}

void printPinMap() {
  Serial.println("\n=== Slave-4 GPIO Map ===");
  Serial.printf("GPS RX/TX: %d / %d\n", PIN_GPS_RX, PIN_GPS_TX);
  Serial.printf("VL53 SDA/SCL: %d / %d\n", PIN_VL53_SDA, PIN_VL53_SCL);
  Serial.printf("DHT Data: %d\n", PIN_DHT_DATA);
  Serial.printf("Heart Sensor: %d\n", PIN_HEART_SENSOR);
  Serial.printf("Heart Ctrl: %d\n", PIN_HEART_CTRL);
  Serial.printf("UNO RX/TX: %d / %d\n", PIN_UNO_RX, PIN_UNO_TX);
}

void printGpsInfo() {
  Serial.println(F("-------------------------------------"));
  Serial.println("\n Location Info:");

  Serial.print("Latitude:  ");
  Serial.print(gps.location.lat(), 6);
  Serial.print(" ");
  Serial.println(gps.location.rawLat().negative ? "S" : "N");

  Serial.print("Longitude: ");
  Serial.print(gps.location.lng(), 6);
  Serial.print(" ");
  Serial.println(gps.location.rawLng().negative ? "W" : "E");

  Serial.print("Fix Quality: ");
  Serial.println(gps.location.isValid() ? "Valid" : "Invalid");

  Serial.print("Satellites: ");
  Serial.println(gps.satellites.value());

  Serial.print("Altitude:   ");
  Serial.print(gps.altitude.meters());
  Serial.println(" m");

  Serial.print("Speed:      ");
  Serial.print(gps.speed.kmph());
  Serial.println(" km/h");

  Serial.print("Course:     ");
  Serial.print(gps.course.deg());
  Serial.println(" deg");

  Serial.print("Date:       ");
  if (gps.date.isValid()) {
    Serial.printf("%02d/%02d/%04d\n", gps.date.day(), gps.date.month(), gps.date.year());
  } else {
    Serial.println("Invalid");
  }

  Serial.print("Time (UTC): ");
  if (gps.time.isValid()) {
    Serial.printf("%02d:%02d:%02d\n", gps.time.hour(), gps.time.minute(), gps.time.second());
  } else {
    Serial.println("Invalid");
  }

  Serial.print("Time (Local): ");
  if (gps.time.isValid() && gps.date.isValid()) {
    int y = gps.date.year();
    int m = gps.date.month();
    int d = gps.date.day();
    int hh = gps.time.hour();
    int mm = gps.time.minute();
    utcToLocal(y, m, d, hh, mm, GPS_TIME_OFFSET_MINUTES);
    Serial.printf("%02d/%02d/%04d %02d:%02d:%02d\n", d, m, y, hh, mm, gps.time.second());
  } else {
    Serial.println("Invalid");
  }

  Serial.println(F("-------------------------------------"));
}

void runConnectionCheck() {
  Serial.println("\n=== Slave-4 Connection Check ===");

  const bool vl53Present = isI2CDevicePresent(VL53_I2C_ADDR);
  updateVl53();
  float tempC = 0.0f;
  float humidity = 0.0f;
  const bool dhtOk = readDhtCached(tempC, humidity, true);
  const int heartRaw = analogRead(PIN_HEART_SENSOR);
  lastHeartRaw = heartRaw;
  const int heartCtrl = digitalRead(PIN_HEART_CTRL);
  const bool gpsOk = checkGpsData();
  const bool unoOk = checkUnoData();

  Serial.printf("VL53 (0x%02X): %s\n", VL53_I2C_ADDR, vl53Present ? "OK" : "NOT DETECTED");
  Serial.printf("VL53 Distance: %d mm\n", vl53DistanceMm);
  Serial.printf("VL53 RangeStatus: %d\n", vl53LastRangeStatus);
  Serial.printf("DHT Read: %s\n", dhtOk ? "OK" : "FAIL");
  if (dhtOk) {
    Serial.printf("Temperature: %.1f C, Humidity: %.1f %%\n", tempC, humidity);
  }
  Serial.printf("Heart ADC: %d (OK)\n", heartRaw);
  Serial.printf("Heart Ctrl: %d\n", heartCtrl);
  Serial.printf("GPS Decode: %s\n", gpsOk ? "OK" : "NO NMEA");
  Serial.printf("GPS Fix: %s\n", gps.location.isValid() ? "VALID" : "INVALID");
  Serial.printf("GPS Satellites: %lu\n", gps.satellites.value());
  Serial.printf("UNO Serial Data: %s\n", unoOk ? "RECEIVING" : "NO DATA");
  Serial.printf("UNO Ready Flag: %s\n", unoReady ? "YES" : "NO");

  Serial.println("Result Note:");
  Serial.println("- DHT11 updates every >=2 seconds (cached in between reads).");
  Serial.println("- GPS needs open sky for valid fix.");
}

void printSerialHelp() {
  Serial.println("\n--- Slave4 Serial Commands ---");
  Serial.println("check | gps | pins | status");
  Serial.println("mode auto|line|manual|health|gesture|location|map");
  Serial.println("move f|b|l|r|s");
  Serial.println("temp | loc | dist | all");
  Serial.println("remote                 (show last remote-controller command)");
  Serial.println("remoteall              (show unknown-short remote packets count)");
  Serial.println("rx                     (show last received ESP-NOW packet info)");
  Serial.println("espnow <TEXT_CMD>      (simulate ESP-NOW text trigger)");
  Serial.println("vc <HEX_CODE>          (simulate VC02 cmd, e.g. vc 1A)");
  Serial.println("help");
}

void handleMoveChar(char c, const char* source = "LOCAL", bool requireManualGate = false) {
  if (requireManualGate) {
    if (!manualControlArmed || g_mode != MODE_MANUAL) {
      Serial.printf("MOVE ignored (%c) source=%s reason=MANUAL_NOT_ARMED\n", c, source);
      return;
    }
  }

  const char moveCode = (c == 'F' || c == 'B' || c == 'L' || c == 'R') ? c : 'S';
  switch (c) {
    case 'F': sendUnoCommand("MOVE:F"); break;
    case 'B': sendUnoCommand("MOVE:B"); break;
    case 'L': sendUnoCommand("MOVE:L"); break;
    case 'R': sendUnoCommand("MOVE:R"); break;
    default: sendUnoCommand("MOVE:S"); break;
  }
  publishNow(MSG_EVENT, 0x31, "UNO:MOVE_SENT=" + String(moveCode) + " SRC=" + String(source));
}

void ensureManualForRemoteControl() {
  if (g_mode != MODE_MANUAL) {
    manualControlArmed = true;
    setMode(MODE_MANUAL, true, true);
    Serial.println("Remote control forced MODE:MANUAL");
    publishNow(MSG_EVENT, 0x33, "MANUAL_CTRL:ARMED");
  } else if (!manualControlArmed) {
    manualControlArmed = true;
    publishNow(MSG_EVENT, 0x33, "MANUAL_CTRL:ARMED");
  }
}

void ensureManualForMasterMove() {
  if (g_mode != MODE_MANUAL || !manualControlArmed) {
    manualControlArmed = true;
    setMode(MODE_MANUAL, true, true);
    Serial.println("Master move forced MODE:MANUAL");
    publishNow(MSG_EVENT, 0x33, "MANUAL_CTRL:ARMED");
  }
}

// Accept both letter and numeric movement encodings.
// Mapping: 0=S, 1=F, 2=B, 3=R, 4=L
char decodeMoveCode(char in) {
  switch (in) {
    case '0': return 'S';
    case '1': return 'F';
    case '2': return 'B';
    case '3': return 'R';
    case '4': return 'L';
    default: return in;
  }
}

void handleVc02Command(uint8_t cmd) {
  switch (cmd) {
    case 0x03: handleMoveChar('F'); break;
    case 0x04: handleMoveChar('B'); break;
    case 0x05: handleMoveChar('L'); break;
    case 0x06: handleMoveChar('R'); break;
    case 0x07: handleMoveChar('S'); break;
    case 0x13: sendTemperatureEvent(); break;
    case 0x1A: sendLocationEvent(); break;
    case 0x14: setMode(MODE_AUTO); break;
    default: break;
  }
}

void handleCommandText(String cmdText, uint8_t code, bool fromRemoteController = false) {
  (void)code;
  cmdText.trim();
  cmdText.toUpperCase();

  if (cmdText == "MODE:MANUAL" || cmdText == "MANUAL") {
    manualControlArmed = true;
    setMode(MODE_MANUAL, true, true);
    Serial.println("Manual control armed by master");
    publishNow(MSG_EVENT, 0x33, "MANUAL_CTRL:ARMED");
    return;
  }
  if (cmdText == "MODE:AUTO" || cmdText == "AUTO") {
    setMode(MODE_AUTO, true, true);
    publishNow(MSG_EVENT, 0x33, "MANUAL_CTRL:DISARMED");
    return;
  }
  if (cmdText == "MODE:LINE" || cmdText == "LINE") {
    setMode(MODE_LINE, true, true);
    publishNow(MSG_EVENT, 0x33, "MANUAL_CTRL:DISARMED");
    return;
  }
  if (cmdText == "MODE:HEALTH" || cmdText == "HEALTH:ON") {
    setMode(MODE_HEALTH);
    publishNow(MSG_EVENT, 0x33, "MANUAL_CTRL:DISARMED");
    return;
  }
  if (cmdText == "MODE:LOCATION" || cmdText == "LOCATION:ON" || cmdText == "LOCATION") {
    setMode(MODE_LOCATION);
    publishNow(MSG_EVENT, 0x33, "MANUAL_CTRL:DISARMED");
    return;
  }
  if (cmdText == "MODE:MAP" || cmdText == "MAP:ON" || cmdText == "MAP") {
    setMode(MODE_LOCATION);
    publishNow(MSG_EVENT, 0x33, "MAP:ACTIVE");
    publishNow(MSG_EVENT, 0x33, "MAP:URL=http://" + WiFi.softAPIP().toString() + "/map");
    return;
  }
  if (cmdText == "HEALTH:OFF") {
    setMode(MODE_MANUAL);
    return;
  }
  // Treat gesture mode same as manual mode.
  if (cmdText == "MODE:GESTURE" || cmdText == "GESTURE:ON" || cmdText == "GESTURE") {
    setMode(MODE_MANUAL);
    manualControlArmed = true;
    publishNow(MSG_EVENT, 0x33, "MANUAL_CTRL:ARMED");
    return;
  }
  if (cmdText == "GESTURE:OFF") {
    setMode(MODE_MANUAL);
    return;
  }

  // Accept plain single-char movement from controller packets.
  if (cmdText.length() == 1) {
    const char dec = decodeMoveCode(cmdText[0]);
    if (dec == 'F' || dec == 'B' || dec == 'L' || dec == 'R' || dec == 'S') {
      if (fromRemoteController) {
        ensureManualForRemoteControl();
      }
      if (fromRemoteController && ignoreRemoteStopInManual && dec == 'S' && g_mode == MODE_MANUAL) {
        return;
      }
      handleMoveChar(dec, fromRemoteController ? "REMOTE" : "MASTER", fromRemoteController);
      return;
    }
  }

  if (cmdText == "MOVE:F" || cmdText == "MOVE:1" || cmdText == "MOVE:FORWARD" || cmdText == "GESTURE:FRONT" || cmdText == "GESTURE:F") {
    if (fromRemoteController) ensureManualForRemoteControl();
    else ensureManualForMasterMove();
    handleMoveChar('F', fromRemoteController ? "REMOTE" : "MASTER", fromRemoteController);
    return;
  }
  if (cmdText == "MOVE:B" || cmdText == "MOVE:2" || cmdText == "MOVE:BACK" || cmdText == "GESTURE:BACK" || cmdText == "GESTURE:B") {
    if (fromRemoteController) ensureManualForRemoteControl();
    else ensureManualForMasterMove();
    handleMoveChar('B', fromRemoteController ? "REMOTE" : "MASTER", fromRemoteController);
    return;
  }
  if (cmdText == "MOVE:L" || cmdText == "MOVE:4" || cmdText == "MOVE:LEFT" || cmdText == "GESTURE:LEFT" || cmdText == "GESTURE:L") {
    if (fromRemoteController) ensureManualForRemoteControl();
    else ensureManualForMasterMove();
    handleMoveChar('L', fromRemoteController ? "REMOTE" : "MASTER", fromRemoteController);
    return;
  }
  if (cmdText == "MOVE:R" || cmdText == "MOVE:3" || cmdText == "MOVE:RIGHT" || cmdText == "GESTURE:RIGHT" || cmdText == "GESTURE:R") {
    if (fromRemoteController) ensureManualForRemoteControl();
    else ensureManualForMasterMove();
    handleMoveChar('R', fromRemoteController ? "REMOTE" : "MASTER", fromRemoteController);
    return;
  }
  if (cmdText == "MOVE:S" || cmdText == "MOVE:0" || cmdText == "MOVE:STOP" || cmdText == "GESTURE:STOP" || cmdText == "GESTURE:S") {
    if (fromRemoteController && ignoreRemoteStopInManual && g_mode == MODE_MANUAL) {
      return;
    }
    handleMoveChar('S', fromRemoteController ? "REMOTE" : "MASTER", fromRemoteController);
    return;
  }

  if (cmdText == "SENSOR:TEMP" || cmdText == "CHECK:TEMP") {
    sendTemperatureEvent();
    return;
  }
  if (cmdText == "GPS:SEND_LOCATION" || cmdText == "GPS:LOCATION") {
    sendLocationEvent();
    return;
  }
  if (cmdText == "SENSOR:DIST" || cmdText == "CHECK:DIST") {
    sendDistanceEvent();
    return;
  }
  if (cmdText == "SENSOR:ALL") {
    sendTemperatureEvent();
    sendLocationEvent();
    sendDistanceEvent();
    return;
  }

  if (cmdText == "S4:IP?" || cmdText == "SLAVE4:IP?" || cmdText == "IP?") {
    reportIpToMaster(true);
    return;
  }

  if (cmdText == "EMERGENCY") {
    setHeartSensorPower(true);
    lastHeartRaw = analogRead(PIN_HEART_SENSOR);
    handleMoveChar('S');
    publishNow(MSG_EVENT, 0xE1, "EMERGENCY:STOPPED");
    publishNow(MSG_EVENT, 0xE2, "HEART:RAW=" + String(lastHeartRaw) + ",BPM=" + String(currentBpm));
    sendTemperatureEvent();
    sendLocationEvent();
    sendDistanceEvent();
    return;
  }
}

void onEspNowRecv(const esp_now_recv_info_t* recvInfo, const uint8_t* data, int len) {
  const uint8_t* mac = recvInfo->src_addr;
  anyRxCount++;
  lastAnyRxMs = millis();
  lastAnyRxLen = len;
  memcpy(lastAnyRxMac, mac, 6);
  memset(lastAnyRxPreview, 0, sizeof(lastAnyRxPreview));
  if (len > 0) {
    const int copyLen = (len < (int)sizeof(lastAnyRxPreview) - 1) ? len : (int)sizeof(lastAnyRxPreview) - 1;
    memcpy(lastAnyRxPreview, data, copyLen);
  }

  const bool fromRemoteController = macEquals(mac, SLAVE4_REMOTE_CTRL_MAC);
  if (fromRemoteController) {
    remoteRxCount++;
    lastRemoteRxMs = millis();
    Serial.printf("REMOTE RX #%lu len=%d\n", (unsigned long)remoteRxCount, len);
  }

  // Fast path for controller move payload.
  // In MANUAL mode, optionally accept short move packets even if MAC doesn't match
  // (helps when controller firmware/mac changes during testing).
  const bool allowShortRemote = fromRemoteController || (!strictRemoteMac && g_mode == MODE_MANUAL);
  if (allowShortRemote && len > 0 && len <= 4) {
    char c = (char)data[0];
    if ((uint8_t)data[0] <= 4) {
      // Raw numeric 0..4 byte mapping.
      c = (char)('0' + (uint8_t)data[0]);
    }
    c = decodeMoveCode(c);
    if (c == 'F' || c == 'B' || c == 'L' || c == 'R' || c == 'S') {
      ensureManualForRemoteControl();
      remoteAcceptedCount++;
      if (ignoreRemoteStopInManual && c == 'S' && g_mode == MODE_MANUAL) {
        lastRemoteCmd = "MOVE:S_IGNORED";
        return;
      }
      lastRemoteCmd = String(c);
      if (g_mode == MODE_MANUAL && !manualControlArmed) {
        manualControlArmed = true;
        Serial.println("Manual control auto-armed on first controller byte");
        publishNow(MSG_EVENT, 0x33, "MANUAL_CTRL:ARMED");
      }
      if (!fromRemoteController) {
        Serial.printf("REMOTE RELAXED MAC=%02X:%02X:%02X:%02X:%02X:%02X byte=%c\n",
                      mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], c);
        Serial.printf("REMOTE_RELAXED->UNO MOVE %c\n", c);
        handleMoveChar(c, "REMOTE_RELAXED", false);
      } else {
        Serial.printf("REMOTE MOVE byte=%c\n", c);
        Serial.printf("REMOTE->UNO MOVE %c\n", c);
        handleMoveChar(c, "REMOTE", false);
      }
      return;
    }
  }

  if (len == sizeof(MasterMsg)) {
    MasterMsg msg{};
    memcpy(&msg, data, sizeof(msg));

    if (msg.type == MSG_VC02 && !fromRemoteController) {
      handleVc02Command(msg.code);
    }

    String text = String(msg.text);
    if (text.length() > 0) {
      String upperText = text;
      upperText.trim();
      upperText.toUpperCase();
      if (!fromRemoteController &&
          (upperText == "SENSOR:TEMP" || upperText == "CHECK:TEMP" || upperText == "CHECK:TEMPERATURE" ||
           upperText == "GPS:SEND_LOCATION" || upperText == "GPS:LOCATION" || upperText == "LOCATION")) {
        Serial.println("MASTER CMD RX: " + upperText);
        publishNow(MSG_EVENT, msg.code, "ACK:" + upperText);
      }
      if (fromRemoteController) {
        String up = text;
        up.toUpperCase();
        if (ignoreRemoteStopInManual && g_mode == MODE_MANUAL &&
            (up == "MOVE:S" || up == "MOVE:0" || up == "MOVE:STOP" || up == "S")) {
          lastRemoteCmd = "MOVE:S_IGNORED";
        } else {
          lastRemoteCmd = text;
        }
        Serial.printf("REMOTE CMD RX code=0x%02X text=%s\n", msg.code, text.c_str());
      }
      if (fromRemoteController || (!strictRemoteMac && g_mode == MODE_MANUAL)) {
        remoteAcceptedCount++;
      }
      handleCommandText(text, msg.code, fromRemoteController);
    }
    return;
  }

  if (fromRemoteController && len > 0 && len < 64) {
    char buf[64] = {0};
    memcpy(buf, data, len);
    String raw = String(buf);
    raw.trim();
    if (raw.length() > 0) {
      lastRemoteCmd = raw;
      Serial.printf("REMOTE CMD RX raw=%s\n", raw.c_str());
      handleCommandText(raw, 0, true);
    }
  }

  // Ignore short move-like packets from unknown MACs to prevent ghost motion.

  if (!fromRemoteController && len > 0 && len <= 8) {
    remoteUnknownCount++;
    char preview[12] = {0};
    const int copyLen = (len < 11) ? len : 11;
    memcpy(preview, data, copyLen);
    Serial.printf("REMOTE? MAC=%02X:%02X:%02X:%02X:%02X:%02X len=%d raw=%s\n",
                  mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], len, preview);
  }
}

void onEspNowSent(const wifi_tx_info_t* txInfo, esp_now_send_status_t status) {
  (void)txInfo;
  if (status != ESP_NOW_SEND_SUCCESS) {
    Serial.println("ESP-NOW send failed");
  }
}

#include "slave4_web_page.h"

void handleWebRoot() {
  web.send(200, "text/html", WEB_PAGE);
}

void handleApiLive() {
  float t = 0.0f;
  float h = 0.0f;
  const bool ok = readDhtCached(t, h, false);
  updateVl53();

  String gpsDate = "INVALID";
  if (gps.date.isValid()) {
    char buf[24];
    snprintf(buf, sizeof(buf), "%02d/%02d/%04d", gps.date.day(), gps.date.month(), gps.date.year());
    gpsDate = String(buf);
  }

  String gpsUtc = "INVALID";
  if (gps.time.isValid()) {
    char buf[16];
    snprintf(buf, sizeof(buf), "%02d:%02d:%02d", gps.time.hour(), gps.time.minute(), gps.time.second());
    gpsUtc = String(buf);
  }

  String gpsLocal = "INVALID";
  if (gps.time.isValid() && gps.date.isValid()) {
    int y = gps.date.year();
    int m = gps.date.month();
    int d = gps.date.day();
    int hh = gps.time.hour();
    int mm = gps.time.minute();
    utcToLocal(y, m, d, hh, mm, GPS_TIME_OFFSET_MINUTES);
    char buf[24];
    snprintf(buf, sizeof(buf), "%02d/%02d/%04d %02d:%02d:%02d", d, m, y, hh, mm, gps.time.second());
    gpsLocal = String(buf);
  }

  char macBuf[24];
  snprintf(macBuf, sizeof(macBuf), "%02X:%02X:%02X:%02X:%02X:%02X",
           lastAnyRxMac[0], lastAnyRxMac[1], lastAnyRxMac[2],
           lastAnyRxMac[3], lastAnyRxMac[4], lastAnyRxMac[5]);

  String payload = "{";
  payload += "\"mode\":\"" + String(modeName(g_mode)) + "\",";
  payload += "\"distance_mm\":" + String(vl53DistanceMm) + ",";
  payload += "\"temp_c\":" + String(ok ? String(t, 1) : "null") + ",";
  payload += "\"hum_pct\":" + String(ok ? String(h, 1) : "null") + ",";
  payload += "\"bpm\":" + String(currentBpm) + ",";
  payload += "\"heart_raw\":" + String(lastHeartRaw) + ",";
  payload += "\"heart_sensor_on\":" + String((g_mode == MODE_HEALTH) ? 1 : 0) + ",";
  payload += "\"heart_threshold\":" + String(HEART_ADC_THRESHOLD) + ",";
  payload += "\"gps_fix\":" + String(gps.location.isValid() ? 1 : 0) + ",";
  payload += "\"sat\":" + String(gps.satellites.value()) + ",";
  payload += "\"lat\":" + String(gps.location.lat(), 6) + ",";
  payload += "\"lon\":" + String(gps.location.lng(), 6) + ",";
  payload += "\"alt_m\":" + String(gps.altitude.meters(), 1) + ",";
  payload += "\"spd_kmph\":" + String(gps.speed.kmph(), 1) + ",";
  payload += "\"course_deg\":" + String(gps.course.deg(), 1) + ",";
  payload += "\"gps_date\":\"" + jsonEscape(gpsDate) + "\",";
  payload += "\"gps_utc\":\"" + jsonEscape(gpsUtc) + "\",";
  payload += "\"gps_local\":\"" + jsonEscape(gpsLocal) + "\",";
  payload += "\"espnow_ready\":" + String(espNowReady ? 1 : 0) + ",";
  payload += "\"uno_ready\":" + String(unoReady ? 1 : 0) + ",";
  payload += "\"uno_us2_cm\":" + String(unoUs2Cm) + ",";
  payload += "\"dht_ok\":" + String(ok ? 1 : 0) + ",";
  payload += "\"vl53_ready\":" + String(vl53Ready ? 1 : 0) + ",";
  payload += "\"manual_armed\":" + String(manualControlArmed ? 1 : 0) + ",";
  payload += "\"remote_rx_count\":" + String(remoteRxCount) + ",";
  payload += "\"remote_accepted_count\":" + String(remoteAcceptedCount) + ",";
  payload += "\"remote_unknown_count\":" + String(remoteUnknownCount) + ",";
  payload += "\"last_remote_cmd\":\"" + jsonEscape(lastRemoteCmd) + "\",";
  payload += "\"any_rx_count\":" + String(anyRxCount) + ",";
  payload += "\"last_any_rx_len\":" + String(lastAnyRxLen) + ",";
  payload += "\"last_any_rx_preview\":\"" + jsonEscape(String(lastAnyRxPreview)) + "\",";
  payload += "\"last_any_rx_mac\":\"" + jsonEscape(String(macBuf)) + "\",";
  payload += "\"ap_ip\":\"" + WiFi.softAPIP().toString() + "\",";
  payload += "\"sta_ip\":\"" + WiFi.localIP().toString() + "\"";
  payload += "}";

  web.send(200, "application/json", payload);
}

void handleApiCmd() {
  String cmd = "";
  if (web.hasArg("cmd")) {
    cmd = web.arg("cmd");
  } else if (web.hasArg("plain")) {
    cmd = web.arg("plain");
  }
  cmd.trim();
  if (cmd.length() == 0) {
    web.send(400, "application/json", "{\"ok\":false,\"error\":\"cmd_required\"}");
    return;
  }

  String upper = cmd;
  upper.trim();
  upper.toUpperCase();
  if (upper.startsWith("MOVE:") && g_mode != MODE_MANUAL) {
    web.send(409, "application/json", "{\"ok\":false,\"error\":\"manual_mode_required\"}");
    return;
  }

  handleCommandText(cmd, 0, false);
  web.send(200, "application/json", "{\"ok\":true}");
}

void initWebServer() {
  web.on("/", HTTP_GET, handleWebRoot);
  web.on("/index.html", HTTP_GET, handleWebRoot);
  web.on("/map", HTTP_GET, handleWebRoot);
  web.on("/api/live", HTTP_GET, handleApiLive);
  web.on("/api/mapping", HTTP_GET, handleApiLive);
  web.on("/api/cmd", HTTP_POST, handleApiCmd);
  web.begin();
  Serial.println("Web live dashboard started");
}

void initEspNow() {
  WiFi.mode(WIFI_AP_STA);
  WiFi.setSleep(false);
  WiFi.begin(SLAVE4_STA_SSID, SLAVE4_STA_PASS);
  const unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - start) < 6000) {
    delay(150);
  }
  const bool staOk = (WiFi.status() == WL_CONNECTED);
  const uint8_t apChannel = staOk ? WiFi.channel() : 1;
  WiFi.softAP(SLAVE4_AP_SSID, SLAVE4_AP_PASS, apChannel);

  Serial.print("Slave4 AP IP: ");
  Serial.println(WiFi.softAPIP());
  if (staOk) {
    Serial.print("Slave4 STA IP: ");
    Serial.println(WiFi.localIP());
    Serial.printf("Slave4 channel (STA/AP): %u\n", apChannel);
  } else {
    Serial.println("Slave4 STA link timeout, AP-only mode on channel 1");
  }
  Serial.print("Slave4 STA MAC: ");
  Serial.println(WiFi.macAddress());
  Serial.print("Slave4 AP  MAC: ");
  Serial.println(WiFi.softAPmacAddress());
  Serial.printf("Expected Controller MAC: %02X:%02X:%02X:%02X:%02X:%02X\n",
                SLAVE4_REMOTE_CTRL_MAC[0], SLAVE4_REMOTE_CTRL_MAC[1], SLAVE4_REMOTE_CTRL_MAC[2],
                SLAVE4_REMOTE_CTRL_MAC[3], SLAVE4_REMOTE_CTRL_MAC[4], SLAVE4_REMOTE_CTRL_MAC[5]);

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init failed");
    espNowReady = false;
    return;
  }

  esp_now_register_recv_cb(onEspNowRecv);
  esp_now_register_send_cb(onEspNowSent);

  esp_now_peer_info_t peer{};
  memcpy(peer.peer_addr, BROADCAST_MAC, 6);
  peer.channel = 0;
  peer.encrypt = false;

  if (!esp_now_is_peer_exist(BROADCAST_MAC)) {
    if (esp_now_add_peer(&peer) != ESP_OK) {
      Serial.println("Broadcast peer add failed");
    }
  }

  Serial.println("ESP-NOW ready");
  espNowReady = true;
  reportIpToMaster(true);
}

void initVl53() {
  vl53Ready = isI2CDevicePresent(VL53_I2C_ADDR);
#if HAS_VL53_LIB
  if (vl53Ready) {
    if (!vl53.begin()) {
      vl53Ready = false;
    }
  }
#endif
  Serial.printf("VL53 runtime: %s\n", vl53Ready ? "READY" : "NOT READY");
}

void processHealthMode() {
  if (g_mode != MODE_HEALTH) return;

  const unsigned long now = millis();
  if (now - lastHeartSampleMs < HEART_SAMPLE_INTERVAL_MS) return;
  lastHeartSampleMs = now;

  setHeartSensorPower(true);
  const int heartRaw = analogRead(PIN_HEART_SENSOR);
  lastHeartRaw = heartRaw;
  const bool above = heartRaw > HEART_ADC_THRESHOLD;

  if (above && !pulseHigh) {
    pulseHigh = true;
    if (lastBeatMs > 0) {
      const unsigned long delta = now - lastBeatMs;
      if (delta >= 250 && delta <= 2000) {
        currentBpm = static_cast<int>(60000UL / delta);
      }
    }
    lastBeatMs = now;
  } else if (!above && pulseHigh) {
    pulseHigh = false;
  }

  bool emergency = false;
  if (currentBpm > 0 && (currentBpm < HEART_BPM_MIN || currentBpm > HEART_BPM_MAX)) emergency = true;

  if (now - lastHeartReportMs > 1000) {
    lastHeartReportMs = now;
    publishNow(MSG_EVENT, 0xE2, "HEART:RAW=" + String(lastHeartRaw) + ",BPM=" + String(currentBpm));
  }

  if (emergency && (now - lastEmergencyMs > 3000)) {
    lastEmergencyMs = now;
    handleMoveChar('S');
    publishNow(MSG_EVENT, 0xE1, "EMERGENCY:PULSE BPM=" + String(currentBpm));
    sendTemperatureEvent();
    sendLocationEvent();
    sendDistanceEvent();
  }
}

void sendPeriodicStatus() {
  const unsigned long now = millis();
  if (now - lastStatusMs < STATUS_REPORT_INTERVAL_MS) return;
  lastStatusMs = now;

  float t = 0.0f;
  float h = 0.0f;
  const bool ok = readDhtCached(t, h, false);
  updateVl53();

  String status = "S4 STATUS MODE=" + String(modeName(g_mode));
  status += " BPM=" + String(currentBpm);
  status += " HRAW=" + String(lastHeartRaw);
  status += " TEMP=" + String(ok ? t : NAN, 1);
  status += " HUM=" + String(ok ? h : NAN, 1);
  status += " DIST=" + String(vl53DistanceMm);
  status += " SAT=" + String(gps.satellites.value());

  publishNow(MSG_EVENT, 0x40, status);

  // Serial diagnostics: show VL53 working state and current distance value.
  if (vl53Ready) {
    Serial.printf("VL53:READY DIST=%dmm\n", vl53DistanceMm);
  } else {
    Serial.println("VL53:NOT_READY");
  }
}

void sendPeriodicTempAndLocation() {
  const unsigned long now = millis();
  if (now - lastPeriodicTempGpsMs < PERIODIC_TEMP_GPS_INTERVAL_MS) return;
  lastPeriodicTempGpsMs = now;

  sendTemperatureEvent();
  sendLocationEvent();
  sendDistanceEvent();
}

void setup() {
  Serial.begin(SERIAL_BAUD_MONITOR);
  delay(400);

  Wire.begin(PIN_VL53_SDA, PIN_VL53_SCL);
  gpsSerial.begin(SERIAL_BAUD_GPS, SERIAL_8N1, PIN_GPS_RX, PIN_GPS_TX);
  unoSerial.begin(SERIAL_BAUD_UNO, SERIAL_8N1, PIN_UNO_RX, PIN_UNO_TX);

  pinMode(PIN_HEART_CTRL, OUTPUT);
  setHeartSensorPower(false);
  pinMode(PIN_HEART_SENSOR, INPUT);
  pinMode(PIN_STATUS_LED, OUTPUT);
  writeStatusLed(0);

  dht.begin();
  readDhtCached(dhtTempC, dhtHumidity, true);

  printPinMap();
  initVl53();
  initEspNow();
  initWebServer();
  sendUnoCommand("READY:ESP");
  // Boot policy: UNO starts in AUTO. Manual is only activated by movement/control commands.
  setMode(MODE_AUTO, false, true);
  publishNow(MSG_EVENT, 0x30, "S4 MODE:AUTO");
  runConnectionCheck();
  printSerialHelp();
}

void loop() {
  while (gpsSerial.available() > 0) {
    gps.encode(gpsSerial.read());
  }
  processUnoSerial();
  maybeSendBothReady();
  processUnoHeartbeat();
  reportIpToMaster(false);

  if (!gpsNotDetectedReported && millis() > 5000 && gps.charsProcessed() < 10) {
    gpsNotDetectedReported = true;
    Serial.println(F("No GPS detected: check wiring."));
    publishNow(MSG_EVENT, 0x1A, "GPS:NO_DETECTED");
  }

  updateVl53();
  processHealthMode();
  if (autoModeRequestedAfterUnoReady && unoReady) {
    // Keep current mode; do not force AUTO after UNO becomes ready.
    autoModeRequestedAfterUnoReady = false;
    Serial.println("S4 UNO ready sync complete (mode unchanged)");
  }
  sendPeriodicTempAndLocation();
  sendPeriodicStatus();
  updateStatusLed();
  web.handleClient();

  if (Serial.available()) {
    String cmd = Serial.readStringUntil('\n');
    cmd.trim();
    String cmdLower = cmd;
    cmdLower.toLowerCase();

    if (cmdLower == "check") {
      runConnectionCheck();
    } else if (cmdLower == "gps") {
      printGpsInfo();
    } else if (cmdLower == "pins") {
      printPinMap();
    } else if (cmdLower == "status") {
      sendPeriodicStatus();
    } else if (cmdLower == "help") {
      printSerialHelp();
    } else if (cmdLower == "remote") {
      Serial.printf("REMOTE STATUS: count=%lu accepted=%lu last_ms=%lu last_cmd=%s\n",
                    (unsigned long)remoteRxCount,
                    (unsigned long)remoteAcceptedCount,
                    (unsigned long)lastRemoteRxMs,
                    lastRemoteCmd.c_str());
    } else if (cmdLower == "remoteall") {
      Serial.printf("REMOTE UNKNOWN SHORT COUNT: %lu\n", (unsigned long)remoteUnknownCount);
    } else if (cmdLower == "rx") {
      Serial.printf("RX STATUS: total=%lu last_ms=%lu last_len=%d last_mac=%02X:%02X:%02X:%02X:%02X:%02X preview=%s\n",
                    (unsigned long)anyRxCount,
                    (unsigned long)lastAnyRxMs,
                    lastAnyRxLen,
                    lastAnyRxMac[0], lastAnyRxMac[1], lastAnyRxMac[2],
                    lastAnyRxMac[3], lastAnyRxMac[4], lastAnyRxMac[5],
                    lastAnyRxPreview);
    } else if (cmdLower.startsWith("mode ")) {
      String m = cmdLower.substring(5);
      if (m == "auto") {
        manualControlArmed = false;
        setMode(MODE_AUTO, true, true);
        publishNow(MSG_EVENT, 0x33, "MANUAL_CTRL:DISARMED");
      } else if (m == "line") {
        manualControlArmed = false;
        setMode(MODE_LINE, true, true);
        publishNow(MSG_EVENT, 0x33, "MANUAL_CTRL:DISARMED");
      } else if (m == "manual") {
        manualControlArmed = true;
        setMode(MODE_MANUAL, true, true);
        Serial.println("Manual control armed by serial");
        publishNow(MSG_EVENT, 0x33, "MANUAL_CTRL:ARMED");
      } else if (m == "health") setMode(MODE_HEALTH, true, true);
      else if (m == "gesture") setMode(MODE_GESTURE, true, true);
      else if (m == "location" || m == "map") setMode(MODE_LOCATION, true, true);
    } else if (cmdLower.startsWith("move ")) {
      String mv = cmdLower.substring(5);
      if (mv == "f") handleMoveChar('F');
      else if (mv == "b") handleMoveChar('B');
      else if (mv == "l") handleMoveChar('L');
      else if (mv == "r") handleMoveChar('R');
      else handleMoveChar('S');
    } else if (cmdLower == "temp") {
      sendTemperatureEvent();
    } else if (cmdLower == "loc") {
      sendLocationEvent();
    } else if (cmdLower == "dist") {
      sendDistanceEvent();
    } else if (cmdLower == "all") {
      sendTemperatureEvent();
      sendLocationEvent();
      sendDistanceEvent();
    } else if (cmdLower.startsWith("espnow ")) {
      String textCmd = cmd.substring(7);
      textCmd.trim();
      if (textCmd.length() > 0) {
        Serial.print("SIM ESP-NOW <= ");
        Serial.println(textCmd);
        handleCommandText(textCmd, 0);
      }
    } else if (cmdLower.startsWith("vc ")) {
      String hexText = cmd.substring(3);
      hexText.trim();
      uint8_t code = (uint8_t)strtoul(hexText.c_str(), nullptr, 16);
      Serial.printf("SIM VC02 <= 0x%02X\n", code);
      handleVc02Command(code);
    } else {
      handleCommandText(cmd, 0);
    }
  }

  delay(10);
}

