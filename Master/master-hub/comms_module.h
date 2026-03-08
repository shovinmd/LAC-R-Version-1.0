#pragma once

#include <Arduino.h>

void commsInitWiFiAndOta();
void commsInitEspNow();
void commsHandleOta();
bool commsIsStaConnected();
bool commsIsEspNowReady();
bool commsHasStaCredentials();
const String& commsGetStaSsid();
void commsSetStaCredentials(const String& ssid, const String& pass);
bool commsConnectSta(unsigned long timeoutMs = 12000);
int commsScanNetworks();
int commsGetScanCount();
String commsGetScanSsid(int index);
int32_t commsGetScanRssi(int index);
bool commsGetScanOpen(int index);
bool commsSendCameraCommand(const String& command, uint8_t code = 0);
const String& commsGetCameraHost();
uint16_t commsGetCameraPort();
void commsSetCameraEndpoint(const String& host, uint16_t port);
void commsRequestTempSmsOnNextReading();
void commsRequestGpsSmsOnNextReading();
String commsResolveHostCached(const String& host, bool allowLookup = true);
void commsSetHealthModeFlag(bool enabled);
void commsNotifyHealthStopped();
