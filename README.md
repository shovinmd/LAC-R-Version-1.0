# LAC-R_Version 1.0

LAC-R is a multi-node robotics system built around one `Master` ESP32 and multiple device-specific nodes (voice, gesture arm, display UI, sensor/health, and motor control).

## Core Architecture

- `Master/master-hub`: central coordinator (Wi-Fi, ESP-NOW, OTA, web dashboard, GSM/SIM800, RFID, VC-02 voice module).
- `Slave1/STT_Gemini_TTS`: speech pipeline node (mic input -> Whisper STT -> Gemini -> TTS playback).
- `Slave2/Slave2.ino`: gesture + web control for servo arm via PCA9685.
- `NodeMCU_Core/DISPLAY UI/main`: display/UI node (touch navigation, mode selection, camera commands, system link status).
- `Slave4/Slave4.ino`: health/location/sensor node and bridge to UNO (GPS, DHT11, pulse, VL53L0X, ESP-NOW).
- `UNO_Core/UNO_Core.ino`: low-level mobility controller (line follow, obstacle avoid, manual movement with AFMotor + sensors).

## Module Responsibilities

### 1) Master (`Master/master-hub`)

Main firmware: `master-hub.ino`

What it does:
- Initializes all subsystems: I/O, SIM800, VC-02, RFID, Wi-Fi/OTA, ESP-NOW, API server.
- Hosts a web dashboard (mode, health state, link status, node IPs, events).
- Routes mode and command events across nodes.
- Tracks connectivity and drives status LED patterns.
- Handles incoming call/SMS related flow through SIM800.

Important files:
- `app_config.h`: pin map, Wi-Fi/AP settings, OTA, peer MACs, mDNS names.
- `api_module.cpp`: HTTP dashboard + APIs.
- `comms_module.*`: Wi-Fi/ESP-NOW communication and helpers.
- `sim800_module.*`, `vc02_module.*`, `rfid_module.*`, `io_module.*`.

### 2) Slave1 Voice AI Node (`Slave1/STT_Gemini_TTS`)

Main firmware: `STT_Gemini_TTS.ino`

What it does:
- Captures mic audio over I2S.
- Sends audio to Whisper server (`/transcribe`).
- Sends text to Gemini model.
- Sends response text to TTS server (`/tts`) and plays output on I2S speaker.
- Sends status/IP/config events to Master by ESP-NOW.
- Provides local web config page (`/api/config`) for AI host/ports/Gemini key/model.

### 3) Slave2 Gesture Arm Node (`Slave2`)

Main firmware: `Slave2.ino`

What it does:
- Controls 6-servo arm via PCA9685.
- Accepts gesture controller data (`PosePacket`) and maps to arm movement.
- Supports `GESTURE` mode and `WEB_MANUAL` mode from internal web UI.
- Exposes arm controls and camera stream panel through web page.
- Reports status and IP to Master over ESP-NOW.

### 4) Display Node (Slave3) (`NodeMCU_Core/DISPLAY UI/main`)

Main firmware: `main.ino`

What it does:
- Runs ST7735 TFT touch UI (home/menu/mode/camera/settings/locked screens).
- Sends mode/camera/system commands to Master over ESP-NOW.
- Displays live link state (Wi-Fi, ESP-NOW, UART, SIM, etc.).
- Tracks call/SMS state and master status updates.
- Reports its own IP and maintains UI/device state.

Key UI source:
- `src/display/*` screen rendering files.

### 5) Slave4 Sensor + UNO Bridge (`Slave4`)

Main firmware: `Slave4.ino`

What it does:
- Reads GPS (`TinyGPSPlus`), DHT11, pulse sensor, VL53L0X distance.
- Communicates with UNO via UART and monitors UNO heartbeat.
- Sends telemetry/events/status to Master over ESP-NOW.
- Converts system mode commands to UNO commands where needed.
- Hosts local web endpoints for diagnostics/control.

### 6) UNO Motion Controller (`UNO_Core`)

Main firmware: `UNO_Core.ino`

What it does:
- Motor driving with `AFMotor` for differential movement.
- Implements 3 motion modes:
  - `AUTO`: obstacle avoidance with ultrasonic + servo scan.
  - `LINE`: line following using front line sensors.
  - `MANUAL`: direct movement commands from ESP32 bridge.
- Provides sensor logs and `US2` distance feedback over serial.

## Command and Data Flow

- Master <-> Slaves: ESP-NOW packets (`MasterMsg`).
- Master <-> Dashboard clients: HTTP over Wi-Fi.
- Slave4 <-> UNO: UART serial commands and acknowledgements.
- Slave1 <-> AI services: HTTP/TLS requests to Whisper/Gemini/TTS endpoints.
- Display node -> Master: mode/camera command packets.

## Directory Notes

The repo also contains supporting/experimental folders:
- `ESP32Cam_Core`, `automation_core`, `OTA`, `Gemini_core`, `STT_Test`, `TTS_TEST`, `VC02_Core`, etc.

These are useful for testing or standalone development, while the main integrated runtime is the module set listed above.

## Build and Flash (Recommended Order)

1. Flash `UNO_Core/UNO_Core.ino` to Arduino UNO.
2. Flash `Slave4/Slave4.ino` (UNO bridge + sensors).
3. Flash `Master/master-hub/master-hub.ino`.
4. Flash `Slave1/STT_Gemini_TTS/STT_Gemini_TTS.ino`.
5. Flash `Slave2/Slave2.ino`.
6. Flash display node `NodeMCU_Core/DISPLAY UI/main/main.ino`.

After flashing:
- Verify Wi-Fi credentials and peer MACs in config headers.
- Power all nodes, then open Master dashboard (port 80 on Master IP).
- Confirm each slave IP/status appears in Master dashboard.

## Configuration Reminder

Before production use, update hardcoded credentials and API keys:
- Wi-Fi SSID/password
- OTA password
- Gemini API key
- Any static IP/host entries
