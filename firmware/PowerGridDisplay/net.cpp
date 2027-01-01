#include "net.h"
#include "charge.h"
#include "modbus.h"
#include "ota.h"
#include "prices.h"
#include "ui.h"
#include "version.h"
#include "webfont.h"
#include "icon.h"
#include <Arduino.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <Preferences.h>
#include <Update.h>
#include <WebServer.h>
#include <WiFi.h>

static const char *TZ_SE = "CET-1CEST,M3.5.0,M10.5.0/3";
static const uint32_t PORTAL_AFTER = 120000;      // utan wifi så länge: öppna inställningsnätet igen

extern const uint8_t CA_START[] asm("_binary_x509_crt_bundle_start");
extern const uint8_t CA_END[] asm("_binary_x509_crt_bundle_end");

static Model M;                                   // skyddas av mtx
static SemaphoreHandle_t mtx;
static Preferences prefs;
static WebServer web(80);
static DNSServer dns;
static NetworkClient mb;
static String ssidOptions;
static volatile bool pricesDirty = true, sigenDirty = true, otaTap = false, chargeKick = false, shellyDirty = true;
static bool restartSoon;
static bool portalOpen;
void (*netScreen)(int, std::string &);
bool (*netPress)(int, int, const char *);
static uint32_t restartAt;

struct Lock { Lock() { xSemaphoreTake(mtx, portMAX_DELAY); } ~Lock() { xSemaphoreGive(mtx); } };

// ---------- inställningar ----------
static void saveLocked() {
  const Config &c = M.cfg;
  prefs.putUChar("area", c.area); prefs.putBool("vat", c.vat); prefs.putUChar("bright", c.brightness);
  prefs.putBool("flip", c.flip); prefs.putBool("auto", c.autoUpdate); prefs.putString("ssid", c.ssid); prefs.putString("pass", c.pass);
  prefs.putString("sigen", c.sigenIp); prefs.putFloat("kwp", c.kwp); prefs.putFloat("batt", c.battKwh);
  prefs.putString("shelly", c.shellyIp); prefs.putBool("chauto", c.chargeAuto);
}
static void load() {
  Config &c = M.cfg;
  c.area = constrain(prefs.getUChar("area", c.area), 1, 4);
  c.vat = prefs.getBool("vat", c.vat);
  c.brightness = constrain(prefs.getUChar("bright", c.brightness), 10, 100);
  c.flip = prefs.getBool("flip", c.flip);
  c.autoUpdate = prefs.getBool("auto", c.autoUpdate);
  strlcpy(c.ssid, prefs.getString("ssid", "").c_str(), sizeof c.ssid);
  strlcpy(c.pass, prefs.getString("pass", "").c_str(), sizeof c.pass);
  strlcpy(c.sigenIp, prefs.getString("sigen", "").c_str(), sizeof c.sigenIp);
  strlcpy(c.shellyIp, prefs.getString("shelly", "").c_str(), sizeof c.shellyIp);
  c.chargeAuto = prefs.getBool("chauto", c.chargeAuto);
  ChargeState cs;
  if (prefs.getBytes("charge", &cs, sizeof cs) == sizeof cs) M.charger.st = cs;
  c.kwp = prefs.getFloat("kwp", c.kwp);
  c.battKwh = prefs.getFloat("batt", c.battKwh);

  String ap = prefs.getString("appass", "");      // eget slumpat lösenord per enhet
  if (ap.length() != 8) {
    char b[9]; snprintf(b, sizeof b, "%08lu", (unsigned long)(esp_random() % 100000000UL));
    ap = b; prefs.putString("appass", ap);
  }
  strlcpy(M.apPass, ap.c_str(), sizeof M.apPass);
  snprintf(M.apSsid, sizeof M.apSsid, "Elpris-%04X", (unsigned)((ESP.getEfuseMac() >> 32) & 0xFFFF));
}

void netCopy(Model &out) { Lock l; out = M; }
void netSetArea(uint8_t a) {
  Lock l;
  if (a < 1 || a > 4 || a == M.cfg.area) return;
  M.cfg.area = a; M.nSlots = 0; M.charger.st.night = 0; pricesDirty = true; saveLocked();
}
void netSetVat(bool on) { Lock l; M.cfg.vat = on; saveLocked(); }
void netSetBrightness(uint8_t p) { Lock l; M.cfg.brightness = constrain(p, 10, 100); saveLocked(); }
static bool haveTime() { return time(nullptr) > 1700000000; }
void netCharge(bool on) {
  Lock l;
  if (!M.cfg.shellyIp[0]) return;
  chargeManual(M.charger.st, on, time(nullptr));
  chargeKick = true;
}
void netUpdate() {
  Lock l;
  if (M.net != Net::Online || M.ota == Ota::Checking || M.ota == Ota::Installing) return;
  if (M.ota != Ota::Available) M.ota = Ota::Checking;   // syns direkt på knappen
  otaTap = true;
}

// ---------- elpriser ----------
enum class Fetch { Ok, NotYet, Failed };

static Fetch fetchDay(time_t day, uint8_t area) {
  struct tm tm; localtime_r(&day, &tm);
  char url[96];
  snprintf(url, sizeof url, "https://www.elprisetjustnu.se/api/v1/prices/%04d/%02d-%02d_SE%d.json",
           tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, area);
  NetworkClientSecure tls;
  tls.setCACertBundle(CA_START, CA_END - CA_START);
  tls.setHandshakeTimeout(12);                    // sekunder, annars 120
  HTTPClient http;
  http.setConnectTimeout(8000); http.setTimeout(8000);
  http.setUserAgent("PowerGridDisplay");
  if (!http.begin(tls, url)) return Fetch::Failed;
  int code = http.GET();
  if (code == 404) { http.end(); return Fetch::NotYet; }
  if (code != 200) { Serial.printf("Elpris: HTTP %d\n", code); http.end(); return Fetch::Failed; }
  String body = http.getString();
  http.end();

  static Slot tmp[MAX_SLOTS];
  int n = parsePrices(body.c_str(), tmp, 0, MAX_SLOTS);
  if (n < 92 || n > 100 || tmp[0].start != day) { Serial.printf("Elpris: oväntat svar (%d kvartar)\n", n); return Fetch::Failed; }
  Lock l;
  if (M.cfg.area != area) return Fetch::Failed;   // elområdet byttes under hämtningen
  int keep = 0;                                   // behåll allt utom gammalt och samma dag
  for (int i = 0; i < M.nSlots; i++)
    if (M.slots[i].start < day && M.slots[i].start >= dayStart(day, -1)) M.slots[keep++] = M.slots[i];
  if (keep + n > MAX_SLOTS) keep = 0;
  memcpy(M.slots + keep, tmp, n * sizeof(Slot));
  M.nSlots = keep + n;
  Serial.printf("Elpris SE%d: %d kvartar för %02d-%02d\n", area, n, tm.tm_mon + 1, tm.tm_mday);
  return Fetch::Ok;
}

static bool haveDay(time_t day) {
  Lock l;
  for (int i = 0; i < M.nSlots; i++) if (M.slots[i].start == day) return true;
  return false;
}

static void pollPrices() {
  static uint32_t next;
  static int fails;
  if (pricesDirty) { pricesDirty = false; next = millis(); fails = 0; }
  if ((int32_t)(millis() - next) < 0) return;
  time_t now = time(nullptr);
  uint8_t area; { Lock l; area = M.cfg.area; }
  time_t today = dayStart(now, 0), tomorrow = dayStart(now, 1);
  Fetch r = Fetch::Ok;
  if (!haveDay(today)) r = fetchDay(today, area);
  if (r == Fetch::Ok) {
    struct tm tm; localtime_r(&now, &tm);
    if (tm.tm_hour >= 13 && !haveDay(tomorrow)) r = fetchDay(tomorrow, area);
  }
  { Lock l; M.priceError = r != Fetch::Ok && findSlot(M.slots, M.nSlots, now) < 0; }
  // Allt klart: titta igen om en minut (billigt, gör inget anrop). Annars vänta längre för varje miss.
  if (r == Fetch::Ok) { fails = 0; next = millis() + 60000; }
  else if (r == Fetch::NotYet) next = millis() + 600000 + esp_random() % 60000;
  else { fails = min(fails + 1, 6); next = millis() + (15000UL << fails); }
}

// ---------- Sigenergy ----------
static void pollSigen() {
  static uint32_t next, lastOk;
  static int fails;
  if (sigenDirty) { sigenDirty = false; mb.stop(); next = millis(); fails = 0; Lock l; M.sigen = Sigen(); }
  if ((int32_t)(millis() - next) < 0) return;
  char ip[40]; { Lock l; strlcpy(ip, M.cfg.sigenIp, sizeof ip); }
  if (!ip[0]) { next = millis() + 5000; return; }
  Sigen s;
  bool ok = mb.connected() || mb.connect(ip, 502, 1500);
  if (ok) {
    while (mb.available()) mb.read();             // släng eventuella sena svar
    mb.setTimeout(1500);
    ok = sigenRead(mb, s, [](int ms) { delay(ms); });
  }
  if (ok) { fails = 0; lastOk = millis(); Lock l; M.sigen = s; next = millis() + 5000; return; }
  mb.stop();
  fails = min(fails + 1, 6);
  next = millis() + 5000UL * fails;
  if (millis() - lastOk > 30000) { Lock l; M.sigen.ok = false; }   // visa hellre inget än gamla värden
}

// ---------- elbilens laddare (Shelly) ----------
// /relay/0 finns i alla generationer av Shelly.
static int shellyGet(const char *ip, const char *path, String &body) {
  NetworkClient c; HTTPClient http;
  http.setConnectTimeout(3000); http.setTimeout(5000);   // Shellyn kan dröja flera sekunder
  if (!http.begin(c, String("http://") + ip + path)) return -1;
  int code = http.GET();
  body = code == 200 ? http.getString() : String();
  body.replace(" ", "");
  http.end();
  return code;
}
static Shelly shellyRelay(const char *ip, const char *path, bool &on, int &code) {
  String b; code = shellyGet(ip, path, b);
  if (code != 200) Serial.printf("Shelly: %s gav %d\n", path, code);
  if (code == 401) return Shelly::Password;
  if (code > 0 && code != 200) return Shelly::Refused;
  on = b.indexOf("\"ison\":true") >= 0;
  return on || b.indexOf("\"ison\":false") >= 0 ? Shelly::Ok : Shelly::NoContact;
}
static void shellyPower(const char *ip, Charger &c) {
  static int misses;
  String b;
  if (shellyGet(ip, "/status", b) == 200) { misses = 0; c.hasPower = parsePower(b.c_str(), c.watt); }
  else if (++misses >= 4) c.hasPower = false;     // visa hellre inget än gamla värden
}
static bool shellySchedule(const char *ip) {
  String b;
  if (shellyGet(ip, "/rpc/Schedule.List", b) == 200) return b.indexOf("\"enable\":true") >= 0 && b.indexOf("\"Switch.") >= 0;
  return shellyGet(ip, "/settings/relay/0", b) == 200 && b.indexOf("\"schedule\":true") >= 0;   // generation 1
}

static void pollCharger() {
  static uint32_t tick, next, nextSchedule;
  static ShellyCtl ctl;
  static ChargeState saved;
  bool kick = chargeKick;
  if (!kick && !shellyDirty && (int32_t)(millis() - tick) < 0) return;
  tick = millis() + 1000; chargeKick = false;
  if (shellyDirty) { shellyDirty = false; ctl = ShellyCtl(); next = nextSchedule = millis(); }

  char ip[40]; Charger c; bool autoOn;
  time_t now = time(nullptr);
  {
    Lock l;
    strlcpy(ip, M.cfg.shellyIp, sizeof ip);
    if (!ip[0]) return;
    autoOn = M.cfg.chargeAuto && haveTime();
    if (autoOn) chargeTick(M.charger.st, M.slots, M.nSlots, now);
    c = M.charger;
  }
  if (autoOn && memcmp(&c.st, &saved, sizeof saved)) { saved = c.st; prefs.putBytes("charge", &saved, sizeof saved); }
  if (!kick && !(!ctl.fails && ctl.pending(c, autoOn, now)) && (int32_t)(millis() - next) < 0) return;

  ChargeState before = c.st;
  Shelly r = ctl.step([&](const char *path, bool &on) { return shellyRelay(ip, path, on, c.code); }, c, autoOn, now);
  c.link = ctl.settle(r, c.link);
  next = millis() + ctl.waitMs();
  if (r == Shelly::Ok) shellyPower(ip, c);
  if (r == Shelly::Ok && (int32_t)(millis() - nextSchedule) >= 0) {
    c.schedule = shellySchedule(ip);
    nextSchedule = millis() + (c.schedule ? 60000 : 600000);
  }
  Lock l;
  if (memcmp(&M.charger.st, &before, sizeof before)) c.st = M.charger.st;   // knappen trycktes under tiden
  M.charger = c;
}

// ---------- uppdatering via wifi ----------
static void setOta(Ota s) { Lock l; M.ota = s; }

static void install(const Manifest &m, const char *branch = "main") {
  setOta(Ota::Installing);
  prefs.putInt("tried", m.version);               // en version som inte klarar sig provas inte om automatiskt
  if (otaInstall(m, [](int pct) { Lock l; M.otaPct = pct; }, branch)) { delay(300); ESP.restart(); }
  prefs.remove("tried");                          // avbruten hämtning räknas inte som försök
  setOta(Ota::Failed);
}

static void pollOta() {
  static uint32_t next = millis() + 20000;        // efter starten går priserna först
  static Manifest m;
  static bool newer;
  bool tap = otaTap, autoOn;
  { Lock l; autoOn = M.cfg.autoUpdate; }
  if (tap) {
    otaTap = false;
    if (newer) { install(m); newer = false; next = millis() + 3600000; return; }
  }
  if (tap || (int32_t)(millis() - next) >= 0) {
    OtaCheck r = otaCheck(m);
    newer = r == OtaCheck::Newer;
    if (r != OtaCheck::Failed) otaConfirm();      // wifi och uppdatering fungerar: behåll den här versionen
    next = millis() + (r == OtaCheck::Failed ? 600000 : 6 * 3600000);
    Lock l;
    M.otaVersion = newer ? m.version : 0;
    M.ota = newer ? Ota::Available : !tap ? Ota::Idle : r == OtaCheck::Failed ? Ota::Failed : Ota::Current;
  }
  if (newer && autoOn && prefs.getInt("tried", 0) != m.version) {
    time_t now = time(nullptr); struct tm tm; localtime_r(&now, &tm);
    if (tm.tm_hour >= 3 && tm.tm_hour < 5) { install(m); newer = false; next = millis() + 600000; }
  }
}

// ---------- inställningssida ----------
static String esc(const char *s) {
  String r;
  for (; *s; s++) switch (*s) {
    case '&': r += "&amp;"; break; case '<': r += "&lt;"; break; case '>': r += "&gt;"; break;
    case '"': r += "&quot;"; break; case '\'': r += "&#39;"; break; default: r += *s;
  }
  return r;
}
static String field(const char *label, const char *name, const String &val, const char *extra = "") {
  return String("<label>") + label + "<input name=" + name + " value=\"" + val + "\" " + extra + "></label>";
}
// Skärmens sidor som SVG, en i taget för att spara minne.
static void sendScreens() {
  for (int i = 0; i < UI_PAGES && netScreen; i++) {
    std::string s; s.reserve(8192);
    netScreen(i, s);
    web.sendContent(s.c_str(), s.size());
  }
}
static void screens() {
  web.sendHeader("Cache-Control", "no-store");
  web.setContentLength(CONTENT_LENGTH_UNKNOWN);
  web.send(200, "text/html; charset=utf-8", "");
  sendScreens();
  web.sendContent("");
}
static void press() {
  // Det egna huvudfältet och kollen av Origin gör att andra webbplatser inte kan trycka åt dig.
  String origin = web.header("Origin");
  if (web.header("X-Elpris") != "1" || (origin.length() && origin != "http://" + web.hostHeader())) { web.send(403, "text/plain", "Nej"); return; }
  if (!web.hasArg("sida") || !web.hasArg("knapp") || !netPress ||
      !netPress(web.arg("sida").toInt(), web.arg("knapp").toInt(), web.arg("text").c_str())) {
    web.send(409, "text/plain; charset=utf-8", "Knappen hann ändras. Titta igen och försök en gång till."); return;
  }
  screens();                                      // svaret visar det nya läget direkt
}
static void asset(const char *type, const void *p, size_t n) {
  web.sendHeader("Cache-Control", "max-age=31536000");
  web.send_P(200, type, (const char *)p, n);
}
static void page() {
  Config c; { Lock l; c = M.cfg; }
  String h = F("<!doctype html><html lang=sv><meta charset=utf-8><meta name=viewport content='width=device-width'>"
    "<title>Elprisdisplay</title><link rel=icon href=/ikon.png sizes=32x32 type=image/png><link rel=icon href=/ikon.svg sizes=any type=image/svg+xml>"
    "<link rel=apple-touch-icon href=/apple-touch-icon.png><style>body{font:16px system-ui;max-width:26rem;margin:1.5rem auto;padding:0 1rem;background:#eef4fa;color:#141828}"
    "label{display:block;margin:.9rem 0;font-weight:600}input,select{display:block;width:100%;box-sizing:border-box;font:inherit;padding:.6rem;margin-top:.3rem;border:1px solid #9ab;border-radius:.5rem}"
    "input[type=checkbox]{display:inline;width:auto;margin-right:.5rem}button{font:inherit;font-weight:700;width:100%;padding:.8rem;border:0;border-radius:.5rem;background:#3d9fec}small{font-weight:400}"
    "@font-face{font-family:M;font-weight:500;src:url(/m500.woff2)}@font-face{font-family:M;font-weight:700;src:url(/m700.woff2)}"
    "#d{display:flex;gap:.8rem;overflow-x:auto;scroll-snap-type:x mandatory;width:min(100vw,80rem);box-sizing:border-box;margin-left:calc(50% - min(50vw,40rem));padding:0 1rem .8rem}"
    "#d svg{flex:1 0 14rem;min-width:0;max-width:17rem;border-radius:.8rem;scroll-snap-align:center;font-family:M,Montserrat,sans-serif}#d text{white-space:pre}#d .k{cursor:pointer;-webkit-tap-highlight-color:transparent}#d .k:hover{opacity:.85}#d .k:active,#d .k.p{opacity:.5}"
    "#d svg:first-child{margin-left:auto}#d svg:last-child{margin-right:auto}</style>"
    "<h1>Elprisdisplay</h1>");
  web.sendHeader("Cache-Control", "no-store");
  web.setContentLength(CONTENT_LENGTH_UNKNOWN);
  web.send(200, "text/html; charset=utf-8", "");
  web.sendContent(h);
  if (!portalOpen) {                              // vid första starten finns inget att visa än
    web.sendContent("<div id=d tabindex=0 aria-label='Displayens sidor'>");
    sendScreens();
    web.sendContent(F("</div><p><small>Samma sidor som på displayen, uppdateras var femte sekund. Knapparna gör samma sak som där.</small></p><p id=m role=status></p><script>"
      "const d=document.getElementById('d'),m=document.getElementById('m');let down=0,busy=0;"
      "function show(h){const t=document.createElement('template');t.innerHTML=h;const n=t.content.children,o=d.children;if(n.length!=o.length)return;"
      "for(let i=0;i<n.length;i++)if(o[i].innerHTML!=n[i].innerHTML){const f=o[i].contains(document.activeElement)&&document.activeElement.dataset.k;"
      "o[i].innerHTML=n[i].innerHTML;if(f)o[i].querySelector(`[data-k='${f}']`)?.focus({preventScroll:true})}}"
      "async function load(){if(document.hidden||down||busy)return;try{const r=await fetch('/skarmar'),h=await r.text();if(r.ok&&!down&&!busy)show(h)}catch(e){}}"
      "async function press(k){if(busy)return;busy=1;m.textContent='';k.classList.add('p');try{"
      "const r=await fetch('/tryck',{method:'POST',headers:{'X-Elpris':'1'},body:new URLSearchParams({sida:[...d.children].indexOf(k.closest('svg')),knapp:k.dataset.k,text:k.textContent})});"
      "if(r.ok)show(await r.text());else m.textContent=await r.text()}catch(e){m.textContent='Ingen kontakt med displayen. Titta efter om trycket gick fram.'}"
      "k.classList.remove('p');busy=0;setTimeout(load,1500)}"
      "d.onclick=e=>{const k=e.target.closest('.k');if(k)press(k)};"
      "d.onkeydown=e=>{const k=e.target.closest('.k');if(k&&(e.key=='Enter'||e.key==' ')){e.preventDefault();press(k)}};"
      "d.onpointerdown=()=>{down=1};onpointerup=onpointercancel=()=>setTimeout(()=>{down=0});"
      "setInterval(load,5000)</script>"));
  }
  h = F("<h2>Inställningar</h2><form method=post action=/save>");
  h += field("Wifi (2,4 GHz)", "ssid", esc(c.ssid), "list=nets maxlength=32 required autocapitalize=none");
  h += "<datalist id=nets>" + ssidOptions + "</datalist>";
  h += field("Wifi-lösenord <small>(lämna tomt för att behålla)</small>", "pass", "", "type=password maxlength=63");
  h += "<label>Elområde<select name=area>";
  static const char *N[] = {"SE1 Luleå", "SE2 Sundsvall", "SE3 Stockholm", "SE4 Malmö"};
  for (int i = 1; i <= 4; i++) h += String("<option value=") + i + (c.area == i ? " selected>" : ">") + N[i - 1];
  h += "</select></label>";
  h += field("Sigenergy: växelriktarens IP-adress <small>(tomt = används inte)</small>", "sigen", esc(c.sigenIp), "maxlength=39 inputmode=decimal");
  h += field("Elbilens laddare: Shellyns IP-adress <small>(tomt = används inte)</small>", "shelly", esc(c.shellyIp), "maxlength=39 inputmode=decimal");
  h += String("<label><input type=checkbox name=chauto ") + (c.chargeAuto ? "checked" : "") + ">Ladda elbilen på nattens 5 billigaste timmar</label>";
  h += field("Solceller, kWp", "kwp", String(c.kwp, 1), "type=number step=0.1 min=0");
  h += field("Batteri, kWh", "batt", String(c.battKwh, 1), "type=number step=0.1 min=0");
  h += String("<label><input type=checkbox name=vat ") + (c.vat ? "checked" : "") + ">Visa priser inkl. moms</label>";
  h += String("<label><input type=checkbox name=flip ") + (c.flip ? "checked" : "") + ">Vänd bilden 180°</label>";
  h += String("<label><input type=checkbox name=auto ") + (c.autoUpdate ? "checked" : "") + ">Installera nya versioner automatiskt på natten</label>";
  h += F("<button>Spara</button></form><h2>Ladda upp firmware</h2>"
    "<label>Fil <small>(firmware-v….bin eller PowerGridDisplay.ino.bin)</small><input type=file id=f accept=.bin></label>"
    "<label>Kod <small>(står längst ner på displayens sida 5)</small><input id=k inputmode=numeric maxlength=8></label>"
    "<button id=b type=button>Ladda upp</button><p id=s></p>"
    "<script>const $=i=>document.getElementById(i);$('k').value=localStorage.kod||'';"
    "$('b').onclick=()=>{const f=$('f').files[0];if(!f){$('s').textContent='Välj en fil först.';return}"
    "const x=new XMLHttpRequest,d=new FormData;d.append('fil',f,'fw.bin');x.open('POST','/upload');x.setRequestHeader('X-Kod',$('k').value.trim());"
    "$('b').disabled=true;x.upload.onprogress=e=>$('s').textContent='Laddar upp '+Math.round(100*e.loaded/e.total)+' %';"
    "x.onload=()=>{$('s').textContent=x.responseText;$('b').disabled=false;if(x.status==200)localStorage.kod=$('k').value.trim()};"
    "x.onerror=()=>{$('s').textContent='Kontakten bröts. Försök igen.';$('b').disabled=false};x.send(d)}</script>");
  h += String("<p><small>Version ") + FW_VERSION + ". Startade för " + millis() / 1000 + " s sedan. Wifi-signal " + WiFi.RSSI() + F(" dBm. Priser från elprisetjustnu.se</small>");
  web.sendContent(h);
  web.sendContent("");
}
static void save() {
  // Andra webbplatser ska inte kunna skicka formuläret åt dig.
  String origin = web.header("Origin");
  if (origin.length() && origin != "http://" + web.hostHeader()) { web.send(403, "text/plain", "Nej"); return; }
  IPAddress ip;
  String sig = web.arg("sigen"); sig.trim();
  if (sig.length() && !ip.fromString(sig)) { web.send(400, "text/plain; charset=utf-8", "IP-adressen ser inte rätt ut. Gå tillbaka och ändra."); return; }
  String shy = web.arg("shelly"); shy.trim();
  if (shy.length() && !ip.fromString(shy)) { web.send(400, "text/plain; charset=utf-8", "Shellyns IP-adress ser inte rätt ut. Gå tillbaka och ändra."); return; }
  if (!web.arg("ssid").length()) { web.send(400, "text/plain; charset=utf-8", "Wifi-namn saknas. Gå tillbaka och ändra."); return; }
  bool wifiChanged;
  {
    Lock l; Config &c = M.cfg;
    wifiChanged = web.arg("ssid") != c.ssid || web.arg("pass").length();
    if (web.arg("ssid") != c.ssid || web.arg("pass").length()) strlcpy(c.pass, web.arg("pass").c_str(), sizeof c.pass);
    strlcpy(c.ssid, web.arg("ssid").c_str(), sizeof c.ssid);
    uint8_t a = constrain(web.arg("area").toInt(), 1, 4);
    if (a != c.area) { c.area = a; M.nSlots = 0; M.charger.st.night = 0; pricesDirty = true; }
    if (sig != c.sigenIp) { strlcpy(c.sigenIp, sig.c_str(), sizeof c.sigenIp); sigenDirty = true; }
    bool ca = web.hasArg("chauto");
    if (shy != c.shellyIp || ca != c.chargeAuto) {
      strlcpy(c.shellyIp, shy.c_str(), sizeof c.shellyIp); c.chargeAuto = ca;
      M.charger = Charger(); shellyDirty = true;
    }
    c.kwp = web.arg("kwp").toFloat(); c.battKwh = web.arg("batt").toFloat();
    c.vat = web.hasArg("vat"); c.flip = web.hasArg("flip"); c.autoUpdate = web.hasArg("auto");
    saveLocked();
  }
  web.send(200, "text/html; charset=utf-8", String("<meta charset=utf-8><meta name=viewport content='width=device-width'><p style='font:18px system-ui;margin:2rem'>Sparat. ") +
           (wifiChanged ? "Displayen startar om och ansluter till wifi." : "<a href=/>Tillbaka</a>"));
  if (wifiChanged) { restartSoon = true; restartAt = millis() + 1500; }
}

// ---------- ladda upp egen firmware ----------
// Koden visas på displayens sida 5 och skickas i ett eget huvudfält, så att varken andra
// på nätet eller främmande webbsidor kan byta programmet utan att ha sett den.
static const char *upError;                       // nullptr = filen är inlagd
static bool upFile, upStarted;

static void uploadPart() {
  HTTPUpload &u = web.upload();
  if (u.status == UPLOAD_FILE_START) {
    upError = nullptr; upFile = true; upStarted = false;
    if (web.header("X-Kod") != M.apPass) upError = "Fel kod. Den står längst ner på displayens sida 5.";
    else if (!Update.begin(UPDATE_SIZE_UNKNOWN)) upError = "Kunde inte börja skriva till minnet.";
    else { upStarted = true; Lock l; M.ota = Ota::Installing; M.otaPct = 0; }
  } else if (upError) {
    return;                                       // resten av filen läses men kastas
  } else if (u.status == UPLOAD_FILE_WRITE) {
    if (!u.totalSize && !isAppImage(u.buf, u.currentSize)) upError = "Fel sorts fil. Välj firmware-v….bin eller PowerGridDisplay.ino.bin.";
    else if (Update.write(u.buf, u.currentSize) != u.currentSize) upError = "Filen gick inte att skriva. Den kan vara för stor.";
    Lock l;
    M.otaPct = min(100, (int)(u.totalSize * 100ULL / max(1, web.clientContentLength())));
  } else if (u.status == UPLOAD_FILE_END) {
    if (!Update.end(true)) upError = "Filen är skadad och lades inte in.";
  } else upError = "Uppladdningen avbröts.";
  if (upError && upStarted) { Update.abort(); setOta(Ota::Failed); }
}
static void uploadDone() {
  if (!upFile) upError = "Ingen fil.";
  upFile = false;
  web.send(upError ? 400 : 200, "text/plain; charset=utf-8", upError ? upError : "Klart. Displayen startar om.");
  if (!upError) { restartSoon = true; restartAt = millis() + 1000; }
}

// ---------- testversioner från repot ----------
// curl -X POST -H "X-Elpris: 1" "http://elpris.local/install?gren=claude/..."
// Behöver ingen kod, eftersom filen alltid hämtas från projektets eget repo. Kravet på ett eget
// huvudfält och inget Origin gör att webbsidor inte kan skicka anropet från din webbläsare.
static Manifest testM;
static char testBranch[80];
static uint32_t testAt;

static void installTest() {
  String g = web.arg("gren");
  if (web.header("X-Elpris") != "1" || web.header("Origin").length()) { web.send(403, "text/plain", "Nej"); return; }
  if (!isTestBranch(g.c_str())) { web.send(400, "text/plain; charset=utf-8", "Okänd gren."); return; }
  if (otaCheck(testM, g.c_str()) == OtaCheck::Failed) { web.send(502, "text/plain; charset=utf-8", "Hittar ingen version där."); return; }
  strlcpy(testBranch, g.c_str(), sizeof testBranch);
  testAt = millis() + 500;                        // svaret hinner fram först
  web.send(200, "text/plain; charset=utf-8", String("Installerar version ") + testM.version + ".");
}

// ---------- wifi ----------
static void openPortal() {
  if (portalOpen) return;
  portalOpen = true;
  WiFi.mode(WIFI_STA);
  int n = WiFi.scanNetworks();
  ssidOptions = "";
  for (int i = 0; i < n && i < 20; i++) ssidOptions += "<option value=\"" + esc(WiFi.SSID(i).c_str()) + "\">";
  WiFi.scanDelete();
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(M.apSsid, M.apPass);
  dns.start(53, "*", WiFi.softAPIP());
}
static void closePortal() {
  if (!portalOpen) return;
  portalOpen = false;
  dns.stop(); WiFi.softAPdisconnect(true); WiFi.mode(WIFI_STA);
}

static void task(void *) {
  WiFi.persistent(false);
  WiFi.setSleep(false);                           // går på nätström: snabbare svar och färre tappade paket
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);      // välj starkaste accesspunkten, inte den första som svarar
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
  WiFi.setHostname("elpris");
  char ssid[33], pass[65];
  { Lock l; strlcpy(ssid, M.cfg.ssid, sizeof ssid); strlcpy(pass, M.cfg.pass, sizeof pass); }
  if (ssid[0]) {
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(ssid, pass);
  } else openPortal();
  configTzTime(TZ_SE, "se.pool.ntp.org", "pool.ntp.org", "time.google.com");
  web.on("/", HTTP_GET, page);
  web.on("/skarmar", HTTP_GET, screens);
  web.on("/tryck", HTTP_POST, press);
  web.on("/m500.woff2", HTTP_GET, [] { asset("font/woff2", FONT_500, sizeof FONT_500); });
  web.on("/m700.woff2", HTTP_GET, [] { asset("font/woff2", FONT_700, sizeof FONT_700); });
  web.on("/ikon.svg", HTTP_GET, [] { asset("image/svg+xml", ICON_SVG, sizeof ICON_SVG - 1); });
  web.on("/ikon.png", HTTP_GET, [] { asset("image/png", ICON_32, sizeof ICON_32); });
  web.on("/favicon.ico", HTTP_GET, [] { asset("image/png", ICON_32, sizeof ICON_32); });
  web.on("/apple-touch-icon.png", HTTP_GET, [] { asset("image/png", ICON_180, sizeof ICON_180); });
  web.on("/save", HTTP_POST, save);
  web.on("/upload", HTTP_POST, uploadDone, uploadPart);
  web.on("/install", HTTP_POST, installTest);
  web.onNotFound([] {                             // får mobilen att öppna sidan själv
    if (portalOpen) { web.sendHeader("Location", "http://192.168.4.1/"); web.send(302, "text/plain", ""); }
    else web.send(404, "text/plain", "");
  });
  const char *hdr[] = {"Origin", "X-Kod", "X-Elpris"};
  web.collectHeaders(hdr, 3);
  web.begin();

  uint32_t offlineSince = millis(), lastTry = millis();
  bool was = false;
  for (;;) {
    bool up = WiFi.status() == WL_CONNECTED;
    if (up && !was) {
      closePortal();
      MDNS.end(); MDNS.begin("elpris");
      pricesDirty = true;
      Lock l; strlcpy(M.ip, WiFi.localIP().toString().c_str(), sizeof M.ip);
      Serial.printf("Wifi: %s\n", M.ip);
    }
    if (!up && was) { offlineSince = millis(); mb.stop(); Lock l; M.ip[0] = 0; M.sigen.ok = false; M.charger.link = Shelly::NoContact; }
    was = up;
    if (!up && ssid[0]) {
      if (millis() - offlineSince > PORTAL_AFTER) openPortal();
      if (millis() - lastTry > 60000 && !(portalOpen && WiFi.softAPgetStationNum())) { lastTry = millis(); WiFi.begin(ssid, pass); }
    }
    { Lock l; M.net = up ? Net::Online : portalOpen ? Net::Portal : Net::Connecting; }
    if (portalOpen) dns.processNextRequest();
    web.handleClient();
    if (up && haveTime()) pollPrices();
    if (up) pollCharger();
    if (up) pollSigen();
    if (up && haveTime()) pollOta();
    if (up && testBranch[0] && (int32_t)(millis() - testAt) > 0) { install(testM, testBranch); testBranch[0] = 0; }
    if (restartSoon && (int32_t)(millis() - restartAt) > 0) ESP.restart();
    delay(10);
  }
}

void netBegin() {
  mtx = xSemaphoreCreateMutex();
  setenv("TZ", TZ_SE, 1); tzset();
  prefs.begin("elpris", false);
  load();
  xTaskCreate(task, "net", 12288, nullptr, 1, nullptr);
}
