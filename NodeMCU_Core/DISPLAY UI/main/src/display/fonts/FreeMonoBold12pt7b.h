#pragma once

#include <Adafruit_GFX.h>

static const uint8_t FreeMonoBold12pt7bBitmaps[] PROGMEM = {0x00};
static const GFXglyph FreeMonoBold12pt7bGlyphs[] PROGMEM = {
  {0, 0, 0, 0, 0, 0}
};

static const GFXfont FreeMonoBold12pt7b PROGMEM = {
  (uint8_t*)FreeMonoBold12pt7bBitmaps,
  (GFXglyph*)FreeMonoBold12pt7bGlyphs,
  0x20, 0x20, 0
};
