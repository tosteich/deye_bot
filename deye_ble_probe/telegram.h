#pragma once
#include <cJSON.h>
#include <time.h>
#include <esp_log.h>
#include "ota_update.h"

constexpr uint32_t TG_CONFIG_VERSION = 1;
struct TelegramConfig {
  uint32_t version = TG_CONFIG_VERSION;
  char token[128] = {};
  int64_t adminId = 0;
};
TelegramConfig tgConfig;
Preferences tgNvs;
SemaphoreHandle_t tgMutex = nullptr;
bool tgStorage = false, tgReady = false, tgHealth = false;
volatile bool otaBootPending = false;
uint32_t tgRevision = 0;
uint64_t pairExpires = 0, otaBootDeadline = 0;
String pairCode, tgState = "Not configured", tgBotName;
// Only the Telegram worker accesses the last transport error. Never include URLs or tokens.
String tgLastError;
void tgStateSet(const String& s, bool ready = false) {
  if (!tgMutex) return;
  xSemaphoreTake(tgMutex, portMAX_DELAY);
  tgState = s; tgReady = ready;
  xSemaphoreGive(tgMutex);
}
bool validBotToken(const String& token) {
  if (token.length() < 20 || token.length() > 127) return false;
  int colon = token.indexOf(':');
  if (colon < 1 || colon > 20 || colon >= int(token.length())-1) return false;
  for (int i=0;i<colon;++i) if (!isdigit((unsigned char)token[i])) return false;
  for (unsigned i=colon+1;i<token.length();++i) {
    char c=token[i]; if (!isalnum((unsigned char)c) && c!='_' && c!='-') return false;
  }
  return true;
}
String tgForm(const String& value) {
  String out; out.reserve(value.length()*2);
  for (size_t i=0;i<value.length();++i) {
    unsigned char c=value[i];
    if (isalnum(c)||c=='-'||c=='_'||c=='.'||c=='~') out+=char(c);
    else { char enc[4]; snprintf(enc,sizeof(enc),"%%%02X",c); out+=enc; }
  }
  return out;
}
String idText(int64_t id) { char buf[24]; snprintf(buf,sizeof(buf),"%lld",(long long)id); return String(buf); }
String tgString(cJSON* value) { return cJSON_IsString(value) && value->valuestring ? String(value->valuestring) : String(""); }
cJSON* field(cJSON* obj, const char* key) { return cJSON_GetObjectItemCaseSensitive(obj,key); }
int64_t tgNumber(cJSON* value) { return cJSON_IsNumber(value) ? (int64_t)value->valuedouble : 0; }
bool otaRunning() {
  portENTER_CRITICAL(&stateMux); bool v=otaBusy; portEXIT_CRITICAL(&stateMux);return v;
}
// All API operations are outbound TLS with the SDK root CA bundle.
// Never log the token, URL, response bodies or chat messages.
cJSON* tgCall(const String& token, const char* method, const String& body, int timeout = 12000) {
  String url = "https://api.telegram.org/bot"+token+"/"+method;
  tgLastError = "";
  auto http = httpsClient(url, timeout);
  if (!http) { tgLastError = "HTTPS allocation failed"; return nullptr; }
  esp_http_client_set_method(http, HTTP_METHOD_POST);
  esp_http_client_set_header(http,"Content-Type","application/x-www-form-urlencoded");
  String result; result.reserve(4096);
  bool ok=false;
  esp_err_t openResult=esp_http_client_open(http,body.length());
  if(openResult==ESP_OK) {
    int sent=body.length()?esp_http_client_write(http,body.c_str(),body.length()):0;
    if(sent==(int)body.length()) {
      int64_t length=esp_http_client_fetch_headers(http);
      if(esp_http_client_get_status_code(http)==200 && length<=12000) {
        char buffer[1025];
        while(result.length()<12000) {
          int n=esp_http_client_read(http,buffer,sizeof(buffer)-1);
          if(n<0)break;
          if(n==0){ok=esp_http_client_is_complete_data_received(http);break;}
          if(result.length()+n>12000)break;
          buffer[n]=0; result.concat(buffer,n);
          if (length>=0 && result.length()==(size_t)length){ok=true; break;}
        }
      }
    }
  }
  if (!ok) {
    int code = esp_http_client_get_status_code(http), tls = 0, flags = 0;
    esp_http_client_get_and_clear_last_tls_error(http, &tls, &flags);
    if(code > 0 && code != 200) tgLastError = "HTTP " + String(code);
    else {
      tgLastError = String("HTTPS ") + esp_err_to_name(openResult) + "; TLS " + String(tls) +
        "; heap " + String(ESP.getFreeHeap()/1024) + "K, block " +
        String(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)/1024) + "K";
    }
  }
  esp_http_client_close(http); esp_http_client_cleanup(http);
  if (!ok) return nullptr;
  cJSON* json=cJSON_Parse(result.c_str());
  if(!json||!cJSON_IsTrue(field(json,"ok"))){tgLastError="Invalid Telegram API response";cJSON_Delete(json);return nullptr;}
  return json;
}
bool tgSend(const String& token,int64_t chat,const String& text) {
  auto json=tgCall(token,"sendMessage","chat_id="+idText(chat)+"&text="+tgForm(text));
  bool ok=json!=nullptr;cJSON_Delete(json);return ok;
}
void newPairLocked() {
  pairCode=randomHex(); pairExpires=monotonicMs()+600000;
}
bool saveTgLocked(const TelegramConfig& cfg) {
  if(!tgStorage||tgNvs.putBytes("config",&cfg,sizeof(cfg))!=sizeof(cfg))return false;
  tgConfig=cfg;return true;
}
String telegramStatusJson() {
  if(!tgMutex)return "{\"configured\":false,\"ready\":false,\"state\":\"Initializing\"}";
  xSemaphoreTake(tgMutex,portMAX_DELAY);
  String json="{\"configured\":";json+=jb(tgConfig.token[0]!=0);
  json+=",\"ready\":";json+=jb(tgReady);
  json+=",\"state\":"+jstr(tgState);
  json+=",\"bot\":"+jstr(tgBotName);
  json+=",\"paired\":";json+=jb(tgConfig.adminId!=0);
  json+=",\"pairCode\":"+jstr(!tgConfig.adminId&&tgConfig.token[0]&&monotonicMs()<pairExpires?pairCode:String(""));
  json+=",\"otaKey\":";json+=jb(otaKeyReady());
  json+=",\"otaBusy\":";json+=jb(otaRunning());
  json+="}";
  xSemaphoreGive(tgMutex);return json;
}
void configureTelegram() {
  if(!authorizedPost())return;
  if(!tgMutex||otaRunning()){message(409,"Telegram settings unavailable during update");return;}
  String token=server.arg("token");token.trim();
  if(token.length()&&!validBotToken(token)){message(400,"Invalid bot token");return;}
  xSemaphoreTake(tgMutex,portMAX_DELAY);
  TelegramConfig candidate=tgConfig;
  if(token.length()&&token!=String(tgConfig.token)) {
    candidate=TelegramConfig{};
    token.toCharArray(candidate.token,sizeof(candidate.token));
  }
  bool ok=candidate.token[0]&&saveTgLocked(candidate);
  if(ok){++tgRevision;tgReady=false;tgHealth=false;tgBotName="";tgState="Connecting";if(!tgConfig.adminId)newPairLocked();}
  xSemaphoreGive(tgMutex);
  message(ok?200:400,ok?"Telegram settings saved. Wait for connection.":"Enter a valid token; settings not saved");
}
void regeneratePair() {
  if(!authorizedPost())return;
  if(!tgMutex||otaRunning()){message(409,"Telegram settings unavailable");return;}
  xSemaphoreTake(tgMutex,portMAX_DELAY);
  TelegramConfig candidate=tgConfig;candidate.adminId=0;
  bool ok=candidate.token[0]&&saveTgLocked(candidate);
  if(ok){++tgRevision;newPairLocked();}
  xSemaphoreGive(tgMutex);
  message(ok?200:400,ok?"New private pairing code generated":"Configure a bot first");
}
String batteryText() {
  bool active;Reading t=snapshotReading(active);
  if(t.soc<0)return "🔋 Deye: дані про заряд недоступні.";
  uint64_t age=(monotonicMs()-t.lastGood)/1000;
  bool stale=!t.lastOk||age>120;
  return String(stale?"⚠️ Застарілі дані. ":"🔋 ")+
    "Заряд батареї: "+String(t.soc)+" %. Відповідь логера "+String((unsigned long)age)+
    " с тому. Актуальність вимірювання інвертора не підтверджена.";
}
String controllerText() {
  bool active;Reading t=snapshotReading(active);
  return String("Deye Bot v")+VERSION+"\n"+batteryText()+"\nWi-Fi: "+
    (WiFi.status()==WL_CONNECTED?WiFi.SSID():String("offline"))+" "+String(WiFi.RSSI())+
    " dBm\nBLE: "+String(t.phase)+"\nRAM: "+String(ESP.getFreeHeap()/1024)+
    " KiB\nUptime: "+String((unsigned long)(monotonicMs()/1000))+" s\n"+
    (t.error[0]?String(t.error):String("No recorded BLE error"));
}
bool validFilePath(const String& path) {
  if(!path.length()||path.length()>240||path[0]=='/'||path.indexOf("..")>=0)return false;
  for(size_t i=0;i<path.length();++i){char c=path[i];if(!isalnum((unsigned char)c)&&c!='/'&&c!='_'&&c!='-'&&c!='.')return false;}
  return true;
}
bool beginOtaLock() {
  portENTER_CRITICAL(&stateMux);
  bool ok=!busy&&!otaBusy; if(ok)otaBusy=true;
  portEXIT_CRITICAL(&stateMux);return ok;
}
void endOtaLock() {portENTER_CRITICAL(&stateMux);otaBusy=false;portEXIT_CRITICAL(&stateMux);}
void telegramWorker(void*) {
  uint32_t revision=UINT32_MAX;
  int64_t offset=0;
  bool initialized=false;
  String fileId, nonce;
  size_t packageSize=0; uint64_t expires=0;
  for(;;) {
    TelegramConfig cfg;uint32_t current;
    xSemaphoreTake(tgMutex,portMAX_DELAY);cfg=tgConfig;current=tgRevision;xSemaphoreGive(tgMutex);
    if(revision!=current){revision=current;offset=0;initialized=false;fileId="";nonce="";}
    String token(cfg.token);
    if(!token.length()){tgStateSet("Not configured");delay(1000);continue;}
    if(WiFi.status()!=WL_CONNECTED){tgStateSet("Waiting for Wi-Fi");initialized=false;delay(3000);continue;}
    if(time(nullptr)<1700000000){tgStateSet("Waiting for secure clock (NTP)");delay(3000);continue;}
    if(!initialized) {
      auto me=tgCall(token,"getMe","");
      if(!me){tgStateSet("Telegram: "+tgLastError);delay(10000);continue;}
      String bot=tgString(field(field(me,"result"),"username"));cJSON_Delete(me);
      // Discard queued old messages on new credentials / restart, never execute stale commands.
      auto old=tgCall(token,"getUpdates","offset=-1&limit=1&timeout=0&allowed_updates=%5B%22message%22%5D");
      if(!old){tgStateSet("getUpdates: "+tgLastError);delay(10000);continue;}
      cJSON* item=nullptr;cJSON_ArrayForEach(item,field(old,"result"))offset=tgNumber(field(item,"update_id"))+1;
      cJSON_Delete(old);
      xSemaphoreTake(tgMutex,portMAX_DELAY);
      if(revision==tgRevision){tgBotName=bot;tgReady=true;tgHealth=true;tgState="Connected";}
      xSemaphoreGive(tgMutex);
      initialized=true;
      // One boot notification only after an OTA attempt, with actual version.
      xSemaphoreTake(tgMutex,portMAX_DELAY);bool note=tgStorage&&tgNvs.getBool("otaPending",false);xSemaphoreGive(tgMutex);
      if(cfg.adminId&&note&&!otaBootPending) {
        if(tgSend(token,cfg.adminId,String("ESP32 запустилася. Поточна версія: ")+VERSION)){xSemaphoreTake(tgMutex,portMAX_DELAY);tgNvs.remove("otaPending");xSemaphoreGive(tgMutex);}
      }
    }
    xSemaphoreTake(tgMutex,portMAX_DELAY);bool bootNote=tgStorage&&tgNvs.getBool("otaPending",false);xSemaphoreGive(tgMutex);
    if(cfg.adminId&&bootNote&&!otaBootPending){if(tgSend(token,cfg.adminId,String("ESP32 працює. Поточна версія: ")+VERSION)){xSemaphoreTake(tgMutex,portMAX_DELAY);tgNvs.remove("otaPending");xSemaphoreGive(tgMutex);}}
    auto updates=tgCall(token,"getUpdates","offset="+idText(offset)+"&limit=3&timeout=8&allowed_updates=%5B%22message%22%5D",15000);
    if(!updates){tgStateSet("Poll: "+tgLastError);initialized=false;delay(5000);continue;}
    tgStateSet("Connected",true);
    cJSON* event=nullptr;
    cJSON_ArrayForEach(event,field(updates,"result")) {
      int64_t id=tgNumber(field(event,"update_id"));if(id>=offset)offset=id+1;
      // Abort processing if local config changed during poll.
      xSemaphoreTake(tgMutex,portMAX_DELAY);bool same=tgRevision==revision;cfg=tgConfig;String code=pairCode;uint64_t until=pairExpires;xSemaphoreGive(tgMutex);
      if(!same)break;
      auto msg=field(event,"message");auto chat=field(msg,"chat");auto from=field(msg,"from");
      int64_t chatId=tgNumber(field(chat,"id")), fromId=tgNumber(field(from,"id"));
      if(!chatId||chatId!=fromId||tgString(field(chat,"type"))!="private")continue;
      String text=tgString(field(msg,"text"));text.trim();
      if(!cfg.adminId) {
        if(monotonicMs()<until&&text==String("/pair ")+code) {
          xSemaphoreTake(tgMutex,portMAX_DELAY);
          bool paired=false;if(tgRevision==revision&&!tgConfig.adminId&&pairCode==code){TelegramConfig candidate=tgConfig;candidate.adminId=fromId;paired=saveTgLocked(candidate);if(paired){pairCode="";pairExpires=0;}}
          xSemaphoreGive(tgMutex);
          if(paired)tgSend(token,chatId,"✅ Адміністратор підключений. /status або /battery");
        }
        continue;
      }
      if(fromId!=cfg.adminId)continue;
      // Commands only from the paired administrator's private chat, never the residents' group.
      if(text=="/start"||text=="/help")tgSend(token,chatId,"/status — контролер\n/battery — заряд\nOTA: надішліть підписаний .deye файл і підтвердьте код.");
      else if(text=="/status")tgSend(token,chatId,controllerText());
      else if(text=="/battery")tgSend(token,chatId,batteryText());
      else if(text.startsWith("/install ")) {
        if(!nonce.length()||text!=String("/install ")+nonce||monotonicMs()>expires){tgSend(token,chatId,"Код оновлення невірний або прострочений.");continue;}
        if(!beginOtaLock()){tgSend(token,chatId,"BLE зайнятий. Спробуйте той самий код після завершення запиту.");continue;}
        String selected=fileId;size_t size=packageSize;fileId="";nonce="";
        tgSend(token,chatId,"Перевіряю підпис і записую неактивний розділ...");
        auto info=tgCall(token,"getFile","file_id="+tgForm(selected));
        String path=tgString(field(field(info,"result"),"file_path"));
        int64_t actual=tgNumber(field(field(info,"result"),"file_size"));cJSON_Delete(info);
        String error;
        bool installed=validFilePath(path)&&actual==(int64_t)size&&installSignedPackage("https://api.telegram.org/file/bot"+token+"/"+path,size,error);
        if(installed) {
          xSemaphoreTake(tgMutex,portMAX_DELAY);if(tgStorage)tgNvs.putBool("otaPending",true);xSemaphoreGive(tgMutex);
          tgSend(token,chatId,"✅ Підпис і образ перевірено. Перезапускаю ESP32.");
          delay(1000);ESP.restart();
        }
        endOtaLock();
        tgSend(token,chatId,"❌ Оновлення не встановлено: "+(error.length()?error:String("file lookup failed")));
      } else {
        auto document=field(msg,"document");
        String filename=tgString(field(document,"file_name"));
        if(document) {
          if(!otaKeyReady()){tgSend(token,chatId,"OTA вимкнено: немає ключа підпису.");continue;}
          int64_t size=tgNumber(field(document,"file_size"));
          String candidate=tgString(field(document,"file_id"));
          if(!filename.endsWith(".deye")||size<=(int64_t)OTA_HEADER||size>(int64_t)(OTA_HEADER+OTA_MAX_IMAGE)||!candidate.length()||candidate.length()>300){tgSend(token,chatId,"Потрібний підписаний файл .deye відповідного розміру.");continue;}
          fileId=candidate;packageSize=(size_t)size;nonce=randomHex();expires=monotonicMs()+300000;
          tgSend(token,chatId,"Отримав пакет OTA. Підтвердіть протягом 5 хвилин:\n/install "+nonce);
        }
      }
    }
    cJSON_Delete(updates);
    delay(250);
  }
}
void initTelegram() {
  tgMutex=xSemaphoreCreateMutex();if(!tgMutex)return;
  tgStorage=tgNvs.begin("deye_tg",false);
  TelegramConfig candidate;
  if(tgStorage&&tgNvs.getBytesLength("config")==sizeof(candidate)&&
      tgNvs.getBytes("config",&candidate,sizeof(candidate))==sizeof(candidate)&&candidate.version==TG_CONFIG_VERSION&&candidate.token[127]==0&&validBotToken(candidate.token))tgConfig=candidate;
  if(tgConfig.token[0]&&!tgConfig.adminId)newPairLocked();
  // Certificate validation uses NTP time; never fall back to insecure TLS.
  configTime(0,0,"pool.ntp.org","time.google.com");
  esp_log_level_set("HTTP_CLIENT",ESP_LOG_NONE);
  esp_log_level_set("esp-tls",ESP_LOG_NONE);
  esp_ota_img_states_t imageState;
  otaBootPending=esp_ota_get_state_partition(esp_ota_get_running_partition(),&imageState)==ESP_OK&&imageState==ESP_OTA_IMG_PENDING_VERIFY;
  otaBootDeadline=monotonicMs()+120000;
  if(xTaskCreate(telegramWorker,"telegram",12288,nullptr,1,nullptr)!=pdPASS)tgStateSet("Telegram worker unavailable");
}
void otaHealthTick() {
  if(!otaBootPending||!tgMutex)return;
  xSemaphoreTake(tgMutex,portMAX_DELAY);bool healthy=tgHealth;xSemaphoreGive(tgMutex);
  if(healthy&&readQueue&&WiFi.status()==WL_CONNECTED) {
    if(esp_ota_mark_app_valid_cancel_rollback()==ESP_OK)otaBootPending=false;
  } else if(monotonicMs()>otaBootDeadline) {
    // A new application that cannot establish authenticated Telegram and initialize
    // local monitoring is not accepted; only this ESP32 is reverted.
    esp_ota_mark_app_invalid_rollback_and_reboot();
  }
}
