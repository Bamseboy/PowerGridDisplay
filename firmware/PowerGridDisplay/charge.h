// Laddning av elbilen på nattens billigaste timmar. Utan Arduino-beroenden, så att den kan testas på en dator.
#pragma once
#include "model.h"
#include <stdio.h>

static const int CHARGE_FROM = 19, CHARGE_TO = 6, CHARGE_HOURS = 5;   // klockslag och antal hela timmar
static const int FALLBACK_FROM = 1, FALLBACK_TO = 6;                  // används om priserna saknas

struct ChargeWindow { time_t start, end; int hours; };                // 11 timmar, 10 eller 12 när klockan ställs om

// Natten som pågår, eller nästa om klockan är mellan CHARGE_TO och CHARGE_FROM.
ChargeWindow chargeWindow(time_t now);
// Väljer de billigaste timmarna av dem som inte har börjat. false om priserna för natten inte är kompletta.
bool   makePlan(const Slot *s, int n, time_t now, ChargeState &c);
// Bit i = ladda timme i. Utan plan för natten används reservtimmarna.
uint16_t chargeMask(const ChargeState &c, const ChargeWindow &w);
bool   chargePlanned(const ChargeState &c, time_t now);
// Nästa gång automatiken stänger av: slutet på pågående eller nästa laddpass, annars nattens slut.
time_t chargeOff(const ChargeState &c, time_t now);
time_t chargeNextOn(const ChargeState &c, time_t now);                // 0 om inget mer pass är planerat
// Gör en plan när priserna finns och släpper ett manuellt val när automatiken stänger av.
void   chargeTick(ChargeState &c, const Slot *s, int n, time_t now);
bool   chargeWant(const ChargeState &c, time_t now);
void   chargeManual(ChargeState &c, bool on, time_t now);

// Håller Shellyn i rätt läge. relay(path, on) gör anropet och lämnar reläets läge i on.
struct ShellyCtl {
  int     known = -1;          // senast bekräftade läge, -1 = okänt
  int32_t armed = 0;           // då stänger Shellyns egen timer av

  bool    want(const Charger &c, bool autoOn, time_t now) const {
    return autoOn ? chargeWant(c.st, now) : c.st.manual ? c.st.manual == MANUAL_ON : known == 1;
  }
  int32_t offAt(const Charger &c, bool autoOn, time_t now) const {
    return autoOn && want(c, autoOn, now) ? chargeOff(c.st, now) : 0;
  }
  bool    pending(const Charger &c, bool autoOn, time_t now) const {
    int32_t off = offAt(c, autoOn, now);
    return want(c, autoOn, now) != (known == 1) || (off && off != armed);
  }
  template <class R>
  Shelly step(R relay, Charger &c, bool autoOn, time_t now) {
    bool on = false;
    Shelly r = relay("/relay/0", on);
    if (r != Shelly::Ok) return r;
    // Någon annan, till exempel Shelly-appen, slog på: räkna det som en manuell start.
    if (autoOn && on && known == 0 && !chargeWant(c.st, now)) chargeManual(c.st, true, now);
    if (!autoOn && !c.st.manual) known = on;      // utan automatik visas bara läget
    bool w = want(c, autoOn, now); int32_t off = offAt(c, autoOn, now);
    if (on != w || (off && off != armed)) {
      char path[48];
      // Timern gör att Shellyn stänger av själv om displayen eller wifi slutar fungera.
      if (off) snprintf(path, sizeof path, "/relay/0?turn=on&timer=%ld", (long)(off - now + 60));
      else snprintf(path, sizeof path, "/relay/0?turn=%s", w ? "on" : "off");
      known = -1;                                 // kan ha gått fram även om svaret uteblir
      r = relay(path, on);
      if (r == Shelly::Ok && on != w) r = Shelly::NoContact;
      if (r != Shelly::Ok) return r;
      armed = off;
    }
    known = c.on = on;
    if (!autoOn) c.st.manual = MANUAL_NONE;       // utfört
    return r;
  }
};
