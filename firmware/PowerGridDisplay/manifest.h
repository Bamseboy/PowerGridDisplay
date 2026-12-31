// release/version.json i repot: {"version": 3, "size": 1582688, "sha256": "..."}
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static const uint32_t APP_MAX = 0x330000;         // programpartitionens storlek
struct Manifest { int version; uint32_t size; char sha256[65]; };

// Programfiler har ett eget märke efter filhuvudet. USB-filen (PowerGridDisplay.bin) börjar i
// stället med startladdaren och får inte hamna i programpartitionen.
inline bool isAppImage(const uint8_t *p, size_t n) {
  static const uint8_t MARK[4] = {0x32, 0x54, 0xCD, 0xAB};
  return n >= 36 && p[0] == 0xE9 && p[12] == 13 && !memcmp(p + 32, MARK, 4);   // 13 = ESP32-C6
}

// Testversioner får bara hämtas från grenar i det egna repot. Commit-nummer och pull-förfrågningar
// släpps inte igenom, eftersom GitHub även visar andras kopior av repot under dem.
inline bool isTestBranch(const char *s) {
  size_t n = strlen(s);
  return !strcmp(s, "main") || (n > 7 && n < 80 && !strncmp(s, "claude/", 7) && !strstr(s, "..") &&
         strspn(s, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_./") == n);
}

inline const char *jsonValue(const char *json, const char *key) {
  const char *p = strstr(json, key);
  if (!p) return nullptr;
  p += strlen(key);
  while (*p == ' ' || *p == ':' || *p == '"') p++;
  return p;
}
inline bool parseManifest(const char *json, Manifest &m) {
  const char *v = jsonValue(json, "\"version\""), *s = jsonValue(json, "\"size\""), *h = jsonValue(json, "\"sha256\"");
  if (!v || !s || !h) return false;
  m.version = atoi(v);
  m.size = strtoul(s, nullptr, 10);
  if (strspn(h, "0123456789abcdef") != 64) return false;
  memcpy(m.sha256, h, 64); m.sha256[64] = 0;
  return m.version > 0 && m.size > 0 && m.size <= APP_MAX;
}
