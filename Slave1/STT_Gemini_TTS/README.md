# Slave1 STT + Gemini + TTS (`STT_Gemini_TTS`)

Voice AI processing node.

## Main Firmware

- `STT_Gemini_TTS.ino`

## Responsibilities

- Records microphone audio over I2S.
- Sends WAV audio to Whisper server (`/transcribe`).
- Sends transcript to Gemini model.
- Sends generated text to TTS server (`/tts`) and plays output.
- Reports events/IP/config updates to Master via ESP-NOW.
- Provides local config UI on HTTP port `80`.

## Network/AI Endpoints

Default runtime config (editable from web UI):
- AI host
- Whisper port/path
- TTS port/path
- Gemini API key/model

API endpoints:
- `GET /api/config`
- `POST /api/config`

## I2S Pins

- MIC: `BCLK=18`, `LRC=17`, `DIN=15`
- SPEAKER: `BCLK=27`, `LRC=26`, `DOUT=25`
- Status LED: `GPIO2`

## Dependencies

- ESP32 core
- `WiFi`, `WiFiClientSecure`, `WebServer`, `Preferences`
- `ArduinoJson`
- `driver/i2s.h`
- `esp_now`

## Build and Flash

1. Open `STT_Gemini_TTS.ino`.
2. Select ESP32 board and COM port.
3. Compile and upload.
4. Open serial monitor (`115200`) and confirm Wi-Fi + ESP-NOW ready.

## Quick Test

1. Open `http://<slave1-ip>/`.
2. Set AI host/ports and Gemini key/model.
3. Trigger voice pipeline command from Master.
4. Confirm STT response and TTS playback.

## Notes

- Move API keys out of source for production use.
