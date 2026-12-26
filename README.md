# Deye Bot — ESP32 local monitor

A read-only diagnostic for Deye three-phase low-voltage hybrid inverters with a
WiBLE data logger. Reads the logger's battery SOC over BLE and displays it on an
ESP32-hosted web page. No RS485 adapter or Deye Cloud account required.

## Build and first setup

1. Use a spare classic ESP32 Dev Module with at least **4 MB flash**, powered via USB.
   Arduino IDE / ESP32 board package **3.3.12**. Open
   `deye_ble_probe/deye_ble_probe.ino`. The bundled BLE, WiFi, Preferences and
   WebServer libraries are used; no extra libraries needed.
2. In Tools → Partition Scheme select **Minimal SPIFFS (1.9MB APP with OTA/128KB SPIFFS)**. Compile and upload. The included `partitions.csv` is a 4 MB layout with two
   1.875 MiB application slots reserved for future OTA. On an existing test board,
   install this partition table via USB; do not flash an existing production device.
3. Open Serial Monitor at **115200 baud**. It prints the per-device `DeyeBot-XXXXXX`
   access point and its generated password. Connect a phone or laptop to this
   WPA-protected AP, then open **http://192.168.4.1/**.
   Web username: `admin`; password: the same generated password from Serial Monitor.
4. In the web UI enter the target Wi-Fi SSID and password and save. The ESP32
   will connect to the network. The page shows its station IP, which is also printed
   over serial. Connect your client to that network and open that IP in a browser.
   The setup AP closes two minutes after joining and returns if Wi-Fi is lost
   for 30 seconds. If credentials are wrong, reconnect to the setup AP and correct them.
5. Enter the exact Bluetooth name printed on the logger and save it. Choose
   "Read now" for a single test, or enable minute-by-minute polling. Close the
   Deye app's Bluetooth connection before a test; the logger allows only one client.
   Compare SOC with the real inverter display.

The form stores Wi-Fi and logger preferences in ESP32 NVS. Passwords are not
returned by the HTTP API or committed to source. A blank Wi-Fi password only
retains an existing password for the same SSID. Protected networks with 8–63-byte
passwords are supported. The page and JSON API use HTTP Basic authentication with
a per-device password, and POST actions additionally require a session CSRF token.
**HTTP is unencrypted: use only the trusted local LAN or the protected setup AP.
Never forward this port to the Internet.** The password is available on the
physical serial console; treat that console and the NVS flash as sensitive.

## Monitoring and safety

- Wi-Fi state, SSID, IP, RSSI and setup AP status.
- BLE stage, last RSSI, success/failure counts and diagnostic error.
- Last valid SOC, age since the response and a stale flag (failure or >120 seconds).
  The logger may cache register values; elapsed time since receipt does not establish
  inverter-measurement freshness.
- Firmware version, uptime, free/minimum heap and reset reason code.
- BLE runs in its own FreeRTOS worker; web page remains responsive during a normal read.
- The only inverter request generated is FC03: one holding register at address
  588 / 0x024C, unit 1. CRC/header/value range are validated. No write function
  is implemented; no inverter settings or power controls are exposed.
- The BLE session is released after each read. Automatic polling waits 60 seconds
  after completion; manual requests have a 15-second cooldown.
- A hung cycle triggers an ESP32-only reboot, then automatic polling pauses until
  manually re-enabled. A normal reboot restores saved settings.

The logger must communicate with the inverter (COM steady, sub-device details
present). Until live SOC is compared with the display, this is a prototype.
Do not use this as a safety-critical monitor. If the logger does not respond,
the web page shows failure rather than publishing a made-up value.

## Serial diagnostics

115200 baud, Newline:
- `status` — setup AP credentials and network address (local physical console only).
- `read <logger BLE name>` — one read.
- `watch <logger BLE name>` — recurring reads; session-only override.
- `stop` — pause polling (session only); save logger settings via web to persist.
- `help` — commands.

## References and tests

- [BLE protocol](https://github.com/PetePeter/deye-bluetooth/blob/master/docs/protocol.md)
- [hass-deye-local](https://github.com/maxbanton/hass-deye-local)
- [Three-phase register map](https://github.com/davidrapan/ha-solarman/blob/main/custom_components/solarman/inverter_definitions/deye_p3.yaml)
- Host protocol tests: `g++ -std=c++11 -Wall -Wextra -Werror tests/protocol_test.cpp -o protocol_test && ./protocol_test`.

- Web UI state tests (mock DOM/API): `node tests/web_ui_test.js`.

Next: validate actual SOC and cloud coexistence; add power/grid telemetry and
measurement freshness, then Telegram and a signed OTA update with rollback.
No Telegram tokens, Wi-Fi passwords or signing private keys in Git.

