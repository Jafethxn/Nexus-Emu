// Nexus Emu, por Jafeth.xn. GPL 2.0 o posterior.
// RetroAchievements para todas las consolas. PSP ya lo traía PPSSPP; aquí van las demás, con la misma cuenta.
#pragma once

#include <cstdint>
#include <string>

#include "Common/File/Path.h"

struct retro_memory_map;

namespace Nexus {

// De dónde saca cada motor su memoria. Lo de Wii solo lo tiene el suyo.
struct LogrosMotor {
	void *(*data)(unsigned id);
	size_t (*size)(unsigned id);
	uint32_t (*wii)(uint32_t address, uint8_t *buffer, uint32_t size);
	uint64_t (*wiiFrames)();  // Los que han pasado dentro de la consola.
	void *(*discOpen)(const char *path);
	size_t (*discRead)(void *disc, uint64_t offset, void *buffer, size_t size);
	uint64_t (*discSize)(void *disc);
	void (*discClose)(void *disc);
};

// Desde el hilo del motor.
void LogrosMap(const retro_memory_map *map);
void LogrosStart(const char *console, const Path &game, const void *rom, size_t romSize, const LogrosMotor &motor);
void LogrosFrame();
void LogrosReset();
void LogrosStop();
void LogrosSave(const Path &file);
void LogrosLoad(const Path &file);

// Para el menú. account: el archivo donde se guarda el permiso de ese perfil.
void LogrosProfile(const std::string &profile);
void LogrosLogin(const std::string &user, const std::string &password);
void LogrosLogout();
std::string LogrosJSON();

}  // namespace Nexus
