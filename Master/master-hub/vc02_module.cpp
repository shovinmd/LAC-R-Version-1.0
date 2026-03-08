#include "vc02_module.h"

#include "app_config.h"
#include "app_context.h"
#include "app_types.h"
#include "comms_module.h"
#include "io_module.h"
#include "sim800_module.h"

namespace {
uint8_t vcState = 0;
char uartLine[64];
uint8_t uartLineLen = 0;
unsigned long lastGeminiListenCmdMs = 0;

void sendSlaveCommand(const String& cmd) {
  vcSerial.println(cmd);
  Serial.print("UART->SLAVE: ");
  Serial.println(cmd);
}

void sendModeToSlave2AndSlave4(const String& modeCmd, uint8_t code) {
  sendSlaveCommand(modeCmd);           // Slave2/UNO over UART
  publishNow(MSG_EVENT, code, modeCmd);  // Slave4 over ESP-NOW
}

void sendAutomationCommand(uint8_t code, const String& textCmd) {
  publishTo(AUTOMATION_SLAVE_MAC, MSG_VC02, code, textCmd);
  publishTo(AUTOMATION_SLAVE_MAC, MSG_EVENT, code, textCmd);
  // Broadcast fallback for channel/peer edge cases.
  publishNow(MSG_VC02, code, textCmd);
  publishNow(MSG_EVENT, code, textCmd);
}

String vcCommandName(uint8_t cmd) {
  switch (cmd) {
    case 0x02: return "TurnOn";
    case 0x03: return "MoveForward";
    case 0x04: return "MoveBack";
    case 0x05: return "TurnLeft";
    case 0x06: return "TurnRight";
    case 0x07: return "Stop";
    case 0x08: return "HandUp";
    case 0x09: return "HandDown";
    case 0x0C: return "FanOn";
    case 0x0D: return "FanOff";
    case 0x0E: return "LightOn";
    case 0x0F: return "LightOff";
    case 0x10: return "HomeRoomLight";
    case 0x11: return "HomeLivingLight";
    case 0x12: return "OpenMainDoor";
    case 0x13: return "CheckTemperature";
    case 0x14: return "AutoMode";
    case 0x15: return "EventOn";
    case 0x16: return "EventOff";
    case 0x17: return "PickCall";
    case 0x18: return "EndCall";
    case 0x19: return "MakeCall";
    case 0x1A: return "SendLocation";
    case 0x1B: return "CameraOn";
    case 0x1C: return "CameraOff";
    case 0x1D: return "TakePhoto";
    case 0x1E: return "Exit";
    case 0x20: return "Shutdown";
    case 0x21: return "GeminiListen";
    default: return "Unknown";
  }
}

void vcHandleCmd(uint8_t cmd) {
  // VC02 can emit duplicate frames; suppress repeated Gemini trigger bursts.
  if (cmd == 0x21) {
    const unsigned long now = millis();
    if (now - lastGeminiListenCmdMs < 3500UL) {
      Serial.println("VC02 CMD: 0x21 duplicate ignored");
      return;
    }
    lastGeminiListenCmdMs = now;
  }

  const String name = vcCommandName(cmd);
  g_lastVcCmd = cmd;
  g_lastVcName = name;
  Serial.printf("VC02 CMD: 0x%02X -> %s\n", cmd, name.c_str());
  publishNow(MSG_VC02, cmd, name);
  ioSignalEvent(120);

  // Master-decide routing for every VC-02 command.
  switch (cmd) {
    case 0x02: // TurnOn
      setActiveMode("MODE:AUTO");
      sendSlaveCommand("MODE:AUTO");
      break;

    case 0x03: // MoveForward
      setActiveMode("MODE:MANUAL");
      sendModeToSlave2AndSlave4("MODE:MANUAL", cmd);
      sendSlaveCommand("MOVE:F");
      break;
    case 0x04: // MoveBack
      setActiveMode("MODE:MANUAL");
      sendModeToSlave2AndSlave4("MODE:MANUAL", cmd);
      sendSlaveCommand("MOVE:B");
      break;
    case 0x05: // TurnLeft
      setActiveMode("MODE:MANUAL");
      sendModeToSlave2AndSlave4("MODE:MANUAL", cmd);
      sendSlaveCommand("MOVE:L");
      break;
    case 0x06: // TurnRight
      setActiveMode("MODE:MANUAL");
      sendModeToSlave2AndSlave4("MODE:MANUAL", cmd);
      sendSlaveCommand("MOVE:R");
      break;
    case 0x07: // Stop
      setActiveMode("MODE:MANUAL");
      sendModeToSlave2AndSlave4("MODE:MANUAL", cmd);
      sendSlaveCommand("MOVE:S");
      break;

    case 0x08: // HandUp
      sendSlaveCommand("ARM:UP");
      break;
    case 0x09: // HandDown
      sendSlaveCommand("ARM:DOWN");
      break;

    case 0x0C: // FanOn
      sendSlaveCommand("FAN:ON");
      break;
    case 0x0D: // FanOff
      sendSlaveCommand("FAN:OFF");
      break;

    case 0x0E: // LightOn
      ioFlashSet(true);
      sendSlaveCommand("LIGHT:ON");
      sendAutomationCommand(cmd, "LIGHT:ON");
      break;
    case 0x0F: // LightOff
      ioFlashSet(false);
      sendSlaveCommand("LIGHT:OFF");
      sendAutomationCommand(cmd, "LIGHT:OFF");
      break;

    case 0x10: // HomeRoomLight
      sendSlaveCommand("HOME:ROOM_LIGHT");
      sendAutomationCommand(cmd, "HOME:ROOM_LIGHT");
      break;
    case 0x11: // HomeLivingLight
      sendSlaveCommand("HOME:LIVING_LIGHT");
      sendAutomationCommand(cmd, "HOME:LIVING_LIGHT");
      break;
    case 0x12: // OpenMainDoor
      sendSlaveCommand("HOME:OPEN_MAIN_DOOR");
      sendAutomationCommand(cmd, "HOME:OPEN_MAIN_DOOR");
      break;
    case 0x13: // CheckTemperature
      commsRequestTempSmsOnNextReading();
      publishTo(SLAVE4_MAC, MSG_EVENT, 0x13, "SENSOR:TEMP");
      publishNow(MSG_EVENT, 0x13, "ACK:SENSOR:TEMP");
      break;

    case 0x14: // AutoMode
      setActiveMode("MODE:AUTO");
      sendSlaveCommand("MODE:AUTO");
      break;

    case 0x15: // EventOn
      sendSlaveCommand("EVENT:ON");
      break;
    case 0x16: // EventOff
      sendSlaveCommand("EVENT:OFF");
      break;

    case 0x17: // PickCall
      simAnswerCall();
      break;
    case 0x18: // EndCall
      simHangUp();
      break;
    case 0x19: // MakeCall
      simMakeCallLast();
      break;

    case 0x1A: // SendLocation
      commsRequestGpsSmsOnNextReading();
      publishTo(SLAVE4_MAC, MSG_EVENT, 0x1A, "GPS:SEND_LOCATION");
      publishNow(MSG_EVENT, 0x1A, "ACK:GPS:SEND_LOCATION");
      break;

    case 0x1B: // CameraOn
      sendSlaveCommand("CAMERA:ON");
      commsSendCameraCommand("CAMERA:ON", 0x1B);
      break;
    case 0x1C: // CameraOff
      sendSlaveCommand("CAMERA:OFF");
      commsSendCameraCommand("CAMERA:OFF", 0x1C);
      break;
    case 0x1D: // TakePhoto
      ioFlashBreathFor(5000);
      Serial.println("VC02 TakePhoto trigger -> camera + vision relay");
      sendSlaveCommand("CAMERA:CAPTURE");
      commsSendCameraCommand("CAMERA:CAPTURE", 0x1D);
      break;

    case 0x1E: // Exit
      sendSlaveCommand("MOVE:S");
      break;

    case 0x20: // Shutdown
      sendSlaveCommand("SYSTEM:SHUTDOWN");
      break;

    case 0x21: // GeminiListen
      sendSlaveCommand("AI:LISTEN");
      // Direct unicast to STT slave for reliability + existing broadcast path.
      publishTo(SLAVE1_STT_MAC, MSG_VC02, 0x21, "GeminiListen");
      publishTo(SLAVE1_STT_MAC, MSG_EVENT, 0x21, "AI:LISTEN");
      Serial.println("ESP-NOW direct -> Slave1 GeminiListen");
      break;

    default:
      break;
  }
}

void handleUartLine(const char* line) {
  String upper = String(line);
  upper.trim();
  upper.toUpperCase();
  if (upper.length() == 0) {
    return;
  }

  if (upper.indexOf("READY:UNO") >= 0) {
    const bool wasReady = g_unoReady;
    g_unoReady = true;
    g_unoLastReadyMs = millis();
    if (!wasReady) {
      logEvent("UNO ready via UART");
    }
  }

  // Some VC02 firmware builds emit text tokens instead of frame code 0x21 for Gemini listen.
  // Accept common spellings/typos and map them to the same command path.
  const bool hasGeminiWord = (upper.indexOf("GEMINI") >= 0) || (upper.indexOf("GEMNI") >= 0);
  const bool hasListenWord = (upper.indexOf("LISTEN") >= 0) || (upper.indexOf("LISTN") >= 0) ||
                             (upper.indexOf("LIST") >= 0) || (upper.indexOf("ISTEM") >= 0);
  if (hasGeminiWord && hasListenWord) {
    vcHandleCmd(0x21);
    return;
  }

  if (upper.indexOf("AI:LISTEN") >= 0 || upper.indexOf("GEMINILISTEN") >= 0) {
    vcHandleCmd(0x21);
    return;
  }

  // Fallback for VC02 text outputs where binary frame may be missing.
  if (upper.indexOf("PICKCALL") >= 0 || upper.indexOf("PICK CALL") >= 0 ||
      upper.indexOf("ANSWER") >= 0 || upper.indexOf("ATTEND") >= 0) {
    vcHandleCmd(0x17);
    return;
  }
  if (upper.indexOf("ENDCALL") >= 0 || upper.indexOf("END CALL") >= 0 ||
      upper.indexOf("HANGUP") >= 0 || upper.indexOf("HANG UP") >= 0) {
    vcHandleCmd(0x18);
    return;
  }
  if (upper.indexOf("MAKECALL") >= 0 || upper.indexOf("MAKE CALL") >= 0) {
    vcHandleCmd(0x19);
    return;
  }
  if (upper.indexOf("SENDLOCATION") >= 0 || upper.indexOf("SEND LOCATION") >= 0) {
    vcHandleCmd(0x1A);
    return;
  }
}
}

void vcInit() {
  vcSerial.begin(9600, SERIAL_8N1, PIN_VC02_RX, PIN_VC02_TX);
}

void vcForwardModeOverride(const String& modeText) {
  String upper = modeText;
  upper.trim();
  upper.toUpperCase();
  if (upper == "AUTO" || upper == "MODE:AUTO") {
    setActiveMode("MODE:AUTO");
    sendSlaveCommand("MODE:AUTO");
  } else if (upper == "LINE" || upper == "MODE:LINE") {
    setActiveMode("MODE:LINE");
    sendSlaveCommand("MODE:LINE");
  } else if (upper == "MANUAL" || upper == "MODE:MANUAL") {
    setActiveMode("MODE:MANUAL");
    sendSlaveCommand("MODE:MANUAL");
  } else if (upper == "GESTURE" || upper == "MODE:GESTURE") {
    setActiveMode("MODE:GESTURE");
    sendSlaveCommand("MODE:MANUAL");
  } else if (upper == "HEALTH" || upper == "MODE:HEALTH") {
    setActiveMode("MODE:HEALTH");
    sendSlaveCommand("MODE:HEALTH");
  } else if (upper == "LOCATION" || upper == "MODE:LOCATION") {
    setActiveMode("MODE:LOCATION");
    sendSlaveCommand("MODE:LOCATION");
  } else if (upper == "MAP" || upper == "MODE:MAP") {
    setActiveMode("MODE:MAP");
    sendSlaveCommand("MODE:MAP");
  } else if (upper == "EMERGENCY" || upper == "MODE:EMERGENCY") {
    setActiveMode("MODE:EMERGENCY");
    sendSlaveCommand("MOVE:S");
  }
}

void vcHandleFrames() {
  while (vcSerial.available()) {
    const uint8_t b = static_cast<uint8_t>(vcSerial.read());
    g_uartReady = true;
    g_uartLastRxMs = millis();

    if (b == '\n' || b == '\r') {
      if (uartLineLen > 0) {
        uartLine[uartLineLen] = '\0';
        handleUartLine(uartLine);
        uartLineLen = 0;
      }
    } else if (b >= 32 && b <= 126) {
      if (uartLineLen < sizeof(uartLine) - 1) {
        uartLine[uartLineLen++] = static_cast<char>(b);
      } else {
        uartLineLen = 0;
      }
    }

    switch (vcState) {
      case 0:
        vcState = (b == 0xAA) ? 1 : 0;
        break;
      case 1:
        vcState = (b == 0x55) ? 2 : 0;
        break;
      case 2:
        vcState = (b == 0x01) ? 3 : 0;
        break;
      case 3:
        vcHandleCmd(b);
        vcState = 0;
        break;
      default:
        vcState = 0;
        break;
    }
  }
}

void vcTriggerGeminiListen() {
  vcHandleCmd(0x21);
}
