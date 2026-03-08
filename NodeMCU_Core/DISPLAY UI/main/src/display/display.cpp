#include "display.h"
#include "screen_boot.h"
#include "screen_auth.h"
#include "screen_connection.h"
#include "screen_corecheck.h"
#include "screen_locked.h"
#include "screen_home.h"
#include "screen_menu.h"
#include "screen_mode.h"
#include "screen_settings.h"

extern Adafruit_ST7735 tft;

void displayInit() {
  tft.initR(INITR_REDTAB);
  tft.setRotation(0);
  tft.setAddrWindow(0, 0, 128, 128);
}

void drawScreen(ScreenID id) {
  yield(); // keep WDT happy during heavy drawing
  yield();
  tft.fillScreen(ST77XX_BLACK);
  yield();

  switch (id) {
    case SCREEN_BOOT:        drawBootScreen(); break;
    case SCREEN_AUTH:        drawAuthScreen(); break;
    case SCREEN_CONNECTION:  drawConnectionScreen(); break;
    case SCREEN_CORECHECK:   drawCoreCheckScreen(); break;
    case SCREEN_LOCKED:      drawLockedScreen(); break;
    case SCREEN_HOME:        drawHomeScreen(); break;
    case SCREEN_MENU:        drawMenuScreen(); break;
    case SCREEN_MODE:        drawModeScreen(); break;
    case SCREEN_SETTINGS:    drawSettingsScreen(); break;
  }
  yield();
}
