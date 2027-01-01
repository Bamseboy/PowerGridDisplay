// Prislogik utan Arduino-beroenden, så att den kan testas på en dator.
#pragma once
#include "model.h"

static const int SLOT_SEC = 900;

// Läser svaret från elprisetjustnu.se och lägger till i out. Ger antalet nya, -1 om svaret är trasigt.
int   parsePrices(const char *json, Slot *out, int have, int max);
// Index för den kvart som innehåller t, eller -1.
int   findSlot(const Slot *s, int n, time_t t);
// Billigaste sammanhängande perioden av len kvartar som börjar i [from, to-len]. -1 om den inte ryms.
int   cheapest(const Slot *s, int from, int to, int len);
// De två billigaste timmarna i följd kl. 08-24, utan kvartar som har passerat. Ryms inte två timmar
// före midnatt gäller det morgondagen i stället, och då sätts tomorrow. -1 om priserna saknas.
int   bestDaytime(const Slot *s, int n, time_t now, bool *tomorrow);
struct Stats { int n; float lo, hi, avg; };
Stats stats(const Slot *s, int from, int to);
// 0 = billigt .. 3 = dyrt, relativt spannet lo..hi.
int   level(float p, float lo, float hi);
// Lokal midnatt för dagen som innehåller t, plus addDays.
time_t dayStart(time_t t, int addDays);
