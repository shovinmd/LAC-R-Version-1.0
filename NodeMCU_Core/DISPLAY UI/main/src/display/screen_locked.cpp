#include "screen_locked.h"
#include <Adafruit_ST7735.h>

extern Adafruit_ST7735 tft;

static const unsigned char PROGMEM image_device_lock_bits[] = {0x0f,0x80,0x10,0x40,0x27,0x20,0x48,0x90,0x50,0x50,0x50,0x50,0x7f,0xf0,0xc0,0x18,0xa7,0x28,0x88,0x88,0x88,0x88,0x85,0x08,0x85,0x08,0xa2,0x28,0xc0,0x18,0x7f,0xf0};


void drawLockedScreen(void) {
    yield();

    // Layer 1
    tft.setTextColor(0xF206);
    tft.setTextSize(2);
    tft.setTextWrap(false);
    tft.setCursor(30, 33);
    tft.print("LOCKED");
    yield();

    // device_lock
    tft.drawBitmap(59, 61, image_device_lock_bits, 13, 16, 0xFFFF);
    yield();

    // Layer 3
    tft.setTextColor(0x4B1);
    tft.setTextSize(1);
    tft.setCursor(18, 93);
    tft.print("Re-TAG to Unlock");
    yield();

    yield();
}



