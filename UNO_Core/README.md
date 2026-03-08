# UNO Core (`UNO_Core`)

Low-level motor and obstacle/line/manual control firmware.

## Main Firmware

- `UNO_Core.ino`

## Responsibilities

- Drives 4 DC motors through Adafruit Motor Shield (`AFMotor`).
- Supports three movement modes:
  - `AUTO` obstacle avoidance
  - `LINE` line following
  - `MANUAL` direct move commands
- Sends periodic sensor logs over serial.
- Replies to ESP32 bridge commands and heartbeat (`PING` -> `ACK:PONG`).

## Hardware Mapping

Sensors:
- Line sensors: `A0`, `A1`
- Rear IR: `A2`, `A3`
- Ultrasonic 1 (AUTO): `TRIG=A4`, `ECHO=A5`
- Ultrasonic 2 (MANUAL safety/report): `TRIG=8`, `ECHO=10`

Servo:
- Scan servo: `9`

Motors (AFMotor shield):
- Right: `M1`, `M2`
- Left: `M3`, `M4`

## Dependencies

- AVR/UNO core
- `AFMotor`
- `Servo`

## Serial Protocol (to/from Slave4)

Incoming examples:
- `MODE:AUTO`, `MODE:LINE`, `MODE:MANUAL`
- `MOVE:F`, `MOVE:B`, `MOVE:L`, `MOVE:R`, `MOVE:S`
- `PING`

Outgoing examples:
- `READY:UNO`
- `ACK:...`
- `US2:<value>` (distance telemetry)

## Build and Flash

1. Open `UNO_Core.ino`.
2. Select Arduino UNO and correct COM port.
3. Compile and upload.
4. Open serial monitor at `9600` to check startup and ACK lines.

## Quick Test

1. Confirm `READY:UNO` on boot.
2. Send `MODE:MANUAL` then `MOVE:F` and verify movement.
3. Send `PING` and verify `ACK:PONG`.
4. Confirm `US2` reports stream periodically.
