#include <HardwareSerial.h>

HardwareSerial sim800(1);

#define SIM800_TX 27
#define SIM800_RX 26

void sendAT(const char* cmd, int waitMs = 1500) {
  Serial.print(">> ");
  Serial.println(cmd);
  sim800.println(cmd);

  long t = millis();
  while (millis() - t < waitMs) {
    while (sim800.available()) {
      char c = sim800.read();
      if (c >= 32 && c <= 126) Serial.write(c);
    }
  }
  Serial.println();
}

void printHelp() {
  Serial.println();
  Serial.println("Available commands:");
  Serial.println("AT");
  Serial.println("SIM");
  Serial.println("NET");
  Serial.println("SIGNAL");
  Serial.println("OPERATOR");
  Serial.println("SMSREADY");
  Serial.println("SENDSMS <num> <msg>");
  Serial.println("CALL <num>");
  Serial.println("ANSWER        -> Answer incoming call");
  Serial.println("HANGUP        -> End / reject call");
  Serial.println("ALL");
  Serial.println("HELP");
  Serial.println();
}

void sendSMS(String number, String message) {
  sendAT("AT+CMGF=1");
  sim800.print("AT+CMGS=\"");
  sim800.print(number);
  sim800.println("\"");
  delay(500);
  sim800.print(message);
  sim800.write(26); // CTRL+Z
}

void makeCall(String number) {
  sim800.print("ATD");
  sim800.print(number);
  sim800.println(";");
}

void answerCall() {
  Serial.println("Answering call...");
  sim800.println("ATA");
}

void hangUp() {
  Serial.println("Hanging up call...");
  sim800.println("ATH");
}

void setup() {
  Serial.begin(115200);
  delay(1000);

  sim800.begin(9600, SERIAL_8N1, SIM800_RX, SIM800_TX);
  delay(4000);

  sendAT("AT");
  sendAT("AT+CLIP=1");     // Enable caller ID

  // 🔊 AUDIO SETTINGS (Balanced)
  sendAT("AT+CLVL=100");   // Speaker volume MAX (0-100)
  sendAT("AT+CMIC=0,8");  // Mic gain balanced (0-15)
  sendAT("AT+CHFA=0");     // Select main audio channel

  Serial.println("=== SIM800 CALL + SMS TEST ===");
  printHelp();
}

void loop() {
  /* ---- GSM OUTPUT ---- */
  while (sim800.available()) {
    char c = sim800.read();
    if (c >= 32 && c <= 126) Serial.write(c);
  }

  /* ---- USER COMMAND ---- */
  if (Serial.available()) {
    String input = Serial.readString();
    input.trim();

    if (input.length() == 0) return;

    Serial.print("CMD: ");
    Serial.println(input);

    String cmd = input;
    cmd.toUpperCase();

    if (cmd == "HELP") {
      printHelp();

    } else if (cmd == "AT") {
      sendAT("AT");

    } else if (cmd == "SIM") {
      sendAT("AT+CPIN?");

    } else if (cmd == "NET") {
      sendAT("AT+CREG?");

    } else if (cmd == "SIGNAL") {
      sendAT("AT+CSQ");

    } else if (cmd == "OPERATOR") {
      sendAT("AT+COPS?");

    } else if (cmd == "SMSREADY") {
      sendAT("AT+CMGF=1");
      sendAT("AT+CNMI=2,2,0,0,0");

    } else if (cmd.startsWith("SENDSMS")) {
      int s1 = input.indexOf(' ');
      int s2 = input.indexOf(' ', s1 + 1);
      if (s2 > 0) {
        sendSMS(
          input.substring(s1 + 1, s2),
          input.substring(s2 + 1)
        );
      }

    } else if (cmd.startsWith("CALL")) {
      makeCall(input.substring(5));

    } else if (cmd == "ANSWER") {
      answerCall();

    } else if (cmd == "HANGUP") {
      hangUp();

    } else if (cmd == "ALL") {
      sendAT("AT");
      sendAT("AT+CPIN?");
      sendAT("AT+CREG?");
      sendAT("AT+CSQ");
      sendAT("AT+COPS?");
    }
  }
}
