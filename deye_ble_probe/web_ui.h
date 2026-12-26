#pragma once

constexpr char VERSION[] = "0.3.1";
constexpr uint32_t CONFIG_VERSION = 1;
constexpr uint32_t AP_GRACE = 120000;
constexpr uint32_t NET_RETRY = 15000;
struct Config {
  uint32_t version = CONFIG_VERSION;
  char ssid[33] = {};
  char pass[65] = {};
  char logger[33] = {};
  uint8_t autoEnabled = 0;
};
Config config;
Preferences nvs;
WebServer server(80);
String adminKey, csrf, apName, runtimeTarget;
bool storageReady = false, autoPoll = false, apActive = false, wasConnected = false;
bool reconnectPending = false;
uint32_t reconnectAt = 0, disconnectedAt = 0, connectedAt = 0, lastRetry = 0;

String randomHex() {
  char buf[17];
  snprintf(buf, sizeof(buf), "%08lX%08lX", (unsigned long)esp_random(), (unsigned long)esp_random());
  return String(buf);
}
bool storeConfig(const Config& candidate) {
  if (!storageReady || nvs.putBytes("config", &candidate, sizeof(candidate)) != sizeof(candidate)) return false;
  config = candidate;
  return true;
}
void readConfig() {
  storageReady = nvs.begin("deyebot", false);
  Config candidate;
  if (storageReady && nvs.getBytesLength("config") == sizeof(candidate) &&
      nvs.getBytes("config", &candidate, sizeof(candidate)) == sizeof(candidate) &&
      candidate.version == CONFIG_VERSION &&
      candidate.ssid[32] == 0 && candidate.pass[64] == 0 && candidate.logger[32] == 0 &&
      candidate.autoEnabled <= 1) config = candidate;
  if (storageReady) adminKey = nvs.getString("admin", "");
  if (adminKey.length() != 16) {
    adminKey = randomHex();
    if (storageReady && nvs.putString("admin", adminKey) != adminKey.length()) storageReady = false;
  }
  csrf = randomHex();
  runtimeTarget = String(config.logger);
  autoPoll = validTarget(runtimeTarget) && config.autoEnabled;
}
void selectRuntimeTarget(const String& name, bool watch) {
  if (runtimeTarget != name) {
    portENTER_CRITICAL(&stateMux);
    reading = Reading{};
    portEXIT_CRITICAL(&stateMux);
  }
  runtimeTarget = name; autoPoll = watch && validTarget(name);
}
void startAP() {
  if (apActive) return;
  WiFi.mode(WIFI_AP_STA);
  if (WiFi.softAP(apName.c_str(), adminKey.c_str())) {
    apActive = true;
    Serial.printf("Setup AP: %s, IP: %s\n", apName.c_str(), WiFi.softAPIP().toString().c_str());
  } else Serial.println("ERROR starting setup AP");
}
void printAddresses() {
  Serial.printf("Setup AP: %s | password / web admin password: %s\n", apName.c_str(), adminKey.c_str());
  Serial.printf("Wi-Fi status: %s | station IP: %s\n", WiFi.status() == WL_CONNECTED ? "connected" : "offline", WiFi.localIP().toString().c_str());
}
void connectStation() {
  startAP();
  WiFi.disconnect(false, false);
  wasConnected = false; disconnectedAt = millis(); lastRetry = millis();
  if (config.ssid[0]) {
    WiFi.begin(config.ssid, config.pass);
    Serial.printf("Connecting to %s\n", config.ssid);
  }
}
String jstr(const String& value) {
  String result = "\"";
  for (size_t i = 0; i < value.length(); ++i) {
    uint8_t c = value[i];
    if (c == '"' || c == '\\') { result += '\\'; result += char(c); }
    else if (c < 32) {
      char esc[7]; snprintf(esc, sizeof(esc), "\\u%04x", c); result += esc;
    } else result += char(c);
  }
  result += '"'; return result;
}
const char* jb(bool value) { return value ? "true" : "false"; }
void noCache() {
  server.sendHeader("Cache-Control", "no-store");
  server.sendHeader("X-Content-Type-Options", "nosniff");
  server.sendHeader("X-Frame-Options", "DENY");
}
bool authenticated() {
  noCache();
  if (server.authenticate("admin", adminKey.c_str())) return true;
  server.requestAuthentication(BASIC_AUTH, "Deye Bot");
  return false;
}
void message(int code, const char* text) {
  server.send(code, "application/json; charset=utf-8", "{\"message\":" + jstr(String(text)) + "}");
}
bool authorizedPost() {
  if (!authenticated()) return false;
  if (!server.hasArg("csrf") || server.arg("csrf") != csrf) {
    message(403, "Invalid session token. Reload the page."); return false;
  }
  return true;
}
String statusJson() {
  bool active;
  Reading t = snapshotReading(active);
  bool connected = WiFi.status() == WL_CONNECTED;
  const uint64_t now = monotonicMs();
  const bool hasValue = t.soc >= 0;
  const bool stale = hasValue && (!t.lastOk || now-t.lastGood > 120000);
  String j; j.reserve(1200);
  j = "{\"version\":" + jstr(VERSION);
  j += ",\"csrf\":" + jstr(csrf);
  j += ",\"wifiConnected\":"; j += jb(connected);
  j += ",\"wifiSsid\":" + jstr(String(config.ssid));
  j += ",\"stationIp\":" + jstr(connected ? WiFi.localIP().toString() : String(""));
  j += ",\"wifiRssi\":"; j += connected ? String(WiFi.RSSI()) : String("null");
  j += ",\"apActive\":"; j += jb(apActive);
  j += ",\"apName\":" + jstr(apName);
  j += ",\"apIp\":" + jstr(apActive ? WiFi.softAPIP().toString() : String(""));
  j += ",\"storageReady\":"; j += jb(storageReady);
  j += ",\"target\":" + jstr(runtimeTarget);
  j += ",\"autoPoll\":"; j += jb(autoPoll);
  j += ",\"workerReady\":"; j += jb(readQueue != nullptr);
  j += ",\"busy\":"; j += jb(active);
  j += ",\"phase\":" + jstr(t.phase);
  j += ",\"error\":" + jstr(t.error);
  j += ",\"soc\":"; j += hasValue ? String(t.soc) : String("null");
  j += ",\"stale\":"; j += jb(stale);
  j += ",\"age\":"; j += hasValue ? String((unsigned long)((now-t.lastGood)/1000)) : String("null");
  j += ",\"bleRssi\":"; j += t.seen ? String(t.rssi) : String("null");
  j += ",\"successes\":" + String(t.successes);
  j += ",\"failures\":" + String(t.failures);
  j += ",\"uptime\":" + String((unsigned long)(now/1000));
  j += ",\"freeHeap\":" + String(ESP.getFreeHeap());
  j += ",\"minHeap\":" + String(ESP.getMinFreeHeap());
  j += ",\"largestHeap\":" + String(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
  j += ",\"resetReason\":" + String((int)esp_reset_reason());
  j += ",\"telegram\":" + telegramStatusJson();
  j += "}";
  return j;
}
void configureWifi() {
  if (!authorizedPost()) return;
  if (otaRunning()) { message(409, "OTA in progress"); return; }
  String ssid = server.arg("ssid"), pass = server.arg("pass");
  if (ssid.length() == 0 || ssid.length() > 32 || strlen(ssid.c_str()) != ssid.length() ||
      pass.length() > 63 || strlen(pass.c_str()) != pass.length()) {
    message(400, "SSID: 1-32 bytes; password: 8-63 bytes."); return;
  }
  if (!pass.length() && ssid == String(config.ssid)) pass = config.pass;
  if (pass.length() < 8) { message(400, "Enter WPA2/WPA3 network password (8-63 bytes)."); return; }
  Config candidate = config;
  memset(candidate.ssid, 0, sizeof(candidate.ssid));
  memset(candidate.pass, 0, sizeof(candidate.pass));
  ssid.toCharArray(candidate.ssid, sizeof(candidate.ssid));
  pass.toCharArray(candidate.pass, sizeof(candidate.pass));
  if (!storeConfig(candidate)) { message(500, "Settings could not be saved."); return; }
  message(200, "Saved. ESP32 will connect; the setup AP remains available for 2 minutes after connection.");
  reconnectAt = millis() + 500; reconnectPending = true;
}
void configureLogger() {
  if (!authorizedPost()) return;
  if (otaRunning()) { message(409, "OTA in progress"); return; }
  String name = server.arg("target"); name.trim();
  if (!validTarget(name)) { message(400, "Enter the exact BLE name printed on the logger."); return; }
  bool active; snapshotReading(active);
  if (active) { message(409, "BLE read in progress. Wait and retry."); return; }
  Config candidate = config;
  memset(candidate.logger, 0, sizeof(candidate.logger));
  name.toCharArray(candidate.logger, sizeof(candidate.logger));
  candidate.autoEnabled = server.arg("auto") == "1";
  if (!storeConfig(candidate)) { message(500, "Settings could not be saved."); return; }
  selectRuntimeTarget(name, candidate.autoEnabled);
  message(200, "Logger settings saved.");
}
void manualRead() {
  if (!authorizedPost()) return;
  if (!readQueue || !validTarget(runtimeTarget)) { message(409, "Save a valid logger name first."); return; }
  if (!requestRead(runtimeTarget)) { message(409, "Read in progress or cooldown: wait 15 seconds."); return; }
  message(202, "Read requested.");
}
void beginNetwork() {
  WiFi.persistent(false);
  WiFi.mode(WIFI_AP_STA);  // Enable radio before generating per-device passwords.
  WiFi.setAutoReconnect(true);
  WiFi.setHostname("deye-bot");
  char name[24];
  snprintf(name, sizeof(name), "DeyeBot-%06lX", (unsigned long)(ESP.getEfuseMac() & 0xFFFFFF));
  apName = name;
  readConfig();
  startAP();
  connectStation();
  server.on("/", HTTP_GET, [](){ if (authenticated()) server.send_P(200, "text/html; charset=utf-8", PAGE); });
  server.on("/api/status", HTTP_GET, [](){ if (authenticated()) server.send(200, "application/json; charset=utf-8", statusJson()); });
  server.on("/api/wifi", HTTP_POST, configureWifi);
  server.on("/api/logger", HTTP_POST, configureLogger);
  server.on("/api/read", HTTP_POST, manualRead);
  server.on("/api/telegram", HTTP_POST, configureTelegram);
  server.on("/api/telegram/pair", HTTP_POST, regeneratePair);
  server.onNotFound([](){ noCache(); server.send(404, "text/plain", "Not found"); });
  server.begin();
  printAddresses();
}
void networkLoop() {
  server.handleClient();
  uint32_t now = millis();
  if (reconnectPending && int32_t(now - reconnectAt) >= 0) {
    reconnectPending = false; connectStation(); return;
  }
  bool connected = WiFi.status() == WL_CONNECTED;
  if (connected && !wasConnected) {
    connectedAt = now;
    Serial.printf("Wi-Fi connected. Web: http://%s/\n", WiFi.localIP().toString().c_str());
  }
  if (!connected && wasConnected) disconnectedAt = now;
  wasConnected = connected;
  if (connected) {
    if (apActive && now - connectedAt >= AP_GRACE) {
      WiFi.softAPdisconnect(true); WiFi.mode(WIFI_STA); apActive = false;
      Serial.println("Setup AP closed; use station IP");
    }
  } else {
    if (!apActive && now - disconnectedAt >= 30000) startAP();
    if (config.ssid[0] && now - lastRetry >= NET_RETRY) { lastRetry = now; WiFi.reconnect(); }
  }
}
