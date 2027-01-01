#pragma once
#include "model.h"
#include <string>

static const int UI_PAGES = 5;

struct UiActions {              // anropas när någon trycker på inställningssidan
  void (*setArea)(uint8_t area);
  void (*setVat)(bool on);
  void (*setBrightness)(uint8_t percent);
  void (*charge)(bool on);      // knappen på laddsidan
  void (*update)();             // leta efter eller installera ny version
};

void uiInit(const UiActions &a);
void uiUpdate(const Model &m, time_t now);
void uiGoHome();                // tillbaka till prissidan
void uiShowPage(int page);
void uiSvg(int page, std::string &out);   // lägger till sidan som SVG, precis som den ser ut just nu
// Trycker på en knapp från webbsidan. label är texten som visades där: stämmer den inte längre görs inget,
// så att till exempel "Starta laddning" aldrig kan bli ett stopp.
bool uiPress(int page, int key, const char *label);
