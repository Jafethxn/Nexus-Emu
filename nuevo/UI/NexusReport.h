// Nexus Emu, por Jafeth. GPL 2.0 o posterior.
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
int MemoryMB();                               // Lo que ocupa la app ahora. 0 si no se sabe.

// Un punto guardado que bloquea el juego se recuerda, para avisar antes de volver a cargarlo.
void PointLoaded(const std::string &key);  // El juego sigue desde ese punto.
void PointFailed();                        // El juego se ha bloqueado. Solo cuenta si hacía poco que se cargó.
bool PointIsBad(const std::string &key);

}  // namespace Nexus
