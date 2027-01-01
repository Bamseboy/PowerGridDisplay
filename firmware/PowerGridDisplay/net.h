// Wifi, elpriser, Sigenergy och inställningssidan. Körs i en egen tråd så att skärmen aldrig hackar.
#pragma once
#include "model.h"
#include <string>

void netBegin();                 // läser sparade inställningar och startar tråden
void netCopy(Model &out);        // trådsäker kopia för skärmen
void netSetArea(uint8_t area);
void netSetVat(bool on);
void netSetBrightness(uint8_t percent);
void netCharge(bool on);         // starta eller stoppa laddningen för hand
void netUpdate();                // leta efter ny version, eller installera den som hittats
extern void (*netScreen)(int page, std::string &svg);   // ritar en av skärmens sidor till webbsidan, trådsäkert
extern bool (*netPress)(int page, int key, const char *label);  // trycker på en knapp åt webbsidan, trådsäkert
