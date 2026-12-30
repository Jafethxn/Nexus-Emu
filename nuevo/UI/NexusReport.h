// Nexus Emu, por Jafeth.xn y ItsKroxz. GPL 2.0 o posterior.
// Si la app se cierra de golpe, deja escrito en Informe.txt qué estaba pasando.
#pragma once

#include <string>

#include "Common/File/Path.h"

namespace Nexus {

// Al arrancar. Si la vez anterior se cerró en medio de un juego sin avisar, lo anota.
void ReportInit(const Path &folder);
void ReportPlaying(const std::string &game);  // Vacío: ya no se juega a nada.
void ReportTick();                            // De vez en cuando, para apuntar la memoria.
void ReportLog(const char *line);             // Lo último que dice el motor.
std::string ReportText();

}  // namespace Nexus
