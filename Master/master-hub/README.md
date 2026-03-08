# Master Hub (`master-hub`)

Central coordinator for LAC-R.

## Main Firmware

- `master-hub.ino`

## Responsibilities

- Boots and manages Wi-Fi STA/AP, ESP-NOW, OTA, mDNS.
- Hosts web dashboard and control APIs (port 80).
- Routes mode/command events to slave nodes.
- Handles SIM800 (call/SMS), VC-02 voice module, RFID events.
- Drives RGB/status LED patterns.

## Key Files

- `app_config.h`: GPIO map, Wi-Fi credentials, OTA, peer MACs.
- `api_module.cpp`: dashboard + `/api/*` handlers.
- `comms_module.*`: network, ESP-NOW, hostname resolve.
- `sim800_module.*`, `vc02_module.*`, `rfid_module.*`, `io_module.*`.

## Hardware Pins (from `app_config.h`)

- SIM800 UART: `RX=16`, `TX=17`, `RING=27`
- VC-02 UART: `RX=25`, `TX=26`
- RGB LED: `R=14`, `G=disabled`, `B=13`
- Status/flash/indicator: `32`, `33`, `21`, `22`, `2`, `15`
- RFID MFRC522: `SS=5`, `SCK=18`, `MISO=19`, `MOSI=23`, `RST=4`

## Dependencies

- ESP32 core
- `WiFi`, `WebServer`, `HTTPClient`, `Preferences`
- `ArduinoJson`
- `esp32cam` (included in project)

## Build and Flash

1. Open `master-hub.ino` in Arduino IDE.
2. Select ESP32 board + correct COM port.
3. Verify credentials and peer MACs in `app_config.h`.
4. Compile and upload.

## Quick Test

1. Open serial monitor at `115200`.
2. Confirm `Master hub ready`.
3. Open `http://<master-ip>/` and check dashboard status.
4. Verify mode button actions propagate to slaves.

## Notes

- Change hardcoded Wi-Fi, OTA password, and any production secrets before deployment.
