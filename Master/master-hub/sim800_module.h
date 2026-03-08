#pragma once

#include <Arduino.h>

void simInit();
void simHandleOutput();
void simPollRing();
bool simIsRingActive();
bool simIsReady();

void simSendAT(const String& cmd);
void simMakeCall(const String& number);
bool simMakeCallSelected();
bool simMakeCallLast();
void simAnswerCall();
void simHangUp();
void simSendSMS(const String& number, const String& message);
bool simConsumeSmsAction(String& action, String& senderNumber);
bool simHasRecentSms();

constexpr int SIM_CONTACT_MAX = 5;
String simGetContact(int index);
bool simSetContact(int index, const String& number);
int simGetSelectedContactIndex();
bool simSetSelectedContactIndex(int index);
String simGetLastCalledNumber();
