#pragma once
#include <esp_http_client.h>
#include <esp_crt_bundle.h>
#include <esp_ota_ops.h>
#include <mbedtls/pk.h>
#include <mbedtls/sha256.h>
#if __has_include("signing_public_key.h")
#include "signing_public_key.h"
#else
static const char OTA_PUBLIC_KEY[] = "";
#endif

constexpr size_t OTA_HEADER = 268;  // magic[8], little endian length[4], RSA signature[256]
constexpr size_t OTA_MAX_IMAGE = 0x1e0000;
constexpr char OTA_MAGIC[] = "DEYEOTA1";
bool otaKeyReady() { return OTA_PUBLIC_KEY[0] != '\0'; }

esp_http_client_handle_t httpsClient(const String& url, int timeoutMs) {
  esp_http_client_config_t cfg = {};
  cfg.url = url.c_str();
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.timeout_ms = timeoutMs;
  cfg.disable_auto_redirect = true;
  cfg.buffer_size = 2048;
  cfg.buffer_size_tx = 1024;
  return esp_http_client_init(&cfg);
}
bool readExact(esp_http_client_handle_t http, uint8_t* p, size_t n) {
  while (n) {
    int got = esp_http_client_read(http, reinterpret_cast<char*>(p), n);
    if (got <= 0) return false;
    p += got; n -= got;
  }
  return true;
}
bool validSignedImage(const uint8_t* digest, const uint8_t* signature) {
  mbedtls_pk_context pk; mbedtls_pk_init(&pk);
  bool ok = false;
  if (otaKeyReady() && mbedtls_pk_parse_public_key(&pk,
          reinterpret_cast<const unsigned char*>(OTA_PUBLIC_KEY), strlen(OTA_PUBLIC_KEY)+1) == 0 &&
      mbedtls_pk_can_do(&pk, MBEDTLS_PK_RSA) && mbedtls_pk_get_bitlen(&pk) == 2048) {
    ok = mbedtls_pk_verify(&pk, MBEDTLS_MD_SHA256, digest, 32, signature, 256) == 0;
  }
  mbedtls_pk_free(&pk); return ok;
}
// Downloads only to the inactive app slot. No switch until hash, signature,
// format and flash image validation all succeed.
bool installSignedPackage(const String& url, size_t expected, String& error) {
  error = "OTA download failed";
  if (!otaKeyReady()) { error = "OTA signing key not installed"; return false; }
  const esp_partition_t* part = esp_ota_get_next_update_partition(nullptr);
  if (!part || part->size < expected - OTA_HEADER || expected <= OTA_HEADER ||
      expected > OTA_HEADER + OTA_MAX_IMAGE) { error = "Invalid OTA package size or partition"; return false; }
  auto http = httpsClient(url, 15000);
  if (!http) { error = "HTTPS initialization failed"; return false; }
  esp_ota_handle_t handle = 0;
  bool writing = false, ok = false;
  mbedtls_sha256_context sha; mbedtls_sha256_init(&sha);
  uint8_t header[OTA_HEADER], buf[2048], digest[32];
  if (esp_http_client_open(http, 0) == ESP_OK) {
    const int64_t length = esp_http_client_fetch_headers(http);
    if (esp_http_client_get_status_code(http) == 200 && length == (int64_t)expected &&
        readExact(http, header, sizeof(header))) {
      const uint32_t size = (uint32_t)header[8] | (uint32_t)header[9]<<8 |
                            (uint32_t)header[10]<<16 | (uint32_t)header[11]<<24;
      if (memcmp(header, OTA_MAGIC, 8) != 0 || size != expected - OTA_HEADER || size > part->size) {
        error = "Invalid signed package header";
      } else if (esp_ota_begin(part, size, &handle) != ESP_OK) {
        error = "Could not start writing inactive slot";
      } else {
        writing = true;
        size_t remaining = size;
        bool hashed = mbedtls_sha256_starts(&sha, 0) == 0;
        bool first = true;
        while (remaining && hashed) {
          size_t chunk = remaining < sizeof(buf) ? remaining : sizeof(buf);
          if (!readExact(http, buf, chunk)) { error = "Incomplete download"; hashed = false; break; }
          if (first && buf[0] != 0xe9) { error = "Not an ESP32 application image"; hashed = false; break; }
          first = false;
          if (esp_ota_write(handle, buf, chunk) != ESP_OK ||
              mbedtls_sha256_update(&sha, buf, chunk) != 0) {
            error = "Flash write or hash failed"; hashed = false; break;
          }
          remaining -= chunk;
          delay(1);
        }
        if (hashed && remaining == 0 && mbedtls_sha256_finish(&sha, digest) == 0) {
          if (!validSignedImage(digest, header+12)) error = "Firmware signature invalid; old firmware retained";
          else {
            esp_err_t result = esp_ota_end(handle);
            writing = false;
            if (result != ESP_OK) error = "Application validation failed";
            else if (esp_ota_set_boot_partition(part) != ESP_OK) error = "Could not select verified application";
            else { ok = true; error = ""; }
          }
        }
      }
    } else error = "HTTPS status, file length or header mismatch";
  }
  if (writing) esp_ota_abort(handle);
  mbedtls_sha256_free(&sha);
  esp_http_client_close(http);
  esp_http_client_cleanup(http);
  return ok;
}
