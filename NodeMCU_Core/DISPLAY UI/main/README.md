# Display Node (Slave3 UI) (`DISPLAY UI/main`)

TFT touch interface node for user controls and status.

## Main Firmware

- `main.ino`

## Responsibilities

- Renders multi-screen UI (home, menu, mode, camera, settings, lock).
- Sends mode/camera commands to Master via ESP-NOW.
- Shows connectivity state and core status values.
- Tracks command/session state from Master updates.

## Display and Input Wiring

TFT ST7735:
- `CS=D2`
- `DC=D1`
- `MOSI=D7`
- `SCK=D5`
- `RST=D3`

Touch buttons:
- `UP=D0`
- `DOWN=D6`
- `SELECT=D4`

Status LED:
- `D8`

## Dependencies

- ESP8266 core (NodeMCU target)
- `Adafruit_GFX`, `Adafruit_ST7735`, `SPI`
- ESP-NOW support (`espnow.h` on ESP8266)
- `ESP8266WiFi`, `ESP8266WebServer`

## Build and Flash

1. Open `main.ino` under `NodeMCU_Core/DISPLAY UI/main`.
2. Select NodeMCU/ESP8266 board.
3. Compile and upload.

## Quick Test

1. Boot display and verify startup flow.
2. Navigate with touch keys.
3. Send a mode command from UI and verify Master reaction.
4. Confirm home screen updates with link status.
