# Bluetooth and Transport Assessment

## Scope and current status

This note records what the current branch implements. It is not a device-acceptance pass, and it does not promote [v1.6.0-rc2](https://github.com/fanfan142/aero-hand-open_websockets/releases/tag/v1.6.0-rc2) (or the earlier [v1.6.0-rc1](https://github.com/fanfan142/aero-hand-open_websockets/releases/tag/v1.6.0-rc1)) over stable [v1.5.8](https://github.com/fanfan142/aero-hand-open_websockets/releases/tag/v1.5.8).

The XIAO ESP32-S3 supports Bluetooth Low Energy (BLE) and GATT according to [Seeed Studio's XIAO ESP32-S3 Bluetooth documentation](https://wiki.seeedstudio.com/cn/xiao_esp32s3_bluetooth/). On this branch that board capability is used by `firmware_ws/v0.2.0` and the Android app. Older firmware images do not gain a BLE service from an app upgrade.

The Android app exposes `WIFI`, `USB`, and `BLE` connection modes. `firmware_ws/v0.2.0` implements WiFi/WebSocket, USB CDC serial, and a NimBLE GATT service. The service UUIDs are:

- service `8c6f4a20-6c0b-4b7a-9d27-6df8a3210001`
- command `8c6f4a20-6c0b-4b7a-9d27-6df8a3210002`
- response `8c6f4a20-6c0b-4b7a-9d27-6df8a3210003`
- identity `8c6f4a20-6c0b-4b7a-9d27-6df8a3210004`

BLE uses encrypted Just Works bonding. That is not MITM authentication. A matching name or UUID does not prove who controls the device. Disconnect clears queued commands; it does not retract a command already handed to the actuator, and it is not an e-stop. Homing rechecks the BLE link and command deadline after the servo-bus wait. Expiry or disconnect must reject the command and must not write calibration or send a success acknowledgement.

## Existing transports

`firmware_ws/v0.2.0` is the unified firmware for the supported app paths:

- **USB:** official USB CDC serial control uses the 16-byte binary protocol at 921600 baud.
- **WiFi:** WebSocket control supports AP and STA operation.
- **BLE:** GATT command, response notification, and identity readback, after pairing and an encrypted link.
- **DUAL setting:** this means trying STA and falling back to AP on connection failure. The implementation switches to `WIFI_STA` or `WIFI_AP`; it is not concurrent `WIFI_AP_STA` operation.

The standalone `esp32_wifi` firmware is a separate WiFi/WebSocket path and is not the unified firmware with the official USB serial-control path or the BLE service.

## WiFi discovery and identity

When connected in STA mode, the unified firmware registers the mDNS service `_aerohand._tcp` and reports its mDNS host in `hand_info`. The app uses the `hand_info` exchange to validate the expected device identity when connecting. This is identity checking for connection selection, not authentication: it does not prove who controls the device or secure the connection.

## Validation still pending

Cloud compilation, unit tests, and static UUID checks do not prove a phone can pair, subscribe, or read identity. They also do not prove guided calibration against a real hand. See the [acceptance log](v1.6.0-rc1-device-acceptance.md). A desktop Android emulator, even one that can open a webcam, is not a substitute for that phone or for the ESP32-S3 radio.

USB enumeration, official PC interoperability, AP/STA timing, BLE pairing, and actuator tests remain separate from automated contracts. Do not send motion, torque, or homing commands on an independent ESP32-S3 communication board.
