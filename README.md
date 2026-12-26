# Deye Bot — ESP32 local monitor

A read-only diagnostic for Deye three-phase low-voltage hybrid inverters with a
WiBLE data logger. Reads the logger's battery SOC over BLE and displays it on an
ESP32-hosted web page. No RS485 adapter or Deye Cloud account required.

## Build and first setup

1. Use a spare classic ESP32 Dev Module with at least **4 MB flash**, powered via USB.
   Arduino IDE / ESP32 board package **3.3.12**. Open
   `deye_ble_probe/deye_ble_probe.ino`. Install **NimBLE-Arduino 2.6.0** from Arduino Library Manager (v0.3.1 uses it to reduce RAM). WiFi, Preferences and WebServer are bundled.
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

## Telegram (v0.3)

1. Create a **dedicated** bot with BotFather; obtain a bot token. Do not send it
   in a group or commit it. Enter it through the authenticated local web UI,
   preferably while connected directly to the protected ESP32 setup AP.
2. Wait until the Telegram card reports Connected and shows the bot username.
   Send the displayed `/pair <code>` **in a private chat** with the bot.
   The code expires after 10 minutes and is single-use; regenerate locally if needed.
3. After pairing, `/status`, `/battery`, and OTA are accepted only from the
   paired numeric Telegram ID in its private chat. No resident-group integration
   or automatic notifications are enabled yet. Use a fresh dedicated bot with no
   webhook or other update consumer. The device connects outbound via HTTPS with
   the SDK CA bundle; time sync (NTP) and working Internet are required.

## Signed Telegram OTA (v0.3)

On the Windows development computer, run `pwsh -File tools/Init-OtaKey.ps1` once
before building. The RSA-2048 signing key is non-exportable in the current user's
Windows key store. The script generates only the public header (ignored by Git).
Without this header OTA is disabled. Keep this Windows account/key safe; if lost,
new signed OTA releases require physical USB reprovisioning with a new key.

Compile a Deye Bot application .bin with the same 4 MB partition scheme; do not
use the merged flash image. Run `pwsh -File tools/Sign-Firmware.ps1 -Firmware <app.bin> -Output <version.deye>`.
Send the resulting .deye file as a document in the paired administrator's private
chat, then send the displayed `/install <code>` within five minutes. The ESP32
streams to the inactive OTA partition, verifies the RSA/SHA-256 signature and the
image, and only then selects it. Failed checks retain the old image. A new image
pending verification must initialize local BLE and connect to Telegram before it
is accepted; the ESP-IDF bootloader rollback option must be enabled. Verify the
reported version afterwards. The private key, tokens and Wi-Fi passwords never
belong in Git. No public-facing ports are needed.

First validate actual SOC, cloud coexistence and live OTA on a spare board with
USB recovery available before deploying in the basement. Power/grid telemetry,
measurement freshness and residents' group notifications remain future work.
