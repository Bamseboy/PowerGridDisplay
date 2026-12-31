// Allt som skärmen visar. Nätverkstråden fyller i, UI:t läser en kopia.
#pragma once
#include <stdint.h>
#include <time.h>

struct Slot { int32_t start; float sek; };       // starttid (epoch) och kr/kWh exkl. moms
static const int MAX_SLOTS = 220;                // två dygn à högst 100 kvartar

enum class Ota : uint8_t { Idle, Checking, Available, Installing, Current, Failed };
enum class Net : uint8_t { Connecting, Online, Portal };

struct Config {
  uint8_t area = 4;            // SE1..SE4
  bool    vat = false;         // visa priser inkl. 25 % moms
  uint8_t brightness = 70;     // procent
  bool    flip = false;        // vänd bilden 180 grader
  bool    autoUpdate = true;   // installera nya versioner på natten
  char    ssid[33] = "";
  char    pass[65] = "";
  char    sigenIp[40] = "";    // tom = inget Sigenergy-system
  char    shellyIp[40] = "";   // tom = ingen laddare
  bool    chargeAuto = true;   // ladda på nattens billigaste timmar
  float   kwp = 19.8f;
  float   battKwh = 27.0f;
};

struct Sigen {
  bool  ok = false;            // senaste avläsningen lyckades
  bool  hasPvToday = false, hasLoadToday = false;   // saknas i äldre firmware
  float soc = 0;               // procent
  float pv = 0;                // kW
  float ess = 0;               // kW, >0 laddar
  float grid = 0;              // kW, >0 köper
  float load = 0;              // kW, pv + grid - ess
  float pvToday = 0, loadToday = 0;                 // kWh
};

enum : int32_t { MANUAL_NONE, MANUAL_ON, MANUAL_OFF };
struct ChargeState {           // sparas i minnet, så att planen överlever en omstart mitt i natten
  int32_t night = 0;           // nattens start (epoch) som mask gäller, annan natt = ingen plan
  int32_t mask = 0;            // bit i = ladda timme i
  int32_t manual = MANUAL_NONE;
  int32_t until = 0;           // då släpps det manuella valet
};
enum class Shelly : uint8_t { Waiting, Ok, NoContact, Password, Refused };
struct Charger {
  Shelly link = Shelly::Waiting;
  int    code = 0;             // HTTP-kod från senaste anropet, <0 = anslutningsfel
  bool   on = false;           // vad Shellyn svarade senast
  bool   hasPower = false;     // Shellyn mäter effekt
  float  watt = 0;
  bool   schedule = false;     // Shellyns eget schema är på och skulle krocka
  ChargeState st;
};

struct Model {
  Config cfg;
  Ota    ota = Ota::Idle;
  int    otaVersion = 0, otaPct = 0;
  Net    net = Net::Connecting;
  bool   priceError = false;
  char   ip[16] = "";
  char   apSsid[20] = "", apPass[12] = "";
  int    nSlots = 0;
  Slot   slots[MAX_SLOTS];
  Sigen  sigen;
  Charger charger;
};
