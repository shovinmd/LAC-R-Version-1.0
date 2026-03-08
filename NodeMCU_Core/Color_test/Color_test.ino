#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>

// ================= TFT PIN CONFIG =================
#define TFT_CS   D2
#define TFT_DC   D1
#define TFT_MOSI D7
#define TFT_SCK  D5
#define TFT_RST  -1

Adafruit_ST7735 tft = Adafruit_ST7735(
  TFT_CS, TFT_DC, TFT_MOSI, TFT_SCK, TFT_RST
);

// ================= COLOR TEST FUNCTION =================

void showColor(uint16_t color, const char* name) {
  tft.fillScreen(color);

  tft.setTextColor(ST77XX_WHITE);
  tft.setTextSize(2);
  tft.setTextWrap(false);
  tft.setCursor(10, 55);
  tft.print(name);

  delay(1200);
}

// ================= SETUP =================

void setup() {
  delay(200);

  // 🔒 LOCKED CONFIG (already tested)
  tft.initR(INITR_REDTAB);
  tft.setRotation(0);
  tft.setAddrWindow(0, 0, 128, 128);

  tft.fillScreen(ST77XX_BLACK);
}

// ================= LOOP =================

void loop() {

  // ===== BASIC COLORS =====
  showColor(ST77XX_BLACK,   "BLACK");
  showColor(ST77XX_WHITE,   "WHITE");
  showColor(ST77XX_RED,     "RED");
  showColor(ST77XX_GREEN,   "GREEN");
  showColor(ST77XX_BLUE,    "BLUE");
  showColor(ST77XX_YELLOW,  "YELLOW");
  showColor(ST77XX_CYAN,    "CYAN");
  showColor(ST77XX_MAGENTA, "MAGENTA");

  // ===== GRAYS =====
  showColor(tft.color565(40,40,40),   "DARK GRAY");
  showColor(tft.color565(80,80,80),   "GRAY");
  showColor(tft.color565(160,160,160),"LIGHT GRAY");

  // ===== BLUES =====
  showColor(tft.color565(0,80,160),   "DARK BLUE");
  showColor(tft.color565(30,144,255), "SKY BLUE");
  showColor(tft.color565(0,122,204),  "UI BLUE");

  // ===== GREENS =====
  showColor(tft.color565(0,255,0),    "NEON GREEN");
  showColor(tft.color565(0,180,120),  "MINT GREEN");
  showColor(tft.color565(0,120,0),    "DARK GREEN");

  // ===== REDS =====
  showColor(tft.color565(255,0,0),    "PURE RED");
  showColor(tft.color565(200,40,40),  "SOFT RED");
  showColor(tft.color565(120,0,0),    "DARK RED");

  // ===== YELLOW / ORANGE =====
  showColor(tft.color565(255,255,0),  "YELLOW");
  showColor(tft.color565(255,165,0),  "ORANGE");
  showColor(tft.color565(255,200,80), "WARM YELLOW");

  // ===== PURPLE / PINK =====
  showColor(tft.color565(180,0,255),  "PURPLE");
  showColor(tft.color565(255,20,147), "PINK");

  // ===== END MARKER =====
  showColor(ST77XX_BLACK, "RESTART");
}
