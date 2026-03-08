# Slave2 Gesture Arm (`Slave2`)

Servo arm control node (gesture + web manual).

## Main Firmware

- `Slave2.ino`

## Responsibilities

- Drives 6 servos through PCA9685.
- Receives controller pose data and maps to arm joints.
- Supports `GESTURE` and `WEB_MANUAL` control modes.
- Hosts local web control panel and camera stream preview.
- Reports status/IP to Master via ESP-NOW.

## Hardware Pins

- I2C (PCA9685): `SDA=21`, `SCL=22`
- Status LED: `GPIO2`

PCA9685 channels:
- `0` Right Shoulder
- `1` Right Elbow
- `2` Right Grip
- `3` Left Shoulder
- `4` Left Elbow
- `5` Left Grip

## Dependencies

- ESP32 core
- `WiFi`, `WebServer`, `esp_now`, `esp_wifi`
- `Wire`
- `Adafruit_PWMServoDriver`

## Build and Flash

1. Open `Slave2.ino`.
2. Select ESP32 board + COM port.
3. Verify MAC addresses and Wi-Fi values in file.
4. Compile and upload.

## Quick Test

1. Open `http://<slave2-ip>/`.
2. Switch between Gesture and Web Manual mode.
3. Move sliders/buttons and verify servo response.
4. Confirm Master receives IP/status updates.
