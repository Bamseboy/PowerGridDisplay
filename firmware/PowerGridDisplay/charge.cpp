#include "charge.h"
#include "prices.h"

static time_t clockOn(time_t t, int addDays, int hour) {
  struct tm tm; localtime_r(&t, &tm);
  tm.tm_mday += addDays; tm.tm_hour = hour; tm.tm_min = tm.tm_sec = 0; tm.tm_isdst = -1;
  return mktime(&tm);
}

ChargeWindow chargeWindow(time_t now) {
  int d = now < clockOn(now, 0, CHARGE_TO) ? -1 : 0;
  ChargeWindow w;
  w.start = clockOn(now, d, CHARGE_FROM); w.end = clockOn(now, d + 1, CHARGE_TO);
  w.hours = (w.end - w.start) / 3600;
  return w;
}

bool makePlan(const Slot *s, int n, time_t now, ChargeState &c) {
  ChargeWindow w = chargeWindow(now);
  float price[16]; bool free[16];
  for (int h = 0; h < w.hours; h++) {
    time_t t = w.start + h * 3600;
    free[h] = now < t + SLOT_SEC;                 // en nyss påbörjad timme räknas med
    if (!free[h]) continue;
    int f = findSlot(s, n, t);
    if (f < 0 || f + 4 > n || s[f + 3].start != t + 3 * SLOT_SEC) return false;
    price[h] = stats(s, f, f + 4).avg;
  }
  uint16_t mask = 0;
  for (int k = 0; k < CHARGE_HOURS; k++) {
    int best = -1;
    for (int h = 0; h < w.hours; h++) if (free[h] && (best < 0 || price[h] < price[best] - 1e-5f)) best = h;
    if (best < 0) break;
    free[best] = false; mask |= 1 << best;
  }
  c.night = w.start; c.mask = mask;
  return true;
}

uint16_t chargeMask(const ChargeState &c, const ChargeWindow &w) {
  if (c.night == w.start) return c.mask;
  uint16_t m = 0;
  for (int h = 0; h < w.hours; h++) {
    time_t t = w.start + h * 3600; struct tm tm; localtime_r(&t, &tm);
    if (tm.tm_hour >= FALLBACK_FROM && tm.tm_hour < FALLBACK_TO) m |= 1 << h;
  }
  return m;
}

static int hourAt(const ChargeWindow &w, time_t now) { return now < w.start ? -1 : (now - w.start) / 3600; }

bool chargePlanned(const ChargeState &c, time_t now) {
  ChargeWindow w = chargeWindow(now); int h = hourAt(w, now);
  return h >= 0 && (chargeMask(c, w) >> h & 1);
}

time_t chargeOff(const ChargeState &c, time_t now) {
  ChargeWindow w = chargeWindow(now); uint16_t m = chargeMask(c, w);
  int h = hourAt(w, now); if (h < 0) h = 0;
  while (h < w.hours && !(m >> h & 1)) h++;
  if (h == w.hours) return w.end;
  while (h < w.hours && (m >> h & 1)) h++;
  return w.start + h * 3600;
}

time_t chargeNextOn(const ChargeState &c, time_t now) {
  ChargeWindow w = chargeWindow(now); uint16_t m = chargeMask(c, w);
  for (int h = hourAt(w, now) + 1; h < w.hours; h++)
    if ((m >> h & 1) && (h == 0 || !(m >> (h - 1) & 1))) return w.start + h * 3600;
  return 0;
}

void chargeTick(ChargeState &c, const Slot *s, int n, time_t now) {
  if (c.night != chargeWindow(now).start) makePlan(s, n, now, c);
  if (c.manual && now >= c.until) c.manual = MANUAL_NONE;       // gäller även om displayen var avstängd då
  if (c.manual == (chargePlanned(c, now) ? MANUAL_ON : MANUAL_OFF)) c.manual = MANUAL_NONE;
  c.until = c.manual ? chargeOff(c, now) : 0;
}

bool chargeWant(const ChargeState &c, time_t now) {
  return c.manual ? c.manual == MANUAL_ON : chargePlanned(c, now);
}

void chargeManual(ChargeState &c, bool on, time_t now) {
  c.manual = on ? MANUAL_ON : MANUAL_OFF;
  c.until = chargeOff(c, now);
}
