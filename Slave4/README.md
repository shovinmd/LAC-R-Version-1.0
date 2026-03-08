# Slave4 Sensor + UNO Bridge (`Slave4`)

Sensor aggregation node and serial bridge to UNO motor controller.

## Main Firmware

- `Slave4.ino`

## Responsibilities

- Reads GPS, DHT11, pulse sensor, and VL53L0X distance.
- Bridges commands/events between Master and UNO over UART.
- Maintains UNO heartbeat (`PING`/timeout behavior).
- Sends telemetry/events/IP via ESP-NOW.
- Hosts local diagnostics web interface.

## Hardware Pins (from `slave4_config.h`)

- GPS UART: `RX=16`, `TX=17`
- UNO UART: `RX=27`, `TX=26`
- VL53L0X I2C: `SDA=21`, `SCL=22`
- DHT11: `GPIO4`
- Pulse sensor ADC: `GPIO34`
- Pulse control: `GPIO19`
- Status LED: `GPIO2`

Serial rates:
- Monitor: `115200`
- GPS: `9600`
- UNO: `9600`

## Dependencies

- ESP32 core
- `WiFi`, `WebServer`, `esp_now`
- `TinyGPSPlus`, `DHT`
- `Adafruit_VL53L0X`

## Build and Flash

1. Open `Slave4.ino`.
2. Confirm pin config in `slave4_config.h`.
3. Select ESP32 board + COM port.
4. Compile and upload.

## Quick Test

1. Verify serial output shows sensor activity.
2. Confirm UNO readiness/heartbeat messages.
3. Check Master dashboard receives Slave4 IP and telemetry.
4. Test mode changes (`AUTO`, `LINE`, `MANUAL`, `HEALTH`, `LOCATION`).
