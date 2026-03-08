#include "rfid_module.h"

#include <SPI.h>

#include "app_config.h"
#include "app_context.h"
#include "app_types.h"
#include "io_module.h"

namespace {
unsigned long lastRfidPollMs = 0;
const byte kValidUid[4] = {0x24, 0x32, 0xEA, 0xA3};
constexpr byte kValidUidLen = 4;
}

void rfidInit() {
  SPI.begin(PIN_RFID_SCK, PIN_RFID_MISO, PIN_RFID_MOSI, PIN_RFID_SS);
  rfid.PCD_Init();
}

void rfidPoll() {
  if (millis() - lastRfidPollMs < 150) {
    return;
  }
  lastRfidPollMs = millis();

  if (!rfid.PICC_IsNewCardPresent() || !rfid.PICC_ReadCardSerial()) {
    return;
  }

  String uid;
  for (byte i = 0; i < rfid.uid.size; ++i) {
    if (rfid.uid.uidByte[i] < 0x10) uid += '0';
    uid += String(rfid.uid.uidByte[i], HEX);
  }
  uid.toUpperCase();

  const bool validLen = (rfid.uid.size == kValidUidLen);
  bool validUid = validLen;
  for (byte i = 0; validUid && i < kValidUidLen; ++i) {
    if (rfid.uid.uidByte[i] != kValidUid[i]) {
      validUid = false;
    }
  }

  if (validUid) {
    g_lastRfidUid = uid;
    Serial.println("RFID UID OK: " + uid);
    ioSetRgb(0, 0, 0);
    ioRfidNotifyValid();
    publishNow(MSG_RFID, 0, uid);
    ioSignalEvent(90);
  } else {
    Serial.println("RFID UID DENIED: " + uid);
    ioRfidNotifyDenied();
  }

  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();
}
