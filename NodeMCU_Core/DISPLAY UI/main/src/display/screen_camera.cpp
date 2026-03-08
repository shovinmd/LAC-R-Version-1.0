#include "screen_camera.h"

#include <Adafruit_ST7735.h>

extern Adafruit_ST7735 tft;

static int cameraCheckY(uint8_t selectedIndex) {
  if (selectedIndex == 0) return 37;
  if (selectedIndex == 1) return 58;
  return 79;
}

static void drawCameraCheck(uint8_t selectedIndex, uint16_t color) {
  tft.setTextSize(2);
  tft.setTextColor(color, ST77XX_BLACK);
  tft.setCursor(8, cameraCheckY(selectedIndex));
  tft.print(">");
  tft.setTextSize(1);
}

void drawCameraScreen() {
  drawCameraScreen(0);
}

void drawCameraScreen(uint8_t selectedIndex) {
  yield();
  tft.fillScreen(ST77XX_BLACK);
  tft.setTextSize(1);
  tft.setTextWrap(false);

  tft.setTextColor(0x3A96);
  tft.setCursor(34, 12);
  tft.print("CAMERA MENU");

  tft.drawRect(22, 33, 88, 16, 0x3A96);
  tft.drawRect(22, 54, 88, 16, 0x3A96);
  tft.drawRect(22, 75, 88, 16, 0x3A96);

  tft.setTextColor(ST77XX_WHITE);
  tft.setCursor(32, 38);
  tft.print("STREAM ON");
  tft.setCursor(30, 59);
  tft.print("STREAM OFF");
  tft.setCursor(38, 80);
  tft.print("CAPTURE");

  tft.setTextColor(0x4B1);
  tft.setCursor(34, 110);
  tft.print("SELECT");

  drawCameraCheck(selectedIndex, 0x4B1);
  yield();
}

void updateCameraSelection(uint8_t previousIndex, uint8_t selectedIndex) {
  if (previousIndex == selectedIndex) return;
  drawCameraCheck(previousIndex, ST77XX_BLACK);
  drawCameraCheck(selectedIndex, 0x4B1);
  yield();
}
