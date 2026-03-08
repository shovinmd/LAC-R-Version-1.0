#include "sim800_module.h"

#include <Preferences.h>

#include "app_config.h"
#include "app_context.h"
#include "app_types.h"
#include "io_module.h"

namespace {
int lastRingState = HIGH;
unsigned long ringLowSinceMs = 0;
unsigned long lastRingPulseMs = 0;
unsigned long ringDetectArmedAtMs = 0;
unsigned long lastAnswerCmdMs = 0;
unsigned long lastAnswerRetryMs = 0;
uint8_t answerRetryCount = 0;
char simLine[96];
uint8_t simLineLen = 0;
Preferences simPrefs;
bool simPrefsReady = false;
bool simLinkOk = false;
String contacts[SIM_CONTACT_MAX];
int selectedContactIndex = 0;
String lastCalledNumber = "";
bool smsExpectBody = false;
String smsBodySender = "";
bool smsRecentFlag = false;
unsigned long smsRecentUntilMs = 0;
bool smsSessionActive = false;
String smsSessionNumber = "";
bool smsSmartMenuActive = false;
String smsPendingAction = "";
String smsPendingSender = "";
unsigned long lastLinkRetryMs = 0;

constexpr const char* SIM_PREF_NAMESPACE = "simcfg";
constexpr const char* SIM_PREF_KEY_SELECTED = "sel";
constexpr const char* SIM_PREF_KEY_LAST = "last";
constexpr unsigned long RING_STARTUP_IGNORE_MS = 5000;
constexpr unsigned long RING_LOW_DEBOUNCE_MS = 90;
constexpr unsigned long RING_END_SILENCE_MS = 4000;
constexpr unsigned long SMS_RECENT_MS = 10000;
constexpr unsigned long SIM_LINK_RETRY_MS = 5000;
constexpr unsigned long RING_IGNORE_AFTER_CALL_CMD_MS = 3500;
constexpr unsigned long ANSWER_RETRY_WINDOW_MS = 9000;
constexpr unsigned long ANSWER_RETRY_GAP_MS = 1200;

String contactKey(int index) {
  return String("c") + String(index);
}

bool simSendCmdExpect(const String& cmd, const char* tokenA, const char* tokenB, unsigned long timeoutMs) {
  String rx = "";
  rx.reserve(220);

  sim800.println(cmd);
  const unsigned long start = millis();
  while (millis() - start < timeoutMs) {
    while (sim800.available()) {
      const char c = static_cast<char>(sim800.read());
      if (c >= 32 || c == '\n' || c == '\r') {
        rx += c;
      }
      if (rx.length() > 220) {
        rx.remove(0, rx.length() - 220);
      }

      if (tokenA != nullptr && rx.indexOf(tokenA) >= 0) {
        return true;
      }
      if (tokenB != nullptr && rx.indexOf(tokenB) >= 0) {
        return true;
      }
      if (rx.indexOf("ERROR") >= 0 || rx.indexOf("NO CARRIER") >= 0) {
        return false;
      }
    }
    delay(5);
  }
  return false;
}

void loadSimPrefs() {
  if (simPrefsReady) {
    return;
  }

  simPrefsReady = simPrefs.begin(SIM_PREF_NAMESPACE, false);
  if (!simPrefsReady) {
    return;
  }

  for (int i = 0; i < SIM_CONTACT_MAX; ++i) {
    contacts[i] = simPrefs.getString(contactKey(i).c_str(), "");
  }

  selectedContactIndex = simPrefs.getInt(SIM_PREF_KEY_SELECTED, 0);
  if (selectedContactIndex < 0 || selectedContactIndex >= SIM_CONTACT_MAX) {
    selectedContactIndex = 0;
  }

  lastCalledNumber = simPrefs.getString(SIM_PREF_KEY_LAST, "");
}

void saveSelectedIndex() {
  if (simPrefsReady) {
    simPrefs.putInt(SIM_PREF_KEY_SELECTED, selectedContactIndex);
  }
}

void saveLastCalled() {
  if (simPrefsReady) {
    simPrefs.putString(SIM_PREF_KEY_LAST, lastCalledNumber);
  }
}

void latchRingDetected(const char* reason) {
  const unsigned long now = millis();
  lastRingPulseMs = now;
  if (!g_ringActive) {
    g_ringActive = true;
    logEvent(String("SIM800 RING detected (") + reason + ")");
    ioFlashSet(true);
    ioSetPattern(IO_PATTERN_RING_ALERT);
  }
}

String normalizeSms(String text) {
  text.trim();
  String out = "";
  out.reserve(text.length());
  for (size_t i = 0; i < text.length(); ++i) {
    char c = text[i];
    if (c >= 'A' && c <= 'Z') c = (char)(c + ('a' - 'A'));
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
    out += c;
  }
  return out;
}

String extractNumberFromCmt(const String& line) {
  const int firstQuote = line.indexOf('"');
  if (firstQuote < 0) return "";
  const int secondQuote = line.indexOf('"', firstQuote + 1);
  if (secondQuote < 0 || secondQuote <= firstQuote + 1) return "";
  return line.substring(firstQuote + 1, secondQuote);
}

bool isMainSmsOption(const String& normalized) {
  return normalized == "1" || normalized == "2" || normalized == "3" || normalized == "4" ||
         normalized == "temp" || normalized == "temperature" ||
         normalized == "location" || normalized == "loc" ||
         normalized == "pulse" || normalized == "heart" ||
         normalized == "smarthome" || normalized == "home";
}

bool isSmartSmsOption(const String& normalized) {
  return normalized == "r" || normalized == "room" || normalized == "roomlight" || normalized == "1" ||
         normalized == "l" || normalized == "living" || normalized == "livinglight" || normalized == "2" ||
         normalized == "d" || normalized == "door" || normalized == "maindoor" || normalized == "3";
}

void queueSmsAction(const String& action, const String& sender) {
  smsPendingAction = action;
  smsPendingSender = sender;
}

void handleSmsText(const String& sender, const String& rawBody) {
  const unsigned long now = millis();
  smsRecentFlag = true;
  smsRecentUntilMs = now + SMS_RECENT_MS;
  publishNow(MSG_EVENT, 0x54, "SMS:RECEIVED");

  const String normalized = normalizeSms(rawBody);
  const bool closeReq = (normalized == "0" || normalized == "exit" || normalized == "close");

  if (smsSessionActive && sender != smsSessionNumber) {
    simSendSMS(sender, "LAC-R SMS service busy. Try again later.");
    return;
  }

  if (normalized == "#hellolac@1219" || normalized == "#hellolar@1219") {
    smsSessionActive = true;
    smsSessionNumber = sender;
    smsSmartMenuActive = false;

    String reply = "Hello LAC-R here. How can I assist you?\n";
    reply += "Reply: 1 Temp, 2 Location, 3 Pulse, 4 SmartHome, 0 Close";
    simSendSMS(sender, reply);
    publishNow(MSG_EVENT, 0x54, "SMS:SESSION_ACTIVE:" + sender);
    publishNow(MSG_EVENT, 0x54, "SMS:AUTH_OK");
    return;
  }

  if (!smsSessionActive || sender != smsSessionNumber) {
    // Explicitly tell user to authenticate when they send option-like inputs without session.
    if (isMainSmsOption(normalized) || isSmartSmsOption(normalized) || normalized == "0") {
      simSendSMS(sender, "LAC-R: Session inactive. Send code first.");
    }
    return;
  }

  if (closeReq) {
    smsSessionActive = false;
    smsSmartMenuActive = false;
    smsSessionNumber = "";
    simSendSMS(sender, "LAC-R SMS session closed.");
    publishNow(MSG_EVENT, 0x54, "SMS:SESSION_CLOSED");
    return;
  }

  if (!smsSmartMenuActive) {
    if (normalized == "1" || normalized == "temp" || normalized == "temperature") {
      queueSmsAction("SMSCMD:TEMP", sender);
      simSendSMS(sender, "LAC-R: Temperature request accepted.");
      return;
    }
    if (normalized == "2" || normalized == "location" || normalized == "loc") {
      queueSmsAction("SMSCMD:LOCATION", sender);
      simSendSMS(sender, "LAC-R: Location request accepted.");
      return;
    }
    if (normalized == "3" || normalized == "pulse" || normalized == "heart") {
      queueSmsAction("SMSCMD:PULSE", sender);
      simSendSMS(sender, "LAC-R: Pulse request accepted.");
      return;
    }
    if (normalized == "4" || normalized == "smarthome" || normalized == "home") {
      smsSmartMenuActive = true;
      simSendSMS(sender, "Smart home: reply R room light, L living light, D main door, 0 close.");
      return;
    }
    simSendSMS(sender, "LAC-R: Invalid option. Use 1/2/3/4 or 0 close.");
    return;
  }

  if (normalized == "r" || normalized == "room" || normalized == "roomlight" || normalized == "1") {
    queueSmsAction("SMSCMD:HOME_ROOM_LIGHT", sender);
    simSendSMS(sender, "LAC-R: Room light command accepted.");
  } else if (normalized == "l" || normalized == "living" || normalized == "livinglight" || normalized == "2") {
    queueSmsAction("SMSCMD:HOME_LIVING_LIGHT", sender);
    simSendSMS(sender, "LAC-R: Living room light command accepted.");
  } else if (normalized == "d" || normalized == "door" || normalized == "maindoor" || normalized == "3") {
    queueSmsAction("SMSCMD:HOME_OPEN_MAIN_DOOR", sender);
    simSendSMS(sender, "LAC-R: Main door command accepted.");
  } else {
    simSendSMS(sender, "LAC-R: Invalid smart option. Use R/L/D or 0 close.");
  }
}

void processSimLine(const char* line) {
  String raw = String(line);
  raw.trim();
  if (raw.length() == 0) {
    return;
  }

  if (smsExpectBody) {
    smsExpectBody = false;
    handleSmsText(smsBodySender, raw);
    return;
  }

  String upper = raw;
  upper.toUpperCase();

  if (upper.startsWith("+CMT:")) {
    smsBodySender = extractNumberFromCmt(raw);
    smsExpectBody = true;
    return;
  }

  // Drop random UART garbage; only keep known SIM URCs/replies.
  const bool known =
      (upper == "RING") ||
      (upper == "OK") ||
      (upper == "ERROR") ||
      (upper.indexOf("+CLIP:") >= 0) ||
      (upper.indexOf("+CMT:") >= 0) ||
      (upper.indexOf("NO CARRIER") >= 0) ||
      (upper.indexOf("BUSY") >= 0) ||
      (upper.indexOf("NO ANSWER") >= 0) ||
      (upper.indexOf("CALL READY") >= 0) ||
      (upper.indexOf("SMS READY") >= 0);
  if (!known) {
    return;
  }

  Serial.print("SIM: ");
  Serial.println(upper);

  // Any valid URC/reply indicates UART link is alive now.
  simLinkOk = true;

  if (upper == "RING" || upper.indexOf("+CLIP:") >= 0) {
    if (millis() >= ringDetectArmedAtMs) {
      latchRingDetected("URC");
    }
  }
}
}

void simInit() {
  pinMode(PIN_SIM800_RING, INPUT_PULLUP);
  loadSimPrefs();

  sim800.begin(9600, SERIAL_8N1, PIN_SIM800_RX, PIN_SIM800_TX);
  delay(100);

  const unsigned long now = millis();
  ringDetectArmedAtMs = now + RING_STARTUP_IGNORE_MS;
  ringLowSinceMs = 0;
  lastRingState = digitalRead(PIN_SIM800_RING);
  lastRingPulseMs = now;
  g_ringActive = false;

  // Basic SIM link check for wiring/baud sanity.
  simLinkOk = simSendCmdExpect("AT", "OK", nullptr, 1200);
  if (!simLinkOk) {
    Serial.println("SIM link check failed (AT no response) - verify SIM TX/RX wiring and baud.");
  } else {
    sim800.println("AT+CMGF=1");
    sim800.println("AT+CNMI=2,2,0,0,0");
  }
}

void simHandleOutput() {
  while (sim800.available()) {
    const char c = static_cast<char>(sim800.read());
    if (c == '\n' || c == '\r') {
      if (simLineLen > 0) {
        simLine[simLineLen] = '\0';
        processSimLine(simLine);
        simLineLen = 0;
      }
    } else if (c >= 32 && c <= 126) {
      if (simLineLen < sizeof(simLine) - 1) {
        simLine[simLineLen++] = c;
      } else {
        simLineLen = 0;
      }
    }
  }
}

void simPollRing() {
  const int ringNow = digitalRead(PIN_SIM800_RING);
  const unsigned long now = millis();
  if (now < ringDetectArmedAtMs) {
    lastRingState = ringNow;
    return;
  }

  // RING is pulse-based and often noisy: require stable LOW before latching.
  if (ringNow == LOW) {
    if (ringLowSinceMs == 0) {
      ringLowSinceMs = now;
    }

    if (now - ringLowSinceMs >= RING_LOW_DEBOUNCE_MS) {
      lastRingPulseMs = now;
      if (!g_ringActive) {
        latchRingDetected("RI");
      }
    }
  } else {
    ringLowSinceMs = 0;
    if (g_ringActive && (now - lastRingPulseMs > RING_END_SILENCE_MS)) {
      // Ring considered ended only after no low pulses for a while.
      g_ringActive = false;
      ioFlashSet(false);
    }
  }

  lastRingState = ringNow;

  const unsigned long now2 = millis();
  if (smsRecentFlag && now2 > smsRecentUntilMs) {
    smsRecentFlag = false;
  }

  // If ring came back shortly after PickCall, retry ATA automatically.
  if (g_ringActive &&
      lastAnswerCmdMs > 0 &&
      (now2 - lastAnswerCmdMs) <= ANSWER_RETRY_WINDOW_MS &&
      answerRetryCount < 2 &&
      (now2 - lastAnswerRetryMs) >= ANSWER_RETRY_GAP_MS) {
    lastAnswerRetryMs = now2;
    answerRetryCount++;
    sim800.println("ATA");
    Serial.printf("SIM800 auto-retry ATA #%u\n", (unsigned)answerRetryCount);
  }

  // Recover SIM link if boot-time AT probe failed.
  if (!simLinkOk && (now2 - lastLinkRetryMs >= SIM_LINK_RETRY_MS)) {
    lastLinkRetryMs = now2;
    simLinkOk = simSendCmdExpect("AT", "OK", nullptr, 900);
    if (simLinkOk) {
      Serial.println("SIM link restored");
      sim800.println("AT+CMGF=1");
      sim800.println("AT+CNMI=2,2,0,0,0");
    }
  }
}

bool simIsRingActive() {
  return g_ringActive;
}

bool simIsReady() {
  return simLinkOk;
}

void simSendAT(const String& cmd) {
  Serial.print(">> ");
  Serial.println(cmd);
  sim800.println(cmd);
}

void simMakeCall(const String& number) {
  String n = number;
  n.trim();
  if (n.length() == 0) {
    return;
  }

  sim800.print("ATD");
  sim800.print(n);
  sim800.println(";");
  lastCalledNumber = n;
  saveLastCalled();
  publishNow(MSG_GSM, 0x19, "MakeCall");
}

bool simMakeCallSelected() {
  if (selectedContactIndex < 0 || selectedContactIndex >= SIM_CONTACT_MAX) {
    return false;
  }
  const String number = contacts[selectedContactIndex];
  if (number.length() == 0) {
    return false;
  }
  simMakeCall(number);
  return true;
}

bool simMakeCallLast() {
  if (lastCalledNumber.length() > 0) {
    simMakeCall(lastCalledNumber);
    return true;
  }
  return simMakeCallSelected();
}

void simAnswerCall() {
  // Keep behavior aligned with SIM_TEST: direct ATA on PickCall command.
  sim800.flush();
  sim800.println("ATA");
  delay(120);
  sim800.println("ATA");
  lastAnswerCmdMs = millis();
  lastAnswerRetryMs = 0;
  answerRetryCount = 0;
  ringDetectArmedAtMs = millis() + RING_IGNORE_AFTER_CALL_CMD_MS;
  lastRingPulseMs = millis();
  ringLowSinceMs = 0;
  g_ringActive = false;
  ioFlashSet(false);
  logEvent("SIM800 answer command sent");
  publishNow(MSG_GSM, 0x17, "PickCall");
  publishNow(MSG_EVENT, 0x17, "ACK:PICKCALL");
}

void simHangUp() {
  sim800.println("ATH");
  lastAnswerCmdMs = 0;
  lastAnswerRetryMs = 0;
  answerRetryCount = 0;
  ringDetectArmedAtMs = millis() + RING_IGNORE_AFTER_CALL_CMD_MS;
  lastRingPulseMs = millis();
  ringLowSinceMs = 0;
  g_ringActive = false;
  ioFlashSet(false);
  publishNow(MSG_GSM, 0x18, "EndCall");
}

void simSendSMS(const String& number, const String& message) {
  String n = number;
  n.trim();
  if (n.length() == 0) {
    return;
  }

  sim800.println("AT+CMGF=1");
  delay(250);
  sim800.print("AT+CMGS=\"");
  sim800.print(n);
  sim800.println("\"");
  delay(400);
  sim800.print(message);
  sim800.write(26);
}

bool simConsumeSmsAction(String& action, String& senderNumber) {
  if (smsPendingAction.length() == 0) return false;
  action = smsPendingAction;
  senderNumber = smsPendingSender;
  smsPendingAction = "";
  smsPendingSender = "";
  return true;
}

bool simHasRecentSms() {
  return smsRecentFlag;
}

String simGetContact(int index) {
  if (index < 0 || index >= SIM_CONTACT_MAX) {
    return "";
  }
  return contacts[index];
}

bool simSetContact(int index, const String& number) {
  if (index < 0 || index >= SIM_CONTACT_MAX) {
    return false;
  }

  String n = number;
  n.trim();
  contacts[index] = n;
  if (simPrefsReady) {
    simPrefs.putString(contactKey(index).c_str(), n);
  }
  return true;
}

int simGetSelectedContactIndex() {
  return selectedContactIndex;
}

bool simSetSelectedContactIndex(int index) {
  if (index < 0 || index >= SIM_CONTACT_MAX) {
    return false;
  }
  selectedContactIndex = index;
  saveSelectedIndex();
  return true;
}

String simGetLastCalledNumber() {
  return lastCalledNumber;
}
