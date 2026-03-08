#pragma once

#include <Arduino.h>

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
