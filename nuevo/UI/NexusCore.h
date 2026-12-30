// Nexus Emu, por Jafeth.xn. GPL 2.0 o posterior.
// Pantalla de juego de las consolas que no son PSP. Cada una usa un motor libre con la interfaz de libretro,
// que va en Frameworks/ dentro de la app. Los descarga y compila motores.sh.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "Common/File/Path.h"

class Screen;

namespace Nexus {

struct System;  // Una consola.
// Por el nombre que usa el menú: ps1, nes, snes, gb, gba, nds. nullptr si no es de las de aquí.
const System *FindSystem(std::string_view name);
const char *SystemFolder(const System *system);

constexpr int TOUCH_BUTTONS = 10;
// Los sitios de serie. En el orden de TouchButton, en NexusCore.cpp.
struct TouchPlace { const char *name; float x, y; };
const TouchPlace *TouchPlaces(const System *system);

struct CoreSettings {
	const System *system = nullptr;
	Path game;
	std::vector<Path> discs;  // Todos los discos del juego, si tiene más de uno.
	Path memoryCard;
	Path saveState;
	Path biosDir;
	bool hires = false;      // Doble resolución en los juegos 3D.
	bool smooth = true;      // Suavizado al ampliar.
	bool scanlines = false;  // El filtro CRT.
	int aspect = 0;          // 0 original, 1 estirada, 2 completa.
	bool showFps = false;
	bool resume = true;      // Guardar al salir y seguir ahí al volver.
	bool fresh = false;      // Esta vez, desde el principio.
	float volume = 1.0f;
	float touchSize = 1.0f;
	float touchOpacity = 0.75f;
	// Centro de cada botón, de 0 a 1. En el orden de TouchPlaces.
	float touchPos[TOUCH_BUTTONS][2]{};
	float touchScale[TOUCH_BUTTONS]{ 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };
};

Screen *CreateCoreScreen(const CoreSettings &settings);

}  // namespace Nexus
