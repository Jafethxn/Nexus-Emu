// Nexus Emu, por Jafeth. GPL 2.0 o posterior.
// El mando: qué se está pulsando, el dibujo que lo enseña en medio de la partida y la vibración.
#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include "Common/Input/InputState.h"
#include "Common/Math/geom2d.h"

class UIContext;

namespace Nexus {

// Los botones van en el orden estándar que usa el menú: abajo, derecha, izquierda, arriba, L1, R1, L2, R2,
// Select, Start, L3, R3 y las flechas arriba, abajo, izquierda y derecha.
struct PadState {
	std::string name;  // Vacío: no hay mando.
	uint32_t buttons = 0;
	float axes[4]{};   // Palanca izquierda x, y; derecha x, y. Hacia abajo es positivo.
};

void PadConnected(const std::string &name);  // Vacío: se ha ido.
// Lo que llega del mando, antes de cambiar ningún botón. Devuelve true si se acaba de pulsar Select + Start.
bool PadKey(const KeyInput &key);
void PadAxis(const AxisInput &axis);
PadState PadNow();

// Los mandos de los demás jugadores, del 0 al 2. Sin nombre, no hay.
constexpr int EXTRA_PADS = 3;
void SetExtraPad(int index, const PadState &pad);
PadState ExtraPad(int index);
int PadCount();  // Con el primero.
// Uno juega con la pantalla y los demás con mando: los botones de la pantalla no se esconden.
void PadShare(bool share);
bool PadShared();

// Se está jugando con el mando: los botones de la pantalla sobran. Al tocarla, vuelven.
bool PadInUse();
void PadStartGame();  // Con un mando conectado, se empieza con él.
void PadTouched();

// La cruceta de PSP, con forma de palanca.
void SetDpadStick(bool stick);
bool DpadStick();

// Hacia dónde queda arriba visto desde el iPhone (x a la derecha, y hacia arriba, z hacia quien mira), en m/s².
void SetPadGravity(float x, float y, float z);
void PadGravity(float out[3]);

// Cuánto se ha girado desde la última vez, en radianes: a la derecha y hacia arriba. Es el giroscopio del iPhone, o el
// del mando si se juega con uno que lo tiene (los de PlayStation).
void AddTurn(float x, float y, float z, double timestamp);
void AddPadTurn(float right, float up, double timestamp);
bool TakeTurn(float out[2]);

// Un mando de Wii de verdad solo vale para los juegos de Wii.
void PadWiiGame(bool playing);
bool PadBlocked();

// De los ajustes del menú. kind: ps4, ps5, xbox o sw.
void PadSettings(const std::string &kind, bool show, float rumble);
void DrawPad(UIContext &dc, const Bounds &screen);

// De 0 a 1. En el iPhone la hace ios/Controls.mm.
void SetRumbler(std::function<void(float strength)> rumbler);
void Rumble(float strength);

}  // namespace Nexus
