Slave4 UNO Control (ESP-NOW)

This sketch listens to:
1) Master broadcast commands (MODE:* and optionally MOVE:*)
2) A specific remote controller MAC (MOVE commands only)

Behavior:
- Remote MOVE commands only forward to UNO when MODE is MANUAL.
- Set the remote controller MAC in: Slave4/slave4_config.h (SLAVE4_REMOTE_CTRL_MAC).

