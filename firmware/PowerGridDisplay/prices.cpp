#include "prices.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Dagar sedan 1970-01-01 (gregoriansk kalender).
static int32_t daysFromCivil(int y, int m, int d) {
  y -= m <= 2;
  int era = y / 400, yoe = y - era * 400;
  int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}

static bool parseIso(const char *s, int32_t *out) {
  int y, mo, d, h, mi, se, oh, om; char sign;
  if (sscanf(s, "%4d-%2d-%2dT%2d:%2d:%2d%c%2d:%2d", &y, &mo, &d, &h, &mi, &se, &sign, &oh, &om) != 9) return false;
  if (sign != '+' && sign != '-') return false;
  int32_t off = (oh * 3600 + om * 60) * (sign == '-' ? -1 : 1);
  *out = daysFromCivil(y, mo, d) * 86400 + h * 3600 + mi * 60 + se - off;
  return true;
}

static const char *value(const char *obj, const char *end, const char *key) {
  const char *p = strstr(obj, key);
  if (!p || p > end) return nullptr;
  p += strlen(key);
  while (*p == ' ' || *p == ':' || *p == '"') p++;
  return p < end ? p : nullptr;
}

int parsePrices(const char *json, Slot *out, int have, int max) {
  int n = have;
  const char *p = json;
  while ((p = strchr(p, '{'))) {
    const char *end = strchr(p, '}');
    if (!end) return -1;
    const char *sek = value(p, end, "\"SEK_per_kWh\"");
    const char *ts = value(p, end, "\"time_start\"");
    const char *te = value(p, end, "\"time_end\"");
    int32_t a, b;
    if (!sek || !ts || !te || !parseIso(ts, &a) || !parseIso(te, &b)) return -1;
    char *stop;
    float price = strtof(sek, &stop);
    if (stop == sek || b <= a || b - a > 3600) return -1;
    for (; a < b; a += SLOT_SEC) {            // ett timpris blir fyra kvartar
      if (n >= max) return -1;
      if (n && a <= out[n - 1].start) return -1;
      out[n++] = {a, price};
    }
    p = end;
  }
  return n > have ? n - have : -1;
}

int findSlot(const Slot *s, int n, time_t t) {
  for (int i = 0; i < n; i++)
    if (t >= s[i].start && t < s[i].start + SLOT_SEC) return i;
  return -1;
}

int cheapest(const Slot *s, int from, int to, int len) {
  int best = -1; float bestSum = 0;
  for (int i = from; i >= 0 && i + len <= to; i++) {
    if (s[i + len - 1].start - s[i].start != (len - 1) * SLOT_SEC) continue;   // lucka i datan
    float sum = 0;
    for (int k = 0; k < len; k++) sum += s[i + k].sek;
    if (best < 0 || sum < bestSum - 1e-5f) { best = i; bestSum = sum; }
  }
  return best;
}

int bestDaytime(const Slot *s, int n, time_t now, bool *tomorrow) {
  static const int LEN = 2 * 3600 / SLOT_SEC;
  *tomorrow = now > dayStart(now, 1) - LEN * SLOT_SEC;
  time_t day = dayStart(now, *tomorrow), end = dayStart(now, *tomorrow + 1);
  struct tm tm; localtime_r(&day, &tm);
  tm.tm_hour = 8; tm.tm_isdst = -1;            // via mktime, så att det stämmer när klockan ställs om
  time_t begin = mktime(&tm);
  int from = 0, to = 0;
  while (from < n && (s[from].start < begin || s[from].start + SLOT_SEC <= now)) from++;
  while (to < n && s[to].start < end) to++;
  return cheapest(s, from, to, LEN);
}

Stats stats(const Slot *s, int from, int to) {
  Stats r = {0, 0, 0, 0};
  for (int i = from; i < to; i++) {
    float p = s[i].sek;
    if (!r.n || p < r.lo) r.lo = p;
    if (!r.n || p > r.hi) r.hi = p;
    r.avg += p; r.n++;
  }
  if (r.n) r.avg /= r.n;
  return r;
}

int level(float p, float lo, float hi) {
  if (hi - lo < 0.05f) return 1;              // nästan platt pris: ingen dramatik
  float q = (p - lo) / (hi - lo);
  return q < 0.25f ? 0 : q < 0.5f ? 1 : q < 0.75f ? 2 : 3;
}

time_t dayStart(time_t t, int addDays) {
  struct tm tm; localtime_r(&t, &tm);
  tm.tm_mday += addDays; tm.tm_hour = tm.tm_min = tm.tm_sec = 0; tm.tm_isdst = -1;
  return mktime(&tm);
}
