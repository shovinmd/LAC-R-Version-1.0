#define VC_RX 16
#define VC_TX 17

HardwareSerial vcSerial(2);

uint8_t state = 0;
uint8_t cmd = 0;

void setup() {
  Serial.begin(115200);
  vcSerial.begin(9600, SERIAL_8N1, VC_RX, VC_TX);
  Serial.println("=== LACO MASTER TEST MODE ===");
}

void loop() {

  while (vcSerial.available()) {

    uint8_t byteIn = vcSerial.read();

    switch (state) {

      case 0:
        if (byteIn == 0xAA) state = 1;
        break;

      case 1:
        if (byteIn == 0x55) state = 2;
        else state = 0;
        break;

      case 2:
        if (byteIn == 0x01) state = 3;
        else state = 0;
        break;

      case 3:
        cmd = byteIn;
        printCommand(cmd);
        state = 0;
        break;
    }
  }
}

void printCommand(uint8_t cmd) {

  Serial.print("HEX: AA 55 01 ");
  Serial.println(cmd, HEX);

  switch (cmd) {

    case 0x02: Serial.println("TurnOn OK"); break;
    case 0x03: Serial.println("MoveForward OK"); break;
    case 0x04: Serial.println("MoveBack OK"); break;
    case 0x05: Serial.println("TurnLeft OK"); break;
    case 0x06: Serial.println("TurnRight OK"); break;
    case 0x07: Serial.println("Stop OK"); break;

    case 0x08: Serial.println("HandUp OK"); break;
    case 0x09: Serial.println("HandDown OK"); break;

    case 0x0C: Serial.println("FanOn OK"); break;
    case 0x0D: Serial.println("FanOff OK"); break;

    case 0x0E: Serial.println("LightOn OK"); break;
    case 0x0F: Serial.println("LightOff OK"); break;

    case 0x10: Serial.println("HomeRoomLight OK"); break;
    case 0x11: Serial.println("HomeLivingLight OK"); break;
    case 0x12: Serial.println("OpenMainDoor OK"); break;
    case 0x13: Serial.println("CheckTemperature OK"); break;

    case 0x14: Serial.println("AutoMode OK"); break;

    case 0x15: Serial.println("EventOn OK"); break;
    case 0x16: Serial.println("EventOff OK"); break;

    case 0x17: Serial.println("PickCall OK"); break;
    case 0x18: Serial.println("EndCall OK"); break;
    case 0x19: Serial.println("MakeCall OK"); break;

    case 0x1A: Serial.println("SendLocation OK"); break;

    case 0x1B: Serial.println("CameraOn OK"); break;
    case 0x1C: Serial.println("CameraOff OK"); break;
    case 0x1D: Serial.println("TakePhoto OK"); break;

    case 0x1E: Serial.println("Exit OK"); break;

    case 0x20: Serial.println("Shutdown OK"); break;

    case 0x21: Serial.println("GeminiListen OK"); break;

    default:
      Serial.println("Unknown Command !!!");
      break;
  }

  Serial.println("---------------------------");
}
