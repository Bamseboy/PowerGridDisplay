#pragma once
#include "model.h"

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
