// Nexus Emu, por Jafeth.xn. GPL 2.0 o posterior.
// Parches de juegos: .ips, .ups y .bps. Se aplican en memoria al abrir el juego. El archivo original no se toca.
#pragma once

#include <string>

namespace Nexus {

// Devuelve el error, o vacío si fue bien. Si falla, rom se queda como estaba.
std::string ApplyPatch(const std::string &patch, std::string *rom);

}  // namespace Nexus
