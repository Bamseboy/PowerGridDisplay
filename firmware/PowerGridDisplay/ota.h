// Uppdatering via wifi från projektets GitHub-repo. Anropas bara från nätverkstråden.
#pragma once
#include "manifest.h"

enum class OtaCheck : uint8_t { Failed, Current, Newer };

OtaCheck otaCheck(Manifest &m, const char *branch = "main");     // hämtar version.json
bool otaInstall(const Manifest &m, void (*progress)(int pct), const char *branch = "main");   // hämtar, kontrollerar och väljer ny version
void otaConfirm();                                               // den här versionen fungerar, ångra inte
