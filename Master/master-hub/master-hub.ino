#include "api_module.h"
#include "comms_module.h"
#include "console_module.h"
#include "io_module.h"
#include "rfid_module.h"
#include "sim800_module.h"
#include "vc02_module.h"

void setup() {
  Serial.begin(115200);
  delay(500);

  ioInit();
  simInit();
  vcInit();
  rfidInit();

  commsInitWiFiAndOta();
  commsInitEspNow();
  apiInit();
  ioSetPattern(commsIsStaConnected() ? IO_PATTERN_WIFI_ONLINE : IO_PATTERN_IDLE);

  simSendAT("AT");
  simSendAT("AT+CLIP=1");
  simSendAT("AT+CMGF=1");
  simSendAT("AT+CNMI=2,2,0,0,0");

  Serial.println("Master hub ready");
}

void loop() {
  commsHandleOta();
  apiHandle();
  consoleHandle();
  vcHandleFrames();
  simHandleOutput();
  simPollRing();
  if (simIsRingActive()) {
    ioSetPattern(IO_PATTERN_RING_ALERT);
  } else {
    ioSetPattern(commsIsStaConnected() ? IO_PATTERN_WIFI_ONLINE : IO_PATTERN_IDLE);
  }
  rfidPoll();
  ioUpdate();
}
