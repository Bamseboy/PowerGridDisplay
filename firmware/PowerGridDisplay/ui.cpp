#include "ui.h"
#include "charge.h"
#include "prices.h"
#include "version.h"
#include <lvgl.h>
#include <initializer_list>
#include <math.h>
#include <stdio.h>
#include <string.h>

LV_FONT_DECLARE(font_r10);
LV_FONT_DECLARE(font_r13);
LV_FONT_DECLARE(font_b11);
LV_FONT_DECLARE(font_b12);
LV_FONT_DECLARE(font_b18);
LV_FONT_DECLARE(font_b50);
LV_FONT_DECLARE(font_b44);   // bara PÅ, AV och –

#define C(x) lv_color_hex(x)
// Panelen visar mörka toner ljusare än en datorskärm, så de är valda extra mörka.
static const uint32_t LIGHT = 0xD3E5F4, DARK = 0x05070D, PANEL = 0x161B28, INK = 0x000000, BLUE = 0x2B5FC7,
                      MUTED_ON_LIGHT = 0x2A3344, MUTED = 0x9AA6BC, CYAN = 0x56BDF0, BUTTON = 0x7CC4FA,
                      GRIDLINE = 0x2C3448, UNPICKED = 0x465069, WHITE = 0xF2F6FC;
static const uint32_t LEVEL[4] = {0x3D6BF0, 0xA9CDE8, 0xF2A03D, 0xD9553A};

static const int W = 172, H = 320, PAGES = UI_PAGES;

static Model M;
static time_t NOW;
static UiActions act;
static lv_obj_t *tiles, *tile[PAGES], *dot[PAGES], *portal;

// ---------- små hjälpare ----------
static lv_obj_t *box(lv_obj_t *p, int x, int y, int w, int h, uint32_t col, int radius = 0) {
  lv_obj_t *o = lv_obj_create(p);
  lv_obj_remove_style_all(o);
  lv_obj_set_pos(o, x, y); lv_obj_set_size(o, w, h);
  lv_obj_set_style_bg_color(o, C(col), 0); lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(o, radius, 0);
  lv_obj_clear_flag(o, (lv_obj_flag_t)(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
  return o;
}
static lv_obj_t *text(lv_obj_t *p, int x, int y, int w, const lv_font_t *f, uint32_t col, lv_text_align_t al, const char *s = "") {
  lv_obj_t *l = lv_label_create(p);
  lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  lv_obj_set_pos(l, x, y); lv_obj_set_width(l, w);
  lv_obj_set_style_text_font(l, f, 0); lv_obj_set_style_text_color(l, C(col), 0);
  lv_obj_set_style_text_align(l, al, 0);
  lv_label_set_text(l, s);
  return l;
}
static void setText(lv_obj_t *l, const char *s) { if (strcmp(lv_label_get_text(l), s)) lv_label_set_text(l, s); }
static void color(lv_obj_t *l, uint32_t c) { lv_obj_set_style_text_color(l, C(c), 0); }

// Svenskt decimalkomma. Undviker "-0,0".
static const char *num(char *b, size_t n, float v, int dec) {
  if (fabsf(v) < 0.5f * powf(10, -dec)) v = 0;
  snprintf(b, n, "%.*f", dec, v);
  for (char *c = b; *c; c++) if (*c == '.') *c = ',';
  return b;
}
static void hhmm(char *b, time_t t) { struct tm tm; localtime_r(&t, &tm); snprintf(b, 6, "%02d:%02d", tm.tm_hour, tm.tm_min); }
static float shown(float sek) { return M.cfg.vat ? sek * 1.25f : sek; }

// ---------- stapeldiagram ----------
struct Chart {
  lv_obj_t *o;
  int n = 0, pitch = 3, barW = 2, mark = -1;   // mark = stapel som är "nu"
  int pick = -1;                               // bitmask över valda staplar, -1 = färg efter pris
  float v[48]; bool has[48];
  char xl[3][6];
};
static Chart cNow, cDay[2], cNight;
static const int PLOT_X = 24, PLOT_W = 144;

// rect(x, y, b, h, färg) och label(x, y, b, justering, text) ritar, så att skärmen och webbsidan får samma diagram.
template <class R, class L>
static void paintChart(const Chart &c, int x0, int y1, R rect, L label) {
  int plotH = lv_obj_get_height(c.o) - 21, top = y1 + 6, px = x0 + PLOT_X;
  float lo = 0, hi = 0, vlo = 0, vhi = 0; bool any = false;
  for (int i = 0; i < c.n; i++) if (c.has[i]) {
    if (!any || c.v[i] < vlo) vlo = c.v[i];
    if (!any || c.v[i] > vhi) vhi = c.v[i];
    any = true;
  }
  if (!any) return;
  lo = LV_MIN(0.0f, vlo); hi = LV_MAX(0.0f, vhi);
  static const float STEP[] = {0.05f, 0.1f, 0.2f, 0.5f, 1, 2, 5, 10};
  float step = 10;
  for (float s : STEP) if (ceilf(hi / s - 1e-3f) - floorf(lo / s + 1e-3f) <= 3) { step = s; break; }
  int t0 = (int)floorf(lo / step + 1e-3f), t1 = (int)ceilf(hi / step - 1e-3f);
  if (t1 == t0) t1++;
  float span = (t1 - t0) * step;
  auto Y = [&](float v) { return top + (int)lroundf((t1 * step - v) / span * plotH); };

  for (int t = t0; t <= t1; t++) {
    int y = Y(t * step);
    rect(px, y, PLOT_W, 1, C(GRIDLINE));
    char b[12]; num(b, sizeof b, t * step, t == 0 ? 0 : step < 0.1f ? 2 : step < 1 ? 1 : 0);
    label(x0, y - 6, PLOT_X - 3, LV_TEXT_ALIGN_RIGHT, b);
  }
  int y0 = Y(0);
  for (int i = 0; i < c.n; i++) if (c.has[i]) {
    int y = Y(c.v[i]);
    if (y == y0) y--;                                   // nollpris syns som en tunn linje
    int a = LV_MIN(y, y0 + 1), z = LV_MAX(y, y0 - 1);
    rect(px + i * c.pitch, a, c.barW, z - a + 1,
         i == c.mark ? C(WHITE) : c.pick >= 0 ? C(c.pick >> i & 1 ? BUTTON : UNPICKED) : C(LEVEL[level(c.v[i], vlo, vhi)]));
  }
  static const lv_text_align_t AL[3] = {LV_TEXT_ALIGN_LEFT, LV_TEXT_ALIGN_CENTER, LV_TEXT_ALIGN_RIGHT};
  for (int i = 0; i < 3; i++) label(px, top + plotH + 3, PLOT_W, AL[i], c.xl[i]);
}
static void drawChart(lv_event_t *e) {
  Chart &c = *(Chart *)lv_event_get_user_data(e);
  lv_draw_ctx_t *d = lv_event_get_draw_ctx(e);
  lv_area_t a; lv_obj_get_coords(c.o, &a);
  paintChart(c, a.x1, a.y1, [&](int x, int y, int w, int h, lv_color_t col) {
    lv_draw_rect_dsc_t rd; lv_draw_rect_dsc_init(&rd); rd.bg_color = col;
    lv_area_t r = {(lv_coord_t)x, (lv_coord_t)y, (lv_coord_t)(x + w - 1), (lv_coord_t)(y + h - 1)};
    lv_draw_rect(d, &rd, &r);
  }, [&](int x, int y, int w, lv_text_align_t al, const char *s) {
    lv_draw_label_dsc_t ld; lv_draw_label_dsc_init(&ld); ld.font = &font_r10; ld.color = C(MUTED); ld.align = al;
    lv_area_t r = {(lv_coord_t)x, (lv_coord_t)y, (lv_coord_t)(x + w - 1), (lv_coord_t)(y + 12)};
    lv_draw_label(d, &ld, &r, s, NULL);
  });
}
static void makeChart(Chart &c, lv_obj_t *p, int y, int h) {
  c.o = lv_obj_create(p);
  lv_obj_remove_style_all(c.o);
  lv_obj_set_pos(c.o, 0, y); lv_obj_set_size(c.o, W, h);
  lv_obj_clear_flag(c.o, (lv_obj_flag_t)(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
  lv_obj_add_event_cb(c.o, drawChart, LV_EVENT_DRAW_MAIN, &c);
}

// ---------- sida 1: elpris nu ----------
static lv_obj_t *pArea, *pPrice, *pVat, *pBestT, *pBest, *pStatus, *pLamp;

static void buildPrice(lv_obj_t *t) {
  box(t, 0, 0, W, 158, LIGHT);
  text(t, 16, 22, 100, &font_r13, INK, LV_TEXT_ALIGN_LEFT, "ELPRIS NU");
  pArea = text(t, 100, 18, 56, &font_b18, BLUE, LV_TEXT_ALIGN_RIGHT);
  pPrice = text(t, 0, 48, W, &font_b50, INK, LV_TEXT_ALIGN_CENTER);
  text(t, 0, 104, W, &font_b18, BLUE, LV_TEXT_ALIGN_CENTER, "kr/kWh");
  pVat = text(t, 0, 130, W, &font_r13, MUTED_ON_LIGHT, LV_TEXT_ALIGN_CENTER);
  text(t, 16, 163, 150, &font_b12, CYAN, LV_TEXT_ALIGN_LEFT, "NÄSTA 12 TIMMAR");
  makeChart(cNow, t, 178, 70);
  lv_obj_t *b = box(t, 8, 250, W - 16, 41, BUTTON, 8);
  pBestT = text(b, 0, 4, W - 16, &font_b11, INK, LV_TEXT_ALIGN_CENTER);
  pBest = text(b, 0, 17, W - 16, &font_b18, INK, LV_TEXT_ALIGN_CENTER);
  pStatus = text(t, 0, 294, W, &font_r10, MUTED, LV_TEXT_ALIGN_CENTER);
  pLamp = box(t, 0, 298, 5, 5, CYAN, 3);
}

static void updatePrice() {
  char b[40];
  snprintf(b, sizeof b, "SE%d", M.cfg.area); setText(pArea, b);
  setText(pVat, M.cfg.vat ? "Spotpris inkl. moms" : "Spotpris exkl. moms");
  int i = findSlot(M.slots, M.nSlots, NOW);
  setText(pPrice, i < 0 ? "–" : num(b, sizeof b, shown(M.slots[i].sek), 2));

  int to = i < 0 ? 0 : LV_MIN(M.nSlots, i + 48);
  time_t start = i < 0 ? NOW - NOW % SLOT_SEC : M.slots[i].start;
  cNow.n = 48; cNow.pitch = 3; cNow.barW = 2;
  for (int k = 0; k < 48; k++) {
    cNow.has[k] = i >= 0 && i + k < to;
    if (cNow.has[k]) cNow.v[k] = shown(M.slots[i + k].sek);
  }
  for (int k = 0; k < 3; k++) hhmm(cNow.xl[k], start + k * 6 * 3600);
  lv_obj_invalidate(cNow.o);

  bool tomorrow;
  int best = bestDaytime(M.slots, M.nSlots, NOW, &tomorrow);
  setText(pBestT, tomorrow ? "Bästa timmarna imorgon" : "Två bästa timmarna idag");
  if (best < 0) setText(pBest, "–");
  else {
    char f[6], t[6]; hhmm(f, M.slots[best].start); hhmm(t, M.slots[best].start + 8 * SLOT_SEC);
    snprintf(b, sizeof b, "%s–%s", f, t); setText(pBest, b);
  }

  bool good = M.net == Net::Online && i >= 0;
  setText(pStatus, M.net != Net::Online ? "Ansluter till wifi" : NOW < 1700000000 ? "Hämtar tid" :
                   i >= 0 ? "Ansluten" : M.priceError ? "Ingen prisdata, försöker igen" : "Hämtar priser");
  lv_obj_set_style_bg_color(pLamp, C(good ? CYAN : LEVEL[2]), 0);
  lv_point_t sz; lv_txt_get_size(&sz, lv_label_get_text(pStatus), &font_r10, 0, 0, W, 0);
  lv_obj_set_x(pLamp, (W - sz.x) / 2 - 10);
}

// ---------- knappar ----------
static lv_obj_t *button(lv_obj_t *p, int x, int y, int w, int h, const char *s, lv_event_cb_t cb, intptr_t arg) {
  lv_obj_t *b = box(p, x, y, w, h, PANEL, 7);
  lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_bg_color(b, C(GRIDLINE), LV_STATE_PRESSED);
  lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)arg);
  lv_obj_t *l = text(b, 0, 0, w, &font_b12, WHITE, LV_TEXT_ALIGN_CENTER, s);
  lv_obj_align(l, LV_ALIGN_CENTER, 0, 0);
  return b;
}
static void select(lv_obj_t *b, bool on) {
  lv_obj_set_style_bg_color(b, C(on ? BUTTON : PANEL), 0);
  color(lv_obj_get_child(b, 0), on ? INK : WHITE);
}

// ---------- sida 2: elbilen ----------
static lv_obj_t *eMode, *eBig, *ePower, *eSub, *eStat, *eEmpty, *eBtn, *eStatus;

static bool charging() {        // det läge knappen utgår från: det valda, även innan Shellyn hunnit svara
  const Charger &c = M.charger;
  return M.cfg.chargeAuto && NOW > 1700000000 ? chargeWant(c.st, NOW) : c.st.manual ? c.st.manual == MANUAL_ON : c.on;
}
static void onCharge(lv_event_t *) { act.charge(!charging()); }

static void buildCar(lv_obj_t *t) {
  box(t, 0, 0, W, 132, LIGHT);
  text(t, 16, 22, 80, &font_r13, INK, LV_TEXT_ALIGN_LEFT, "ELBILEN");
  eMode = text(t, 76, 23, 80, &font_b12, BLUE, LV_TEXT_ALIGN_RIGHT);
  eBig = text(t, 0, 36, W, &font_b44, INK, LV_TEXT_ALIGN_CENTER);
  ePower = text(t, 0, 86, W, &font_b18, BLUE, LV_TEXT_ALIGN_CENTER);
  eSub = text(t, 0, 109, W, &font_r13, MUTED_ON_LIGHT, LV_TEXT_ALIGN_CENTER);
  text(t, 16, 138, 150, &font_b12, CYAN, LV_TEXT_ALIGN_LEFT, "LADDAR I NATT");
  makeChart(cNight, t, 153, 74);
  eEmpty = text(t, 8, 172, W - 16, &font_r13, MUTED, LV_TEXT_ALIGN_CENTER);
  eStat = text(t, 0, 229, W, &font_r10, WHITE, LV_TEXT_ALIGN_CENTER);
  eBtn = button(t, 12, 247, 148, 40, "", onCharge, 0);
  eStatus = text(t, 0, 294, W, &font_r10, MUTED, LV_TEXT_ALIGN_CENTER);
}

static void updateCar() {
  const Charger &c = M.charger; char b[64], t[6], n[12];
  bool have = M.cfg.shellyIp[0], ok = have && c.link == Shelly::Ok, clock = NOW > 1700000000;
  bool aut = have && M.cfg.chargeAuto && clock, want = charging();
  setText(eMode, !have || !clock ? "" : aut && !c.st.manual ? "AUTO" : "MANUELL");
  setText(eBig, !ok ? "–" : c.on ? "PÅ" : "AV");

  if (!ok || !c.hasPower || (!c.on && c.watt < 50)) b[0] = 0;
  else if (c.watt < 100) snprintf(b, sizeof b, "%d W", (int)lroundf(c.watt));
  else snprintf(b, sizeof b, "%s kW", num(n, sizeof n, c.watt / 1000, 1));
  setText(ePower, b);

  time_t next = aut ? chargeNextOn(c.st, NOW) : 0;
  b[0] = 0;
  if (!have) strcpy(b, "Ingen laddare vald");
  else if (ok && c.on != want) strcpy(b, want ? "Startar" : "Stänger av");
  else if (aut && want) { hhmm(t, chargeOff(c.st, NOW)); snprintf(b, sizeof b, "till %s", t); }
  else if (aut && c.st.night != chargeWindow(NOW).start && NOW < chargeWindow(NOW).start) strcpy(b, "Väntar på priser");
  else if (aut && next) { hhmm(t, next); snprintf(b, sizeof b, "Startar %s", t); }
  else if (have && !M.cfg.chargeAuto) strcpy(b, "Automatiken är av");
  setText(eSub, b);

  // Nattens timmar, med de valda markerade
  ChargeWindow w = chargeWindow(NOW);
  bool planned = aut && c.st.night == w.start;
  cNight.n = w.hours; cNight.pitch = 143 / LV_MAX(w.hours, 1); cNight.barW = cNight.pitch - 2;
  cNight.pick = planned ? c.st.mask : 0;
  bool any = false; float sum = 0; int cnt = 0, all = 0;
  for (int h = 0; h < w.hours; h++) {
    int f = findSlot(M.slots, M.nSlots, w.start + h * 3600);
    cNight.has[h] = f >= 0 && f + 4 <= M.nSlots;
    if (cNight.has[h]) cNight.v[h] = shown(stats(M.slots, f, f + 4).avg);
    if (!(cNight.pick >> h & 1)) continue;
    all++;
    if (cNight.has[h]) { sum += cNight.v[h]; cnt++; }
  }
  if (!planned) for (int h = 0; h < w.hours; h++) cNight.has[h] = false;
  else for (int h = 0; h < w.hours; h++) any |= cNight.has[h];
  strcpy(cNight.xl[0], "19"); strcpy(cNight.xl[1], "00"); strcpy(cNight.xl[2], "06");
  lv_obj_invalidate(cNight.o);
  setText(eEmpty, any || !have ? "" : !aut ? (clock ? "Knappen styr laddaren" : "Hämtar tid") :
                  planned ? "Planen är sparad" : NOW < w.start ? "Priserna kommer\nefter kl. 13" : "Priser saknas,\nladdar 01–06");
  if (planned && cnt && cnt == all) snprintf(b, sizeof b, "%d h, snitt %s kr/kWh", all, num(n, sizeof n, sum / cnt, 2));
  else b[0] = 0;
  setText(eStat, b);

  setText(lv_obj_get_child(eBtn, 0), want ? "Stoppa laddning" : "Starta laddning");
  select(eBtn, have);
  if (have) lv_obj_add_flag(eBtn, LV_OBJ_FLAG_CLICKABLE); else lv_obj_clear_flag(eBtn, LV_OBJ_FLAG_CLICKABLE);
  bool warn = have && (c.schedule || c.link == Shelly::NoContact || c.link == Shelly::Password || c.link == Shelly::Refused);
  char err[40];
  if (c.link == Shelly::Refused && c.code != 200) snprintf(err, sizeof err, "Shelly svarar med fel %d", c.code);
  else snprintf(err, sizeof err, c.link == Shelly::Refused ? "Shelly slog inte om" : "Ingen kontakt med Shelly (%d)", c.code);
  setText(eStatus, !have ? "Ange Shellyns IP i mobilen" : c.link == Shelly::Password ? "Shellyn kräver lösenord" :
                   c.link == Shelly::NoContact || c.link == Shelly::Refused ? err : !ok ? "Ansluter till Shelly" :
                   c.schedule ? "Stäng av schemat i Shelly" : "Shelly ansluten");
  color(eStatus, warn ? LEVEL[2] : MUTED);
}

// ---------- sida 3: sol och batteri ----------
static lv_obj_t *sPv, *sPvSub, *sSoc, *sSocBar, *sSocSub, *sLoad, *sGridT, *sGrid, *sStatus;

static void buildSolar(lv_obj_t *t) {
  box(t, 0, 0, W, 132, LIGHT);
  text(t, 16, 22, 100, &font_r13, INK, LV_TEXT_ALIGN_LEFT, "SOLCELLER");
  text(t, 100, 18, 56, &font_b18, BLUE, LV_TEXT_ALIGN_RIGHT, "kW");
  sPv = text(t, 0, 48, W, &font_b50, INK, LV_TEXT_ALIGN_CENTER);
  sPvSub = text(t, 0, 106, W, &font_r13, MUTED_ON_LIGHT, LV_TEXT_ALIGN_CENTER);

  text(t, 16, 139, 80, &font_b12, CYAN, LV_TEXT_ALIGN_LEFT, "BATTERI");
  sSoc = text(t, 86, 135, 70, &font_b18, WHITE, LV_TEXT_ALIGN_RIGHT);
  box(t, 16, 159, W - 32, 18, PANEL, 5);
  sSocBar = box(t, 16, 159, 0, 18, 0x43C383, 5);
  sSocSub = text(t, 16, 181, W - 32, &font_r13, MUTED, LV_TEXT_ALIGN_LEFT);

  lv_obj_t *l = box(t, 12, 206, 71, 78, PANEL, 8), *r = box(t, 89, 206, 71, 78, PANEL, 8);
  text(l, 0, 10, 71, &font_r10, MUTED, LV_TEXT_ALIGN_CENTER, "HUSET");
  sLoad = text(l, 0, 28, 71, &font_b18, WHITE, LV_TEXT_ALIGN_CENTER);
  text(l, 0, 53, 71, &font_r10, MUTED, LV_TEXT_ALIGN_CENTER, "kW");
  sGridT = text(r, 0, 10, 71, &font_r10, MUTED, LV_TEXT_ALIGN_CENTER, "ELNÄT");
  sGrid = text(r, 0, 28, 71, &font_b18, WHITE, LV_TEXT_ALIGN_CENTER);
  text(r, 0, 53, 71, &font_r10, MUTED, LV_TEXT_ALIGN_CENTER, "kW");
  sStatus = text(t, 0, 294, W, &font_r10, MUTED, LV_TEXT_ALIGN_CENTER);
}

static void updateSolar() {
  const Sigen &s = M.sigen; char b[48], n1[12], n2[12];
  setText(sStatus, !M.cfg.sigenIp[0] ? "Ange växelriktarens IP" : s.ok ? "Sigenergy ansluten" : "Ingen kontakt med Sigenergy");
  if (!s.ok) {
    for (lv_obj_t *l : {sPv, sSoc, sLoad, sGrid}) setText(l, "–");
    setText(sPvSub, ""); setText(sSocSub, ""); setText(sGridT, "ELNÄT"); color(sGrid, WHITE);
    lv_obj_set_width(sSocBar, 0);
    return;
  }
  setText(sPv, num(b, sizeof b, s.pv, 1));
  if (s.hasPvToday) snprintf(b, sizeof b, "Idag %s kWh", num(n1, sizeof n1, s.pvToday, 1));
  else snprintf(b, sizeof b, "av %s kWp", num(n1, sizeof n1, M.cfg.kwp, 1));
  setText(sPvSub, b);
  snprintf(b, sizeof b, "%d%%", (int)lroundf(s.soc)); setText(sSoc, b);
  int w = (int)((W - 32) * LV_CLAMP(0.0f, s.soc, 100.0f) / 100);
  lv_obj_set_width(sSocBar, w);
  lv_obj_set_style_bg_color(sSocBar, C(s.soc < 20 ? LEVEL[2] : 0x43C383), 0);
  if (fabsf(s.ess) < 0.05f) snprintf(b, sizeof b, "Vilar, ca %s kWh kvar", num(n1, sizeof n1, M.cfg.battKwh * s.soc / 100, 0));
  else snprintf(b, sizeof b, "%s %s kW", s.ess > 0 ? "Laddar" : "Laddar ur", num(n2, sizeof n2, fabsf(s.ess), 1));
  setText(sSocSub, b);
  setText(sLoad, num(b, sizeof b, s.load, 1));
  bool idle = fabsf(s.grid) < 0.05f;
  setText(sGridT, idle ? "ELNÄT" : s.grid > 0 ? "KÖPER" : "SÄLJER");
  setText(sGrid, num(b, sizeof b, fabsf(s.grid), 1));
  color(sGrid, idle ? WHITE : s.grid > 0 ? LEVEL[2] : 0x43C383);
}

// ---------- sida 4: idag och imorgon ----------
static lv_obj_t *dStat[2], *dEmpty[2];

static void buildDays(lv_obj_t *t) {
  for (int d = 0; d < 2; d++) {
    int y = d ? 158 : 12;
    text(t, 16, y + 8, 140, &font_b12, CYAN, LV_TEXT_ALIGN_LEFT, d ? "IMORGON" : "IDAG");
    text(t, 90, y + 10, 66, &font_r10, MUTED, LV_TEXT_ALIGN_RIGHT, "kr/kWh");
    makeChart(cDay[d], t, y + 24, 86);
    dStat[d] = text(t, 0, y + 113, W, &font_r10, WHITE, LV_TEXT_ALIGN_CENTER);
    dEmpty[d] = text(t, 16, y + 50, W - 32, &font_r13, MUTED, LV_TEXT_ALIGN_CENTER,
                     d ? "Priserna kommer\nefter kl. 13" : "Hämtar priser");
  }
}

static void updateDays() {
  for (int d = 0; d < 2; d++) {
    Chart &c = cDay[d];
    time_t a = dayStart(NOW, d), z = dayStart(NOW, d + 1);
    int from = 0; while (from < M.nSlots && M.slots[from].start < a) from++;
    int to = from; while (to < M.nSlots && M.slots[to].start < z) to++;
    c.n = (to - from + 3) / 4;                 // 23, 24 eller 25 timmar
    if (c.n > 25) c.n = 25;
    c.pitch = c.n > 24 ? 5 : 6; c.barW = c.pitch - 1; c.mark = -1;
    for (int h = 0; h < c.n; h++) {
      int f = from + h * 4, e = LV_MIN(f + 4, to);
      c.has[h] = true; c.v[h] = shown(stats(M.slots, f, e).avg);
      if (NOW >= M.slots[f].start && NOW < M.slots[f].start + 3600) c.mark = h;
    }
    strcpy(c.xl[0], "00"); strcpy(c.xl[1], "12"); strcpy(c.xl[2], "24");
    lv_obj_invalidate(c.o);
    bool any = to > from;
    if (any) lv_obj_add_flag(dEmpty[d], LV_OBJ_FLAG_HIDDEN); else lv_obj_clear_flag(dEmpty[d], LV_OBJ_FLAG_HIDDEN);
    if (!any) { setText(dStat[d], ""); continue; }
    Stats s = stats(M.slots, from, to);
    char b[64], l[12], m[12], h[12];
    snprintf(b, sizeof b, "Min %s  Medel %s  Max %s", num(l, 12, shown(s.lo), 2), num(m, 12, shown(s.avg), 2), num(h, 12, shown(s.hi), 2));
    setText(dStat[d], b);
  }
}

// ---------- sida 5: inställningar ----------
static lv_obj_t *aBtn[4], *vBtn[2], *bVal, *cInfo, *uBtn, *uVer;

static void onArea(lv_event_t *e) { act.setArea((uint8_t)(intptr_t)lv_event_get_user_data(e)); }
static void onVat(lv_event_t *e) { act.setVat((intptr_t)lv_event_get_user_data(e) != 0); }
static void onBright(lv_event_t *e) {
  int v = M.cfg.brightness + (int)(intptr_t)lv_event_get_user_data(e);
  M.cfg.brightness = LV_CLAMP(10, v, 100);
  act.setBrightness(M.cfg.brightness);
}

static void onUpdate(lv_event_t *) { act.update(); }

static void buildSettings(lv_obj_t *t) {
  text(t, 16, 16, 140, &font_b12, CYAN, LV_TEXT_ALIGN_LEFT, "ELOMRÅDE");
  static const char *NAMES[4] = {"SE1", "SE2", "SE3", "SE4"};
  for (int i = 0; i < 4; i++) aBtn[i] = button(t, 12 + i * 38, 33, 34, 36, NAMES[i], onArea, i + 1);
  text(t, 16, 77, 140, &font_b12, CYAN, LV_TEXT_ALIGN_LEFT, "MOMS");
  vBtn[0] = button(t, 12, 94, 71, 36, "Exkl.", onVat, 0);
  vBtn[1] = button(t, 89, 94, 71, 36, "Inkl.", onVat, 1);
  text(t, 16, 138, 140, &font_b12, CYAN, LV_TEXT_ALIGN_LEFT, "LJUSSTYRKA");
  button(t, 12, 155, 46, 36, "–", onBright, -10);
  bVal = text(t, 58, 165, 56, &font_b12, WHITE, LV_TEXT_ALIGN_CENTER);
  button(t, 114, 155, 46, 36, "+", onBright, 10);
  text(t, 16, 199, 140, &font_b12, CYAN, LV_TEXT_ALIGN_LEFT, "FLER VAL I MOBILEN");
  cInfo = text(t, 16, 214, W - 32, &font_r13, WHITE, LV_TEXT_ALIGN_LEFT);
  uBtn = button(t, 12, 252, 148, 36, "", onUpdate, 0);
  uVer = text(t, 0, 293, W, &font_r10, MUTED, LV_TEXT_ALIGN_CENTER);
}
static void updateSettings() {
  char b[64];
  for (int i = 0; i < 4; i++) select(aBtn[i], M.cfg.area == i + 1);
  select(vBtn[0], !M.cfg.vat); select(vBtn[1], M.cfg.vat);
  snprintf(b, sizeof b, "%d%%", M.cfg.brightness); setText(bVal, b);
  snprintf(b, sizeof b, "http://elpris.local\n%s", M.ip[0] ? M.ip : "Inget wifi"); setText(cInfo, b);

  const char *s = "Sök uppdatering";
  if (M.ota == Ota::Checking) s = "Söker";
  if (M.ota == Ota::Current) s = "Senaste versionen";
  if (M.ota == Ota::Failed) s = "Det gick inte, försök igen";
  if (M.ota == Ota::Available) { snprintf(b, sizeof b, "Installera version %d", M.otaVersion); s = b; }
  if (M.ota == Ota::Installing) { snprintf(b, sizeof b, "Uppdaterar %d%%", M.otaPct); s = b; }
  setText(lv_obj_get_child(uBtn, 0), s);
  select(uBtn, M.ota == Ota::Available);
  snprintf(b, sizeof b, "Version %d   Kod %s", FW_VERSION, M.apPass); setText(uVer, b);
}

// ---------- första start: anslut till wifi ----------
static lv_obj_t *qr, *poInfo;
static void buildPortal() {
  portal = box(lv_scr_act(), 0, 0, W, H, LIGHT);
  lv_obj_add_flag(portal, LV_OBJ_FLAG_CLICKABLE);
  text(portal, 0, 20, W, &font_b18, INK, LV_TEXT_ALIGN_CENTER, "Anslut wifi");
  text(portal, 12, 44, W - 24, &font_r13, MUTED_ON_LIGHT, LV_TEXT_ALIGN_CENTER, "Skanna med mobilen");
  qr = lv_qrcode_create(portal, 116, C(INK), C(LIGHT));
  lv_obj_set_pos(qr, (W - 116) / 2, 68);
  poInfo = text(portal, 10, 194, W - 20, &font_r13, INK, LV_TEXT_ALIGN_CENTER);
  lv_obj_add_flag(portal, LV_OBJ_FLAG_HIDDEN);
}
static void updatePortal() {
  static char last[80] = "";
  if (M.net != Net::Portal) { lv_obj_add_flag(portal, LV_OBJ_FLAG_HIDDEN); return; }
  char b[160];
  snprintf(b, sizeof b, "WIFI:T:WPA;S:%s;P:%s;;", M.apSsid, M.apPass);
  if (strcmp(b, last)) { strcpy(last, b); lv_qrcode_update(qr, b, strlen(b)); }
  snprintf(b, sizeof b, "Nät: %s\nLösenord: %s\n\nÖppna sedan\nhttp://192.168.4.1", M.apSsid, M.apPass);
  setText(poInfo, b);
  lv_obj_clear_flag(portal, LV_OBJ_FLAG_HIDDEN);
}

// ---------- ram ----------
static void onPage(lv_event_t *) {
  lv_obj_t *t = lv_tileview_get_tile_act(tiles);
  for (int i = 0; i < PAGES; i++) lv_obj_set_style_bg_color(dot[i], C(tile[i] == t ? WHITE : GRIDLINE), 0);
}
void uiShowPage(int p) { lv_obj_set_tile(tiles, tile[p], LV_ANIM_OFF); onPage(nullptr); }
void uiGoHome() { if (lv_tileview_get_tile_act(tiles) != tile[0]) lv_obj_set_tile(tiles, tile[0], LV_ANIM_ON); }

void uiInit(const UiActions &a) {
  act = a;
  lv_obj_t *s = lv_scr_act();
  lv_obj_set_style_bg_color(s, C(DARK), 0);
  lv_obj_clear_flag(s, LV_OBJ_FLAG_SCROLLABLE);
  tiles = lv_tileview_create(s);
  lv_obj_set_size(tiles, W, H);
  lv_obj_set_style_bg_color(tiles, C(DARK), 0);
  lv_obj_set_scrollbar_mode(tiles, LV_SCROLLBAR_MODE_OFF);
  for (int i = 0; i < PAGES; i++) tile[i] = lv_tileview_add_tile(tiles, i, 0, LV_DIR_HOR);
  buildPrice(tile[0]); buildCar(tile[1]); buildSolar(tile[2]); buildDays(tile[3]); buildSettings(tile[4]);
  for (int i = 0; i < PAGES; i++) dot[i] = box(s, (W - PAGES * 11 + 6) / 2 + i * 11, 311, 5, 5, GRIDLINE, 3);
  lv_obj_add_event_cb(tiles, onPage, LV_EVENT_VALUE_CHANGED, nullptr);
  lv_obj_set_tile(tiles, tile[0], LV_ANIM_OFF);
  onPage(nullptr);
  buildPortal();
}

void uiUpdate(const Model &m, time_t now) {
  M = m; NOW = now;
  updatePrice(); updateCar(); updateSolar(); updateDays(); updateSettings(); updatePortal();
}

// ---------- samma sidor som SVG, till webbsidan ----------
// Läser av det som redan är uppritat, så en ändring av en sida syns automatiskt på båda ställena.
static void svgRect(std::string &o, int x, int y, int w, int h, int r, lv_color_t c) {
  char b[112]; r = LV_MIN(r, LV_MIN(w, h) / 2);
  int n = snprintf(b, sizeof b, "<rect x='%d' y='%d' width='%d' height='%d'", x, y, w, h);
  if (r > 0) n += snprintf(b + n, sizeof b - n, " rx='%d'", r);
  snprintf(b + n, sizeof b - n, " fill='#%06x'/>", (unsigned)(lv_color_to32(c) & 0xFFFFFF));
  o += b;
}
static void svgText(std::string &o, int x, int y, int w, const lv_font_t *f, lv_color_t c, lv_text_align_t al, const char *s, int lineSpace = 0) {
  static const struct { const lv_font_t *f; int size, weight; } FONTS[] = {
    {&font_r10, 10, 500}, {&font_r13, 13, 500}, {&font_b11, 11, 700}, {&font_b12, 12, 700}, {&font_b18, 18, 700}, {&font_b44, 44, 700}, {&font_b50, 50, 700}};
  int size = 13, weight = 500;
  for (auto &k : FONTS) if (k.f == f) { size = k.size; weight = k.weight; }
  const char *anchor = al == LV_TEXT_ALIGN_CENTER ? "middle" : al == LV_TEXT_ALIGN_RIGHT ? "end" : "start";
  if (al == LV_TEXT_ALIGN_CENTER) x += w / 2; else if (al == LV_TEXT_ALIGN_RIGHT) x += w;
  for (y += f->line_height - f->base_line; *s; y += f->line_height + lineSpace) {
    uint32_t n = _lv_txt_get_next_line(s, f, 0, w, NULL, LV_TEXT_FLAG_NONE);   // bryter raden där skärmen gör det
    if (!n) break;
    char b[144];
    snprintf(b, sizeof b, "<text x='%d' y='%d' font-size='%d' font-weight='%d' text-anchor='%s' fill='#%06x'>",
             x, y, size, weight, anchor, (unsigned)(lv_color_to32(c) & 0xFFFFFF));
    o += b;
    for (const char *e = s + n; s < e; s++) switch (*s) {
      case '&': o += "&amp;"; break; case '<': o += "&lt;"; break; case '\n': case '\r': break; default: o += *s;
    }
    o += "</text>";
  }
}
static void svgTree(std::string &o, lv_obj_t *p, int ox, int oy, bool top = true) {
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(p); i++) {
    lv_obj_t *k = lv_obj_get_child(p, i);
    if (lv_obj_has_flag(k, LV_OBJ_FLAG_HIDDEN)) continue;
    lv_area_t a; lv_obj_get_coords(k, &a);
    int x = a.x1 - ox, y = a.y1 - oy, w = lv_area_get_width(&a), h = lv_area_get_height(&a);
    bool key = top && lv_obj_has_flag(k, LV_OBJ_FLAG_CLICKABLE);     // knapp: webbsidan skickar numret och texten till uiPress
    if (key) { char b[56]; snprintf(b, sizeof b, "<g class=k data-k='%d' role=button tabindex=0>", (int)i); o += b; }
    const Chart *chart = nullptr;
    for (const Chart *c : {&cNow, &cNight, &cDay[0], &cDay[1]}) if (c->o == k) chart = c;
    if (chart) paintChart(*chart, x, y, [&](int x, int y, int w, int h, lv_color_t c) { svgRect(o, x, y, w, h, 0, c); },
      [&](int x, int y, int w, lv_text_align_t al, const char *s) { svgText(o, x, y, w, &font_r10, C(MUTED), al, s); });
    else if (lv_obj_check_type(k, &lv_label_class)) {
      char b[24]; const char *s = lv_label_get_text(k);
      // Koden skyddar uppladdning av firmware och får bara gå att läsa på själva displayen.
      if (k == uVer) { snprintf(b, sizeof b, "Version %d", FW_VERSION); s = b; }
      svgText(o, x, y, w, lv_obj_get_style_text_font(k, 0), lv_obj_get_style_text_color(k, 0), lv_obj_get_style_text_align(k, 0), s,
              lv_obj_get_style_text_line_space(k, 0));
    } else if (w > 0 && h > 0 && lv_obj_get_style_bg_opa(k, 0) > LV_OPA_50)
      svgRect(o, x, y, w, h, lv_obj_get_style_radius(k, 0), lv_obj_get_style_bg_color(k, 0));
    svgTree(o, k, ox, oy, false);
    if (key) o += "</g>";
  }
}
void uiSvg(int page, std::string &o) {
  static const char *NAMES[PAGES] = {"Elpris nu", "Elbilen", "Sol och batteri", "Idag och imorgon", "Inställningar"};
  if (page < 0 || page >= PAGES || !tiles) return;
  lv_obj_update_layout(tiles);
  lv_area_t a; lv_obj_get_coords(tile[page], &a);
  o += "<svg viewBox='0 0 172 320' role=img aria-label='"; o += NAMES[page]; o += "'>";
  svgRect(o, 0, 0, W, H, 0, C(DARK));
  svgTree(o, tile[page], a.x1, a.y1);
  for (int i = 0; i < PAGES; i++) svgRect(o, (W - PAGES * 11 + 6) / 2 + i * 11, 311, 5, 5, 3, C(i == page ? WHITE : GRIDLINE));
  o += "</svg>";
}
bool uiPress(int page, int key, const char *label) {
  if (page < 0 || page >= PAGES || !tiles || key < 0 || key >= (int)lv_obj_get_child_cnt(tile[page])) return false;
  lv_obj_t *b = lv_obj_get_child(tile[page], key);
  if (!lv_obj_has_flag(b, LV_OBJ_FLAG_CLICKABLE) || lv_obj_has_flag(b, LV_OBJ_FLAG_HIDDEN)) return false;
  if (strcmp(lv_label_get_text(lv_obj_get_child(b, 0)), label)) return false;   // knappen har hunnit byta betydelse
  lv_event_send(b, LV_EVENT_CLICKED, nullptr);
  return true;
}
