#include "console_module.h"

#include "io_module.h"
#include "sim800_module.h"
#include "vc02_module.h"

void consoleHandle() {
  if (!Serial.available()) {
    return;
  }

  String line = Serial.readStringUntil('\n');
  line.trim();
  if (line.length() == 0) {
    return;
  }

  String upper = line;
  upper.toUpperCase();

  if (upper == "HELP") {
    Serial.println("HELP | FLASH ON/OFF | RGB r g b | PATTERN BOOT/IDLE/WIFI/RING | VC GEMINI | CALL num | ANSWER | HANGUP | SMS num msg | AT cmd");
  } else if (upper == "FLASH ON") {
    ioFlashSet(true);
  } else if (upper == "FLASH OFF") {
    ioFlashSet(false);
  } else if (upper.startsWith("RGB ")) {
    int r = 0;
    int g = 0;
    int b = 0;
    if (sscanf(line.c_str(), "RGB %d %d %d", &r, &g, &b) == 3) {
      ioSetRgb(constrain(r, 0, 255), constrain(g, 0, 255), constrain(b, 0, 255));
    }
  } else if (upper == "PATTERN BOOT") {
    ioSetPattern(IO_PATTERN_BOOT);
  } else if (upper == "PATTERN IDLE") {
    ioSetPattern(IO_PATTERN_IDLE);
  } else if (upper == "PATTERN WIFI") {
    ioSetPattern(IO_PATTERN_WIFI_ONLINE);
  } else if (upper == "PATTERN RING") {
    ioSetPattern(IO_PATTERN_RING_ALERT);
  } else if (upper.startsWith("CALL ")) {
    simMakeCall(line.substring(5));
  } else if (upper == "ANSWER") {
    simAnswerCall();
  } else if (upper == "HANGUP") {
    simHangUp();
  } else if (upper.startsWith("SMS ")) {
    const int s = line.indexOf(' ', 4);
    if (s > 0) {
      simSendSMS(line.substring(4, s), line.substring(s + 1));
    }
  } else if (upper.startsWith("AT ")) {
    simSendAT(line.substring(3));
  } else if (upper == "VC GEMINI") {
    Serial.println("Manual VC GeminiListen trigger");
    vcTriggerGeminiListen();
  } else {
    Serial.println("Unknown command. Type HELP");
  }
}
