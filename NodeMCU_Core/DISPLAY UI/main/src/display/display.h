#pragma once

#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>

enum ScreenID {
  SCREEN_BOOT,
  SCREEN_AUTH,
  SCREEN_CONNECTION,
  SCREEN_CORECHECK,
  SCREEN_LOCKED,
  SCREEN_HOME,
  SCREEN_MENU,
  SCREEN_MODE,
  SCREEN_SETTINGS
};

void displayInit();
void drawScreen(ScreenID id);
