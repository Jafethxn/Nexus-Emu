// Nexus Emu, por Jafeth. GPL 2.0 o posterior.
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
// Por el nombre que usa el menú: ps1, nes, snes, n64, gb, gba, nds y wii. nullptr si no es de las de aquí.
const System *FindSystem(std::string_view name);
const char *SystemFolder(const System *system);
// La Wii tiene cuatro maneras de coger el mando, y cada una es una System con sus botones. -1 en las demás consolas.
enum { WII_SIDEWAYS, WII_UPRIGHT, WII_NUNCHUK, WII_CLASSIC, WII_MODES };
int WiiMode(const System *system);
const System *WiiSystem(int mode);
const char *SystemName(const System *system);

constexpr int TOUCH_BUTTONS = 22;
constexpr int GONE = 10;  // Se suma a la forma de los botones quitados.
// Los sitios de serie. En el orden de TouchButton, en NexusCore.cpp.
struct TouchPlace { const char *name; float x, y; };
const TouchPlace *TouchPlaces(const System *system, bool portrait);

// Dónde está una pantalla: su centro y su ancho, en partes de la del iPhone. Con ancho 0 no se ve.
struct ScreenSpot { bool set = false; float x = 0.5f, y = 0.5f, w = 0.5f; };
// Los cuatro diseños: horizontal y vertical, y cada uno con los botones de la pantalla o con mando.
enum { LAYOUT_H, LAYOUT_H_PAD, LAYOUT_V, LAYOUT_V_PAD, LAYOUTS };
extern const char *const g_layoutNames[LAYOUTS];  // Como se llaman en el menú.

constexpr int POINTS = 3;  // Los puntos que se guardan. El 0 es el último.

struct CoreSettings {
	const System *system = nullptr;
	Path game;
	std::vector<Path> discs;  // Todos los discos del juego, si tiene más de uno.
	Path memoryCard;
	Path points[POINTS];
	std::string pointKey;  // Para recordar los puntos que fallan.
	std::vector<Path> patches;
	std::vector<std::string> cheats;
	Path biosDir;
	int scale = 1;           // La resolución elegida, de 1 a 4. Por ahora solo la usa la Wii.
	bool tilt = false;       // En Wii, el giroscopio: apunta, o gira el mando si se coge de lado.
	float tiltSpeed = 1.0f;
	int players = 1;         // Cuántos juegan en este iPhone.
	std::string language = "en";  // El de los juegos, con dos letras.
	bool hires = false;      // Doble resolución en los juegos 3D.
	bool smooth = true;      // Suavizado al ampliar.
	bool scanlines = false;  // El filtro CRT.
	int aspect = 0;          // 0 original, 1 estirada, 2 completa.
	bool showFps = false;
	bool resume = true;      // Guardar un punto al salir.
	int point = 0;           // Desde cuál seguir. -1: desde el principio.
	bool crop = true;        // Quitar los bordes negros del propio juego.
	bool rotate = true;      // Se puede poner en vertical.
	float volume = 1.0f;
	float touchSize = 1.0f;
	float touchOpacity = 0.75f;
	bool padStick = false;  // La cruceta de la pantalla, con forma de palanca.
	// Centro de cada botón, de 0 a 1, en el orden de TouchPlaces. En horizontal y en vertical.
	struct Buttons {
		float pos[TOUCH_BUTTONS][2]{};
		float scale[TOUCH_BUTTONS];
		int shape[TOUCH_BUTTONS]{};  // De TouchShape.
		bool gone[TOUCH_BUTTONS]{};  // Quitados: no se ven ni se pulsan. Se guardan sumando GONE a la forma.
		Buttons() { for (float &one : scale) one = 1.0f; }
	} buttons[2];
	ScreenSpot screens[LAYOUTS][2];
};

Screen *CreateCoreScreen(const CoreSettings &settings);
// Los ajustes de ahora para el juego que ya está abierto. En NexusBridge.cpp.
CoreSettings RefreshCoreSettings(const CoreSettings &old);
// Hasta cuántos pueden jugar a la vez en esta consola.
int MaxPlayers(const System *system);
// Los cambios de botones del perfil, para un mando entero. Un bit por botón, en el orden de PadState.
uint32_t RemapPad(uint32_t buttons);
// La app deja de estar delante: iOS la cierra si algún motor sigue dibujando. Espera a que pare.
void CoreSleep(bool asleep);
// La foto de un punto va a su lado.
Path PointPhoto(const Path &point);

}  // namespace Nexus
