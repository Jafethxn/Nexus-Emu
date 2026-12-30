// Nexus Emu, por Jafeth.xn. Basado en PPSSPP. GPL 2.0 o posterior.
// Une el menú de Nexus Emu (assets/nexus) con el emulador.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "Common/File/Path.h"

class ScreenManager;
struct TouchControlConfig;
struct KeyInput;

namespace Nexus {

// Antes de cargar la configuración: elige la carpeta del último perfil usado.
void Init();
bool Enabled();

// En cada fotograma, desde el hilo de la interfaz.
void Pump(ScreenManager *screenManager);
void RunOnUI(std::function<void()> func);

// Con el menú a la vista, el emulador no recibe toques ni botones.
bool MenuVisible();
void SetMenuListener(std::function<void(bool visible)> listener);

// ---- La pausa ----
// La enseña el menú, encima del juego parado. Sin quien la enseñe (en el ordenador), cada pantalla usa la suya.
struct PauseInfo {
	std::string console, gameId, profile;
	struct Point { uint64_t time; int number; Path photo; };
	std::vector<Point> points;
	int discs = 0;
};
void SetPauseListener(std::function<void(const std::string &json)> listener);  // Vacío: se quita.
bool HasPauseMenu();
// act recibe lo que elige el jugador, en el hilo de la interfaz.
void OpenPause(const PauseInfo &info, std::function<void(const std::string &action, int number)> act);
void ClosePause();
bool PauseOpen();
void PauseAction(const std::string &action, int number);
Path PausePhoto(const std::string &name);  // "juego", o el número de un punto.
void PausePhotoReady();                    // Ya está la foto del juego parado.
// El menú de la app o la pausa están delante: los toques y el mando son suyos.
bool WebVisible();
// Para la pausa de PSP.
PauseInfo PSPPauseInfo();
void PSPSettingsChanged();

// El estado que guarda el menú (perfiles y ajustes), en JSON.
void SetState(const std::string &json);
std::string GetState();

// Tardan: no llamar desde el hilo principal.
std::string LibraryJSON();
bool ReadIcon(const std::string &gameId, std::string *png);
// La imagen grande que trae el juego (PIC1). No todos la tienen.
bool ReadArt(const std::string &gameId, std::string *png);
// Mueve el archivo a la carpeta Juegos. Devuelve el error, o vacío si fue bien.
std::string ImportFile(const Path &file);

// point: desde qué punto guardado seguir. -1: desde el principio.
void Boot(const std::string &gameId, const std::string &profile, int point = 0);

// Añade un parche o un paquete de texturas a un juego. Devuelve el error, o vacío si fue bien.
std::string ImportMod(const Path &file, const std::string &gameId);
bool DeleteMod(const std::string &gameId, const std::string &name);

// El juego de ahora se puede poner en vertical. El menú, la PSP y la Vita van siempre en horizontal.
bool PortraitAllowed();
void SetPortraitAllowed(bool allowed);

// El juego de PSP se ha bloqueado. restart: volver a empezarlo sin cargar ningún punto.
void PSPCrashed();
bool PSPFromPoint();
void PSPRestartFresh();
bool DeleteSaves(const std::string &gameId, const std::string &profile);
bool DeleteGame(const std::string &gameId);

// Hay un juego abierto que no es de PSP.
bool CorePlaying();
void SetCorePlaying(bool playing);

// Dónde ha dejado el jugador los botones, editándolos en medio de una partida. El menú lo guarda con lo demás.
struct TouchEdit {
	std::string console;
	std::string game;  // Por si este juego tiene los suyos.
	struct Button { std::string name; float x, y, scale; int shape = 0; };
	std::vector<Button> buttons;
	bool portrait = false;
	// Las pantallas, si se han movido: qué diseño y dónde está cada una. Sin ninguna, el de serie.
	std::string layout;
	struct Spot { float x, y, w; };
	std::vector<Spot> screens;
};
void SetTouchListener(std::function<void(const std::string &json)> listener);
void TouchEdited(const TouchEdit &edit);
void PSPTouchEdited(const TouchControlConfig &config);

// Cambia el botón según lo elegido en Ajustes > Mandos > Botones.
void RemapKey(KeyInput *key);

}  // namespace Nexus
