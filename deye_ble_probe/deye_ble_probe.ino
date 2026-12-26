// Deye WiBLE diagnostic, deliberately read-only. Arduino ESP32 core 3.3.12.
#include <Arduino.h>
#include <BLEDevice.h>
#include <BLEScan.h>
#include <BLEAdvertisedDevice.h>
#include <BLEClient.h>
#include "protocol.h"

constexpr uint32_t POLL_INTERVAL_MS = 60000;
constexpr uint32_t REPLY_TIMEOUT_MS = 5000;
constexpr uint32_t CYCLE_LIMIT_MS = 45000;
constexpr char SERVICE_UUID[] = "00000922-0000-1000-8000-00805f9b34fb";
constexpr char OLD_SERVICE_UUID[] = "0000fee7-0000-1000-8000-00805f9b34fb";
constexpr char COMMAND_UUID[] = "0000fec7-0000-1000-8000-00805f9b34fb";
constexpr char NOTIFY_UUID[] = "0000fed8-0000-1000-8000-00805f9b34fb";
constexpr char OLD_NOTIFY_UUID[] = "0000fed6-0000-1000-8000-00805f9b34fb";

BLEScan* scanner = nullptr;
BLEClient* client = nullptr;
portMUX_TYPE stateMux = portMUX_INITIALIZER_UNLOCKED;
char response[160] = {};
size_t responseLen = 0;
bool waiting = false, overflow = false;
bool busy = false;
uint32_t busySince = 0;
String target, line;
bool periodic = false, dropLine = false;
uint32_t nextPoll = 0;

// BLE notifications may be split and lack newlines. Keep bounded, thread-safe storage.
void onNotify(BLERemoteCharacteristic*, uint8_t* data, size_t len, bool) {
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
// gets stuck, releasing its BLE link. After reboot it is idle, not auto-polling.
void cycleGuard(void*) {
  for (;;) {
    portENTER_CRITICAL(&stateMux);
    const bool expired = busy && uint32_t(millis() - busySince) >= CYCLE_LIMIT_MS;
    portEXIT_CRITICAL(&stateMux);
    if (expired) {
      Serial.println("ERROR BLE cycle stuck; restarting ESP32 to release connection");
      Serial.flush();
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

bool sendCommand(BLERemoteCharacteristic* cmd, const char* request) {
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
bool handshake(BLERemoteCharacteristic* cmd) {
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
bool getSoc(BLERemoteCharacteristic* cmd, uint16_t& soc) {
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
bool doRead(const String& serial) {
  Serial.printf("Scanning for exact BLE name %s ...\n", serial.c_str());
  scanner->clearResults();
  BLEScanResults* results = scanner->start(5, false);
  if (!results) { Serial.println("ERROR scan failed"); return false; }
  int match = -1, count = 0;
  for (int i = 0; i < results->getCount(); ++i) {
    BLEAdvertisedDevice dev = results->getDevice(i);
    if (dev.haveName() && dev.getName() == serial) { match = i; ++count; }
  }
  if (count != 1) {
    Serial.printf("ERROR expected one matching logger; found %d\n", count);
    scanner->clearResults(); return false;
  }
  BLEAdvertisedDevice device = results->getDevice(match);
  Serial.printf("Found logger, RSSI %d dBm\n", device.getRSSI());
  if (!client->connectTimeout(&device, 8000)) {
    Serial.println("ERROR connect failed; close Deye app and try again");
    scanner->clearResults(); return false;
  }
  scanner->clearResults();
  Serial.println("Connected");
  if (!client->setMTU(128)) Serial.println("WARN MTU request failed");
  BLERemoteService* service = client->getService(SERVICE_UUID);
  BLERemoteCharacteristic* cmd = service ? service->getCharacteristic(COMMAND_UUID) : nullptr;
  BLERemoteCharacteristic* notify = service ? service->getCharacteristic(NOTIFY_UUID) : nullptr;
  if (!cmd || !notify) {
    service = client->getService(OLD_SERVICE_UUID);
    cmd = service ? service->getCharacteristic(COMMAND_UUID) : nullptr;
    notify = service ? service->getCharacteristic(OLD_NOTIFY_UUID) : nullptr;
  }
  if (!cmd || !notify || !cmd->canWrite() || (!notify->canNotify() && !notify->canIndicate())) {
    Serial.println("ERROR unsupported GATT layout");
    return false;
  }
  notify->registerForNotify(onNotify, notify->canNotify());
  delay(150);
  uint16_t value = 0;
  if (!handshake(cmd) || !getSoc(cmd, value)) return false;
  // A valid reply can be cached on the logger. Compare with the inverter display.
  Serial.printf("SOC = %u %% (logger-reported; freshness not yet verified)\n", value);
  return true;
}
void runCycle() {
  setBusy(true);
  const bool ok = doRead(target);
  endResponse();
  if (client->isConnected()) {
    client->disconnect();
    const uint32_t start = millis();
    while (client->isConnected() && millis()-start < 3000) delay(20);
    if (client->isConnected()) {
      Serial.println("ERROR disconnect timeout; restarting ESP32");
      Serial.flush(); ESP.restart();
    }
  }
  scanner->clearResults();
  setBusy(false);
  Serial.printf("Cycle %s; BLE released.\n", ok ? "OK" : "FAILED");
  nextPoll = millis() + POLL_INTERVAL_MS;
}
void help() {
  Serial.println("Commands: read <logger BLE name> | watch <logger BLE name> | stop | help");
  Serial.println("read: once; watch: once per minute after disconnect; stop: idle");
}
bool validTarget(const String& s) {
  if (s.length() < 3 || s.length() > 32) return false;
  for (size_t i = 0; i < s.length(); ++i) {
    const char c = s[i];
    if (!(isalnum((unsigned char)c) || c == '_' || c == '-')) return false;
  }
  return true;
}
void process(String input) {
  input.trim();
  if (input == "help") { help(); return; }
  if (input == "stop") { periodic = false; target = ""; Serial.println("Idle"); return; }
  bool watch = input.startsWith("watch ");
  if (!watch && !input.startsWith("read ")) { help(); return; }
  String name = input.substring(watch ? 6 : 5); name.trim();
  if (!validTarget(name)) { Serial.println("ERROR invalid BLE name"); return; }
  target = name; periodic = watch; runCycle();
}
void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\nDeye BLE probe v0.1.0 - no cloud, no setting writes");
  BLEDevice::init("DeyeProbe");
  BLEDevice::setMTU(128);
  scanner = BLEDevice::getScan();
  scanner->setActiveScan(true);
  client = BLEDevice::createClient();
  if (!scanner || !client || xTaskCreate(cycleGuard, "ble_guard", 3072, nullptr, 1, nullptr) != pdPASS) {
    Serial.println("ERROR initialization failed; no BLE polling");
    for (;;) delay(1000);
  }
  help();
}
void loop() {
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
  if (periodic && int32_t(millis() - nextPoll) >= 0) runCycle();
  delay(20);
}

