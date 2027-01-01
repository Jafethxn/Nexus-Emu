// Nexus Emu, por Jafeth. GPL 2.0 o posterior.
#include "ppsspp_config.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstring>
#include <dlfcn.h>
#include <map>
#include <mutex>
#include <pthread.h>
#include <thread>

#if PPSSPP_PLATFORM(IOS)
#include <mach-o/dyld.h>
#endif

#include "Common/Data/Format/PNGLoad.h"
#include "Common/Data/Text/I18n.h"
#include "Common/File/FileUtil.h"
#include "Common/GPU/thin3d.h"
#include "Common/Input/InputState.h"
#include "Common/Input/KeyCodes.h"
#include "Common/Log.h"
#include "Common/Render/DrawBuffer.h"
#include "Common/StringUtils.h"
#include "Common/System/Display.h"
#include "Common/System/System.h"
#include "Common/Thread/ThreadUtil.h"
#include "Common/TimeUtil.h"
#include "Common/UI/Context.h"
#include "Common/UI/Root.h"
#include "Common/UI/ScreenManager.h"
#include "Common/UI/UIScreen.h"
#include "Common/UI/View.h"
#include "Common/UI/ViewGroup.h"
#include "Core/System.h"
#include "UI/NexusBridge.h"
#include "UI/NexusCore.h"
#include "UI/NexusGL.h"
#include "UI/NexusPad.h"
#include "Core/Config.h"
#include "UI/BackgroundAudio.h"
#include "UI/NexusGlass.h"
#include "UI/NexusLogros.h"
#include "UI/NexusPatch.h"
#include "UI/NexusReport.h"

#include "ext/nexus/libretro.h"

namespace Nexus {

// ---- Las consolas ----

enum TouchButton { TB_L1, TB_L2, TB_R1, TB_R2, TB_DPAD, TB_FACE, TB_LEFT, TB_RIGHT, TB_SELECT, TB_START, TB_X, TB_A, TB_B, TB_Y, TB_NA, TB_NB, TB_Z, TB_ONE, TB_TWO, TB_C, TB_HOME, TB_SHAKE, TB_MENU, TB_COUNT };
// TB_FACE no se ve: es el centro de A, B, X e Y mientras no se muevan por separado. Los nombres son los de libretro (en PS1, X es el triángulo).
// En Nintendo 64 esos cuatro son los botones C, y TB_NA, TB_NB y TB_Z son A, B y Z.
enum { C_UP = 16, C_RIGHT, C_DOWN, C_LEFT };  // Para el motor van en la palanca derecha.
// Los botones del mando de Wii, en el orden de nexus_wii_input (motores/iridia).
enum WiiButton { W_A, W_B, W_1, W_2, W_MINUS, W_PLUS, W_HOME, W_UP, W_DOWN, W_LEFT, W_RIGHT, W_C, W_Z, W_SHAKE, W_SHAKE_NUNCHUK, W_X, W_Y, W_L, W_R, W_ZL, W_ZR, W_HIDE };
enum WiiAxis { WA_POINT_X, WA_POINT_Y, WA_LEFT_X, WA_LEFT_Y, WA_RIGHT_X, WA_RIGHT_Y, WA_ROLL, WA_PITCH, WA_COUNT };
static constexpr uint32_t Bit(int id) { return 1u << id; }

enum class Faces { SHAPES, FOUR, TWO, C };

typedef std::vector<std::pair<const char *, const char *>> Options;

struct System {
	const char *name;
	const char *folder;  // De las partidas, dentro del perfil.
	const char *library;
	uint32_t touch;      // Los TouchButton que tiene.
	Faces faces;
	float aspect;
	bool twoScreens;
	Options options;     // Lo que no esté aquí, como venga de serie.
	TouchPlace places[TOUCH_BUTTONS];
	bool gl = false;     // Dibuja con OpenGL.
	int wii = -1;        // De WII_SIDEWAYS a WII_CLASSIC.
};

static constexpr uint32_t BASIC = Bit(TB_DPAD) | Bit(TB_FACE) | Bit(TB_A) | Bit(TB_B) | Bit(TB_SELECT) | Bit(TB_START);
static constexpr uint32_t SHOULDERS = BASIC | Bit(TB_L1) | Bit(TB_R1);
static constexpr uint32_t FOUR_FACES = SHOULDERS | Bit(TB_X) | Bit(TB_Y);

// Los sitios son los mismos que LAY en assets/nexus/ajustes.js.
#define PLACES(l, r, dp, bt, y) { { "l", l, 0.08f }, { "l2", 0.185f, 0.08f }, { "r", r, 0.08f }, { "r2", 0.815f, 0.08f }, { "dp", dp, y }, \
	{ "bt", bt, y }, { "ls", 0.09f, 0.82f }, { "rs", 0.91f, 0.82f }, { "se", 0.24f, 0.94f }, { "st", 0.76f, 0.94f }, \
	{ "bx", 0, 0 }, { "ba", 0, 0 }, { "bb", 0, 0 }, { "by", 0, 0 }, { "na", 0, 0 }, { "nb", 0, 0 }, { "z", 0, 0 }, { "n1", 0, 0 }, { "n2", 0, 0 }, { "nc", 0, 0 }, { "ho", 0, 0 }, { "sh", 0, 0 } }

static const System g_systems[] = {
	{ "ps1", "PS1", "pcsx_rearmed_libretro", Bit(TB_NA) - 1, Faces::SHAPES, 4.0f / 3.0f, false, {
		{ "pcsx_rearmed_rgb32_output", "enabled" }, { "pcsx_rearmed_memcard2", "none" }, { "pcsx_rearmed_vibration", "disabled" },
		{ "pcsx_rearmed_display_fps_v2", "disabled" }, { "pcsx_rearmed_frameskip_type", "disabled" }, { "pcsx_rearmed_drc", "disabled" },
	}, PLACES(0.07f, 0.93f, 0.09f, 0.91f, 0.46f) },
	{ "nes", "NES", "fceumm_libretro", BASIC, Faces::TWO, 4.0f / 3.0f, false, {}, PLACES(0.10f, 0.90f, 0.10f, 0.90f, 0.60f) },
	{ "snes", "SNES", "bsnes_libretro", FOUR_FACES, Faces::FOUR, 4.0f / 3.0f, false, {}, PLACES(0.10f, 0.90f, 0.10f, 0.90f, 0.55f) },
	{ "n64", "N64", "mupen64plus_next_libretro", FOUR_FACES & ~(Bit(TB_SELECT)) | Bit(TB_LEFT) | Bit(TB_NA) | Bit(TB_NB) | Bit(TB_Z), Faces::C, 4.0f / 3.0f, false, {
		{ "mupen64plus-cpucore", "cached_interpreter" }, { "mupen64plus-rdp-plugin", "gliden64" }, { "mupen64plus-rsp-plugin", "hle" }, { "mupen64plus-ThreadedRenderer", "False" },
		{ "mupen64plus-aspect", "4:3" }, { "mupen64plus-EnableShadersStorage", "False" }, { "mupen64plus-EnableTextureCache", "False" }, { "mupen64plus-pak1", "memory" },
	}, { { "l", 0.185f, 0.08f }, { "l2", 0, 0 }, { "r", 0.93f, 0.08f }, { "r2", 0, 0 }, { "dp", 0.09f, 0.82f }, { "bt", 0.905f, 0.34f }, { "ls", 0.095f, 0.45f }, { "rs", 0, 0 },
		{ "se", 0, 0 }, { "st", 0.80f, 0.94f }, { "bx", 0, 0 }, { "ba", 0, 0 }, { "bb", 0, 0 }, { "by", 0, 0 }, { "na", 0.935f, 0.80f }, { "nb", 0.862f, 0.655f }, { "z", 0.07f, 0.08f }, { "n1", 0, 0 }, { "n2", 0, 0 }, { "nc", 0, 0 }, { "ho", 0, 0 }, { "sh", 0, 0 } }, true },
	{ "gb", "GB", "mgba_libretro", BASIC, Faces::TWO, 10.0f / 9.0f, false, {}, PLACES(0.10f, 0.90f, 0.10f, 0.90f, 0.60f) },
	{ "gba", "GBA", "mgba_libretro", SHOULDERS, Faces::TWO, 3.0f / 2.0f, false, {}, PLACES(0.10f, 0.90f, 0.10f, 0.90f, 0.60f) },
	{ "nds", "NDS", "melonds_libretro", FOUR_FACES, Faces::FOUR, 4.0f / 3.0f, true, {
		{ "melonds_console_mode", "DS" }, { "melonds_boot_directly", "enabled" }, { "melonds_screen_layout", "Top/Bottom" }, { "melonds_screen_gap", "0" },
		{ "melonds_touch_mode", "Touch" }, { "melonds_threaded_renderer", "enabled" }, { "melonds_jit_enable", "disabled" }, { "melonds_opengl_renderer", "disabled" },
	}, PLACES(0.07f, 0.93f, 0.08f, 0.92f, 0.62f) },
	{ "wii", "WII", "dolphin_libretro", Bit(TB_DPAD) | Bit(TB_SELECT) | Bit(TB_START) | Bit(TB_HOME) | Bit(TB_NA) | Bit(TB_NB) | Bit(TB_ONE) | Bit(TB_TWO) | Bit(TB_SHAKE) | Bit(TB_LEFT) | Bit(TB_Z) | Bit(TB_C), Faces::FOUR, 16.0f / 9.0f, false, {}, { { "l", 0, 0 }, { "l2", 0, 0 }, { "r", 0, 0 }, { "r2", 0, 0 }, { "dp", 0.1f, 0.36f }, { "bt", 0, 0 }, { "ls", 0.1f, 0.74f }, { "rs", 0, 0 }, { "se", 0.42f, 0.94f }, { "st", 0.58f, 0.94f }, { "bx", 0, 0 }, { "ba", 0, 0 }, { "bb", 0, 0 }, { "by", 0, 0 }, { "na", 0.935f, 0.64f }, { "nb", 0.86f, 0.8f }, { "z", 0.07f, 0.08f }, { "n1", 0.878f, 0.37f }, { "n2", 0.945f, 0.37f }, { "nc", 0.168f, 0.08f }, { "ho", 0.5f, 0.94f }, { "sh", 0.93f, 0.08f } }, false, 2 },
	{ "wiiv", "WII", "dolphin_libretro", Bit(TB_DPAD) | Bit(TB_SELECT) | Bit(TB_START) | Bit(TB_HOME) | Bit(TB_NA) | Bit(TB_NB) | Bit(TB_ONE) | Bit(TB_TWO) | Bit(TB_SHAKE), Faces::FOUR, 16.0f / 9.0f, false, {}, { { "l", 0, 0 }, { "l2", 0, 0 }, { "r", 0, 0 }, { "r2", 0, 0 }, { "dp", 0.1f, 0.62f }, { "bt", 0, 0 }, { "ls", 0, 0 }, { "rs", 0, 0 }, { "se", 0.42f, 0.94f }, { "st", 0.58f, 0.94f }, { "bx", 0, 0 }, { "ba", 0, 0 }, { "bb", 0, 0 }, { "by", 0, 0 }, { "na", 0.935f, 0.64f }, { "nb", 0.86f, 0.8f }, { "z", 0, 0 }, { "n1", 0.878f, 0.37f }, { "n2", 0.945f, 0.37f }, { "nc", 0, 0 }, { "ho", 0.5f, 0.94f }, { "sh", 0.93f, 0.08f } }, false, 1 },
	{ "wiil", "WII", "dolphin_libretro", Bit(TB_DPAD) | Bit(TB_SELECT) | Bit(TB_START) | Bit(TB_HOME) | Bit(TB_NA) | Bit(TB_NB) | Bit(TB_ONE) | Bit(TB_TWO) | Bit(TB_SHAKE), Faces::FOUR, 16.0f / 9.0f, false, {}, { { "l", 0, 0 }, { "l2", 0, 0 }, { "r", 0, 0 }, { "r2", 0, 0 }, { "dp", 0.1f, 0.62f }, { "bt", 0, 0 }, { "ls", 0, 0 }, { "rs", 0, 0 }, { "se", 0.42f, 0.94f }, { "st", 0.58f, 0.94f }, { "bx", 0, 0 }, { "ba", 0, 0 }, { "bb", 0, 0 }, { "by", 0, 0 }, { "na", 0.945f, 0.33f }, { "nb", 0.872f, 0.4f }, { "z", 0, 0 }, { "n1", 0.848f, 0.76f }, { "n2", 0.935f, 0.62f }, { "nc", 0, 0 }, { "ho", 0.5f, 0.94f }, { "sh", 0.93f, 0.08f } }, false, 0 },
	{ "wiic", "WII", "dolphin_libretro", Bit(TB_DPAD) | Bit(TB_SELECT) | Bit(TB_START) | Bit(TB_HOME) | (FOUR_FACES) | Bit(TB_L2) | Bit(TB_R2) | Bit(TB_LEFT) | Bit(TB_RIGHT), Faces::FOUR, 16.0f / 9.0f, false, {}, { { "l", 0.07f, 0.08f }, { "l2", 0.185f, 0.08f }, { "r", 0.93f, 0.08f }, { "r2", 0.815f, 0.08f }, { "dp", 0.09f, 0.46f }, { "bt", 0.91f, 0.46f }, { "ls", 0.09f, 0.82f }, { "rs", 0.91f, 0.82f }, { "se", 0.42f, 0.94f }, { "st", 0.58f, 0.94f }, { "bx", 0, 0 }, { "ba", 0, 0 }, { "bb", 0, 0 }, { "by", 0, 0 }, { "na", 0, 0 }, { "nb", 0, 0 }, { "z", 0, 0 }, { "n1", 0, 0 }, { "n2", 0, 0 }, { "nc", 0, 0 }, { "ho", 0.5f, 0.94f }, { "sh", 0, 0 } }, false, 3 },
};

// Los idiomas que tenía cada consola. Si no tenía el elegido, inglés.
static int WiiLanguage(const std::string &language) {
	static const std::map<std::string, int> languages = { { "ja", 0 }, { "en", 1 }, { "de", 2 }, { "fr", 3 }, { "es", 4 }, { "it", 5 }, { "nl", 6 }, { "zh", 7 }, { "ko", 9 } };
	const auto found = languages.find(language);
	return found == languages.end() ? 1 : found->second;
}
static const char *DSLanguage(const std::string &language) {
	static const std::map<std::string, const char *> languages = { { "ja", "Japanese" }, { "fr", "French" }, { "de", "German" }, { "it", "Italian" }, { "es", "Spanish" } };
	const auto found = languages.find(language);
	return found == languages.end() ? "English" : found->second;
}

const System *FindSystem(std::string_view name) {
	for (const System &system : g_systems) {
		if (name == system.name) {
			return &system;
		}
	}
	return nullptr;
}

const char *SystemFolder(const System *system) { return system->folder; }
const char *SystemName(const System *system) { return system->name; }
int WiiMode(const System *system) { return system->wii; }
const System *WiiSystem(int mode) {
	for (const System &system : g_systems) {
		if (system.wii == mode) {
			return &system;
		}
	}
	return nullptr;
}
// Como la llama el menú.
static const char *ConsoleName(const System *system) { return system->wii >= 0 ? "wii" : system->name; }

const char *const g_layoutNames[LAYOUTS] = { "h", "hm", "v", "vm" };

// En vertical el juego va arriba y los botones debajo. Con dos pantallas queda menos sitio.
#define UPRIGHT(l, l2, r2, r, top, dpx, y, sticks, bottom) { { "l", l, top }, { "l2", l2, top }, { "r", r, top }, { "r2", r2, top }, { "dp", dpx, y }, \
	{ "bt", 1.0f - dpx, y }, { "ls", 0.27f, sticks }, { "rs", 0.73f, sticks }, { "se", 0.30f, bottom }, { "st", 0.70f, bottom }, \
	{ "bx", 0, 0 }, { "ba", 0, 0 }, { "bb", 0, 0 }, { "by", 0, 0 }, { "na", 0, 0 }, { "nb", 0, 0 }, { "z", 0, 0 }, { "n1", 0, 0 }, { "n2", 0, 0 }, { "nc", 0, 0 }, { "ho", 0, 0 }, { "sh", 0, 0 } }

const TouchPlace *TouchPlaces(const System *system, bool portrait) {
	static const TouchPlace ps1[TOUCH_BUTTONS] = UPRIGHT(0.14f, 0.38f, 0.62f, 0.86f, 0.475f, 0.21f, 0.62f, 0.81f, 0.935f);
	static const TouchPlace one[TOUCH_BUTTONS] = UPRIGHT(0.15f, 0.40f, 0.60f, 0.85f, 0.575f, 0.21f, 0.735f, 0.80f, 0.905f);
	static const TouchPlace two[TOUCH_BUTTONS] = UPRIGHT(0.15f, 0.40f, 0.60f, 0.85f, 0.720f, 0.21f, 0.835f, 0.80f, 0.955f);
	static const TouchPlace n64[TOUCH_BUTTONS] = { { "l", 0.38f, 0.475f }, { "l2", 0, 0 }, { "r", 0.86f, 0.475f }, { "r2", 0, 0 }, { "dp", 0.22f, 0.835f }, { "bt", 0.76f, 0.585f },
		{ "ls", 0.22f, 0.635f }, { "rs", 0, 0 }, { "se", 0, 0 }, { "st", 0.50f, 0.875f }, { "bx", 0, 0 }, { "ba", 0, 0 }, { "bb", 0, 0 }, { "by", 0, 0 }, { "na", 0.85f, 0.81f }, { "nb", 0.67f, 0.755f }, { "z", 0.14f, 0.475f }, { "n1", 0, 0 }, { "n2", 0, 0 }, { "nc", 0, 0 }, { "ho", 0, 0 }, { "sh", 0, 0 } };
	static const TouchPlace wii[TOUCH_BUTTONS] = { { "l", 0, 0 }, { "l2", 0, 0 }, { "r", 0, 0 }, { "r2", 0, 0 }, { "dp", 0.22f, 0.57f }, { "bt", 0, 0 }, { "ls", 0.22f, 0.76f }, { "rs", 0, 0 }, { "se", 0.3f, 0.885f }, { "st", 0.7f, 0.885f }, { "bx", 0, 0 }, { "ba", 0, 0 }, { "bb", 0, 0 }, { "by", 0, 0 }, { "na", 0.83f, 0.74f }, { "nb", 0.66f, 0.67f }, { "z", 0.15f, 0.44f }, { "n1", 0.66f, 0.53f }, { "n2", 0.86f, 0.53f }, { "nc", 0.36f, 0.44f }, { "ho", 0.5f, 0.885f }, { "sh", 0.85f, 0.44f } };
	static const TouchPlace wiiv[TOUCH_BUTTONS] = { { "l", 0, 0 }, { "l2", 0, 0 }, { "r", 0, 0 }, { "r2", 0, 0 }, { "dp", 0.24f, 0.62f }, { "bt", 0, 0 }, { "ls", 0, 0 }, { "rs", 0, 0 }, { "se", 0.3f, 0.82f }, { "st", 0.7f, 0.82f }, { "bx", 0, 0 }, { "ba", 0, 0 }, { "bb", 0, 0 }, { "by", 0, 0 }, { "na", 0.83f, 0.7f }, { "nb", 0.66f, 0.63f }, { "z", 0, 0 }, { "n1", 0.66f, 0.48f }, { "n2", 0.86f, 0.48f }, { "nc", 0, 0 }, { "ho", 0.5f, 0.82f }, { "sh", 0.22f, 0.46f } };
	static const TouchPlace wiil[TOUCH_BUTTONS] = { { "l", 0, 0 }, { "l2", 0, 0 }, { "r", 0, 0 }, { "r2", 0, 0 }, { "dp", 0.24f, 0.62f }, { "bt", 0, 0 }, { "ls", 0, 0 }, { "rs", 0, 0 }, { "se", 0.3f, 0.82f }, { "st", 0.7f, 0.82f }, { "bx", 0, 0 }, { "ba", 0, 0 }, { "bb", 0, 0 }, { "by", 0, 0 }, { "na", 0.85f, 0.47f }, { "nb", 0.65f, 0.49f }, { "z", 0, 0 }, { "n1", 0.63f, 0.67f }, { "n2", 0.84f, 0.62f }, { "nc", 0, 0 }, { "ho", 0.5f, 0.82f }, { "sh", 0.22f, 0.46f } };
	static const TouchPlace wiic[TOUCH_BUTTONS] = { { "l", 0.14f, 0.475f }, { "l2", 0.38f, 0.475f }, { "r", 0.86f, 0.475f }, { "r2", 0.62f, 0.475f }, { "dp", 0.21f, 0.62f }, { "bt", 0.79f, 0.62f }, { "ls", 0.27f, 0.8f }, { "rs", 0.73f, 0.8f }, { "se", 0.3f, 0.89f }, { "st", 0.7f, 0.89f }, { "bx", 0, 0 }, { "ba", 0, 0 }, { "bb", 0, 0 }, { "by", 0, 0 }, { "na", 0, 0 }, { "nb", 0, 0 }, { "z", 0, 0 }, { "n1", 0, 0 }, { "n2", 0, 0 }, { "nc", 0, 0 }, { "ho", 0.5f, 0.89f }, { "sh", 0, 0 } };
	static const TouchPlace *const wiis[WII_MODES] = { wiil, wiiv, wii, wiic };
	return !portrait ? system->places : system->wii >= 0 ? wiis[system->wii] : system->gl ? n64 : system->twoScreens ? two : system->touch & Bit(TB_LEFT) ? ps1 : one;
}

// ---- El motor, en su propio hilo ----

static constexpr unsigned NEXUS_SAVE_NOW = 0x4E58;

struct Api {
	void (*retro_set_environment)(retro_environment_t);
	void (*retro_set_video_refresh)(retro_video_refresh_t);
	void (*retro_set_audio_sample)(retro_audio_sample_t);
	void (*retro_set_audio_sample_batch)(retro_audio_sample_batch_t);
	void (*retro_set_input_poll)(retro_input_poll_t);
	void (*retro_set_input_state)(retro_input_state_t);
	void (*retro_init)();
	void (*retro_deinit)();
	void (*retro_get_system_av_info)(retro_system_av_info *);
	void (*retro_set_controller_port_device)(unsigned, unsigned);
	void (*retro_reset)();
	void (*retro_run)();
	size_t (*retro_serialize_size)();
	bool (*retro_serialize)(void *, size_t);
	bool (*retro_unserialize)(const void *, size_t);
	bool (*retro_load_game)(const retro_game_info *);
	void (*retro_unload_game)();
	void *(*retro_get_memory_data)(unsigned);
	size_t (*retro_get_memory_size)(unsigned);
	void (*retro_cheat_reset)();  // Estos dos pueden faltar.
	void (*retro_cheat_set)(unsigned, bool, const char *);
	// Lo que solo tiene el motor de Wii, que sigue solo en sus propios hilos.
	void (*nexus_pause)(bool);
	bool (*nexus_save)(const char *);
	bool (*nexus_load)(const char *);
	void (*nexus_wii_mode)(int);
	void (*nexus_wii_scale)(int);
	void (*nexus_wii_input)(uint32_t, const float *);
	void (*nexus_wii_player)(int, uint32_t, const float *);
	void (*nexus_wii_players)(int);
	uint32_t (*nexus_memory)(uint32_t, uint8_t *, uint32_t);
	uint64_t (*nexus_frames)();
	void *(*nexus_disc_open)(const char *);
	size_t (*nexus_disc_read)(void *, uint64_t, void *, size_t);
	uint64_t (*nexus_disc_size)(void *);
	void (*nexus_disc_close)(void *);
};

static std::string LibraryPath(const char *library) {
#if PPSSPP_PLATFORM(IOS)
	char path[4096];
	uint32_t size = sizeof(path);
	if (_NSGetExecutablePath(path, &size) != 0) {
		return "";
	}
	return Path(path).NavigateUp().ToString() + "/Frameworks/" + library + ".dylib";
#else
	const char *folder = getenv("NEXUS_CORES");
	return std::string(folder ? folder : ".") + "/" + library + ".so";
#endif
}

// Una vez cargado, se queda. Devuelve el error, o vacío si fue bien.
static std::string LoadLibrary(const char *library, const Api **out) {
	static std::map<std::string, Api> loaded;  // Solo en el hilo del motor, y solo hay uno a la vez.
	auto found = loaded.find(library);
	if (found == loaded.end()) {
		void *handle = dlopen(LibraryPath(library).c_str(), RTLD_NOW | RTLD_LOCAL);
		if (!handle) {
			const char *reason = dlerror();
			ERROR_LOG(Log::System, "Motor: %s", reason ? reason : "?");
			return std::string("No se pudo abrir el motor de esta consola. Prueba a firmar e instalar la app otra vez.\n") + (reason ? std::string(reason).substr(0, 300) : "");
		}
		Api api{};
#define GET(name) if (!(api.name = (decltype(api.name))dlsym(handle, #name))) { return "Al motor le falta " #name "."; }
		GET(retro_set_environment) GET(retro_set_video_refresh) GET(retro_set_audio_sample) GET(retro_set_audio_sample_batch)
		GET(retro_set_input_poll) GET(retro_set_input_state) GET(retro_init) GET(retro_deinit) GET(retro_get_system_av_info)
		GET(retro_set_controller_port_device) GET(retro_reset) GET(retro_run) GET(retro_serialize_size) GET(retro_serialize)
		GET(retro_unserialize) GET(retro_load_game) GET(retro_unload_game) GET(retro_get_memory_data) GET(retro_get_memory_size)
#undef GET
		api.retro_cheat_reset = (decltype(api.retro_cheat_reset))dlsym(handle, "retro_cheat_reset");
		api.retro_cheat_set = (decltype(api.retro_cheat_set))dlsym(handle, "retro_cheat_set");
		api.nexus_pause = (decltype(api.nexus_pause))dlsym(handle, "nexus_pause");
		api.nexus_save = (decltype(api.nexus_save))dlsym(handle, "nexus_save");
		api.nexus_load = (decltype(api.nexus_load))dlsym(handle, "nexus_load");
		api.nexus_wii_mode = (decltype(api.nexus_wii_mode))dlsym(handle, "nexus_wii_mode");
		api.nexus_wii_scale = (decltype(api.nexus_wii_scale))dlsym(handle, "nexus_wii_scale");
		api.nexus_wii_input = (decltype(api.nexus_wii_input))dlsym(handle, "nexus_wii_input");
		api.nexus_wii_player = (decltype(api.nexus_wii_player))dlsym(handle, "nexus_wii_player");
		api.nexus_wii_players = (decltype(api.nexus_wii_players))dlsym(handle, "nexus_wii_players");
		api.nexus_memory = (decltype(api.nexus_memory))dlsym(handle, "nexus_memory");
		api.nexus_frames = (decltype(api.nexus_frames))dlsym(handle, "nexus_frames");
		api.nexus_disc_open = (decltype(api.nexus_disc_open))dlsym(handle, "nexus_disc_open");
		api.nexus_disc_read = (decltype(api.nexus_disc_read))dlsym(handle, "nexus_disc_read");
		api.nexus_disc_size = (decltype(api.nexus_disc_size))dlsym(handle, "nexus_disc_size");
		api.nexus_disc_close = (decltype(api.nexus_disc_close))dlsym(handle, "nexus_disc_close");
		found = loaded.emplace(library, api).first;
	}
	*out = &found->second;
	return "";
}

enum class Order { NONE, SAVE, LOAD, RESET, DISC, CHEATS, WII };

Path PointPhoto(const Path &point) { return point.WithExtraExtension(".png"); }
static Path PointLogros(const Path &point) { return point.WithExtraExtension(".logros"); }

// Solo puede haber uno: los motores guardan su estado en variables globales.
static std::atomic<bool> g_asleep{ false }, g_busy{ false };  // De CoreSleep.

class Core {
public:
	explicit Core(const CoreSettings &settings) : settings_(settings), cheats_(settings.cheats) {}
	~Core() { Stop(); }

	void Start() {
		pthread_attr_t attr;
		pthread_attr_init(&attr);
		pthread_attr_setstacksize(&attr, 8 * 1024 * 1024);  // En iOS los hilos traen solo medio mega.
		started_ = pthread_create(&thread_, &attr, [](void *self) -> void * {
			SetCurrentThreadName("NexusCore");
			g_busy = true;
			((Core *)self)->Run();
			g_busy = false;
			return nullptr;
		}, this) == 0;
		pthread_attr_destroy(&attr);
		if (!started_) {
			SetError("No se pudo arrancar el motor de PS1.");
		}
	}

	void Stop() {
		quit_ = true;
		if (started_) {
			pthread_join(thread_, nullptr);
			started_ = false;
		}
	}

	// number: el disco, o el punto.
	void NewCheats(const std::vector<std::string> &cheats) {
		{
			std::lock_guard<std::mutex> guard(lock_);
			newCheats_ = cheats;
		}
		Give(Order::CHEATS);
	}

	void Give(Order order, int number = 0) {
		orderNumber_ = number;
		order_ = order;
	}

	std::string Error() {
		std::lock_guard<std::mutex> guard(lock_);
		return error_;
	}
	std::string TakeNotice() {
		std::lock_guard<std::mutex> guard(lock_);
		return std::move(notice_);
	}
	// Devuelve true si hay una imagen nueva.
	bool TakeFrame(std::vector<uint32_t> *pixels, int *width, int *height) {
		std::lock_guard<std::mutex> guard(lock_);
		if (!frameNew_) {
			return false;
		}
		frameNew_ = false;
		pixels->swap(frame_);
		*width = frameWidth_;
		*height = frameHeight_;
		return true;
	}

	std::atomic<uint32_t> buttons{};       // Un bit por RETRO_DEVICE_ID_JOYPAD_*
	std::atomic<int16_t> sticks[2][2]{};
	std::atomic<uint32_t> pointer{};       // La pantalla táctil de DS: y, x. 0 si no se toca.
	std::atomic<bool> paused{};
	std::atomic<float> aspect{};           // Si el juego lo dice. 0: el de la consola.
	// Los demás jugadores, del 1 al 3.
	std::atomic<uint32_t> moreButtons[EXTRA_PADS]{};
	std::atomic<int16_t> moreSticks[EXTRA_PADS][2][2]{};
	std::atomic<int> players{ 1 };
	void WiiPlayer(int player, uint32_t pressed, const float *axes) {
		if (const auto input = wiiPlayer_.load()) {
			input(player, pressed, axes);
		}
	}
	void WiiInput(uint32_t pressed, const float *axes) {
		if (const auto input = wiiInput_.load()) {
			input(pressed, axes);
		}
	}
	std::atomic<double> lastSeen{};        // La última vez que se dibujó. Si la app está detrás, el juego espera.
	std::atomic<int> fps{};
	std::atomic<int> frames{};

private:
	static Core *self_;

	void SetError(const std::string &error) {
		std::lock_guard<std::mutex> guard(lock_);
		error_ = error;
	}
	void Notice(const std::string &notice) {
		std::lock_guard<std::mutex> guard(lock_);
		notice_ = notice;
	}

	static void LogLine(enum retro_log_level level, const char *format, ...) {
		char line[1024];
		va_list args;
		va_start(args, format);
		vsnprintf(line, sizeof(line), format, args);
		va_end(args);
		ReportLog(line);
#if !PPSSPP_PLATFORM(IOS)
		if (getenv("NEXUS_TEST")) {
			printf("Motor: %s", line);
		}
#endif
		if (level >= RETRO_LOG_ERROR) {
			ERROR_LOG(Log::System, "Motor: %s", line);
		} else {
			INFO_LOG(Log::System, "Motor: %s", line);
		}
	}

	bool Option(retro_variable *variable) {
		variable->value = nullptr;
		if (startsWith(variable->key, "nexus_wii_")) {
			const std::string key = variable->key + strlen("nexus_wii_");
			option_ = key == "mode" ? std::to_string(settings_.system->wii) : key == "scale" ? std::to_string(settings_.scale) : key == "players" ? std::to_string(players.load()) : key == "sys" ? WiiData() : key == "language" ? std::to_string(WiiLanguage(settings_.language)) : "";
#if !PPSSPP_PLATFORM(IOS)
			if (key == "video") {
				option_ = "Vulkan";
			} else if (key == "shaders") {
				option_ = "0";  // Aquí los prepara el procesador, y todos de golpe no caben en la memoria.
			}
#endif
			variable->value = option_.empty() ? nullptr : option_.c_str();
			return !option_.empty();
		}
		if (!strcmp(variable->key, "melonds_language")) {
			variable->value = DSLanguage(settings_.language);
			return true;
		}
		if (!strcmp(variable->key, "melonds_use_fw_settings")) {
			variable->value = "disabled";  // Si no, manda el idioma guardado en la consola y no el elegido.
			return true;
		}
		if (!strcmp(variable->key, "pcsx_rearmed_neon_enhancement_enable")) {
			variable->value = settings_.hires ? "enabled" : "disabled";
			return true;
		}
		if (!strcmp(variable->key, "mupen64plus-43screensize")) {
			variable->value = settings_.hires ? "960x720" : "640x480";
			return true;
		}
		if (soft_ && !strcmp(variable->key, "mupen64plus-rdp-plugin")) {
			variable->value = "angrylion";
			return true;
		}
		if (soft_ && !strcmp(variable->key, "mupen64plus-rsp-plugin")) {
			variable->value = "cxd4";
			return true;
		}
		for (const auto &[key, value] : settings_.system->options) {
			if (!strcmp(variable->key, key)) {
				variable->value = value;
				return true;
			}
		}
		// El resto, como venga de serie. El de Nintendo 64 no se acuerda él solo de sus valores.
		const auto found = defaults_.find(variable->key);
		if (found != defaults_.end()) {
			variable->value = found->second.c_str();
			return true;
		}
		return false;
	}

	// La carpeta Sys de Dolphin.
	static std::string WiiData() {
#if PPSSPP_PLATFORM(IOS)
		return Path(LibraryPath("")).NavigateUp().NavigateUp().ToString() + "/Sys";
#else
		const char *folder = getenv("NEXUS_WII_SYS");
		return folder ? folder : "";
#endif
	}

	void Defaults(const retro_core_options_v2 *options) {
		for (const retro_core_option_v2_definition *one = options ? options->definitions : nullptr; one && one->key; one++) {
			if (one->default_value) {
				defaults_[one->key] = one->default_value;
			}
		}
	}

	static bool OnRumble(unsigned port, enum retro_rumble_effect effect, uint16_t strength) {
		if (port == (PadShared() ? 1u : 0u)) {  // El primer mando puede ser del jugador 2.
			self_->motors_[effect == RETRO_RUMBLE_STRONG ? 0 : 1] = strength / 65535.0f;
			Rumble(std::max(self_->motors_[0], self_->motors_[1] * 0.6f));
		}
		return true;
	}

	static bool Environment(unsigned command, void *data) {
		switch (command) {
		case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
			((retro_log_callback *)data)->log = &LogLine;
			return true;
		case RETRO_ENVIRONMENT_GET_CAN_DUPE:
			*(bool *)data = true;
			return true;
		case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
			*(const char **)data = self_->settings_.biosDir.c_str();
			return true;
		case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
			*(const char **)data = self_->saveDir_.c_str();
			return true;
		case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
			self_->format_ = *(const retro_pixel_format *)data;
			return self_->format_ <= RETRO_PIXEL_FORMAT_RGB565;
		case RETRO_ENVIRONMENT_GET_VARIABLE:
			return self_->Option((retro_variable *)data);
		case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
			*(bool *)data = false;
			return true;
		case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
			return true;
		case RETRO_ENVIRONMENT_GET_DISK_CONTROL_INTERFACE_VERSION:
			*(unsigned *)data = 0;
			return true;
		case RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE:
			self_->disk_ = *(const retro_disk_control_callback *)data;
			return true;
		case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
			self_->rate_ = ((const retro_system_av_info *)data)->timing.fps;
			self_->soundRate_ = ((const retro_system_av_info *)data)->timing.sample_rate;
			return true;
		case RETRO_ENVIRONMENT_SET_MEMORY_MAPS:
			LogrosMap((const retro_memory_map *)data);
			return true;
		case RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE:
			((retro_rumble_interface *)data)->set_rumble_state = &OnRumble;
			return true;
		case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
			if (!self_->settings_.system->gl) {
				return false;
			}
			*(unsigned *)data = 2;
			return true;
		case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2:
			if (self_->settings_.system->gl) {
				self_->Defaults((const retro_core_options_v2 *)data);
			}
			return self_->settings_.system->gl;
		case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL:
			if (self_->settings_.system->gl) {
				self_->Defaults(((const retro_core_options_v2_intl *)data)->us);
			}
			return self_->settings_.system->gl;
		case RETRO_ENVIRONMENT_SET_HW_RENDER: {
			retro_hw_render_callback *hw = (retro_hw_render_callback *)data;
			if (!self_->settings_.system->gl || self_->soft_ || hw->context_type != RETRO_HW_CONTEXT_OPENGLES3) {
				return false;
			}
			hw->get_current_framebuffer = [] { return self_->gl_.Framebuffer(); };
			hw->get_proc_address = [](const char *name) { return (retro_proc_address_t)OffscreenGL::Proc(name); };
			self_->hw_ = *hw;
			return true;
		}
		case RETRO_ENVIRONMENT_SET_GEOMETRY:
			if (self_->settings_.system->wii >= 0) {
				self_->aspect = ((const retro_game_geometry *)data)->aspect_ratio;  // Algunos juegos de Wii son 4:3.
			}
			return true;
		default:
			return false;
		}
	}

	static void Video(const void *data, unsigned width, unsigned height, size_t pitch) {
		if (!data || !width || !height) {
			return;  // Igual que la anterior.
		}
		auto &out = self_->drawing_;
		self_->drawn_++;
		const bool ready = self_->settings_.system->wii >= 0;  // Ya viene como hace falta.
		const bool drawn = data == RETRO_HW_FRAME_BUFFER_VALID || ready;
		if (ready) {
			out.resize((size_t)width * height);
			memcpy(out.data(), data, out.size() * 4);
		} else if (drawn) {
			if (!self_->gl_.Read((int)width, (int)height, &out)) {
				return;
			}
		} else {
			out.resize((size_t)width * height);
		}
		for (unsigned y = 0; y < height && !drawn; y++) {
			const uint8_t *line = (const uint8_t *)data + y * pitch;
			uint32_t *dest = out.data() + (size_t)y * width;
			if (self_->format_ == RETRO_PIXEL_FORMAT_XRGB8888) {
				const uint32_t *source = (const uint32_t *)line;
				for (unsigned x = 0; x < width; x++) {
					const uint32_t c = source[x];
					dest[x] = 0xFF000000 | (c & 0xFF00) | ((c >> 16) & 0xFF) | ((c & 0xFF) << 16);
				}
			} else {
				const uint16_t *source = (const uint16_t *)line;
				const bool five = self_->format_ == RETRO_PIXEL_FORMAT_0RGB1555;
				for (unsigned x = 0; x < width; x++) {
					const uint32_t c = source[x];
					const uint32_t r = five ? (c >> 10) & 31 : c >> 11, g = five ? ((c >> 5) & 31) << 1 : (c >> 5) & 63, b = c & 31;
					dest[x] = 0xFF000000 | (b * 255 / 31) << 16 | (g * 255 / (five ? 62 : 63)) << 8 | (r * 255 / 31);
				}
			}
		}
		std::lock_guard<std::mutex> guard(self_->lock_);
		self_->frame_.swap(out);
		self_->frameWidth_ = (int)width;
		self_->frameHeight_ = (int)height;
		self_->frameNew_ = true;
	}

	static void AudioOne(int16_t left, int16_t right) {
		const int16_t pair[2] = { left, right };
		Audio(pair, 1);
	}

	// Cada consola suena a su velocidad, y PPSSPP espera 44100.
	static size_t Audio(const int16_t *data, size_t count) {
		Core &core = *self_;
		const double step = core.soundRate_ > 1000.0 ? core.soundRate_ / 44100.0 : 1.0;
		for (size_t i = 0; i < count; i++) {
			const int32_t now[2] = { data[i * 2], data[i * 2 + 1] };
			while (core.soundPos_ < 1.0) {
				for (int side = 0; side < 2; side++) {
					const int32_t value = core.soundLast_[side] + (int32_t)((now[side] - core.soundLast_[side]) * core.soundPos_);
					core.sound_[core.soundCount_ * 2 + side] = value;
					core.peak_ = std::max(core.peak_, std::abs(value));
				}
				if (++core.soundCount_ == SOUND_BLOCK) {
					core.PushSound();
				}
				core.soundPos_ += step;
			}
			core.soundPos_ -= 1.0;
			core.soundLast_[0] = now[0];
			core.soundLast_[1] = now[1];
		}
		return count;
	}

	void PushSound() {
		if (soundCount_) {
			System_AudioPushSamples(sound_, soundCount_, settings_.volume);
			soundCount_ = 0;
		}
	}

	static void Poll() {}

	static int16_t Input(unsigned port, unsigned device, unsigned index, unsigned id) {
		if (port != 0) {
			if ((int)port >= self_->players || port > EXTRA_PADS) {
				return 0;
			}
			if ((device & RETRO_DEVICE_MASK) == RETRO_DEVICE_JOYPAD) {
				const uint32_t buttons = self_->moreButtons[port - 1];
				return id == RETRO_DEVICE_ID_JOYPAD_MASK ? (int16_t)buttons : (int16_t)((buttons >> id) & 1);
			}
			return (device & RETRO_DEVICE_MASK) == RETRO_DEVICE_ANALOG && index < 2 && id < 2 ? self_->moreSticks[port - 1][index][id].load() : (int16_t)0;
		}
		if ((device & RETRO_DEVICE_MASK) == RETRO_DEVICE_JOYPAD) {
			const uint32_t buttons = self_->buttons;
			return id == RETRO_DEVICE_ID_JOYPAD_MASK ? (int16_t)buttons : (int16_t)((buttons >> id) & 1);
		}
		if ((device & RETRO_DEVICE_MASK) == RETRO_DEVICE_ANALOG && index < 2 && id < 2) {
			return self_->sticks[index][id];
		}
		if ((device & RETRO_DEVICE_MASK) == RETRO_DEVICE_POINTER && index == 0) {
			const uint32_t point = self_->pointer;
			return id == RETRO_DEVICE_ID_POINTER_PRESSED ? point != 0 : id == RETRO_DEVICE_ID_POINTER_X ? (int16_t)(point & 0xFFFF) : id == RETRO_DEVICE_ID_POINTER_Y ? (int16_t)(point >> 16) : 0;
		}
		return 0;
	}

	bool WriteFile(const Path &path, const void *data, size_t size) {
		// Primero en otro archivo, para no perder la partida si se corta a medias.
		const Path temp = path.WithExtraExtension(".tmp");
		return File::WriteDataToFile(false, data, size, temp) && File::Rename(temp, path);
	}

	void SaveCard() {
		if (!strcmp(settings_.system->name, "snes")) {
			// bsnes guarda él en saveDir_, pero solo al cerrar. Con motores.sh también cuando se le pide así.
			api_->retro_get_memory_size(NEXUS_SAVE_NOW);
			return;
		}
		const void *card = api_->retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
		const size_t size = api_->retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
		if (!card || !size || (card_.size() == size && !memcmp(card_.data(), card, size))) {
			return;
		}
		if (WriteFile(settings_.memoryCard, card, size)) {
			card_.assign((const char *)card, size);
		} else {
			Notice("No se pudo guardar la partida. Mira si te queda espacio.");
		}
	}

	bool SaveState() {
		// Primero aparte: los de antes solo se mueven si este se ha escrito bien.
		const Path fresh = settings_.points[0].WithExtraExtension(".nuevo");
		if (api_->nexus_save) {
			if (!api_->nexus_save(fresh.c_str())) {
				return false;
			}
		} else {
			std::vector<uint8_t> state(api_->retro_serialize_size());
			if (state.empty() || !api_->retro_serialize(state.data(), state.size()) || !WriteFile(fresh, state.data(), state.size())) {
				return false;
			}
		}
		for (int i = POINTS - 1; i > 0; i--) {
			if (File::Exists(settings_.points[i - 1])) {
				File::Delete(settings_.points[i], true);
				File::Rename(settings_.points[i - 1], settings_.points[i]);
				File::Delete(PointPhoto(settings_.points[i]), true);
				if (File::Exists(PointPhoto(settings_.points[i - 1]))) {
					File::Rename(PointPhoto(settings_.points[i - 1]), PointPhoto(settings_.points[i]));
				}
				File::Delete(PointLogros(settings_.points[i]), true);
				if (File::Exists(PointLogros(settings_.points[i - 1]))) {
					File::Rename(PointLogros(settings_.points[i - 1]), PointLogros(settings_.points[i]));
				}
			}
		}
		if (!File::Rename(fresh, settings_.points[0])) {
			return false;
		}
		LogrosSave(PointLogros(settings_.points[0]));
		// La foto, de lo último que se dibujó, a la mitad si es grande.
		std::vector<uint32_t> photo;
		int width, height;
		{
			std::lock_guard<std::mutex> guard(lock_);
			const std::vector<uint32_t> &from = frame_.size() == (size_t)frameWidth_ * frameHeight_ && !frame_.empty() ? frame_ : drawing_;
			if (from.size() < (size_t)frameWidth_ * frameHeight_ || !frameWidth_) {
				return true;
			}
			const int step = frameWidth_ > 400 ? 2 : 1;
			width = frameWidth_ / step;
			height = frameHeight_ / step;
			photo.resize((size_t)width * height);
			for (int y = 0; y < height; y++) {
				for (int x = 0; x < width; x++) {
					photo[(size_t)y * width + x] = from[(size_t)y * step * frameWidth_ + x * step];
				}
			}
		}
		pngSave(PointPhoto(settings_.points[0]), photo.data(), width, height, 4);
		return true;
	}

	bool LoadState(int point) {
		std::string state;
		if (point >= 0 && point < POINTS && api_->nexus_load) {
			if (!api_->nexus_load(settings_.points[point].c_str())) {
				return false;
			}
		} else if (point < 0 || point >= POINTS || !File::ReadBinaryFileToString(settings_.points[point], &state) || !api_->retro_unserialize(state.data(), state.size())) {
			return false;
		}
		LogrosLoad(PointLogros(settings_.points[point]));
		File::FileInfo info;
		if (File::GetFileInfo(settings_.points[point], &info)) {
			PointLoaded(settings_.pointKey + "\t" + std::to_string(info.mtime));
		}
		return true;
	}

	void SetCheats() {
		if (cheats_.empty() || !api_->retro_cheat_set) {
			return;
		}
		if (api_->retro_cheat_reset) {
			api_->retro_cheat_reset();
		}
		for (int i = 0; i < (int)cheats_.size(); i++) {
			api_->retro_cheat_set(i, true, cheats_[i].c_str());
		}
	}

	void Obey(Order order) {
		switch (order) {
		case Order::SAVE:
			Notice(SaveState() ? "Punto guardado" : "No se pudo guardar");
			break;
		case Order::LOAD:
			Notice(LoadState(orderNumber_) ? "Punto cargado" : "Ese punto no se puede cargar");
			break;
		case Order::CHEATS: {
			const bool had = !cheats_.empty();
			{
				std::lock_guard<std::mutex> guard(lock_);
				cheats_ = newCheats_;
			}
			if (had && cheats_.empty() && api_->retro_cheat_reset) {
				api_->retro_cheat_reset();
			}
			SetCheats();
			break;
		}
		case Order::WII:
			if (api_->nexus_wii_mode) {
				api_->nexus_wii_mode(orderNumber_ & 15);
				api_->nexus_wii_scale(orderNumber_ >> 4);
			}
			if (api_->nexus_wii_players) {
				api_->nexus_wii_players(players);
			}
			break;
		case Order::RESET:
			api_->retro_reset();
			LogrosReset();
			SetCheats();
			break;
		case Order::DISC: {
			const int disc = orderNumber_;
			if (disk_.set_eject_state && disc >= 0 && disc < (int)settings_.discs.size()) {
				retro_game_info info{};
				const std::string path = settings_.discs[disc].ToString();
				info.path = path.c_str();
				disk_.set_eject_state(true);
				const bool ok = disk_.replace_image_index(0, &info) && disk_.set_image_index(0);
				disk_.set_eject_state(false);
				Notice(ok ? "Disco " + std::to_string(disc + 1) + " puesto" : "No se pudo cambiar el disco");
			}
			break;
		}
		default:
			break;
		}
	}

	// Hay motores en los que los demás mandos no están enchufados hasta que se piden.
	void ConnectPlayers() {
		const bool ps1 = !strcmp(settings_.system->name, "ps1");
		for (int port = connected_; port < players; port++) {
			if (ps1) {
				api_->retro_set_controller_port_device(port, RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_ANALOG, 1));
			} else if (!strcmp(settings_.system->name, "n64") || !strcmp(settings_.system->name, "snes")) {
				api_->retro_set_controller_port_device(port, RETRO_DEVICE_JOYPAD);
			}
		}
		connected_ = std::max(connected_, players.load());
	}

	void Run() {
		self_ = this;
		saveDir_ = settings_.memoryCard.NavigateUp().ToString();
		File::CreateFullPath(settings_.memoryCard.NavigateUp());
		const std::string problem = LoadLibrary(settings_.system->library, &api_);
		if (!problem.empty()) {
			SetError(problem);
			return;
		}
		// Sin OpenGL también se puede, dibujando con el procesador, aunque va más lento.
		soft_ = settings_.system->gl && !gl_.Start();
		api_->retro_set_environment(&Environment);
		api_->retro_set_video_refresh(&Video);
		api_->retro_set_audio_sample(&AudioOne);
		api_->retro_set_audio_sample_batch(&Audio);
		api_->retro_set_input_poll(&Poll);
		api_->retro_set_input_state(&Input);
		api_->retro_init();

		const std::string path = settings_.game.ToString();
		retro_game_info info{};
		info.path = path.c_str();
		std::string rom;
		const bool ps1 = !strcmp(settings_.system->name, "ps1"), wii = settings_.system->wii >= 0;
		if (!ps1 && !wii) {
			// Los discos se leen poco a poco. Los cartuchos, de una vez.
			File::ReadBinaryFileToString(settings_.game, &rom);
			for (const Path &file : settings_.patches) {
				std::string patch;
				const std::string error = File::ReadBinaryFileToString(file, &patch) ? ApplyPatch(patch, &rom) : "No se puede leer.";
				if (!error.empty()) {
					Notice(file.GetFilename() + ": " + error);
				}
			}
			info.data = rom.data();
			info.size = rom.size();
		}
		if (wii) {
			// De fábrica, Dolphin enchufa un mando de GameCube que aquí no lleva nadie, y el juego lo cuenta como un jugador más.
			const Path config = Path(saveDir_) / "Dolphin" / "Config";
			File::CreateFullPath(config);
			File::WriteStringToFile(true, "[Core]\nSIDevice0 = 0\nSIDevice1 = 0\nSIDevice2 = 0\nSIDevice3 = 0\n", config / "Dolphin.ini");
		}
		if (!api_->retro_load_game(&info)) {
			SetError(ps1 ? "Este disco no se puede abrir. Si es un .cue, su .bin tiene que estar también en la biblioteca." : "Este juego no se puede abrir. Puede que el archivo esté incompleto.");
			api_->retro_deinit();
			return;
		}
		if (ps1) {
			api_->retro_set_controller_port_device(0, RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_ANALOG, 1));  // DualShock
		}
		ConnectPlayers();
		wiiInput_ = api_->nexus_wii_input;
		wiiPlayer_ = api_->nexus_wii_player;
		LogrosStart(settings_.system->name, settings_.game, info.data, info.size, { api_->retro_get_memory_data, api_->retro_get_memory_size, api_->nexus_memory, api_->nexus_frames, api_->nexus_disc_open, api_->nexus_disc_read, api_->nexus_disc_size, api_->nexus_disc_close });
		std::string saved;
		void *card = api_->retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
		const size_t cardSize = api_->retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
		if (card && cardSize) {
			// El motor de GBA pide el tamaño más grande hasta que sabe cuál usa el juego.
			if (File::ReadBinaryFileToString(settings_.memoryCard, &saved)) {
				memcpy(card, saved.data(), std::min(saved.size(), cardSize));
			}
			card_.assign((const char *)card, cardSize);
		}
		retro_system_av_info av{};
		api_->retro_get_system_av_info(&av);
		if (hw_.context_reset) {
			rom = std::string();  // El motor ya tiene su copia.
			if (!gl_.Frame((int)std::max(av.geometry.max_width, 960u), (int)std::max(av.geometry.max_height, 720u))) {
				SetError("El iPhone no ha podido preparar la imagen de esta consola.");
				LogrosStop();
				api_->retro_unload_game();
				api_->retro_deinit();
				gl_.Stop();
				return;
			}
			hw_.context_reset();
		}
		rate_ = av.timing.fps;
		soundRate_ = av.timing.sample_rate;
		System_AudioPushSamples(nullptr, 0, 0.0f);

		bool resume = settings_.point >= 0 && File::Exists(settings_.points[std::min(settings_.point, POINTS - 1)]);
		double next = time_now_d(), second = next;
		int count = 0, total = 0;
		bool waiting = false;
		while (!quit_) {
			const Order order = order_.exchange(Order::NONE);
			if (order != Order::NONE) {
				Obey(order);
			}
			if (paused || g_asleep || time_now_d() - lastSeen > 0.5) {
				if (!waiting) {
					waiting = true;
					Rumble(0.0f);
					gl_.Finish();
					if (api_->nexus_pause) {
						api_->nexus_pause(true);
					}
					g_busy = false;
					SaveCard();  // Por si iOS cierra la app mientras está detrás.
				}
				std::this_thread::sleep_for(std::chrono::milliseconds(8));
				next = second = time_now_d();
				count = 0;
				continue;
			}
			g_busy = true;
			if (g_asleep) {
				g_busy = false;
				continue;
			}
			if (waiting && api_->nexus_pause) {
				api_->nexus_pause(false);
			}
			if (waiting || total == 0) {
				// Una reserva de unos 40 ms, para que el sonido no se corte mientras se llena sola.
				static const int32_t silence[SOUND_BLOCK * 2]{};
				for (int i = 0; i < 4; i++) {
					System_AudioPushSamples(silence, 440, 1.0f);
				}
			}
			waiting = false;
			if (connected_ < players) {
				ConnectPlayers();
			}
			api_->retro_run();
			PushSound();
			LogrosFrame();
			frames = ++total;
			if (resume && total == 2) {
				resume = false;  // El motor necesita haber arrancado antes de cargar.
				if (!LoadState(settings_.point)) {
					Notice("Ese punto no se puede cargar. Empiezas desde el principio.");
				}
			}
			if (total == 3) {
				SetCheats();
			}
			if (total % 300 == 0) {
				ReportTick();
				SaveCard();
			}
			double now = time_now_d();
			count++;
			if (now - second >= 1.0) {
				fps = (int)std::lround((settings_.system->wii >= 0 ? drawn_.load() : count) / (now - second));
				drawn_ = 0;
				count = 0;
				second = now;
			}
			next += 1.0 / (rate_ > 10.0 ? rate_ : 60.0);
			if (next < now - 0.1) {
				next = now;  // Va con retraso: no intentar recuperarlo todo de golpe.
			}
			while (now < next && !quit_) {
				std::this_thread::sleep_for(std::chrono::microseconds((int64_t)(std::min(next - now, 0.02) * 1000000.0)));
				now = time_now_d();
			}
		}
		if (settings_.resume && total > 120) {
			SaveState();
		}
		LogrosStop();
		SaveCard();
		LogLine(RETRO_LOG_INFO, "fin, %d fotogramas, sonido hasta %d\n", total, peak_);
		wiiInput_ = nullptr;
		wiiPlayer_ = nullptr;
		Rumble(0.0f);
		if (hw_.context_destroy) {
			hw_.context_destroy();
		}
		api_->retro_unload_game();
		api_->retro_deinit();
		gl_.Stop();
		System_AudioPushSamples(nullptr, 0, 0.0f);
	}

	const CoreSettings settings_;
	std::vector<std::string> cheats_;  // Solo en el hilo del motor.
	std::string saveDir_;
	pthread_t thread_{};
	bool started_ = false;
	std::atomic<bool> quit_{};
	std::atomic<Order> order_{ Order::NONE };
	std::atomic<int> orderNumber_{};

	// Solo en el hilo del motor.
	std::vector<uint32_t> drawing_;
	OffscreenGL gl_;
	std::atomic<int> drawn_{};
	std::atomic<void (*)(uint32_t, const float *)> wiiInput_{};
	std::atomic<void (*)(int, uint32_t, const float *)> wiiPlayer_{};
	int connected_ = 1;
	std::string option_;
	retro_hw_render_callback hw_{};
	bool soft_ = false;
	std::map<std::string, std::string> defaults_;
	std::string card_;
	retro_disk_control_callback disk_{};
	double rate_ = 60.0;
	int peak_ = 0;
	float motors_[2]{};
	const Api *api_ = nullptr;
	retro_pixel_format format_ = RETRO_PIXEL_FORMAT_0RGB1555;
	static constexpr int SOUND_BLOCK = 512;
	double soundRate_ = 44100.0;
	double soundPos_ = 0.0;
	int32_t soundLast_[2]{};
	int32_t sound_[SOUND_BLOCK * 2]{};
	int soundCount_ = 0;

	std::mutex lock_;  // Protege lo de abajo.
	std::vector<uint32_t> frame_;
	std::vector<std::string> newCheats_;
	int frameWidth_ = 0;
	int frameHeight_ = 0;
	bool frameNew_ = false;
	std::string error_;
	std::string notice_;
};

Core *Core::self_;

// ---- La pantalla ----

// Anchos en partes de la pantalla. Los mismos que TB en assets/nexus/ajustes.js.
static const float g_widths[TB_COUNT] = { 0.105f, 0.105f, 0.105f, 0.105f, 0.15f, 0.16f, 0.12f, 0.12f, 0.08f, 0.08f, 0.055f, 0.055f, 0.055f, 0.055f, 0.076f, 0.064f, 0.105f, 0.058f, 0.064f, 0.060f, 0.080f, 0.105f, 0.046f };
static const float g_ratios[TB_COUNT] = { 0.467f, 0.467f, 0.467f, 0.467f, 1.0f, 1.0f, 1.0f, 1.0f, 0.42f, 0.42f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.467f, 1.0f, 1.0f, 1.0f, 0.42f, 0.467f, 1.0f };

static bool IsFace(int button) { return button >= TB_X && button <= TB_Y; }
static bool IsRound(int button) { return IsFace(button) || button == TB_NA || button == TB_NB || button == TB_ONE || button == TB_TWO || button == TB_C; }

// Una forma que se puede elegir al mover los botones.
class ShapeChoice : public UI::Clickable {
public:
	ShapeChoice(int shape, std::function<int()> chosen, UI::LayoutParams *layoutParams) : Clickable(layoutParams), shape_(shape), chosen_(std::move(chosen)) {}
	void GetContentDimensions(const UIContext &dc, float &w, float &h) const override { w = 44.0f; h = 52.0f; }
	std::string DescribeText() const override { return "Forma"; }
	void Draw(UIContext &dc) override {
		const bool on = chosen_() == shape_;
		if (on || HasFocus()) {
			dc.FillRoundRect(UI::Drawable(colorAlpha(0xFFFFFF, on ? 0.28f : 0.14f)), bounds_, 10.0f);
		}
		const float ratio = ShapeRatio(shape_), side = 31.0f / std::sqrt(ratio);
		DrawArt(dc, shape_, false, Bounds::FromCenterWH(bounds_.centerX(), bounds_.centerY(), side, side * ratio), 0xFFFFFFFF);
	}
private:
	int shape_;
	std::function<int()> chosen_;
};

class CoreScreen : public UIScreen {
public:
	explicit CoreScreen(const CoreSettings &settings) : settings_(settings), core_(settings) {
		SetCorePlaying(true);
		PadWiiGame(settings.system->wii >= 0);
		SetPortraitAllowed(settings.rotate);
		ReportPlaying(std::string(settings.system->name) + ": " + settings.game.GetFilename());
		core_.lastSeen = time_now_d();
		core_.players = settings.players;
		core_.Start();
	}
	~CoreScreen() override {
		core_.Stop();
		ClosePause();
		SetCorePlaying(false);
		PadWiiGame(false);
		PadShare(false);
		SetPortraitAllowed(false);
		ReportPlaying("");
		if (texture_) {
			texture_->Release();
		}
		if (nearest_) {
			nearest_->Release();
		}
	}

	const char *tag() const override { return "NexusCore"; }
	bool isTopLevel() const override { return true; }
	ViewLayoutMode LayoutMode() const override { return ViewLayoutMode::IgnoreInsets; }

	void deviceLost() override {
		if (texture_) {
			texture_->Release();
			texture_ = nullptr;
		}
		if (nearest_) {
			nearest_->Release();
			nearest_ = nullptr;
		}
		UIScreen::deviceLost();
	}

	void resized() override {
		level_ = false;  // Al ponerlo de pie o tumbado, recto vuelve a ser como esté.
		// Al girar el iPhone, los botones cambian de sitio bajo los dedos.
		ReleaseAll();
		dragging_ = false;
		UIScreen::resized();
	}

	void sendMessage(UIMessage message, const char *value) override {
		UIScreen::sendMessage(message, value);
		if (message == UIMessage::REQUEST_GAME_STOP) {
			TriggerFinish(DR_OK);
		} else if (message == UIMessage::LOST_FOCUS || message == UIMessage::APP_RESUMED) {
			ReleaseAll();
		} else if (message == UIMessage::REQUEST_PLAY_SOUND && settings_.volume > 0.0f && value) {
			const bool won = !strcmp(value, "achievement_unlocked");
			g_BackgroundAudio.SFX().Play(won ? UI::UISound::ACHIEVEMENT_UNLOCKED : UI::UISound::LEADERBOARD_SUBMITTED, Volume100ToMultiplier(g_Config.iAchievementVolume));
		}
	}

	void update() override {
		UpdateUIState(menu_ ? UISTATE_PAUSEMENU : UISTATE_INGAME);
		core_.lastSeen = time_now_d();
		if (Wii()) {
			UpdateWii();
		}
		if (!failed_ && !core_.Error().empty()) {
			failed_ = true;
			SetMenu(true);
		}
		UpdateOthers();
		const std::string notice = core_.TakeNotice();
		if (!notice.empty()) {
			notice_ = notice;
			noticeUntil_ = time_now_d() + 2.0;
		}
		UIScreen::update();
	}

	bool key(const KeyInput &key) override {
		const bool down = (bool)(key.flags & KeyInputFlags::DOWN), up = (bool)(key.flags & KeyInputFlags::UP);
		if (key.keyCode == NKCODE_BACK || key.keyCode == NKCODE_ESCAPE || key.keyCode == NKCODE_HOME) {
			if (down && !(key.flags & KeyInputFlags::IS_REPEAT) && editing_) {
				FinishEdit();
			} else if (down && !(key.flags & KeyInputFlags::IS_REPEAT) && !failed_) {
				SetMenu(!menu_);
			}
			return true;
		}
		const uint32_t bit = ButtonOf(key.keyCode);
		if (menu_) {
			if (up) {
				pad_ &= ~bit;
			}
			return UIScreen::key(key);
		}
		if (!bit) {
			return false;
		}
		if (share_ && key.deviceId == DEVICE_ID_PAD_0) {
			return true;  // Es de otro jugador: se lee en SendOthers.
		}
		if (down) {
			pad_ |= bit;
		} else if (up) {
			pad_ &= ~bit;
		}
		Send();
		return true;
	}

	void axis(const AxisInput &axis) override {
		if (menu_) {
			UIScreen::axis(axis);
		}
		if (share_ && axis.deviceId == DEVICE_ID_PAD_0) {
			return;
		}
		const float value = std::clamp(axis.value, -1.0f, 1.0f);
		switch (axis.axisId) {
		case JOYSTICK_AXIS_X: padSticks_[0][0] = value; break;
		case JOYSTICK_AXIS_Y: padSticks_[0][1] = value; break;
		case JOYSTICK_AXIS_Z: padSticks_[1][0] = value; break;
		case JOYSTICK_AXIS_RZ: padSticks_[1][1] = value; break;
		case JOYSTICK_AXIS_LTRIGGER: SetPad(RETRO_DEVICE_ID_JOYPAD_L2, value > 0.35f); break;
		case JOYSTICK_AXIS_RTRIGGER: SetPad(RETRO_DEVICE_ID_JOYPAD_R2, value > 0.35f); break;
		default: return;
		}
		Send();
	}

	bool touch(const TouchInput &touch) override {
		if (editing_) {
			return EditTouch(touch);
		}
		if (menu_) {
			return UIScreen::touch(touch);
		}
		if (touch.flags & (TouchInputFlags::RELEASE_ALL | TouchInputFlags::CANCEL)) {
			ReleaseAll();
			return true;
		}
		if ((touch.flags & TouchInputFlags::HOVER) || touch.id < 0 || touch.id >= MAX_FINGERS) {
			return false;
		}
		Finger &finger = fingers_[touch.id];
		if (touch.flags & TouchInputFlags::DOWN) {
			finger.button = Hit(touch.x, touch.y);
			if (Points() && !OnButton(touch.x, touch.y) && spots_[0].Contains(touch.x, touch.y)) {
				finger.button = POINTER;
			}
			if (settings_.system->twoScreens && !OnButton(touch.x, touch.y) && lower_.w > 0.0f && lower_.Contains(touch.x, touch.y)) {
				finger.button = STYLUS;
			}
			finger.down = true;
			finger.x = touch.x;
			finger.y = touch.y;
			if (finger.button == TB_MENU) {
				SetMenu(true);
				return true;
			}
		}
		if (finger.down && (touch.flags & TouchInputFlags::MOVE)) {
			finger.x = touch.x;
			finger.y = touch.y;
			// El dedo puede pasar de un botón a otro, menos en las palancas.
			if (finger.button != TB_LEFT && finger.button != TB_RIGHT && finger.button != TB_DPAD && finger.button != STYLUS && finger.button != POINTER) {
				const int over = Hit(touch.x, touch.y);
				finger.button = over == TB_MENU || over == TB_LEFT || over == TB_RIGHT ? -1 : over;
			}
		}
		if (touch.flags & TouchInputFlags::UP) {
			finger.down = false;
			finger.button = -1;
		}
		Send();
		return true;
	}

protected:
	void CreateViews() override {
		using namespace UI;
		root_ = new AnchorLayout(new LayoutParams(FILL_PARENT, FILL_PARENT));
		if (editing_) {
			CreateEditViews();
			return;
		}
		if (!menu_) {
			return;
		}
		if (WebPause()) {
			return;
		}
		std::vector<std::pair<std::string, std::function<void()>>> items;
		if (points_) {
			for (int i = 0; i < POINTS; i++) {
				File::FileInfo info;
				if (File::GetFileInfo(settings_.points[i], &info) && info.exists) {
					items.push_back({ (i ? "Punto de " : "El último, de ") + Ago(info.mtime), [this, i] { core_.Give(Order::LOAD, i); SetMenu(false); } });
				}
			}
			if (items.empty()) {
				items.push_back({ "Aún no hay ningún punto", [] {} });
			}
			items.push_back({ "Volver", [this] { points_ = false; RecreateViews(); } });
		} else if (!failed_) {
			items.push_back({ "Seguir jugando", [this] { SetMenu(false); } });
			items.push_back({ "Guardar punto", [this] { core_.Give(Order::SAVE); SetMenu(false); } });
			items.push_back({ "Cargar punto", [this] { points_ = true; RecreateViews(); } });
			for (int i = 0; i < (int)settings_.discs.size(); i++) {
				items.push_back({ "Poner el disco " + std::to_string(i + 1), [this, i] { core_.Give(Order::DISC, i); SetMenu(false); } });
			}
			items.push_back({ "Mover los botones", [this] { StartEdit(false); } });
			items.push_back({ settings_.system->twoScreens ? "Mover las pantallas" : "Mover la pantalla", [this] { StartEdit(true); } });
			items.push_back({ "Reiniciar", [this] { core_.Give(Order::RESET); SetMenu(false); } });
		}
		if (!points_) {
			items.push_back({ "Salir al menú", [this] { TriggerFinish(DR_OK); } });
		}
		// En horizontal, a lo alto no caben todos.
		const int columns = !Portrait() && items.size() > 5 ? 2 : 1;
		LinearLayout *box = root_->Add(new LinearLayout(ORIENT_VERTICAL, new AnchorLayoutParams(columns * 300.0f + 40.0f, WRAP_CONTENT, g_display.dp_xres * 0.5f, g_display.dp_yres * 0.5f, NONE, NONE, Centering::Both)));
		box->SetSpacing(6.0f);
		if (failed_) {
			box->Add(new TextView(core_.Error(), ALIGN_CENTER | FLAG_WRAP_TEXT, true, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT)));
		}
		LinearLayout *sides = box->Add(new LinearLayout(ORIENT_HORIZONTAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT)));
		sides->SetSpacing(6.0f);
		const size_t half = (items.size() + columns - 1) / columns;
		for (int c = 0; c < columns; c++) {
			LinearLayout *list = sides->Add(new LinearLayout(ORIENT_VERTICAL, new LinearLayoutParams(1.0f)));
			list->SetSpacing(6.0f);
			for (size_t i = c * half; i < std::min(items.size(), (c + 1) * half); i++) {
				list->Add(new Choice(items[i].first))->OnClick.Add([func = items[i].second](EventParams &) { func(); });
			}
		}
	}

	void DrawBackground(UIContext &dc) override {
		const Bounds screen = dc.GetBounds();
		screen_ = screen;
		dc.Flush();
		dc.FillRect(UI::Drawable(0xFF000000), screen);
		dc.Flush();
		DrawGame(dc, screen);
		if (editing_) {
			dc.FillRect(UI::Drawable(editScreens_ ? 0x50000000 : 0x90000000), screen);
			dc.Flush();
			if (!editScreens_) {
				DrawTouch(dc);
			} else if (selected_ >= 0 && spots_[selected_].w > 0.0f) {
				const Bounds &b = spots_[selected_];
				for (const Bounds &side : { Bounds(b.x, b.y, b.w, 3.0f), Bounds(b.x, b.y2() - 3.0f, b.w, 3.0f), Bounds(b.x, b.y, 3.0f, b.h), Bounds(b.x2() - 3.0f, b.y, 3.0f, b.h) }) {
					dc.FillRect(UI::Drawable(0xFF6BD98F), side);
				}
				dc.Flush();
			}
			if (bar_ && bar_->GetVisibility() == UI::V_VISIBLE) {
				dc.FillRect(UI::Drawable(0xD0101010), bar_->GetBounds().Expand(8.0f));  // Que se lea con el juego detrás.
				dc.Flush();
			}
			return;
		}
		if (menu_) {
			dc.FillRect(UI::Drawable(0xC0000000), screen);
			dc.Flush();
			return;
		}
		if (PadInUse()) {
			const float top = Portrait() ? SafeTop() : 0.0f;
			DrawPad(dc, Bounds(screen.x, screen.y + top, screen.w, screen.h - top));
		} else {
			DrawTouch(dc);
		}
		const FontStyle &font = dc.GetTheme().uiFont;
		const float top = Portrait() ? SafeTop() : 0.0f;
		DrawHud(dc, Bounds(screen.x, screen.y + top, screen.w, screen.h - top), core_.fps);
		if (time_now_d() < noticeUntil_) {
			dc.DrawTextShadow(font, notice_, screen.centerX(), screen.y2() - 40.0f, 0xFFFFFFFF, ALIGN_CENTER);
		}
		dc.Flush();
	}

private:
	static constexpr int MAX_FINGERS = 10;
	static constexpr int POINTER = 101;  // Este dedo apunta con el mando de Wii.
	static constexpr int STYLUS = 100;  // Este dedo toca la pantalla de abajo de la DS.
	struct Finger {
		bool down = false;
		int button = -1;
		float x = 0.0f, y = 0.0f;
	};

	static uint32_t ButtonOf(InputKeyCode code) {
		switch (code) {
		case NKCODE_BUTTON_2: return Bit(RETRO_DEVICE_ID_JOYPAD_B);  // Cruz
		case NKCODE_BUTTON_3: return Bit(RETRO_DEVICE_ID_JOYPAD_A);  // Círculo
		case NKCODE_BUTTON_4: return Bit(RETRO_DEVICE_ID_JOYPAD_Y);  // Cuadrado
		case NKCODE_BUTTON_1: return Bit(RETRO_DEVICE_ID_JOYPAD_X);  // Triángulo
		case NKCODE_BUTTON_L1: return Bit(RETRO_DEVICE_ID_JOYPAD_L);
		case NKCODE_BUTTON_R1: return Bit(RETRO_DEVICE_ID_JOYPAD_R);
		case NKCODE_BUTTON_L2: return Bit(RETRO_DEVICE_ID_JOYPAD_L2);
		case NKCODE_BUTTON_R2: return Bit(RETRO_DEVICE_ID_JOYPAD_R2);
		case NKCODE_BUTTON_THUMBL: return Bit(RETRO_DEVICE_ID_JOYPAD_L3);
		case NKCODE_BUTTON_THUMBR: return Bit(RETRO_DEVICE_ID_JOYPAD_R3);
		case NKCODE_BUTTON_SELECT: return Bit(RETRO_DEVICE_ID_JOYPAD_SELECT);
		case NKCODE_BUTTON_START: return Bit(RETRO_DEVICE_ID_JOYPAD_START);
		case NKCODE_DPAD_UP: return Bit(RETRO_DEVICE_ID_JOYPAD_UP);
		case NKCODE_DPAD_DOWN: return Bit(RETRO_DEVICE_ID_JOYPAD_DOWN);
		case NKCODE_DPAD_LEFT: return Bit(RETRO_DEVICE_ID_JOYPAD_LEFT);
		case NKCODE_DPAD_RIGHT: return Bit(RETRO_DEVICE_ID_JOYPAD_RIGHT);
		// Un teclado.
		case NKCODE_X: return Bit(RETRO_DEVICE_ID_JOYPAD_B);
		case NKCODE_C: return Bit(RETRO_DEVICE_ID_JOYPAD_A);
		case NKCODE_Z: return Bit(RETRO_DEVICE_ID_JOYPAD_Y);
		case NKCODE_S: return Bit(RETRO_DEVICE_ID_JOYPAD_X);
		case NKCODE_ENTER: return Bit(RETRO_DEVICE_ID_JOYPAD_START);
		case NKCODE_SPACE: return Bit(RETRO_DEVICE_ID_JOYPAD_SELECT);
		default: return 0;
		}
	}

	void SetPad(int id, bool down) {
		if (down) {
			pad_ |= Bit(id);
		} else {
			pad_ &= ~Bit(id);
		}
	}

	void SetMenu(bool open) {
		menu_ = open;
		if (!open) {
			ClosePause();
		} else if (HasPauseMenu() && !failed_) {
			OpenWebPause();
		}
		points_ = false;
		level_ = false;  // Al volver, recto es como esté el iPhone.
		core_.paused = open;
		ReleaseAll();
		RecreateViews();
	}

	void ReleaseAll() {
		for (Finger &finger : fingers_) {
			finger = Finger();
		}
		pad_ = 0;
		memset(padSticks_, 0, sizeof(padSticks_));
		Send();
	}

	bool Portrait() const { return screen_.h > screen_.w * 1.1f; }
	static float SafeTop() { return System_GetPropertyFloat(SYSPROP_DISPLAY_SAFE_INSET_TOP); }
	CoreSettings::Buttons &Buttons() { return settings_.buttons[Portrait()]; }
	const CoreSettings::Buttons &Buttons() const { return settings_.buttons[Portrait()]; }

	// Dónde está un botón de la derecha que sigue con los demás, visto desde el centro de todos y en partes del lado largo.
	void FaceOffset(int button, float *dx, float *dy) const {
		if (settings_.system->faces == Faces::TWO) {
			*dx = button == TB_A ? 0.041f : -0.041f;
			*dy = button == TB_A ? -0.023f : 0.023f;
		} else {
			*dx = button == TB_A ? 0.0512f : button == TB_Y ? -0.0512f : 0.0f;
			*dy = button == TB_B ? 0.0512f : button == TB_X ? -0.0512f : 0.0f;
		}
	}
	bool Loose(int button) const { return !IsFace(button) || Buttons().pos[button][0] > 0.0f; }

	// Lo suelta de los demás, justo donde se ve ahora.
	void Free(int button) {
		if (!Loose(button)) {
			const Bounds b = BoundsOf(button);
			Buttons().pos[button][0] = (b.centerX() - screen_.x) / screen_.w;
			Buttons().pos[button][1] = (b.centerY() - screen_.y) / screen_.h;
			Buttons().scale[button] *= Buttons().scale[TB_FACE];
		}
	}

	Bounds BoundsOf(int button) const {
		// El botón del menú no se mueve: tiene que encontrarse siempre.
		const bool menu = button == TB_MENU, loose = menu || Loose(button);
		const float menuY = !Portrait() ? 0.06f : settings_.system->twoScreens ? 0.955f : settings_.system->touch & Bit(TB_LEFT) ? 0.935f : 0.905f;
		const float *place = menu ? nullptr : Buttons().pos[loose ? button : TB_FACE];
		// El tamaño sale del lado largo, para que un botón mida lo mismo en vertical.
		const float side = std::max(screen_.w, screen_.h);
		const float scale = menu ? 1.0f : settings_.touchSize * Buttons().scale[button] * (loose ? 1.0f : Buttons().scale[TB_FACE]);
		float x = screen_.x + (menu ? 0.5f : place[0]) * screen_.w, y = screen_.y + (menu ? menuY : place[1]) * screen_.h;
		if (!loose) {
			float dx, dy;
			FaceOffset(button, &dx, &dy);
			x += dx * side * scale;
			y += dy * side * scale;
		}
		float w = g_widths[button] * side * scale * (IsFace(button) && settings_.system->faces == Faces::TWO ? 1.25f : 1.0f), h = w * g_ratios[button];
		const int shape = menu ? SHAPE_ORIGINAL : Buttons().shape[button];
		if (shape != SHAPE_ORIGINAL && Shaped(button)) {
			// Con otra forma, ocupa más o menos lo mismo.
			const float area = std::sqrt(w * h), ratio = std::sqrt(ShapeRatio(shape));
			w = area / ratio;
			h = area * ratio;
		}
		return Bounds::FromCenterWH(x, y, w, h);
	}

	// La cruceta y las palancas tienen su forma.
	static bool Shaped(int button) { return button != TB_DPAD && button != TB_FACE && button != TB_LEFT && button != TB_RIGHT && button != TB_MENU; }
	bool Comes(int button) const { return button == TB_MENU || (settings_.system->touch & Bit(button)); }
	bool Gone(int button) const { return button >= 0 && button < TOUCH_BUTTONS && Buttons().gone[button]; }
	// Al moverlos salen también los quitados, para poder volver a ponerlos.
	bool Has(int button) const { return Comes(button) && (editing_ || !Gone(button)); }

	// Lo lejos que está un punto del centro de un botón: 1 es su borde.
	float Reach(int button, float x, float y) const {
		const Bounds b = BoundsOf(button);
		const float dx = std::fabs(x - b.centerX()) / (b.w * 0.5f), dy = std::fabs(y - b.centerY()) / (b.h * 0.5f);
		return IsRound(button) ? std::hypot(dx, dy) : std::max(dx, dy);
	}

	int Hit(float x, float y) const {
		int best = -1;
		float bestDistance = 1.0f;
		for (int i = 0; i < TB_COUNT; i++) {
			if (!Has(i) || i == TB_FACE) {
				continue;
			}
			// Un poco más de lo que se ve, que el dedo tapa. Los de la derecha, más: entre ellos no hay huecos.
			const float distance = Reach(i, x, y) / (i == TB_MENU ? 1.0f : IsFace(i) ? 1.9f : IsRound(i) ? 1.6f : 1.3f);
			if (distance < bestDistance) {
				best = i;
				bestDistance = distance;
			}
		}
		return best;
	}

	// Justo encima de lo que se ve, sin el margen de Hit.
	bool OnButton(float x, float y) const {
		const int button = Hit(x, y);
		return button >= 0 && BoundsOf(button).Contains(x, y);
	}

	// ---- La pausa que enseña el menú de la app ----

	bool WebPause() const { return HasPauseMenu() && !failed_; }

	void OpenWebPause() {
		SavePhoto();
		PauseInfo info;
		const size_t tab = settings_.pointKey.find('\t');
		info.console = ConsoleName(settings_.system);
		info.profile = settings_.pointKey.substr(0, tab);
		info.gameId = tab == std::string::npos ? "" : settings_.pointKey.substr(tab + 1);
		info.discs = (int)settings_.discs.size();
		for (int i = 0; i < POINTS; i++) {
			File::FileInfo file;
			if (File::GetFileInfo(settings_.points[i], &file) && file.exists) {
				info.points.push_back({ (uint64_t)file.mtime, i, PointPhoto(settings_.points[i]) });
			}
		}
		OpenPause(info, [this](const std::string &action, int number) {
			if (action == "resume") {
				SetMenu(false);
			} else if (action == "save") {
				core_.Give(Order::SAVE);
				SetMenu(false);
			} else if (action == "load") {
				core_.Give(Order::LOAD, number);
				SetMenu(false);
			} else if (action == "disc") {
				core_.Give(Order::DISC, number);
				SetMenu(false);
			} else if (action == "reset") {
				core_.Give(Order::RESET);
				SetMenu(false);
			} else if (action == "buttons" || action == "screen") {
				ClosePause();
				StartEdit(action == "screen");
			} else if (action == "apply") {
				Refresh();
			} else if (action == "exit") {
				ClosePause();
				TriggerFinish(DR_OK);
			}
		});
	}

	// Los ajustes que se cambian sin salir del juego.
	void Refresh() {
		const CoreSettings now = RefreshCoreSettings(settings_);
		if (settings_.system->wii >= 0) {
			settings_.system = now.system;
			settings_.tilt = now.tilt;
			settings_.tiltSpeed = now.tiltSpeed;
			core_.players = now.players;
			core_.Give(Order::WII, now.system->wii | now.scale << 4);
		}
		settings_.players = now.players;
		core_.players = now.players;
		settings_.smooth = now.smooth;
		settings_.scanlines = now.scanlines;
		settings_.aspect = now.aspect;
		settings_.crop = now.crop;
		settings_.touchOpacity = now.touchOpacity;
		settings_.touchSize = now.touchSize;
		settings_.padStick = now.padStick;
		settings_.buttons[0] = now.buttons[0];
		settings_.buttons[1] = now.buttons[1];
		for (int i = 0; i < LAYOUTS; i++) {
			settings_.screens[i][0] = now.screens[i][0];
			settings_.screens[i][1] = now.screens[i][1];
		}
		if (!settings_.crop) {
			cropX_ = cropY_ = 0.0f;
		}
		if (settings_.cheats != now.cheats) {
			settings_.cheats = now.cheats;
			core_.NewCheats(now.cheats);
		}
	}

	// Lo que se veía al parar, para ponerlo detrás de la pausa.
	void SavePhoto() {
		const int w = Portrait() ? 360 : 720, h = std::max(1, (int)(w * screen_.h / screen_.w));
		std::vector<uint32_t> photo((size_t)w * h, 0xFF000000);
		if (pixels_.size() >= (size_t)width_ * height_ && width_ > 0) {
			const int first = Screens() == 2 && spots_[0].w < spots_[1].w ? 1 : 0;
			for (int n = 0; n < Screens(); n++) {
				const int i = n ? !first : first;
				const Bounds &b = spots_[i];
				if (b.w <= 0.0f) {
					continue;
				}
				const float u1 = Screens() == 2 ? 0.0f : cropX_, u2 = 1.0f - u1, v1 = Screens() == 2 ? i * 0.5f : cropY_, v2 = Screens() == 2 ? v1 + 0.5f : 1.0f - cropY_;
				for (int y = 0; y < h; y++) {
					const float fy = ((y + 0.5f) / h * screen_.h + screen_.y - b.y) / b.h;
					if (fy < 0.0f || fy >= 1.0f) {
						continue;
					}
					const int sy = std::min(height_ - 1, (int)((v1 + (v2 - v1) * fy) * height_));
					for (int x = 0; x < w; x++) {
						const float fx = ((x + 0.5f) / w * screen_.w + screen_.x - b.x) / b.w;
						if (fx >= 0.0f && fx < 1.0f) {
							photo[(size_t)y * w + x] = pixels_[(size_t)sy * width_ + std::min(width_ - 1, (int)((u1 + (u2 - u1) * fx) * width_))];
						}
					}
				}
			}
		}
		pngSave(PausePhoto("juego"), photo.data(), w, h, 4);
	}

	// ---- Mover los botones en medio de la partida ----

	void StartEdit(bool screens) {
		editing_ = true;
		editScreens_ = screens;
		editPad_ = !PadNow().name.empty();
		selected_ = screens ? 0 : -1;
		dragging_ = false;
		RecreateViews();
	}

	void FinishEdit() {
		SaveEdit();
		editing_ = false;
		editScreens_ = false;
		SetMenu(false);
	}

	void SaveEdit() {
		TouchEdit edit;
		edit.console = settings_.system->name;
		const size_t tab = settings_.pointKey.find('\t');
		edit.game = tab == std::string::npos ? "" : settings_.pointKey.substr(tab + 1);
		if (editScreens_) {
			edit.layout = g_layoutNames[Layout()];
			for (const ScreenSpot &spot : settings_.screens[Layout()]) {
				if (spot.set) {
					edit.screens.push_back({ spot.x, spot.y, spot.w });
				}
			}
		} else {
			edit.portrait = Portrait();
			for (int i = 0; i < TOUCH_BUTTONS; i++) {
				if (Has(i) && Loose(i)) {
					edit.buttons.push_back({ TouchPlaces(settings_.system, false)[i].name, Buttons().pos[i][0], Buttons().pos[i][1], Buttons().scale[i], Buttons().shape[i] + (Gone(i) ? GONE : 0) });
				}
			}
		}
		TouchEdited(edit);
	}

	// ---- Dónde va cada pantalla del juego ----

	int Screens() const { return settings_.system->twoScreens ? 2 : 1; }
	int Layout() const { return (Portrait() ? LAYOUT_V : LAYOUT_H) + ((editing_ ? editPad_ : PadInUse()) ? 1 : 0); }

	// La forma de una pantalla, alto entre ancho.
	float Tall() const { return settings_.system->twoScreens ? 0.75f : (1.0f - 2.0f * cropY_) / ((core_.aspect > 0.1f ? core_.aspect.load() : settings_.system->aspect) * (1.0f - 2.0f * cropX_)); }

	// El diseño de serie. big: la que va en grande con dos pantallas, o -1 si van iguales.
	void Automatic(Bounds out[2], int big = -1) const {
		const bool pad = Layout() & 1;
		const float left = System_GetPropertyFloat(SYSPROP_DISPLAY_SAFE_INSET_LEFT), right = System_GetPropertyFloat(SYSPROP_DISPLAY_SAFE_INSET_RIGHT);
		const float gap = 3.0f, tall = Tall();
		out[1] = Bounds(0.0f, 0.0f, 0.0f, 0.0f);
		if (Portrait()) {
			const float top = screen_.y + SafeTop() + (pad ? 44.0f : 6.0f), bottom = screen_.y2() - System_GetPropertyFloat(SYSPROP_DISPLAY_SAFE_INSET_BOTTOM);
			if (Screens() == 1) {
				const float w = screen_.w, h = w * tall;
				out[0] = Bounds(screen_.x, pad ? std::max(top, (top + bottom - h) * 0.5f) : top, w, h);
				return;
			}
			const float room = (pad ? bottom : screen_.y + screen_.h * 0.69f) - top - gap;
			float w[2] = { screen_.w, screen_.w };
			if (big >= 0) {
				w[!big] = screen_.w * 0.6f;
			}
			const float shrink = std::min(1.0f, room / ((w[0] + w[1]) * tall));
			float y = pad ? top + std::max(0.0f, (room - (w[0] + w[1]) * tall * shrink) * 0.5f) : top;
			for (int i = 0; i < 2; i++) {
				out[i] = Bounds(screen_.centerX() - w[i] * shrink * 0.5f, y, w[i] * shrink, w[i] * shrink * tall);
				y += out[i].h + gap;
			}
			return;
		}
		if (Screens() == 1) {
			// Las teles de la época eran 4:3, sin importar los píxeles que dibuje el juego.
			float h = screen_.h, w = h / tall;
			if (w > screen_.w) {
				w = screen_.w;
				h = w * tall;
			}
			if (settings_.aspect == 1) {
				w = screen_.w;
				h = screen_.h;
			} else if (settings_.aspect == 2) {
				const float zoom = std::min(screen_.w / w, 1.22f);
				w *= zoom;
				h *= zoom;
			}
			out[0] = Bounds::FromCenterWH(screen_.centerX(), screen_.centerY(), w, h);
			return;
		}
		// Una al lado de la otra: en horizontal se ven mucho más grandes que una encima de otra.
		const float room = screen_.w - left - right - gap * 2.0f;
		float w[2];
		if (big >= 0) {
			w[big] = std::min(screen_.h / tall, room * 0.72f);
			w[!big] = std::min(room - w[big], w[big]);
		} else {
			// Con mando no hay botones que esquivar, así que crecen hasta los bordes seguros.
			w[0] = w[1] = std::min(pad ? room * 0.5f : screen_.w * 0.345f * (settings_.aspect == 2 ? 1.2f : 1.0f), screen_.h / tall);
		}
		float x = screen_.x + left + (screen_.w - left - right - w[0] - w[1] - gap * 2.0f) * 0.5f;
		for (int i = 0; i < 2; i++) {
			out[i] = Bounds(x, screen_.centerY() - w[i] * tall * 0.5f, w[i], w[i] * tall);
			x += w[i] + gap * 2.0f;
		}
	}

	void Place() {
		Automatic(spots_);
		const ScreenSpot *spots = settings_.screens[Layout()];
		for (int i = 0; i < Screens(); i++) {
			if (spots[i].set) {
				const float w = spots[i].w * screen_.w;
				spots_[i] = Bounds::FromCenterWH(screen_.x + spots[i].x * screen_.w, screen_.y + spots[i].y * screen_.h, w, w * Tall());
			}
		}
		lower_ = spots_[1];
	}

	// Pasa lo que se ve a sitios propios, para poder moverlos.
	void Keep(const Bounds bounds[2]) {
		for (int i = 0; i < Screens(); i++) {
			settings_.screens[Layout()][i] = { true, (bounds[i].centerX() - screen_.x) / screen_.w, (bounds[i].centerY() - screen_.y) / screen_.h, bounds[i].w / screen_.w };
		}
	}

	void CreateScreenViews() {
		using namespace UI;
		std::vector<std::pair<std::string, std::function<void()>>> items;
		const auto resize = [this](float by) {
			Keep(spots_);
			ScreenSpot &spot = settings_.screens[Layout()][selected_];
			spot.w = std::clamp(spot.w * by, 0.15f, 1.3f);
		};
		items.push_back({ "Más pequeña", [resize] { resize(1.0f / 1.06f); } });
		items.push_back({ "Más grande", [resize] { resize(1.06f); } });
		if (Screens() == 2) {
			items.push_back({ "Cambiar de lado", [this] {
				Keep(spots_);
				std::swap(settings_.screens[Layout()][0], settings_.screens[Layout()][1]);
			} });
			items.push_back({ "Otro diseño", [this] {
				// Iguales, la 1 en grande, la 2 en grande, solo la 1 y solo la 2.
				preset_ = (preset_ + 1) % 5;
				Bounds next[2];
				Automatic(next, preset_ == 0 ? -1 : (preset_ + 1) % 2);
				if (preset_ > 2) {
					const int only = preset_ - 3;
					const float w = Portrait() ? screen_.w : std::min(screen_.w, screen_.h / Tall());
					next[only] = Bounds::FromCenterWH(screen_.centerX(), Portrait() ? screen_.y + SafeTop() + 44.0f + w * Tall() * 0.5f : screen_.centerY(), w, w * Tall());
					next[!only].w = 0.0f;
					selected_ = only;
				}
				Keep(next);
			} });
		}
		items.push_back({ editPad_ ? "Ahora: con mando" : "Ahora: sin mando", [this] { SaveEdit(); editPad_ = !editPad_; preset_ = 0; RecreateViews(); } });
		items.push_back({ "Como venía", [this] {
			preset_ = 0;
			for (ScreenSpot &spot : settings_.screens[Layout()]) {
				spot = ScreenSpot();
			}
		} });
		items.push_back({ "Listo", [this] { FinishEdit(); } });
		const int columns = Portrait() ? 2 : (int)items.size();
		bar_ = root_->Add(new LinearLayout(ORIENT_VERTICAL, new AnchorLayoutParams(g_display.dp_xres * (Portrait() ? 0.94f : 0.88f), WRAP_CONTENT, g_display.dp_xres * 0.5f, NONE, NONE, Portrait() ? 40.0f : 12.0f, Centering::Horizontal)));
		bar_->SetSpacing(5.0f);
		LinearLayout *row = nullptr;
		for (size_t i = 0; i < items.size(); i++) {
			if (i % columns == 0) {
				row = bar_->Add(new LinearLayout(ORIENT_HORIZONTAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT)));
				row->SetSpacing(5.0f);
			}
			Choice *choice = row->Add(new Choice(items[i].first, new LinearLayoutParams(1.0f)));
			choice->SetCentered(true);
			choice->OnClick.Add([func = items[i].second](EventParams &) { func(); });
		}
	}

	bool ScreenTouch(const TouchInput &touch) {
		if ((touch.flags & TouchInputFlags::DOWN) && !dragging_ && !(bar_ && bar_->GetBounds().Contains(touch.x, touch.y))) {
			// La más pequeña va encima, así que manda ella.
			int hit = -1;
			for (int i = 0; i < Screens(); i++) {
				if (spots_[i].w > 0.0f && spots_[i].Contains(touch.x, touch.y) && (hit < 0 || spots_[i].w < spots_[hit].w)) {
					hit = i;
				}
			}
			if (hit >= 0) {
				Keep(spots_);
				selected_ = hit;
				dragging_ = true;
				finger_ = touch.id;
				grabX_ = touch.x - spots_[hit].centerX();
				grabY_ = touch.y - spots_[hit].centerY();
				return true;
			}
		}
		if (dragging_ && touch.id == finger_) {
			if (touch.flags & TouchInputFlags::MOVE) {
				ScreenSpot &spot = settings_.screens[Layout()][selected_];
				spot.x = std::clamp((touch.x - grabX_ - screen_.x) / screen_.w, 0.0f, 1.0f);
				spot.y = std::clamp((touch.y - grabY_ - screen_.y) / screen_.h, 0.0f, 1.0f);
			}
			if (touch.flags & (TouchInputFlags::UP | TouchInputFlags::RELEASE_ALL | TouchInputFlags::CANCEL)) {
				dragging_ = false;
			}
			return true;
		}
		return UIScreen::touch(touch);
	}

	static std::string Ago(uint64_t then) {
		const int64_t minutes = std::max<int64_t>(0, (int64_t)time(nullptr) - (int64_t)then) / 60;
		return minutes < 1 ? "hace un momento" : minutes < 60 ? "hace " + std::to_string(minutes) + " min" : minutes < 60 * 24 ? "hace " + std::to_string(minutes / 60) + " h" : "hace " + std::to_string(minutes / (60 * 24)) + " días";
	}

	// ---- Los bordes negros que dibuja el propio juego ----

	void MeasureBorders() {
		if (!settings_.crop || settings_.system->twoScreens || settings_.aspect == 1 || width_ < 100 || height_ < 100) {
			return;
		}
		const auto black = [this](int x, int y) { const uint32_t c = pixels_[(size_t)y * width_ + x]; return (c & 0xF8F8F8) == 0; };
		const int maxX = width_ * 16 / 100, maxY = height_ * 16 / 100;
		int top = 0, bottom = 0, left = 0, right = 0;
		const auto row = [&](int y) { for (int x = 0; x < width_; x++) if (!black(x, y)) return false; return true; };
		const auto column = [&](int x) { for (int y = 0; y < height_; y++) if (!black(x, y)) return false; return true; };
		while (top < maxY && row(top)) top++;
		while (bottom < maxY && row(height_ - 1 - bottom)) bottom++;
		while (left < maxX && column(left)) left++;
		while (right < maxX && column(width_ - 1 - right)) right++;
		if (top == maxY && bottom == maxY && left == maxX && right == maxX) {
			return;  // Una escena a oscuras no dice nada.
		}
		const float y = std::min(top, bottom) / (float)height_, x = std::min(left, right) / (float)width_;
		// Lo menos que ha habido en los últimos segundos. Si aparece algo en el borde, se enseña enseguida.
		const double now = time_now_d();
		if (now - windowStart_ > 6.0) {
			oldX_ = newX_;
			oldY_ = newY_;
			newX_ = newY_ = 1.0f;
			windowStart_ = now;
		}
		newX_ = std::min(newX_, x);
		newY_ = std::min(newY_, y);
		const auto follow = [](float &value, float target) { value = target < value ? target : std::min(target, value + 0.002f); };
		follow(cropX_, std::min(newX_, oldX_));
		follow(cropY_, std::min(newY_, oldY_));
	}

	void CreateEditViews() {
		using namespace UI;
		bar_ = nullptr;
		if (editScreens_) {
			CreateScreenViews();
			return;
		}
		bar_ = root_->Add(new LinearLayout(ORIENT_VERTICAL, new AnchorLayoutParams(340.0f, WRAP_CONTENT, g_display.dp_xres * 0.5f, g_display.dp_yres * 0.5f, NONE, NONE, Centering::Both)));
		bar_->SetSpacing(6.0f);
		bar_->Add(new TextView("Arrastra cada botón a donde quieras. Toca uno para cambiarle el tamaño y la forma, o quitarlo.", ALIGN_CENTER | FLAG_WRAP_TEXT, true, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT)));
		LinearLayout *sizes = bar_->Add(new LinearLayout(ORIENT_HORIZONTAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT)));
		sizes->SetSpacing(6.0f);
		const auto resize = [this](float by) {
			if (selected_ >= 0) {
				Free(selected_);
				Buttons().scale[selected_] = std::clamp(Buttons().scale[selected_] + by, 0.5f, 2.0f);
			}
		};
		sizes->Add(new Choice("Más pequeño", new LinearLayoutParams(1.0f)))->OnClick.Add([resize](EventParams &) { resize(-0.1f); });
		sizes->Add(new Choice("Más grande", new LinearLayoutParams(1.0f)))->OnClick.Add([resize](EventParams &) { resize(0.1f); });
		LinearLayout *shapes = bar_->Add(new LinearLayout(ORIENT_HORIZONTAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT)));
		shapes->SetSpacing(6.0f);
		for (int shape = SHAPE_ROUND; shape < SHAPE_COUNT; shape++) {
			const auto chosen = [this] {
				if (selected_ < 0 || !Shaped(selected_)) {
					return -1;
				}
				const int now = Buttons().shape[selected_];
				return now != SHAPE_ORIGINAL ? now : IsRound(selected_) ? (int)SHAPE_ROUND : (int)SHAPE_PILL;
			};
			shapes->Add(new ShapeChoice(shape, chosen, new LinearLayoutParams(1.0f)))->OnClick.Add([this, shape](EventParams &) {
				if (selected_ >= 0 && Shaped(selected_)) {
					Free(selected_);
					Buttons().shape[selected_] = shape;
				}
			});
		}
		LinearLayout *remove = bar_->Add(new LinearLayout(ORIENT_HORIZONTAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT)));
		remove->SetSpacing(6.0f);
		const auto quit = [this](bool gone) {
			if (selected_ >= 0) {
				Free(selected_);
				Buttons().gone[selected_] = gone;
			}
		};
		remove->Add(new Choice("Quitar", new LinearLayoutParams(1.0f)))->OnClick.Add([quit](EventParams &) { quit(true); });
		remove->Add(new Choice("Volver a poner", new LinearLayoutParams(1.0f)))->OnClick.Add([quit](EventParams &) { quit(false); });
		LinearLayout *last = bar_->Add(new LinearLayout(ORIENT_HORIZONTAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT)));
		last->SetSpacing(6.0f);
		last->Add(new Choice("Como al principio", new LinearLayoutParams(1.0f)))->OnClick.Add([this](EventParams &) {
			for (int i = 0; i < TOUCH_BUTTONS; i++) {
				Buttons().pos[i][0] = TouchPlaces(settings_.system, Portrait())[i].x;
				Buttons().pos[i][1] = TouchPlaces(settings_.system, Portrait())[i].y;
				Buttons().scale[i] = 1.0f;
				Buttons().shape[i] = SHAPE_ORIGINAL;
				Buttons().gone[i] = false;
			}
		});
		last->Add(new Choice("Listo", new LinearLayoutParams(1.0f)))->OnClick.Add([this](EventParams &) { FinishEdit(); });
	}

	// Mientras se arrastra un botón, el cuadro del centro se quita de en medio.
	void HideBar(bool hide) {
		if (bar_ && !editScreens_) {
			bar_->SetVisibility(hide ? UI::V_INVISIBLE : UI::V_VISIBLE);
		}
	}

	bool EditTouch(const TouchInput &touch) {
		if (editScreens_) {
			return ScreenTouch(touch);
		}
		if (touch.flags & (TouchInputFlags::RELEASE_ALL | TouchInputFlags::CANCEL)) {
			dragging_ = false;
			HideBar(false);
			return UIScreen::touch(touch);
		}
		if (touch.flags & TouchInputFlags::DOWN) {
			// Los botones del juego mandan sobre la barra, por si alguno ha quedado debajo.
			const int button = Hit(touch.x, touch.y);
			if (button >= 0 && button != TB_MENU && OnButton(touch.x, touch.y)) {
				selected_ = button;
				dragging_ = true;
				finger_ = touch.id;
				grabX_ = touch.x - BoundsOf(button).centerX();
				grabY_ = touch.y - BoundsOf(button).centerY();
				return true;
			}
		}
		if (dragging_ && touch.id == finger_) {
			if (touch.flags & TouchInputFlags::MOVE) {
				Free(selected_);
				HideBar(true);
				Buttons().pos[selected_][0] = std::clamp((touch.x - grabX_ - screen_.x) / screen_.w, 0.02f, 0.98f);
				Buttons().pos[selected_][1] = std::clamp((touch.y - grabY_ - screen_.y) / screen_.h, 0.02f, 0.98f);
			}
			if (touch.flags & TouchInputFlags::UP) {
				dragging_ = false;
				HideBar(false);
			}
			return true;
		}
		return UIScreen::touch(touch);
	}

	// ---- El mando de Wii ----

	bool Wii() const { return settings_.system->wii >= 0; }
	bool Points() const { return settings_.system->wii == WII_UPRIGHT || settings_.system->wii == WII_NUNCHUK; }

	// Lo que hace cada botón de un mando normal, según cómo se coja el de Wii.
	uint32_t WiiPad(uint32_t pad) const {
		struct Map { int id, wii[WII_MODES]; };
		static const Map maps[] = {
			{ RETRO_DEVICE_ID_JOYPAD_B, { W_2, W_A, W_A, W_B } }, { RETRO_DEVICE_ID_JOYPAD_A, { W_A, W_B, W_B, W_A } },
			{ RETRO_DEVICE_ID_JOYPAD_Y, { W_1, W_1, W_1, W_Y } }, { RETRO_DEVICE_ID_JOYPAD_X, { W_SHAKE, W_2, W_2, W_X } },
			{ RETRO_DEVICE_ID_JOYPAD_L, { W_B, W_SHAKE, W_C, W_L } }, { RETRO_DEVICE_ID_JOYPAD_R, { W_SHAKE, W_SHAKE, W_SHAKE, W_R } },
			{ RETRO_DEVICE_ID_JOYPAD_L2, { W_B, W_B, W_Z, W_ZL } }, { RETRO_DEVICE_ID_JOYPAD_R2, { W_SHAKE, W_B, W_B, W_ZR } },
			{ RETRO_DEVICE_ID_JOYPAD_SELECT, { W_MINUS, W_MINUS, W_MINUS, W_MINUS } }, { RETRO_DEVICE_ID_JOYPAD_START, { W_PLUS, W_PLUS, W_PLUS, W_PLUS } },
			{ RETRO_DEVICE_ID_JOYPAD_L3, { W_HOME, W_HOME, W_SHAKE_NUNCHUK, W_HOME } }, { RETRO_DEVICE_ID_JOYPAD_R3, { W_HOME, W_HOME, W_HOME, W_HOME } },  // Apuntando, primero centra: ver SendWii.
			{ RETRO_DEVICE_ID_JOYPAD_UP, { W_UP, W_UP, W_UP, W_UP } }, { RETRO_DEVICE_ID_JOYPAD_DOWN, { W_DOWN, W_DOWN, W_DOWN, W_DOWN } },
			{ RETRO_DEVICE_ID_JOYPAD_LEFT, { W_LEFT, W_LEFT, W_LEFT, W_LEFT } }, { RETRO_DEVICE_ID_JOYPAD_RIGHT, { W_RIGHT, W_RIGHT, W_RIGHT, W_RIGHT } },
		};
		uint32_t out = 0;
		for (const Map &map : maps) {
			if (pad & Bit(map.id)) {
				out |= Bit(map.wii[settings_.system->wii]);
			}
		}
		return out;
	}

	// Cuánto se ha girado el iPhone desde que empezó la partida, en cuartos de vuelta.
	void ReadTilt(float *roll, float *pitch) {
		float gravity[3];
		PadGravity(gravity);
		const float flat = std::hypot(gravity[0], gravity[1]);
		if (std::hypot(flat, gravity[2]) < 2.0f) {
			return;
		}
		// Plano sobre la mesa no se sabe hacia dónde se gira: se queda como estaba.
		const float lean = std::atan2(gravity[2], flat), turn = flat > 2.5f ? std::atan2(gravity[1], gravity[0]) : lastTurn_;
		lastTurn_ = turn;
		if (!level_) {
			level_ = true;
			levelTurn_ = turn;
			levelLean_ = lean;
		}
		const float half = 3.14159265f;
		float around = turn - levelTurn_;
		around += around > half ? -2.0f * half : around < -half ? 2.0f * half : 0.0f;
		*roll = std::clamp(around / (half * 0.5f), -1.0f, 1.0f);
		*pitch = std::clamp((lean - levelLean_) / (half * 0.5f), -1.0f, 1.0f);
	}

	void SendWii() {
		uint32_t pad = pad_;
		if (Points() && (pad & Bit(RETRO_DEVICE_ID_JOYPAD_R3))) {
			// R3 lleva el puntero al centro. Es fácil pulsarlo sin querer al apuntar, así que HOME sale solo si se mantiene.
			const double now = time_now_d();
			if (!homeSince_) {
				homeSince_ = now;
				point_[0] = point_[1] = 0.0f;
			}
			if (now - homeSince_ < 0.8) {
				pad &= ~Bit(RETRO_DEVICE_ID_JOYPAD_R3);
			}
		} else {
			homeSince_ = 0.0;
		}
		uint32_t bits = WiiPad(pad);
		float axes[WA_COUNT]{};
		float sticks[2][2];
		memcpy(sticks, padSticks_, sizeof(sticks));
		for (const Finger &finger : fingers_) {
			if (!finger.down || finger.button < 0) {
				continue;
			}
			if (finger.button == POINTER) {
				const Bounds &game = spots_[0];
				if (game.w > 0.0f) {
					point_[0] = std::clamp((finger.x - game.x) / game.w * 2.0f - 1.0f, -1.0f, 1.0f);
					point_[1] = std::clamp((finger.y - game.y) / game.h * 2.0f - 1.0f, -1.0f, 1.0f);
				}
				continue;
			}
			const Bounds b = BoundsOf(finger.button);
			const float dx = (finger.x - b.centerX()) / (b.w * 0.5f), dy = (finger.y - b.centerY()) / (b.h * 0.5f);
			const float length = std::sqrt(dx * dx + dy * dy);
			switch (finger.button) {
			case TB_DPAD:
				if (length > (settings_.padStick ? 0.25f : 0.15f)) {
					if (dx < -0.38f * length) bits |= Bit(W_LEFT);
					if (dx > 0.38f * length) bits |= Bit(W_RIGHT);
					if (dy < -0.38f * length) bits |= Bit(W_UP);
					if (dy > 0.38f * length) bits |= Bit(W_DOWN);
				}
				break;
			case TB_LEFT:
			case TB_RIGHT: {
				const float scale = length > 1.0f ? 1.0f / length : 1.0f;
				sticks[finger.button == TB_RIGHT][0] = dx * scale;
				sticks[finger.button == TB_RIGHT][1] = dy * scale;
				break;
			}
			default:
				for (const WiiLabel &label : WiiLabels()) {
					// En los que están juntos, entre dos se pulsan los dos.
					if (Has(label.button) && (label.button == finger.button || (IsFace(finger.button) && IsFace(label.button) && Reach(label.button, finger.x, finger.y) < 1.5f))) {
						bits |= Bit(label.wii);
					}
				}
				break;
			}
		}
		axes[WA_POINT_X] = point_[0];
		axes[WA_POINT_Y] = point_[1];
		// Solo de lado se gira el mando entero, como un volante. Apuntando, girarlo torcía el puntero o lo sacaba de la pantalla.
		// Con otro mando en las manos, cómo esté el iPhone da igual.
		if (settings_.tilt && settings_.system->wii == WII_SIDEWAYS && !PadInUse()) {
			ReadTilt(&axes[WA_ROLL], &axes[WA_PITCH]);
		}
		WiiSticks(bits, axes, sticks);
		if (menu_) {
			bits = 0;
			memset(axes, 0, sizeof(axes));
		}
		wiiShown_ = bits;
		shown_ = (bits & Bit(W_UP) ? Bit(RETRO_DEVICE_ID_JOYPAD_UP) : 0) | (bits & Bit(W_DOWN) ? Bit(RETRO_DEVICE_ID_JOYPAD_DOWN) : 0) |
			(bits & Bit(W_LEFT) ? Bit(RETRO_DEVICE_ID_JOYPAD_LEFT) : 0) | (bits & Bit(W_RIGHT) ? Bit(RETRO_DEVICE_ID_JOYPAD_RIGHT) : 0);
		memcpy(shownSticks_, sticks, sizeof(sticks));
		core_.WiiInput(bits, axes);
	}

	struct WiiLabel { int button, wii; const char *text; };
	const std::vector<WiiLabel> &WiiLabels() const {
		static const std::vector<WiiLabel> remote = {
			{ TB_NA, W_A, "A" }, { TB_NB, W_B, "B" }, { TB_ONE, W_1, "1" }, { TB_TWO, W_2, "2" }, { TB_SELECT, W_MINUS, "-" }, { TB_START, W_PLUS, "+" },
			{ TB_HOME, W_HOME, "HOME" }, { TB_SHAKE, W_SHAKE, "Agitar" }, { TB_C, W_C, "C" }, { TB_Z, W_Z, "Z" },
		};
		static const std::vector<WiiLabel> classic = {
			{ TB_X, W_X, "X" }, { TB_A, W_A, "A" }, { TB_B, W_B, "B" }, { TB_Y, W_Y, "Y" }, { TB_L1, W_L, "L" }, { TB_R1, W_R, "R" }, { TB_L2, W_ZL, "ZL" }, { TB_R2, W_ZR, "ZR" },
			{ TB_SELECT, W_MINUS, "-" }, { TB_START, W_PLUS, "+" }, { TB_HOME, W_HOME, "HOME" },
		};
		return settings_.system->wii == WII_CLASSIC ? classic : remote;
	}

	// Lo que es propio de cada consola, sea de la pantalla o de un mando.
	void ForConsole(uint32_t &buttons, float (&sticks)[2][2]) const {
		if (!Comes(TB_LEFT)) {
			// En las consolas sin palanca, la del mando hace de cruceta.
			if (sticks[0][0] < -0.5f) buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_LEFT);
			if (sticks[0][0] > 0.5f) buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_RIGHT);
			if (sticks[0][1] < -0.5f) buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_UP);
			if (sticks[0][1] > 0.5f) buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_DOWN);
		}
		if (settings_.system->faces == Faces::C) {
			// Con mando, los C van en la palanca derecha, y también en los dos botones que sobran.
			const uint32_t r2 = Bit(RETRO_DEVICE_ID_JOYPAD_R2), a = Bit(RETRO_DEVICE_ID_JOYPAD_A), x = Bit(RETRO_DEVICE_ID_JOYPAD_X);
			if (buttons & r2) buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_R);
			if (buttons & a) buttons |= Bit(C_DOWN);
			if (buttons & x) buttons |= Bit(C_LEFT);
			buttons &= ~(r2 | a | x);
			if (buttons & Bit(C_UP)) sticks[1][1] = -1.0f;
			if (buttons & Bit(C_DOWN)) sticks[1][1] = 1.0f;
			if (buttons & Bit(C_LEFT)) sticks[1][0] = -1.0f;
			if (buttons & Bit(C_RIGHT)) sticks[1][0] = 1.0f;
		}
	}

	// Lo que pulsan los demás. Con un mando para cada uno, el segundo es del jugador 2. Si falta uno, el jugador 1 usa la
	// pantalla y el primer mando es del 2.
	void UpdateOthers() {
		const int players = menu_ || editing_ ? 1 : settings_.players, pads = PadCount();
		const bool share = settings_.players > 1 && pads > 0 && pads < settings_.players;
		if (share != share_) {
			share_ = share;
			PadShare(share);
			ReleaseAll();
		}
		const double now = time_now_d();
		const float passed = std::min(0.1f, (float)(now - othersTime_));
		othersTime_ = now;
		for (int i = 0; i < EXTRA_PADS; i++) {
			const PadState pad = i + 1 >= players ? PadState() : !share ? ExtraPad(i) : i == 0 ? PadNow() : ExtraPad(i - 1);
			static const int ids[16] = {
				RETRO_DEVICE_ID_JOYPAD_B, RETRO_DEVICE_ID_JOYPAD_A, RETRO_DEVICE_ID_JOYPAD_Y, RETRO_DEVICE_ID_JOYPAD_X, RETRO_DEVICE_ID_JOYPAD_L, RETRO_DEVICE_ID_JOYPAD_R,
				RETRO_DEVICE_ID_JOYPAD_L2, RETRO_DEVICE_ID_JOYPAD_R2, RETRO_DEVICE_ID_JOYPAD_SELECT, RETRO_DEVICE_ID_JOYPAD_START, RETRO_DEVICE_ID_JOYPAD_L3, RETRO_DEVICE_ID_JOYPAD_R3,
				RETRO_DEVICE_ID_JOYPAD_UP, RETRO_DEVICE_ID_JOYPAD_DOWN, RETRO_DEVICE_ID_JOYPAD_LEFT, RETRO_DEVICE_ID_JOYPAD_RIGHT,
			};
			const uint32_t pressed = RemapPad(pad.buttons);
			uint32_t buttons = 0;
			for (int j = 0; j < 16; j++) {
				if (pressed & (1u << j)) {
					buttons |= Bit(ids[j]);
				}
			}
			float sticks[2][2] = { { pad.axes[0], pad.axes[1] }, { pad.axes[2], pad.axes[3] } };
			if (Wii()) {
				SendWiiPlayer(i, buttons, sticks, passed);
				continue;
			}
			ForConsole(buttons, sticks);
			core_.moreButtons[i] = buttons & 0xFFFF;
			for (int j = 0; j < 4; j++) {
				core_.moreSticks[i][j / 2][j % 2] = (int16_t)(std::clamp(sticks[j / 2][j % 2], -1.0f, 1.0f) * 32767.0f);
			}
		}
	}

	void SendWiiPlayer(int i, uint32_t pad, const float (&sticks)[2][2], float passed) {
		const int mode = settings_.system->wii;
		Other &other = others_[i];
		float axes[WA_COUNT]{};
		if (Points()) {
			if (pad & Bit(RETRO_DEVICE_ID_JOYPAD_R3)) {
				const double now = time_now_d();
				if (!other.home) {
					other.home = now;
					other.point[0] = other.point[1] = 0.0f;
				}
				if (now - other.home < 0.8) {
					pad &= ~Bit(RETRO_DEVICE_ID_JOYPAD_R3);
				}
			} else {
				other.home = 0.0;
			}
			const int stick = mode == WII_UPRIGHT && std::hypot(sticks[1][0], sticks[1][1]) < 0.15f ? 0 : 1;
			for (int j = 0; j < 2; j++) {
				const float push = sticks[stick][j];
				if (std::fabs(push) > 0.12f) {
					other.point[j] = std::clamp(other.point[j] + push * std::fabs(push) * passed * 2.2f, -1.0f, 1.0f);
				}
			}
		}
		uint32_t bits = WiiPad(pad);
		WiiSticks(bits, axes, sticks);
		axes[WA_POINT_X] = other.point[0];
		axes[WA_POINT_Y] = other.point[1];
		core_.WiiPlayer(i + 1, bits, axes);
	}

	void WiiSticks(uint32_t &bits, float *axes, const float (&sticks)[2][2]) const {
		const int mode = settings_.system->wii;
		if (mode == WII_NUNCHUK || mode == WII_CLASSIC) {
			axes[WA_LEFT_X] = sticks[0][0];
			axes[WA_LEFT_Y] = sticks[0][1];
		} else {
			if (sticks[0][0] < -0.5f) bits |= Bit(W_LEFT);
			if (sticks[0][0] > 0.5f) bits |= Bit(W_RIGHT);
			if (sticks[0][1] < -0.5f) bits |= Bit(W_UP);
			if (sticks[0][1] > 0.5f) bits |= Bit(W_DOWN);
		}
		if (mode == WII_CLASSIC) {
			axes[WA_RIGHT_X] = sticks[1][0];
			axes[WA_RIGHT_Y] = sticks[1][1];
		}
		if (mode == WII_SIDEWAYS && std::fabs(sticks[1][0]) > 0.12f) {
			axes[WA_ROLL] = sticks[1][0];  // La palanca derecha, como si se girara el mando.
		}
	}

	// En cada fotograma: el puntero que se mueve con la palanca, y el giro del iPhone.
	void UpdateWii() {
		const double now = time_now_d();
		const float passed = std::min(0.1f, (float)(now - wiiTime_));
		wiiTime_ = now;
		if (menu_ || editing_) {
			return;
		}
		float turn[2];
		const bool turned = TakeTurn(turn);  // Se vacía siempre, para que no salte al encenderlo.
		if (Points()) {
			if (turned && settings_.tilt) {
				// Unos 14 grados a cada lado llegan al borde, y unos 10 arriba o abajo.
				point_[0] = std::clamp(point_[0] + turn[0] / 0.25f * settings_.tiltSpeed, -1.0f, 1.0f);
				point_[1] = std::clamp(point_[1] - turn[1] / 0.18f * settings_.tiltSpeed, -1.0f, 1.0f);
			}
			const int stick = settings_.system->wii == WII_UPRIGHT && std::hypot(padSticks_[1][0], padSticks_[1][1]) < 0.15f ? 0 : 1;
			for (int i = 0; i < 2; i++) {
				const float push = padSticks_[stick][i];
				if (std::fabs(push) > 0.12f) {
					point_[i] = std::clamp(point_[i] + push * std::fabs(push) * passed * 2.2f, -1.0f, 1.0f);
				}
			}
		}
		SendWii();
	}

	void Send() {
		if (Wii()) {
			SendWii();
			return;
		}
		uint32_t buttons = pad_, pointer = 0;
		float sticks[2][2];
		memcpy(sticks, padSticks_, sizeof(sticks));
		for (const Finger &finger : fingers_) {
			if (!finger.down || finger.button < 0) {
				continue;
			}
			if (finger.button == STYLUS) {
				// La posición es dentro de las dos pantallas juntas, una encima de otra, de -32767 a 32767.
				const float x = std::clamp((finger.x - lower_.x) / lower_.w, 0.0f, 0.999f), y = std::clamp((finger.y - lower_.y) / lower_.h, 0.0f, 0.999f);
				pointer = 0x00000001 | (uint32_t)(uint16_t)(int16_t)((x * 2.0f - 1.0f) * 32767.0f) | (uint32_t)(uint16_t)(int16_t)(y * 32767.0f) << 16;
				continue;
			}
			const Bounds b = BoundsOf(finger.button);
			const float dx = (finger.x - b.centerX()) / (b.w * 0.5f), dy = (finger.y - b.centerY()) / (b.h * 0.5f);
			const float length = std::sqrt(dx * dx + dy * dy);
			switch (finger.button) {
			case TB_L1: buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_L); break;
			case TB_L2: buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_L2); break;
			case TB_R1: buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_R); break;
			case TB_R2: buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_R2); break;
			case TB_NA: buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_B); break;
			case TB_NB: buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_Y); break;
			case TB_Z: buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_L2); break;
			case TB_SELECT: buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_SELECT); break;
			case TB_START: buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_START); break;
			case TB_DPAD:
				if (length > (settings_.padStick ? 0.25f : 0.15f)) {
					// Ocho direcciones: en las diagonales cuentan las dos.
					if (dx < -0.38f * length) buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_LEFT);
					if (dx > 0.38f * length) buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_RIGHT);
					if (dy < -0.38f * length) buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_UP);
					if (dy > 0.38f * length) buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_DOWN);
				}
				break;
			case TB_X:
			case TB_A:
			case TB_B:
			case TB_Y: {
				// Entre dos botones se pulsan los dos.
				static const int ids[] = { RETRO_DEVICE_ID_JOYPAD_X, RETRO_DEVICE_ID_JOYPAD_A, RETRO_DEVICE_ID_JOYPAD_B, RETRO_DEVICE_ID_JOYPAD_Y };
				static const int c[] = { C_UP, C_RIGHT, C_DOWN, C_LEFT };
				const bool isC = settings_.system->faces == Faces::C;
				for (int i = TB_X; i <= TB_Y; i++) {
					if (Has(i) && (i == finger.button || Reach(i, finger.x, finger.y) < 1.5f)) {
						buttons |= Bit((isC ? c : ids)[i - TB_X]);
					}
				}
				break;
			}
			case TB_LEFT:
			case TB_RIGHT: {
				const float scale = length > 1.0f ? 1.0f / length : 1.0f;
				sticks[finger.button == TB_RIGHT][0] = dx * scale;
				sticks[finger.button == TB_RIGHT][1] = dy * scale;
				break;
			}
			default:
				break;
			}
		}
		ForConsole(buttons, sticks);
		if (menu_) {
			buttons = 0;
		}
		shown_ = buttons;
		core_.buttons = buttons & 0xFFFF;
		core_.pointer = menu_ ? 0 : pointer;
		for (int i = 0; i < 2; i++) {
			for (int j = 0; j < 2; j++) {
				shownSticks_[i][j] = sticks[i][j];
				core_.sticks[i][j] = (int16_t)(menu_ ? 0.0f : std::clamp(sticks[i][j], -1.0f, 1.0f) * 32767.0f);
			}
		}
	}

	void DrawGame(UIContext &dc, const Bounds &screen) {
		if (core_.TakeFrame(&pixels_, &width_, &height_) || (!texture_ && !pixels_.empty())) {
			if (texture_ && (texture_->Width() != width_ || texture_->Height() != height_)) {
				texture_->Release();
				texture_ = nullptr;
			}
			const uint8_t *data = (const uint8_t *)pixels_.data();
			if (texture_) {
				// La misma imagen siempre. Crear una por fotograma llenaba la memoria del iPhone.
				dc.GetDrawContext()->UpdateTextureLevels(texture_, &data, nullptr, 1);
			} else {
				Draw::TextureDesc desc{};
				desc.type = Draw::TextureType::LINEAR2D;
				desc.format = Draw::DataFormat::R8G8B8A8_UNORM;
				desc.width = width_;
				desc.height = height_;
				desc.depth = 1;
				desc.mipLevels = 1;
				desc.tag = "nexus";
				desc.initData.push_back(data);
				texture_ = dc.GetDrawContext()->CreateTexture(desc);
			}
			MeasureBorders();
		}
		if (!texture_) {
			return;
		}
		Place();
		if (!settings_.system->twoScreens) {
			DrawPart(dc, spots_[0], cropX_, cropY_, 1.0f - cropX_, 1.0f - cropY_);
			return;
		}
		// La más pequeña, encima.
		const int first = spots_[0].w >= spots_[1].w ? 0 : 1;
		for (const int i : { first, !first ? 1 : 0 }) {
			if (spots_[i].w > 0.0f) {
				DrawPart(dc, spots_[i], 0.0f, i * 0.5f, 1.0f, i * 0.5f + 0.5f);
			}
		}
	}

	void DrawPart(UIContext &dc, const Bounds &area, float u1, float v1, float u2, float v2) {
		dc.GetDrawContext()->BindTexture(0, texture_);
		if (!settings_.smooth) {
			if (!nearest_) {
				Draw::SamplerStateDesc desc{};
				desc.magFilter = desc.minFilter = desc.mipFilter = Draw::TextureFilter::NEAREST;
				desc.wrapU = desc.wrapV = desc.wrapW = Draw::TextureAddressMode::CLAMP_TO_EDGE;
				nearest_ = dc.GetDrawContext()->CreateSamplerState(desc);
			}
			dc.GetDrawContext()->BindSamplerStates(0, 1, &nearest_);
		}
		dc.Draw()->DrawTexRect(area, u1, v1, u2, v2, 0xFFFFFFFF);
		dc.Flush();
		dc.RebindTexture();
		if (settings_.scanlines) {
			const float line = area.h / 240.0f;
			for (int i = 0; i < 240; i++) {
				dc.FillRect(UI::Drawable(0x50000000), Bounds(area.x, area.y + (i + 0.55f) * line, area.w, line * 0.45f));
			}
			dc.Flush();
		}
	}

	void Picture(UIContext &dc, const char *name, float x, float y, float width, uint32_t color, float angle = 0.0f, bool mirror = false) {
		const ImageID image(name);
		float w = 0.0f, h = 0.0f;
		dc.Draw()->MeasureImage(image, &w, &h);
		if (w > 0.0f) {
			dc.Draw()->DrawImageRotated(image, x, y, width / w, angle, color, mirror);
		}
	}

	void DrawTouch(UIContext &dc) {
		const float opacity = editing_ ? 1.0f : settings_.touchOpacity;  // Editando se tienen que ver bien.
		uint32_t color = 0, bright = 0;
		// Al moverlos, los quitados se ven apagados.
		const auto tint = [&](int button) {
			const float a = Gone(button) ? 0.22f : opacity;
			color = colorAlpha(0xFFFFFF, a);
			bright = colorAlpha(0xFFFFFF, Gone(button) ? a : std::min(1.0f, a * 1.25f));
		};
		tint(TB_MENU);
		const auto on = [this](int id) { return !editing_ && (shown_ & Bit(id)) != 0; };
		struct Label { int button; int id; const char *text; const char *image; };
		static const Label labels[] = {
			{ TB_L1, RETRO_DEVICE_ID_JOYPAD_L, "L1" }, { TB_L2, RETRO_DEVICE_ID_JOYPAD_L2, "L2" }, { TB_R1, RETRO_DEVICE_ID_JOYPAD_R, "R1" }, { TB_R2, RETRO_DEVICE_ID_JOYPAD_R2, "R2" },
			{ TB_NA, RETRO_DEVICE_ID_JOYPAD_B, "A" }, { TB_NB, RETRO_DEVICE_ID_JOYPAD_Y, "B" }, { TB_Z, RETRO_DEVICE_ID_JOYPAD_L2, "Z" },
			{ TB_SELECT, RETRO_DEVICE_ID_JOYPAD_SELECT, "SELECT" }, { TB_START, RETRO_DEVICE_ID_JOYPAD_START, "START" },
			{ TB_X, RETRO_DEVICE_ID_JOYPAD_X, "X", "I_TRIANGLE" }, { TB_A, RETRO_DEVICE_ID_JOYPAD_A, "A", "I_CIRCLE" }, { TB_B, RETRO_DEVICE_ID_JOYPAD_B, "B", "I_CROSS" }, { TB_Y, RETRO_DEVICE_ID_JOYPAD_Y, "Y", "I_SQUARE" },
		};
		std::vector<Label> all(std::begin(labels), std::end(labels));
		if (Wii()) {
			all.clear();
			for (const WiiLabel &label : WiiLabels()) {
				all.push_back({ label.button, label.wii, label.text });
			}
		}
		dc.Flush();
		dc.Begin();
		if (editing_ && selected_ >= 0) {
			const Bounds b = BoundsOf(selected_);
			DrawArt(dc, ART_GLOW, true, Bounds::FromCenterWH(b.centerX(), b.centerY(), b.w * 1.15f, b.h * 1.15f), colorAlpha(0x6BD98F, 0.9f));
		}
		if (!editing_) {
			const Bounds menu = BoundsOf(TB_MENU);
			DrawArt(dc, ART_ROUND, false, menu, color);
			Picture(dc, "I_HAMBURGER", menu.centerX(), menu.centerY(), menu.h * 0.5f, bright);
		}
		if (Has(TB_DPAD)) {
			tint(TB_DPAD);
			const Bounds dpad = BoundsOf(TB_DPAD);
			if (settings_.padStick) {
				// Sigue al dedo, y si no hay dedo, a lo que se pulse en el mando.
				float x = (on(RETRO_DEVICE_ID_JOYPAD_RIGHT) ? 1.0f : 0.0f) - (on(RETRO_DEVICE_ID_JOYPAD_LEFT) ? 1.0f : 0.0f);
				float y = (on(RETRO_DEVICE_ID_JOYPAD_DOWN) ? 1.0f : 0.0f) - (on(RETRO_DEVICE_ID_JOYPAD_UP) ? 1.0f : 0.0f);
				for (const Finger &finger : fingers_) {
					if (!editing_ && finger.down && finger.button == TB_DPAD) {
						x = (finger.x - dpad.centerX()) / (dpad.w * 0.5f);
						y = (finger.y - dpad.centerY()) / (dpad.h * 0.5f);
					}
				}
				const float length = std::max(1.0f, std::hypot(x, y)), side = dpad.w * 0.86f;
				DrawArt(dc, ART_RING, false, Bounds::FromCenterWH(dpad.centerX(), dpad.centerY(), side, side), color);
				DrawArt(dc, ART_ROUND, x != 0.0f || y != 0.0f, Bounds::FromCenterWH(dpad.centerX() + x / length * side * 0.3f, dpad.centerY() + y / length * side * 0.3f, side * 0.56f, side * 0.56f), color);
			} else {
				DrawArt(dc, ART_DPAD, false, dpad, color);
			}
			static const struct { int id; float dx, dy, angle; } arrows[] = {
				{ RETRO_DEVICE_ID_JOYPAD_RIGHT, 1, 0, 0.0f }, { RETRO_DEVICE_ID_JOYPAD_DOWN, 0, 1, 0.5f }, { RETRO_DEVICE_ID_JOYPAD_LEFT, -1, 0, 1.0f }, { RETRO_DEVICE_ID_JOYPAD_UP, 0, -1, 1.5f },
			};
			const float pi = 3.14159265f;
			for (const auto &arrow : arrows) {
				if (settings_.padStick) {
					break;
				}
				const float x = dpad.centerX() + arrow.dx * dpad.w * 0.345f, y = dpad.centerY() + arrow.dy * dpad.h * 0.345f;
				if (on(arrow.id)) {
					DrawArt(dc, ART_GLOW, true, Bounds::FromCenterWH(x, y, dpad.w * 0.3f, dpad.w * 0.3f), color);
				}
				Picture(dc, "I_ARROW", x, y, dpad.w * 0.10f, bright, arrow.angle * pi + pi);
			}
		}
		for (int i = 0; i < 2; i++) {
			if (!Has(i ? TB_RIGHT : TB_LEFT)) {
				continue;
			}
			tint(i ? TB_RIGHT : TB_LEFT);
			const Bounds stick = BoundsOf(i ? TB_RIGHT : TB_LEFT);
			const float x = editing_ ? 0.0f : shownSticks_[i][0], y = editing_ ? 0.0f : shownSticks_[i][1];
			DrawArt(dc, ART_RING, false, stick, color);
			DrawArt(dc, ART_ROUND, x != 0.0f || y != 0.0f, Bounds::FromCenterWH(stick.centerX() + x * stick.w * 0.3f, stick.centerY() + y * stick.h * 0.3f, stick.w * 0.56f, stick.w * 0.56f), color);
		}
		const bool isC = settings_.system->faces == Faces::C, symbols = settings_.system->faces == Faces::SHAPES || isC;
		const auto lit = [&](const Label &label) { return Wii() ? !editing_ && (wiiShown_ & Bit(label.id)) != 0 : on(isC && IsFace(label.button) ? C_UP + label.button - TB_X : label.id); };
		for (const Label &label : all) {
			if (!Has(label.button)) {
				continue;
			}
			tint(label.button);
			const Bounds b = BoundsOf(label.button);
			const int shape = Buttons().shape[label.button];
			DrawArt(dc, shape != SHAPE_ORIGINAL ? shape : IsRound(label.button) ? (int)ART_ROUND : (int)ART_PILL, lit(label), b, color);
			if (label.image && isC) {
				// Las cuatro flechas del mando: amarillas en el clásico; en el de cristal, blancas como el resto.
				const float turn[] = { 1.5f, 0.0f, 0.5f, 1.0f };
				Picture(dc, "I_ARROW", b.centerX(), b.centerY(), std::sqrt(b.w * b.h) * 0.34f, lit(label) ? colorAlpha(0x202020, 1.0f) : GlassButtons() ? bright : colorAlpha(0x3CD2FF, std::min(1.0f, opacity * 1.25f)), (turn[label.button - TB_X] + 1.0f) * 3.14159265f);
			} else if (label.image && symbols) {
				const float side = std::sqrt(b.w * b.h);
				Picture(dc, label.image, b.centerX(), b.centerY() - (label.button == TB_X ? side * 0.04f : 0.0f), side * 0.46f, lit(label) ? colorAlpha(0x202020, 1.0f) : bright);
			}
		}
		dc.Flush();
		for (const Label &label : all) {
			if (!Has(label.button) || (label.image && symbols)) {
				continue;
			}
			tint(label.button);
			const Bounds b = BoundsOf(label.button);
			// Solo la PlayStation tiene dos a cada lado.
			const std::string text = Wii() || Comes(TB_L2) || strlen(label.text) > 2 ? label.text : std::string(label.text, 1);
			dc.DrawTextRectSqueeze(IsRound(label.button) ? dc.GetTheme().uiFont : dc.GetTheme().uiFontSmall, text, b.Expand(-b.w * 0.08f, 0.0f), lit(label) ? colorAlpha(0x202020, 1.0f) : bright, ALIGN_CENTER);
		}
		dc.Flush();
	}

	CoreSettings settings_;
	Core core_;
	Bounds screen_{ 0.0f, 0.0f, 1.0f, 1.0f };
	Bounds lower_{ 0.0f, 0.0f, 0.0f, 0.0f };
	Bounds spots_[2];  // Las pantallas del juego, donde se ven ahora.
	float cropX_ = 0.0f, cropY_ = 0.0f, newX_ = 1.0f, newY_ = 1.0f, oldX_ = 0.0f, oldY_ = 0.0f;
	double windowStart_ = 0.0;
	Draw::Texture *texture_ = nullptr;
	Draw::SamplerState *nearest_ = nullptr;
	std::vector<uint32_t> pixels_;
	int width_ = 0, height_ = 0;

	bool menu_ = false;
	bool failed_ = false;
	bool points_ = false;       // Eligiendo un punto que cargar.
	bool editing_ = false;
	bool editScreens_ = false;  // Las pantallas, y no los botones.
	bool editPad_ = false;      // El diseño para cuando se juega con mando.
	int preset_ = 0;
	UI::LinearLayout *bar_ = nullptr;
	int selected_ = -1;     // El botón o la pantalla que se está moviendo.
	bool dragging_ = false;
	float grabX_ = 0.0f, grabY_ = 0.0f;
	int finger_ = 0;
	std::string notice_;
	double noticeUntil_ = 0.0;

	Finger fingers_[MAX_FINGERS];
	uint32_t pad_ = 0;
	uint32_t wiiShown_ = 0;
	float point_[2]{};
	float levelTurn_ = 0.0f, levelLean_ = 0.0f, lastTurn_ = 0.0f;
	bool level_ = false;
	double homeSince_ = 0.0;
	// Los demás jugadores.
	struct Other { float point[2]{}; double home = 0.0; } others_[EXTRA_PADS];
	bool share_ = false;
	double othersTime_ = 0.0;
	double wiiTime_ = 0.0;
	float padSticks_[2][2]{};
	uint32_t shown_ = 0;
	float shownSticks_[2][2]{};
};

void CoreSleep(bool asleep) {
	g_asleep = asleep;
	for (int i = 0; asleep && g_busy && i < 100; i++) {
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
}

int MaxPlayers(const System *system) {
	const std::string_view name = system->name;
	return system->wii >= 0 || name == "n64" ? 4 : name == "ps1" || name == "nes" || name == "snes" ? 2 : 1;
}

Screen *CreateCoreScreen(const CoreSettings &settings) {
	return new CoreScreen(settings);
}

}  // namespace Nexus
