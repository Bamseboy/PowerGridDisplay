// Minimal Modbus TCP-klient. Den kan bara LÄSA (funktion 0x04) och kan därför
// aldrig ändra något i växelriktaren. Register enligt Sigenergy Modbus Protocol V2.10.
#pragma once
#include "model.h"
#include <string.h>

static const uint8_t SIGEN_PLANT = 247;        // hela anläggningens adress

enum class Mb : uint8_t { Ok, Refused, Broken };  // Refused = registret finns inte, Broken = koppla om

template <class C>
Mb mbRead(C &c, uint16_t addr, uint16_t count, uint16_t *out) {
  static uint16_t tid = 0;
  tid++;
  uint8_t q[12] = {uint8_t(tid >> 8), uint8_t(tid), 0, 0, 0, 6, SIGEN_PLANT, 0x04,
                   uint8_t(addr >> 8), uint8_t(addr), uint8_t(count >> 8), uint8_t(count)};
  if (c.write(q, sizeof q) != sizeof q) return Mb::Broken;
  uint8_t h[9];
  if (c.readBytes(h, 9) != 9) return Mb::Broken;
  if (h[0] != q[0] || h[1] != q[1] || h[2] || h[3] || h[6] != SIGEN_PLANT) return Mb::Broken;
  if (h[7] == 0x84) return Mb::Refused;
  if (h[7] != 0x04 || h[8] != count * 2 || count > 32) return Mb::Broken;
  uint8_t d[64];
  if (c.readBytes(d, h[8]) != h[8]) return Mb::Broken;
  for (int i = 0; i < count; i++) out[i] = d[2 * i] << 8 | d[2 * i + 1];
  return Mb::Ok;
}

inline int32_t mbS32(const uint16_t *r) { return int32_t(uint32_t(r[0]) << 16 | r[1]); }

// Läser allt som visas. pause(ms) håller protokollets krav på minst 100 ms mellan frågor.
template <class C, class P>
bool sigenRead(C &c, Sigen &s, P pause) {
  uint16_t r[4];
  Sigen n;
  if (mbRead(c, 30005, 2, r) != Mb::Ok) return false;
  n.grid = mbS32(r) / 1000.0f; pause(120);
  if (mbRead(c, 30014, 1, r) != Mb::Ok) return false;
  n.soc = r[0] / 10.0f; pause(120);
  if (mbRead(c, 30035, 4, r) != Mb::Ok) return false;
  n.pv = mbS32(r) / 1000.0f; n.ess = mbS32(r + 2) / 1000.0f; pause(120);
  n.load = n.pv + n.grid - n.ess;
  if (n.load < 0) n.load = 0;
  Mb m = mbRead(c, 30272, 2, r);
  if (m == Mb::Broken) return false;
  if (m == Mb::Ok) { n.hasPvToday = true; n.pvToday = uint32_t(mbS32(r)) / 100.0f; }
  pause(120);
  m = mbRead(c, 30092, 2, r);
  if (m == Mb::Broken) return false;
  if (m == Mb::Ok) { n.hasLoadToday = true; n.loadToday = uint32_t(mbS32(r)) / 100.0f; }
  n.ok = true;
  s = n;
  return true;
}
