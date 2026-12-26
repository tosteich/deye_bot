// Deye WiBLE diagnostic, deliberately read-only. Arduino ESP32 core 3.3.12.
#include <Arduino.h>
#include <NimBLEDevice.h>
#include <esp_heap_caps.h>
#include "protocol.h"
#include <freertos/queue.h>
#include <esp_timer.h>
#include <esp_system.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include "page.h"

constexpr uint32_t POLL_INTERVAL_MS = 60000;
constexpr uint32_t REPLY_TIMEOUT_MS = 5000;
constexpr uint32_t CYCLE_LIMIT_MS = 45000;
constexpr char SERVICE_UUID[] = "00000922-0000-1000-8000-00805f9b34fb";
constexpr char OLD_SERVICE_UUID[] = "0000fee7-0000-1000-8000-00805f9b34fb";
constexpr char COMMAND_UUID[] = "0000fec7-0000-1000-8000-00805f9b34fb";
constexpr char NOTIFY_UUID[] = "0000fed8-0000-1000-8000-00805f9b34fb";
constexpr char OLD_NOTIFY_UUID[] = "0000fed6-0000-1000-8000-00805f9b34fb";

NimBLEScan* scanner = nullptr;
NimBLEClient* client = nullptr;
portMUX_TYPE stateMux = portMUX_INITIALIZER_UNLOCKED;
char response[160] = {};
size_t responseLen = 0;
bool waiting = false, overflow = false;
bool busy = false, otaBusy = false;
uint32_t busySince = 0;
struct Reading {
  int soc = -1;
  int rssi = 0;
  bool seen = false, lastOk = false, attempted = false;
  uint64_t lastGood = 0, finished = 0;
  uint32_t successes = 0, failures = 0;
  char phase[48] = "idle";
  char error[96] = "";
};
Reading reading;
QueueHandle_t readQueue = nullptr;
RTC_NOINIT_ATTR uint32_t recoveredFromGuard;
constexpr uint32_t GUARD_MAGIC = 0xDE1E09B1;
uint64_t monotonicMs() { return esp_timer_get_time() / 1000ULL; }
void phase(const char* value) {
  portENTER_CRITICAL(&stateMux);
  snprintf(reading.phase, sizeof(reading.phase), "%s", value);
  portEXIT_CRITICAL(&stateMux);
}
bool fail(const char* error) {
  portENTER_CRITICAL(&stateMux);
  snprintf(reading.error, sizeof(reading.error), "%s", error);
  portEXIT_CRITICAL(&stateMux);
  Serial.println(error);
  return false;
}
Reading snapshotReading(bool& active) {
  portENTER_CRITICAL(&stateMux);
  Reading copy = reading;
  active = busy;
  portEXIT_CRITICAL(&stateMux);
  return copy;
}

// BLE notifications may be split and lack newlines. Keep bounded, thread-safe storage.
void onNotify(NimBLERemoteCharacteristic*, uint8_t* data, size_t len, bool) {
  portENTER_CRITICAL(&stateMux);
  if (waiting) {
    if (len > sizeof(response) - 1 - responseLen) overflow = true;
    else {
      memcpy(response + responseLen, data, len);
      responseLen += len;
      response[responseLen] = '\0';
    }
  }
  portEXIT_CRITICAL(&stateMux);
}
void beginResponse() {
  portENTER_CRITICAL(&stateMux);
  responseLen = 0; response[0] = '\0'; overflow = false; waiting = true;
  portEXIT_CRITICAL(&stateMux);
}
void endResponse() {
  portENTER_CRITICAL(&stateMux);
  waiting = false;
  portEXIT_CRITICAL(&stateMux);
}
bool snapshot(char (&out)[160], size_t& size) {
  portENTER_CRITICAL(&stateMux);
  size = responseLen;
  memcpy(out, response, size+1);
  const bool ok = !overflow;
  portEXIT_CRITICAL(&stateMux);
  return ok;
}
// The library sometimes blocks during discovery. Restart only our ESP32 if it
// gets stuck, releasing its BLE link. After a guarded reboot, automatic polling is paused.
void cycleGuard(void*) {
  for (;;) {
    portENTER_CRITICAL(&stateMux);
    const bool expired = busy && uint32_t(millis() - busySince) >= CYCLE_LIMIT_MS;
    portEXIT_CRITICAL(&stateMux);
    if (expired) {
      Serial.println("ERROR BLE cycle stuck; restarting ESP32 to release connection");
      Serial.flush();
      recoveredFromGuard = GUARD_MAGIC;
      ESP.restart();
    }
    vTaskDelay(pdMS_TO_TICKS(200));
  }
}
void setBusy(bool value) {
  portENTER_CRITICAL(&stateMux);
  busy = value;
  if (value) busySince = millis();
  portEXIT_CRITICAL(&stateMux);
}

bool sendCommand(NimBLERemoteCharacteristic* cmd, const char* request) {
  if (!client->isConnected()) return false;
  const auto n = strlen(request);
  if (client->getMTU() < n + 3) {
    Serial.println("ERROR negotiated BLE MTU too small");
    return false;
  }
  beginResponse();
  // Characteristic write is the BLE transport only; the inverter payload is a read.
  if (!cmd->writeValue((uint8_t*)request, n, true)) {
    endResponse(); Serial.println("ERROR BLE write failed"); return false;
  }
  return true;
}
bool handshake(NimBLERemoteCharacteristic* cmd) {
  if (!sendCommand(cmd, "AT+DTYPE\n")) return false;
  char reply[160]; size_t last = 0;
  uint32_t changed = millis(), start = changed;
  bool ok = false;
  while (client->isConnected() && millis() - start < REPLY_TIMEOUT_MS) {
    size_t n;
    if (!snapshot(reply, n)) break;
    if (n != last) { last = n; changed = millis(); }
    if (deye::handshakeValid(reply) && millis() - changed >= 250) {
      ok = true; break;
    }
    if (strstr(reply, "ERR") || strstr(reply, "err")) break;
    delay(20);
  }
  endResponse();
  if (ok) Serial.println("Logger handshake OK");
  else Serial.println("ERROR AT+DTYPE timeout or invalid reply");
  return ok;
}
bool getSoc(NimBLERemoteCharacteristic* cmd, uint16_t& soc) {
  char request[32]; deye::socCommand(request);
  if (!sendCommand(cmd, request)) return false;
  const uint32_t start = millis();
  char reply[160]; uint8_t exceptionCode = 0;
  bool ok = false;
  while (client->isConnected() && millis() - start < REPLY_TIMEOUT_MS) {
    size_t n;
    if (!snapshot(reply, n)) {
      Serial.println("ERROR reply exceeds buffer"); break;
    }
    const deye::Result result = deye::parseSoc(reply, soc, exceptionCode);
    if (result == deye::Result::Valid) { ok = true; break; }
    if (result == deye::Result::Exception) {
      Serial.printf("ERROR Modbus exception 0x%02X\n", exceptionCode); break;
    }
    if (result == deye::Result::Invalid) {
      Serial.println("ERROR malformed reply, CRC, header or SOC out of range"); break;
    }
    delay(20);
  }
  endResponse();
  if (!ok) Serial.println("NO VALID SOC (no value published)");
  return ok;
}
bool doRead(const String& serial, uint16_t& value) {
  phase("scanning");
  Serial.printf("Scanning for exact BLE name %s ...\n", serial.c_str());
  scanner->clearResults();
  NimBLEScanResults results = scanner->getResults(5000, false);
  int match = -1, count = 0;
  for (int i = 0; i < results.getCount(); ++i) {
    const NimBLEAdvertisedDevice* dev = results.getDevice(i);
    if (dev && dev->haveName() && dev->getName() == serial.c_str()) { match = i; ++count; }
  }
  if (count != 1) {
    Serial.printf("ERROR expected one matching logger; found %d\n", count);
    scanner->clearResults(); return fail(count == 0 ? "Logger not found" : "Multiple matching logger names");
  }
  const NimBLEAdvertisedDevice* device = results.getDevice(match);
  if (!device) return fail("BLE scan result disappeared");
  const int rssi = device->getRSSI();
  Serial.printf("Found logger, RSSI %d dBm\n", rssi);
  portENTER_CRITICAL(&stateMux); reading.rssi = rssi; reading.seen = true; portEXIT_CRITICAL(&stateMux);
  phase("connecting");
  client->setConnectTimeout(8000);
  if (!client->connect(device, true, false, true)) {
    Serial.println("ERROR connect failed; close Deye app and try again");
    scanner->clearResults(); return fail("BLE connect failed; close Deye app");
  }
  scanner->clearResults();
  Serial.println("Connected");
  phase("discovering");
  // NimBLE negotiates MTU during connect; sendCommand checks actual MTU.
  NimBLERemoteService* service = client->getService(SERVICE_UUID);
  NimBLERemoteCharacteristic* cmd = service ? service->getCharacteristic(COMMAND_UUID) : nullptr;
  NimBLERemoteCharacteristic* notify = service ? service->getCharacteristic(NOTIFY_UUID) : nullptr;
  if (!cmd || !notify) {
    service = client->getService(OLD_SERVICE_UUID);
    cmd = service ? service->getCharacteristic(COMMAND_UUID) : nullptr;
    notify = service ? service->getCharacteristic(OLD_NOTIFY_UUID) : nullptr;
  }
  if (!cmd || !notify || !cmd->canWrite() || (!notify->canNotify() && !notify->canIndicate())) {
    return fail("Unsupported GATT layout");
  }
  if (!notify->subscribe(notify->canNotify(), onNotify, true)) return fail("BLE subscribe failed");
  delay(150);
  phase("handshake");
  if (!handshake(cmd)) return fail("Handshake timeout or invalid response");
  phase("reading SOC");
  if (!getSoc(cmd, value)) return fail("No valid SOC reply (timeout, CRC or invalid data)");
  // A valid reply can be cached on the logger. Compare with the inverter display.
  Serial.printf("SOC = %u %% (logger-reported; freshness not yet verified)\n", value);
  return true;
}
void runCycle(const String& serial) {
  uint16_t value = 0;
  const bool ok = doRead(serial, value);
  phase("disconnecting");
  endResponse();
  if (client->isConnected()) {
    client->disconnect();
    const uint32_t start = millis();
    while (client->isConnected() && millis()-start < 3000) delay(20);
    if (client->isConnected()) {
      Serial.println("ERROR disconnect timeout; restarting ESP32");
      Serial.flush(); recoveredFromGuard = GUARD_MAGIC; ESP.restart();
    }
  }
  scanner->clearResults();
  const uint64_t now = monotonicMs();
  portENTER_CRITICAL(&stateMux);
  reading.attempted = true; reading.lastOk = ok; reading.finished = now;
  if (ok) { reading.soc = value; reading.lastGood = now; ++reading.successes; reading.error[0] = 0; }
  else ++reading.failures;
  snprintf(reading.phase, sizeof(reading.phase), "%s", ok ? "idle" : "failed");
  busy = false;
  portEXIT_CRITICAL(&stateMux);
  Serial.printf("Cycle %s; BLE released.\n", ok ? "OK" : "FAILED");
}
// Wi-Fi and HTTP run in loop(); a separate BLE worker keeps the page responsive.
void bleWorker(void*) {
  char name[33];
  for (;;) if (xQueueReceive(readQueue, name, portMAX_DELAY) == pdTRUE) runCycle(String(name));
}
bool validTarget(const String& s) {
  if (s.length() < 3 || s.length() > 32) return false;
  for (size_t i = 0; i < s.length(); ++i) {
    const char c = s[i];
    if (!(isalnum((unsigned char)c) || c == '_' || c == '-')) return false;
  }
  return true;
}
bool requestRead(const String& name) {
  if (!readQueue || !validTarget(name)) return false;
  bool active;
  Reading current = snapshotReading(active);
  if (active || (current.attempted && monotonicMs() - current.finished < 15000)) return false;
  char item[33] = {};
  name.toCharArray(item, sizeof(item));
  portENTER_CRITICAL(&stateMux);
  const bool allowed = !busy && !otaBusy;
  if (allowed) { busy = true; busySince = millis(); }
  portEXIT_CRITICAL(&stateMux);
  if (!allowed) return false;
  phase("queued");
  if (xQueueSend(readQueue, item, 0) != pdTRUE) { setBusy(false); return false; }
  return true;
}

String telegramStatusJson();
void configureTelegram();
void regeneratePair();
bool otaRunning();
#include "web_ui.h"
#include "telegram.h"

String line;
bool dropLine = false;
void help() {
  Serial.println("Commands: read <logger BLE name> | watch <logger BLE name> | stop | status | help");
  Serial.println("Web interface: use the setup AP or the station address printed here.");
}
void process(String input) {
  input.trim();
  if (input == "help") { help(); return; }
  if (input == "status") { printAddresses(); return; }
  if (input == "stop") { autoPoll = false; Serial.println("Automatic BLE polling paused"); return; }
  bool watch = input.startsWith("watch ");
  if (!watch && !input.startsWith("read ")) { help(); return; }
  String name = input.substring(watch ? 6 : 5); name.trim();
  bool active; snapshotReading(active);
  if (!validTarget(name) || active) { Serial.println("Invalid BLE name or busy"); return; }
  selectRuntimeTarget(name, watch);
  if (!requestRead(name)) Serial.println("Read unavailable; wait at least 15 seconds after the last cycle");
}
void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\nDeye Bot v0.3.1 - NimBLE, local web + Telegram, read-only telemetry");
  beginNetwork();
  if (NimBLEDevice::init("DeyeBot")) {
    NimBLEDevice::setMTU(128);
    scanner = NimBLEDevice::getScan();
    if (scanner) scanner->setActiveScan(true);
    client = NimBLEDevice::createClient();
  }
  if (scanner && client) {
    readQueue = xQueueCreate(1, 33);
    if (!readQueue || xTaskCreate(cycleGuard, "ble_guard", 3072, nullptr, 1, nullptr) != pdPASS ||
        xTaskCreate(bleWorker, "ble_reader", 8192, nullptr, 1, nullptr) != pdPASS) {
      readQueue = nullptr; autoPoll = false; fail("BLE worker initialization failed");
    }
  } else { autoPoll = false; fail("BLE initialization failed"); }
  if (recoveredFromGuard == GUARD_MAGIC) {
    recoveredFromGuard = 0; autoPoll = false;
    fail("Previous BLE cycle hung; automatic polling paused. Enable it manually.");
  }
  initTelegram();
  help();
}
void loop() {
  networkLoop();
  otaHealthTick();
  while (Serial.available()) {
    const char ch = char(Serial.read());
    if (ch == '\n') {
      if (!dropLine) process(line);
      else Serial.println("ERROR command too long");
      line = ""; dropLine = false;
    } else if (ch != '\r' && !dropLine) {
      if (line.length() < 64) line += ch;
      else dropLine = true;
    }
  }
  bool active; Reading copy = snapshotReading(active);
  if (autoPoll && readQueue && !active && (!copy.attempted || monotonicMs() - copy.finished >= POLL_INTERVAL_MS)) requestRead(runtimeTarget);
  delay(10);
}
