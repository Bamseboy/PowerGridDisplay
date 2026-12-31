#include "ota.h"
#include "version.h"
#include <Arduino.h>
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <Update.h>
#include <esp_ota_ops.h>
#include <mbedtls/sha256.h>

#define RELEASE_URL "https://raw.githubusercontent.com/Bamseboy/PowerGridDisplay/"

extern const uint8_t CA_START[] asm("_binary_x509_crt_bundle_start");
extern const uint8_t CA_END[] asm("_binary_x509_crt_bundle_end");

// En ny version är på prov tills otaConfirm(). Startar den om dessförinnan, till exempel
// för att den kraschar, går kortet själv tillbaka till den förra.
extern "C" bool verifyRollbackLater() { return true; }

void otaConfirm() { esp_ota_mark_app_valid_cancel_rollback(); }

static bool open(HTTPClient &http, NetworkClientSecure &tls, const char *url) {
  tls.setCACertBundle(CA_START, CA_END - CA_START);
  http.setConnectTimeout(8000); http.setTimeout(8000);
  http.setUserAgent("PowerGridDisplay");
  if (!http.begin(tls, url)) return false;
  int code = http.GET();
  if (code != 200) Serial.printf("Uppdatering: HTTP %d\n", code);
  return code == 200;
}

OtaCheck otaCheck(Manifest &m, const char *branch) {
  char url[192];
  snprintf(url, sizeof url, RELEASE_URL "%s/release/version.json", branch);
  NetworkClientSecure tls; HTTPClient http;
  if (!open(http, tls, url) || http.getSize() > 1024) return OtaCheck::Failed;
  if (!parseManifest(http.getString().c_str(), m)) return OtaCheck::Failed;
  return m.version > FW_VERSION ? OtaCheck::Newer : OtaCheck::Current;
}

bool otaInstall(const Manifest &m, void (*progress)(int), const char *branch) {
  char url[192];
  snprintf(url, sizeof url, RELEASE_URL "%s/release/firmware-v%d.bin", branch, m.version);
  NetworkClientSecure tls; HTTPClient http;
  if (!open(http, tls, url) || http.getSize() != (int)m.size) return false;
  if (!Update.begin(m.size)) return false;

  mbedtls_sha256_context sha;
  mbedtls_sha256_init(&sha);
  mbedtls_sha256_starts(&sha, 0);
  static uint8_t buf[4096];
  NetworkClient *in = http.getStreamPtr();
  uint32_t done = 0, last = millis();
  bool ok = true;
  while (ok && done < m.size) {
    int n = in->read(buf, min((uint32_t)sizeof buf, m.size - done));
    if (n > 0) {
      mbedtls_sha256_update(&sha, buf, n);
      ok = Update.write(buf, n) == (size_t)n;
      done += n; last = millis();
      progress(done * 100ULL / m.size);
    } else {
      if (millis() - last > 15000) ok = false;
      delay(5);
    }
  }
  uint8_t d[32]; char hex[65];
  mbedtls_sha256_finish(&sha, d);
  mbedtls_sha256_free(&sha);
  for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", d[i]);
  // Kortet byter version först när hela filen stämmer med kontrollsumman.
  if (!ok || strcmp(hex, m.sha256)) { Update.abort(); Serial.println("Uppdatering: filen stämmer inte, avbryter"); return false; }
  return Update.end();
}
