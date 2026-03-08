#pragma once
void drawHomeScreen();
void drawHomeScreen(const char* modeText);
void drawHomeScreen(const char* modeText, const char* cameraText);
void drawHomeScreen(const char* modeText, const char* cameraText, const char* smsText);
void drawHomeScreen(const char* modeText, const char* cameraText, const char* smsText, bool wifiOk, bool uartOk, bool vc02Ok);
void drawHomeScreen(const char* modeText, const char* cameraText, const char* smsText, bool wifiOk, bool uartOk, bool vc02Ok, const char* masterIp);
void drawHomeScreen(const char* modeText, const char* cameraText, const char* smsText, bool wifiOk, bool uartOk, bool vc02Ok, const char* masterIp, const char* nodeIp);
