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

// from > 0 fortsätter en avbruten hämtning därifrån.
static bool open(HTTPClient &http, NetworkClientSecure &tls, const char *url, uint32_t from = 0) {
  tls.setCACertBundle(CA_START, CA_END - CA_START);
  tls.setHandshakeTimeout(12);                    // sekunder, annars 120
  http.setConnectTimeout(8000); http.setTimeout(8000);
  http.setUserAgent("PowerGridDisplay");
  if (!http.begin(tls, url)) return false;
  if (from) http.addHeader("Range", String("bytes=") + from + "-");
  int code = http.GET();
  if (code != (from ? 206 : 200)) Serial.printf("Uppdatering: HTTP %d\n", code);
  return code == (from ? 206 : 200);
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
  if (!Update.begin(m.size)) { Serial.println("Uppdatering: kan inte skriva till minnet"); return false; }

  mbedtls_sha256_context sha;
  mbedtls_sha256_init(&sha);
  mbedtls_sha256_starts(&sha, 0);
  static uint8_t buf[4096];
  uint32_t done = 0;
  bool ok = true;
  // Wifi kan vara svajigt: bryts hämtningen fortsätter den där den var, tills sex försök i rad inte gett något.
  for (int tries = 0; ok && done < m.size && tries < 6; tries++) {
    if (tries) delay(1500);
    NetworkClientSecure tls; HTTPClient http;
    if (!open(http, tls, url, done)) continue;
    if (http.getSize() != (int)(m.size - done)) { Serial.println("Uppdatering: fel storlek"); continue; }
    NetworkClient *in = http.getStreamPtr();
    uint32_t last = millis();
    while (ok && done < m.size && millis() - last < 10000) {
      int n = in->read(buf, min((uint32_t)sizeof buf, m.size - done));
      if (n > 0) {
        mbedtls_sha256_update(&sha, buf, n);
        ok = Update.write(buf, n) == (size_t)n;
        done += n; last = millis(); tries = 0;
        progress(done * 100ULL / m.size);
      } else {
        if (!in->connected() && !in->available()) break;
        delay(5);
      }
    }
    if (done < m.size) Serial.printf("Uppdatering: avbrott vid %lu av %lu byte\n", (unsigned long)done, (unsigned long)m.size);
  }
  ok = ok && done == m.size;
  uint8_t d[32]; char hex[65];
  mbedtls_sha256_finish(&sha, d);
  mbedtls_sha256_free(&sha);
  for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", d[i]);
  // Kortet byter version först när hela filen stämmer med kontrollsumman.
  if (!ok || strcmp(hex, m.sha256)) { Update.abort(); Serial.println("Uppdatering: filen stämmer inte, avbryter"); return false; }
  return Update.end();
}
