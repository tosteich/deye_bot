# Deye Bot

Phase 1: a diagnostic ESP32 sketch for reading battery SOC from a WiBLE Deye
data logger over BLE. No RS485 adapter, Deye Cloud account, Wi-Fi credentials, or
Telegram credentials required for this test.

## Hardware and upload

- ESP32 Dev Module (classic ESP32 with BLE), powered via USB.
- Arduino IDE, Espressif ESP32 board package **3.3.12**; uses its bundled BLE library.
- Open `deye_ble_probe/deye_ble_probe.ino`, select ESP32 Dev Module, select the
  board's USB serial port, compile and upload. Do not flash an existing production device.
- Open Serial Monitor at 115200 baud, line ending **Newline**. Type
  `read <logger BLE name>`, using the exact logger serial/name on its label.
  Close the Deye app's Bluetooth connection first. Only one BLE client is supported.
- Compare the printed SOC to the inverter display. For a second test use
  `watch <logger BLE name>` for a one-minute pause between cycles, and `stop`
  to stop polling. A reboot always returns to idle.

## Diagnostic behavior

Scan by exact user-entered BLE name (reject ambiguity), connect, discover the
WiBLE command/notification characteristics, query logger type, request one
holding register (FC03, address 588 / 0x024C, unit 1), validate CRC/header/range,
and disconnect. No inverter write functions exist. A failed cycle never reports
a substitute SOC. A hung BLE cycle triggers an ESP32-only reboot into idle state.

Initial scope is three-phase low-voltage hybrids (SG05LP3 family). The register
map and GATT layout are based on publicly documented reverse engineering and
are not manufacturer-certified. The reported value may be cached; real inverter
identity, freshness and agreement with the display must be verified before any
resident notification. The logger must already be communicating with the
inverter (COM steady, sub-device information populated). This is a diagnostic
prototype, not a production monitor or a firmware update for the inverter.

Public references:
- [Deye BLE protocol](https://github.com/PetePeter/deye-bluetooth/blob/master/docs/protocol.md)
- [hass-deye-local](https://github.com/maxbanton/hass-deye-local)
- [Three-phase register map](https://github.com/davidrapan/ha-solarman/blob/main/custom_components/solarman/inverter_definitions/deye_p3.yaml)

## Roadmap (not implemented yet)

1. Confirm a real valid live SOC and that the logger resumes cloud reporting after disconnect.
2. Read-only power/grid telemetry, timestamps and stale-data handling.
3. Local status page, administrator-only Telegram diagnostics, resident bot.
4. Secure signed OTA and rollback. Never store tokens, credentials or signing
   private keys in this public repository.

Host protocol tests: `g++ -std=c++11 -Wall -Wextra -Werror tests/protocol_test.cpp -o protocol_test && ./protocol_test`.

