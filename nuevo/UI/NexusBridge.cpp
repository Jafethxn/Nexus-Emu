// Nexus Emu, por Jafeth. Basado en PPSSPP. GPL 2.0 o posterior.
#include "ppsspp_config.h"

#include <algorithm>
#include <atomic>
#if !PPSSPP_PLATFORM(IOS)
#include <signal.h>
#include <unistd.h>
#endif
#include <cstdlib>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <regex>
#include <set>
#include <thread>
#include <vector>

#include "Common/Data/Format/JSONReader.h"
#include "Common/Data/Format/JSONWriter.h"
#include "Common/File/DirListing.h"
#include "Common/File/FileUtil.h"
#include "Common/File/VFS/SevenZipFileReader.h"
#include "Common/File/VFS/ZipFileReader.h"
#include "Common/Input/InputState.h"
#include "Common/Input/KeyCodes.h"
#include "Common/Log.h"
#include "Common/StringUtils.h"
#include "Common/System/Display.h"
#include "Common/System/NativeApp.h"
#include "Common/System/Request.h"
#include "Common/System/System.h"
#include "Common/UI/Screen.h"
#include "Common/UI/ScreenManager.h"
#include "Core/Config.h"
#include "Core/ConfigValues.h"
#include "Core/Loaders.h"
#include "Core/Util/GameManager.h"
#include "Core/Core.h"
#include "Core/ELF/ParamSFO.h"
#include "Core/System.h"
#include "Core/MIPS/MIPS.h"
#include "Core/SaveState.h"
#include "Core/Util/PathUtil.h"
#include "UI/GameInfoCache.h"
#include "UI/NexusBridge.h"
#include "UI/NexusGlass.h"
#include "UI/NexusLogros.h"
#include "Core/RetroAchievements.h"

#include "zlib.h"
#include "UI/NexusCore.h"
#include "UI/NexusPad.h"
#include "UI/NexusPatch.h"
#include "UI/NexusReport.h"

namespace Nexus {

static bool g_enabled;
static Path g_base;
static std::string g_profile;
static std::atomic<bool> g_menuVisible{};
static std::function<void(bool)> g_listener;
static std::shared_ptr<std::promise<std::string>> g_unpacking;  // Solo en el hilo de la interfaz.

static std::function<void(ScreenManager *)> g_openCore;  // Solo en el hilo de la interfaz.

static std::mutex g_lock;  // Protege lo de abajo.
static std::vector<std::function<void()>> g_queue;
static std::string g_state;
static std::map<int, InputKeyCode> g_remap;

static Path GamesDir() { return g_base / "Juegos"; }
static Path StateFile() { return g_base / "nexus.json"; }

static bool ValidProfile(const std::string &id) {
	return !id.empty() && id.size() < 40 && std::all_of(id.begin(), id.end(), [](char c) { return isalnum((unsigned char)c) || c == '-' || c == '_'; });
}

static Path ProfileDir(const std::string &id) { return g_base / "Perfiles" / id; }

// Los juegos se nombran por su ruta desde la carpeta de la app, que en iOS cambia de sitio.
static bool GamePath(const std::string &gameId, Path *path) {
	if (gameId.empty() || gameId[0] == '/' || HasParentDirComponent(gameId)) {
		return false;
	}
	*path = g_base / gameId;
	return File::Exists(*path);
}

static void UseProfileFolder(const std::string &id) {
	g_profile = id;
	const Path dir = ProfileDir(id);
	File::CreateFullPath(dir);
	g_Config.memStickDirectory = dir;
	g_Config.nandRootDirectory = GetSysDirectory(DIRECTORY_NAND);
	CreateSysDirectories();
}

void Init() {
#if PPSSPP_PLATFORM(IOS) && !PPSSPP_PLATFORM(TVOS)
	g_enabled = true;
#else
	g_enabled = getenv("NEXUS_TEST") != nullptr;
#endif
	if (!g_enabled) {
		return;
	}
	g_base = g_Config.memStickDirectory;
	File::CreateFullPath(GamesDir());
	ReportInit(g_base);
	g_texturesDirectory = g_base / "Texturas";  // Las mismas para todos los perfiles, que ocupan mucho.

	std::string state, profile;
	if (File::ReadTextFileToString(StateFile(), &state)) {
		SetState(state);
		json::JsonReader reader(state.data(), state.size());
		if (reader.ok()) {
			reader.root().getString("cur", &profile);
		}
	}
	UseProfileFolder(ValidProfile(profile) ? profile : "p1");
	g_Config.defaultCurrentDirectory = GamesDir();
}

bool Enabled() { return g_enabled; }
bool MenuVisible() { return g_menuVisible; }

static std::function<void(const std::string &)> g_pauseListener;
static std::function<void(const std::string &, int)> g_pauseAct;
static PauseInfo g_pause;
static std::atomic<bool> g_pauseOpen;

void SetPauseListener(std::function<void(const std::string &)> listener) { g_pauseListener = std::move(listener); }
bool HasPauseMenu() { return (bool)g_pauseListener; }
bool PauseOpen() { return g_pauseOpen; }
bool WebVisible() { return g_menuVisible || g_pauseOpen; }

void OpenPause(const PauseInfo &info, std::function<void(const std::string &, int)> act) {
	{
		std::lock_guard<std::mutex> guard(g_lock);
		g_pause = info;
	}
	g_pauseAct = std::move(act);
	g_pauseOpen = true;
	json::JsonWriter json;
	json.begin();
	json.writeString("c", info.console);
	json.writeString("id", info.gameId);
	json.writeString("profile", info.profile);
	json.writeInt("discs", info.discs);
	json.pushArray("points");
	for (const auto &point : info.points) {
		json.pushDict();
		json.writeFloat("t", (double)point.time);
		json.writeInt("n", point.number);
		json.writeBool("photo", File::Exists(point.photo));
		json.pop();
	}
	json.pop();
	json.end();
	if (g_pauseListener) {
		g_pauseListener(json.str());
	}
}

void ClosePause() {
	if (g_pauseOpen.exchange(false)) {
		g_pauseAct = nullptr;
		if (g_pauseListener) {
			g_pauseListener("");
		}
	}
}

void PauseAction(const std::string &action, int number) {
	RunOnUI([action, number] {
		if (g_pauseOpen && g_pauseAct) {
			const auto act = g_pauseAct;  // Una copia: puede cerrar la pausa mientras se ejecuta.
			act(action, number);
		}
	});
}

Path PausePhoto(const std::string &name) {
	if (name == "juego") {
		return g_base / ".pausa.img";
	}
	std::lock_guard<std::mutex> guard(g_lock);
	for (const auto &point : g_pause.points) {
		if (std::to_string(point.number) == name) {
			return point.photo;
		}
	}
	return Path();
}

void PausePhotoReady() {
	if (g_pauseOpen && g_pauseListener) {
		g_pauseListener("photo");
	}
}

void SetMenuListener(std::function<void(bool)> listener) {
	RunOnUI([listener] {
		g_listener = listener;
		if (listener) {
			listener(g_menuVisible);
		}
	});
}

void RunOnUI(std::function<void()> func) {
	std::lock_guard<std::mutex> guard(g_lock);
	g_queue.push_back(std::move(func));
}

// Cada perfil entra con su cuenta de RetroAchievements.
void LogrosProfile(const std::string &profile) {
	if (ValidProfile(profile)) {
#if !PPSSPP_PLATFORM(IOS)
		if (getenv("NEXUS_RA")) {
			g_Config.sAchievementsHost = getenv("NEXUS_RA");  // Un servidor de prueba.
		}
#endif
		Achievements::SetAccount(profile, g_base / (".logros_" + profile));
	}
}

#if !PPSSPP_PLATFORM(IOS)
// Para probar sin iPhone: NEXUS_TEST="espera:orden:juego:perfil;..." con la espera en fotogramas.
}
void NativeMix(int16_t *outStereo, int numFrames, int sampleRateHz, void *userdata);
namespace Nexus {
static void RunTest() {
	static int frame = 0;
	static std::vector<std::string> steps;
	if (frame++ == 0) {
		SplitString(getenv("NEXUS_TEST"), ';', steps);
		SetMenuListener([](bool visible) { printf("NEXUS menu=%d\n", visible); fflush(stdout); });
		if (getenv("NEXUS_PAUSE")) {
			SetPauseListener([](const std::string &json) { printf("NEXUS pausa=%s\n", json.c_str()); fflush(stdout); });
		}
	}
	for (const std::string &step : steps) {
		std::vector<std::string> part;
		SplitString(step, ':', part);
		if (part.size() < 2 || atoi(part[0].c_str()) != frame) {
			continue;
		}
		if (part[1] == "lib") {
			printf("NEXUS lib=%s\n", LibraryJSON().c_str());
		} else if (part[1] == "icon") {
			std::string png;
			const bool ok = ReadIcon(part[2], &png);
			printf("NEXUS icon=%d %d bytes\n", ok, (int)png.size());
			const bool art = ReadArt(part[2], &png);
			printf("NEXUS art=%d %d bytes\n", art, (int)png.size());
		} else if (part[1] == "import") {
			std::thread([file = part[2]] {
				printf("NEXUS import %s='%s'\n", Path(file).GetFilename().c_str(), ImportFile(Path(file)).c_str());
				fflush(stdout);
			}).detach();
		} else if (part[1] == "boot") {
			Boot(part[2], part[3], part.size() > 4 ? atoi(part[4].c_str()) : 0);
		} else if (part[1] == "stop") {
			System_PostUIMessage(UIMessage::REQUEST_GAME_STOP);
		} else if (part[1] == "mod") {
			printf("NEXUS mod='%s'\n", ImportMod(Path(part[2]), part[3]).c_str());
		} else if (part[1] == "ra") {
			if (part.size() > 3) {
				LogrosProfile("p1");
				LogrosLogin(part[2], part[3]);
			} else if (part.size() > 2) {
				LogrosProfile(part[2]);
			}
			printf("NEXUS ra=%s\n", LogrosJSON().c_str());
		} else if (part[1] == "act") {
			PauseAction(part[2], part.size() > 3 ? atoi(part[3].c_str()) : 0);
		} else if (part[1] == "psperr") {
			Core_MemoryException(0x7c27, 1, currentMIPS->pc, MemoryExceptionType::WRITE_WORD, "", true);
		} else if (part[1] == "delsave") {
			printf("NEXUS delsave=%d\n", DeleteSaves(part[2], part[3]));
		} else if (part[1] == "delgame") {
			printf("NEXUS delgame=%d\n", DeleteGame(part[2]));
		} else if (part[1] == "cfg") {
			const auto &t = g_Config.GetTouchControlsConfig(DeviceOrientation::Landscape);
			printf("NEXUS dir=%s res=%d vol=%d fps=%d nick=%s dpad=%.2f,%.2f x%.2f op=%d\n", g_Config.memStickDirectory.c_str(), g_Config.iInternalResolution, g_Config.iGameVolume, g_Config.iShowStatusFlags, g_Config.sNickName.c_str(), t.touchDpad.x, t.touchDpad.y, t.touchDpad.scale, g_Config.iTouchButtonOpacity);
		} else if (part[1] == "gyro") {
			// Hacia dónde queda arriba y cuánto gira en cada eje, durante medio segundo.
			std::vector<std::string> n;
			SplitString(part[2], ',', n);
			NativeAccelerometer((float)atof(n[0].c_str()) * 9.8f, (float)atof(n[1].c_str()) * 9.8f, (float)atof(n[2].c_str()) * 9.8f);
			for (int i = 0; i <= 30; i++) {
				NativeGyroscope((float)atof(n[3].c_str()), (float)atof(n[4].c_str()), (float)atof(n[5].c_str()), frame + i / 60.0);
			}
		} else if (part[1] == "key" || part[1] == "unkey") {
			NativeKey(KeyInput(DEVICE_ID_KEYBOARD, (InputKeyCode)atoi(part[2].c_str()), part[1] == "key" ? KeyInputFlags::DOWN : KeyInputFlags::UP));
		} else if (part[1] == "pad" || part[1] == "unpad") {
			if (PadNow().name.empty()) {
				PadConnected("DualSense");
			}
			NativeKey(KeyInput(DEVICE_ID_PAD_0, (InputKeyCode)atoi(part[2].c_str()), part[1] == "pad" ? KeyInputFlags::DOWN : KeyInputFlags::UP));
		} else if (part[1] == "two") {
			// two:botones:x:y, el segundo mando. Sin nada, se va.
			PadState pad;
			if (part.size() > 2 && !part[2].empty()) {
				pad.name = "Xbox";
				pad.buttons = (uint32_t)atoi(part[2].c_str());
				pad.axes[0] = part.size() > 3 ? (float)atof(part[3].c_str()) : 0.0f;
				pad.axes[1] = part.size() > 4 ? (float)atof(part[4].c_str()) : 0.0f;
			}
			SetExtraPad(0, pad);
		} else if (part[1] == "padname") {
			PadConnected(part[2]);
		} else if (part[1] == "axis") {
			AxisInput axis{};
			axis.deviceId = DEVICE_ID_PAD_0;
			axis.axisId = (InputAxis)atoi(part[2].c_str());
			axis.value = (float)atof(part[3].c_str());
			NativeAxis(&axis, 1);
		} else if (part[1] == "touch" || part[1] == "untouch") {
			TouchInput touch{};
			touch.id = 1;
			touch.x = (float)atof(part[2].c_str()) * g_display.dp_xres;  // De 0 a 1.
			touch.y = (float)atof(part[3].c_str()) * g_display.dp_yres;
			touch.flags = part[1] == "touch" ? TouchInputFlags::DOWN : TouchInputFlags::UP;
			NativeTouch(touch);
		} else if (part[1] == "shot") {
			// Con otra herramienta, para ver lo mismo que en pantalla.
			system(("import -window root " + part[2]).c_str());
		} else if (part[1] == "drag") {
			// drag:x1:y1:x2:y2
			for (int i = 0; i < 3; i++) {
				TouchInput touch{};
				touch.id = 1;
				touch.x = (float)atof(part[i ? 4 : 2].c_str()) * g_display.dp_xres;
				touch.y = (float)atof(part[i ? 5 : 3].c_str()) * g_display.dp_yres;
				touch.flags = i == 0 ? TouchInputFlags::DOWN : i == 1 ? TouchInputFlags::MOVE : TouchInputFlags::UP;
				NativeTouch(touch);
			}
		} else if (part[1] == "rec") {
			// Pide el sonido como lo haría un iPhone, a su ritmo exacto.
			std::thread([file = part[2]] {
				FILE *out = fopen(file.c_str(), "wb");
				int16_t block[512 * 2];
				auto next = std::chrono::steady_clock::now();
				while (out) {
					NativeMix(block, 512, 44100, nullptr);
					fwrite(block, 1, sizeof(block), out);
					fflush(out);
					next += std::chrono::nanoseconds(512 * 1000000000LL / 44100);
					std::this_thread::sleep_until(next);
				}
			}).detach();
		} else if (part[1] == "crash") {
			kill(getpid(), atoi(part[2].c_str()));
		} else if (part[1] == "aud0") {
			System_AudioGetDebugStats(nullptr, 0);
		} else if (part[1] == "aud") {
			char stats[2048];
			System_AudioGetDebugStats(stats, sizeof(stats));
			System_AudioGetDebugStats(stats, sizeof(stats));  // Los totales van con una vuelta de retraso.
			printf("%s\n", stats);
		} else if (part[1] == "exit") {
			System_ExitApp();
		}
		fflush(stdout);
	}
}
#endif

void Pump(ScreenManager *screenManager) {
	if (!g_enabled) {
		return;
	}
	std::vector<std::function<void()>> queue;
	{
		std::lock_guard<std::mutex> guard(g_lock);
		queue.swap(g_queue);
	}
	for (auto &func : queue) {
		func();
	}
	if (g_openCore) {
		if (g_menuVisible) {
			g_openCore(screenManager);
		}
		g_openCore = nullptr;
	}
	if (g_unpacking && g_GameManager.GetState() == GameManagerState::IDLE) {
		g_unpacking->set_value(g_GameManager.GetInstallError());
		g_unpacking.reset();
	}
#if !PPSSPP_PLATFORM(IOS)
	RunTest();
#endif
	const Screen *top = screenManager->topScreen();
	const bool visible = !top || equals(top->tag(), "Main") || equals(top->tag(), "Logo");
	if (visible != g_menuVisible) {
		g_menuVisible = visible;
		if (visible) {
			ReportPlaying("");
		}
		if (g_listener) {
			g_listener(visible);
		}
	}
}

void SetState(const std::string &state) {
	json::JsonReader reader(state.data(), state.size());
	if (!reader.ok()) {
		return;
	}
	PadSettings(reader.root().getStringOr("pad", "ps5"), reader.root().getBoolOr("padv", true), reader.root().getBoolOr("vib", true) ? reader.root().getInt("vibp", 80) / 100.0f : 0.0f);
	{
		std::lock_guard<std::mutex> guard(g_lock);
		if (g_state == state) {
			return;
		}
		g_state = state;
	}
	// Primero en otro archivo, para no quedarse sin nada si falla a medias.
	const Path temp = g_base / "nexus.json.tmp";
	if (File::WriteStringToFile(false, state, temp)) {
		File::Rename(temp, StateFile());
	}
}

static std::atomic<bool> g_corePlaying;
static std::function<void(const std::string &)> g_touchListener;

bool CorePlaying() { return g_corePlaying; }
void SetCorePlaying(bool playing) { g_corePlaying = playing; }
void SetTouchListener(std::function<void(const std::string &)> listener) { g_touchListener = std::move(listener); }

void TouchEdited(const TouchEdit &edit) {
	json::JsonWriter json;
	json.begin();
	json.writeString("c", edit.console);
	json.writeString("g", edit.game);
	if (!edit.layout.empty()) {
		json.writeString("sk", edit.layout);
		json.pushArray("scr");
		for (const auto &spot : edit.screens) {
			json.pushArray();
			json.writeFloat(std::round(spot.x * 1000.0f) / 10.0f);
			json.writeFloat(std::round(spot.y * 1000.0f) / 10.0f);
			json.writeFloat(std::round(spot.w * 1000.0f) / 10.0f);
			json.pop();
		}
		json.pop();
	} else {
		json.writeString("k", edit.portrait ? "posv" : "pos");
	}
	json.pushDict("pos");
	for (const auto &button : edit.buttons) {
		json.pushArray(button.name);
		json.writeFloat(std::round(button.x * 1000.0f) / 10.0f);
		json.writeFloat(std::round(button.y * 1000.0f) / 10.0f);
		json.writeFloat(std::round(button.scale * 100.0f));
		if (button.shape) {
			json.writeInt(button.shape);
		}
		json.pop();
	}
	json.pop();
	json.end();
#if !PPSSPP_PLATFORM(IOS)
	if (getenv("NEXUS_TEST")) {
		printf("NEXUS touch=%s\n", json.str().c_str());
	}
#endif
	if (g_touchListener) {
		g_touchListener(json.str());
	}
}

std::string GetState() {
	std::lock_guard<std::mutex> guard(g_lock);
	return g_state;
}

// Lo que el menú guarda para un perfil y una consola: touch (los botones de la pantalla) o map (los del mando).
// Lo de la raíz es de antes, cuando valía para todos los perfiles.
static json::JsonGet ProfileConsole(json::JsonReader &reader, const std::string &profile, const char *what, const char *console) {
	if (const JsonNode *list = reader.root().getArray("pr")) {
		for (const JsonNode *node : list->value) {
			if (node->value.getTag() != JSON_OBJECT) {
				continue;
			}
			const json::JsonGet one(node->value);
			std::string id;
			if (one.getString("id", &id) && id == profile) {
				if (const json::JsonGet all = one.getDict(what)) {
					return all.getDict(console);
				}
				break;
			}
		}
	}
	const json::JsonGet old = reader.root().getDict(what);
	return !old ? json::JsonGet(JSON_NULL) : !strcmp(what, "map") ? old : old.getDict(console);
}

// Los botones de la pantalla: los de este juego si tiene los suyos, y si no los de la consola.
static json::JsonGet ProfileTouch(json::JsonReader &reader, const std::string &profile, const char *console, const std::string &gameId) {
	const json::JsonGet own = gameId.empty() ? json::JsonGet(JSON_NULL) : ProfileConsole(reader, profile, "touchg", gameId.c_str());
	return own ? own : ProfileConsole(reader, profile, "touch", console);
}

// Los botones, en el orden estándar que usa el menú. L2 y R2 son gatillos y no se cambian.
static const InputKeyCode codes[16] = {
	NKCODE_BUTTON_2, NKCODE_BUTTON_3, NKCODE_BUTTON_4, NKCODE_BUTTON_1, NKCODE_BUTTON_L1, NKCODE_BUTTON_R1, NKCODE_UNKNOWN, NKCODE_UNKNOWN,
	NKCODE_BUTTON_SELECT, NKCODE_BUTTON_START, NKCODE_BUTTON_THUMBL, NKCODE_BUTTON_THUMBR, NKCODE_DPAD_UP, NKCODE_DPAD_DOWN, NKCODE_DPAD_LEFT, NKCODE_DPAD_RIGHT,
};

// Los botones del mando que ha cambiado este perfil en esta consola.
static void ApplyRemap(const std::string &profile, const char *console) {
	const std::string state = GetState();
	json::JsonReader reader(state.data(), state.size());
	if (!reader.ok()) {
		return;
	}
	std::map<int, InputKeyCode> remap;
	const json::JsonGet map = ProfileConsole(reader, profile, "map", console);
	for (int target = 0; map && target < 16; target++) {
		const int physical = map.getInt(std::to_string(target).c_str(), -1);
		if (physical >= 0 && physical < 16 && codes[physical] != NKCODE_UNKNOWN && codes[target] != NKCODE_UNKNOWN) {
			remap[codes[physical]] = codes[target];
		}
	}
	std::lock_guard<std::mutex> guard(g_lock);
	g_remap = remap;
}

uint32_t RemapPad(uint32_t buttons) {
	std::lock_guard<std::mutex> guard(g_lock);
	uint32_t out = 0;
	for (int i = 0; i < 16; i++) {
		if (!(buttons & (1u << i))) {
			continue;
		}
		const auto iter = g_remap.find(codes[i]);
		const InputKeyCode code = iter == g_remap.end() ? codes[i] : iter->second;
		const InputKeyCode *found = std::find(codes, codes + 16, code);
		out |= 1u << (codes[i] == NKCODE_UNKNOWN || found == codes + 16 ? i : (int)(found - codes));
	}
	return out;
}

void RemapKey(KeyInput *key) {
	if (!g_enabled || key->deviceId != DEVICE_ID_PAD_0) {
		return;
	}
	std::lock_guard<std::mutex> guard(g_lock);
	auto iter = g_remap.find(key->keyCode);
	if (iter != g_remap.end()) {
		key->keyCode = iter->second;
	}
}

// ---- Biblioteca ----

// ---- Discos de Wii ----

struct NintendoDisc {
	enum { NO, WII, GAMECUBE } type = NO;
	std::string code;  // Como RMGP01.
};

// El principio del archivo dice de qué es. Con WBFS, RVZ y los demás, la cabecera del disco va un poco más adentro.
static NintendoDisc ReadNintendoDisc(const std::string &extension, const uint8_t *data, size_t size) {
	NintendoDisc disc;
	const auto word = [&](size_t at) { return at + 4 <= size ? (uint32_t)data[at] << 24 | data[at + 1] << 16 | data[at + 2] << 8 | data[at + 3] : 0u; };
	size_t header = 0;
	if (extension == ".wad") {
		const uint32_t kind = word(4);
		disc.type = word(0) == 0x20 && (kind == 0x49730000 || kind == 0x69620000) ? NintendoDisc::WII : NintendoDisc::NO;
		return disc;
	}
	if (extension == ".dol") {
		disc.type = word(0) == 0x100 ? NintendoDisc::WII : NintendoDisc::NO;  // Programas libres.
		return disc;
	}
	if (word(0) == 0x57424653) {  // WBFS
		header = 0x200;
	} else if (word(0) == 0x52565A01 || word(0) == 0x57494101) {  // RVZ y WIA
		header = 0x58;
	} else if (word(0) == 0x4349534F && extension == ".ciso") {
		header = 0x8000;
	} else if (word(0) == 0x01C00BB1) {  // GCZ, comprimido: solo se sabe el tipo.
		disc.type = word(4) == 0x01000000 ? NintendoDisc::WII : NintendoDisc::GAMECUBE;
		return disc;
	}
	disc.type = word(header + 0x18) == 0x5D1C9EA3 ? NintendoDisc::WII : word(header + 0x1C) == 0xC2339F3D ? NintendoDisc::GAMECUBE : NintendoDisc::NO;
	if (disc.type != NintendoDisc::NO) {
		for (size_t i = header; i < header + 6; i++) {
			if (isalnum(data[i])) {
				disc.code += (char)data[i];
			}
		}
	}
	return disc;
}

static bool MayBeNintendoDisc(const std::string &extension) {
	static const std::set<std::string> kinds = { ".iso", ".wbfs", ".rvz", ".wia", ".gcz", ".ciso", ".gcm", ".wad", ".dol" };
	return kinds.count(extension) != 0;
}

static NintendoDisc NintendoDiscOf(const Path &path) {
	const std::string extension = path.GetFileExtension();
	if (!MayBeNintendoDisc(extension)) {
		return {};
	}
	std::vector<uint8_t> data(0x8020);
	FILE *file = File::OpenCFile(path, "rb");
	const size_t size = file ? fread(data.data(), 1, data.size(), file) : 0;
	if (file) {
		fclose(file);
	}
	return ReadNintendoDisc(extension, data.data(), size);
}

// Qué mando de Wii le va a cada juego, por las tres primeras letras de su código (la cuarta es la región).
// Si admite el clásico se usa ese: va con dos palancas y no hace falta apuntar ni mover nada. Si no está aquí, con
// Nunchuk, que es lo más normal.
static int DefaultWiiMode(const std::string &code) {
	static const std::set<std::string> classic = {
		"RBR", "RBX", "SC7", "SM8", "RDG", "R2D", "RDB", "RDS", "DBS", "RDP", "RDX", "RDY", "RDZ", "RES", "REY", "R4R", "RF9", "RY9", "S3F", "SEL",
		"SI3", "SQV", "SVH", "RFF", "RFE", "RGL", "RIJ", "RGM", "R3N", "RG2", "R84", "RMC", "RL8", "RMP", "RKM", "DMH", "RMH", "ROM", "RSF", "RQG",
		"RNE", "RNX", "RNY", "SNX", "RX9", "R7O", "SH3", "R7E", "RUY", "RPO", "R2W", "RWE", "S2P", "S3I", "SPV", "SUX", "RPG", "RB4", "RBH", "RE4",
		"RUF", "SO3", "RSS", "S3H", "SB3", "RJZ", "RNC", "SNC", "RSV", "R8I", "RSB", "R2J", "S2T", "S3T", "S5K", "STJ", "RF7", "STK", "R2T", "STE",
		"SLS", "KLS", "RTW", "RKA", "RXA", "SMR", "SW6", "S3X", "S2W", "RHI", "SX4", "SJB", "R96", "SBL", "SX3", "RKF", "RML", "RPJ", "RC8", "R3R",
		"RPB" };
	static const std::set<std::string> sideways = {
		"SMN", "DAK", "SUK", "R8P", "SF8", "RWL", "S72", "SVM", "REX", "RX3", "RSR", "RK5", "SOJ", "R3O", "R3M", "SSQ", "RS9", "R7P" };
	static const std::set<std::string> upright = {
		"RSP", "RZT", "SP2", "RHA", "SC8", "SUP", "RFN", "RFP", "ROD", "RM8", "SOM", "RTZ", "RYW", "RBK", "RYB", "R2Q", "RCC", "RWK", "SBW", "SQK",
		"SDN", "SD2", "SDZ", "SE3", "SE8", "S5E", "S2U", "S5D", "RHD", "RHO", "RGS", "R4E", "RFB", "RCG", "RG9", "S2C", "R6W", "RBP", "RMF", "SAB",
		"SBK", "R22", "SK3" };
	const std::string game = code.substr(0, 3);
	return classic.count(game) ? WII_CLASSIC : sideways.count(game) ? WII_SIDEWAYS : upright.count(game) ? WII_UPRIGHT : WII_NUNCHUK;
}

static void ApplyHud(const json::JsonGet &g) {
	SetHud(g.getBoolOr("fps", false), g.getBoolOr("ram", false), g.getInt("hud", 0));
}

// El idioma en el que se pide que salgan los juegos. Si no se ha elegido, el del iPhone.
static std::string GameLanguage(const json::JsonGet &root) {
	const json::JsonGet sys = root.getDict("sys");
	const std::string chosen = sys ? sys.getStringOr("lang", "auto") : "auto";
	const std::string language = chosen == "auto" ? System_GetProperty(SYSPROP_LANGREGION).substr(0, 2) : chosen;
	return language.size() == 2 ? language : "en";
}
static int PSPLanguage(const std::string &language) {
	static const std::map<std::string, int> languages = {
		{ "ja", 0 }, { "en", 1 }, { "fr", 2 }, { "es", 3 }, { "de", 4 }, { "it", 5 }, { "nl", 6 }, { "pt", 7 }, { "ru", 8 }, { "ko", 9 }, { "zh", 11 },
	};
	const auto found = languages.find(language);
	return found == languages.end() ? 1 : found->second;
}

static const char *ConsoleOf(IdentifiedFileType type, const std::string &extension) {
	switch (type) {
	case IdentifiedFileType::PSP_ISO:
	case IdentifiedFileType::PSP_ISO_NP:
	case IdentifiedFileType::PSP_PBP:
	case IdentifiedFileType::PSP_PBP_DIRECTORY:
	case IdentifiedFileType::PSP_DISC_DIRECTORY:
	case IdentifiedFileType::PSP_UMD_VIDEO_ISO:
	case IdentifiedFileType::PSP_ELF:
		return "psp";
	case IdentifiedFileType::PSX_ISO:
	case IdentifiedFileType::PSP_PS1_PBP:
		return "ps1";
	default:
		break;
	}
	static const std::map<std::string, const char *> cartridges = {
		{ ".nes", "nes" }, { ".sfc", "snes" }, { ".smc", "snes" }, { ".z64", "n64" }, { ".n64", "n64" }, { ".v64", "n64" }, { ".gb", "gb" }, { ".gbc", "gb" }, { ".gba", "gba" }, { ".nds", "nds" },
	};
	auto cartridge = cartridges.find(extension);
	if (cartridge != cartridges.end()) {
		return cartridge->second;
	}
	// Los de PS2 y PS3 se rechazan al añadirlos. Lo demás con forma de disco se enseña como PS1, para que
	// ningún juego añadido se quede sin aparecer.
	static const std::set<std::string> discs = { ".cue", ".bin", ".img", ".chd", ".iso", ".ccd", ".mds", ".mdf" };
	return discs.count(extension) ? "ps1" : nullptr;
}

static void FindGames(const Path &dir, int depth, std::vector<File::FileInfo> *out) {
	std::vector<File::FileInfo> files;
	File::GetFilesInDir(dir, &files, "iso:cso:chd:pbp:cue:bin:img:ccd:mds:mdf:nes:sfc:smc:z64:n64:v64:gb:gbc:gba:nds:wbfs:rvz:wia:gcz:ciso:wad:dol:");
	std::set<std::string> sheets;  // Los archivos que describen un disco, sin la extensión.
	for (const auto &file : files) {
		const std::string extension = file.fullName.GetFileExtension();
		if (!file.isDirectory && (extension == ".cue" || extension == ".ccd" || extension == ".mds")) {
			sheets.insert(file.name.substr(0, file.name.size() - 4));
		}
	}
	for (const auto &file : files) {
		if (file.isDirectory) {
			// Con PSP_GAME es un disco de PSP desmontado, como vienen muchos juegos con mods.
			if (File::Exists(file.fullName / "EBOOT.PBP") || File::Exists(file.fullName / "PSP_GAME" / "PARAM.SFO")) {
				out->push_back(file);
			} else if (depth > 0) {
				FindGames(file.fullName, depth - 1, out);
			}
			continue;
		}
		// El .bin es parte del disco que describe su .cue, y lo mismo con los otros.
		const std::string extension = file.fullName.GetFileExtension();
		if (extension == ".bin" || extension == ".img" || extension == ".mdf") {
			if (std::any_of(sheets.begin(), sheets.end(), [&](const std::string &sheet) { return startsWith(file.name, sheet); })) {
				continue;
			}
		}
		out->push_back(file);
	}
}

static std::string GameKey(const Path &path) {
	std::string key;
	return g_base.ComputePathTo(path, key) ? key : "";
}

static std::shared_ptr<GameInfo> InfoOf(const Path &path, GameInfoFlags flags) {
	// Una lista propia. g_gameInfoCache se destruye cada vez que la app pasa a segundo plano, y aquí se
	// lee desde otros hilos.
	static GameInfoCache cache;
	std::shared_ptr<GameInfo> info = cache.GetInfo(nullptr, path, flags);
	info->WaitUntilReady(flags);
	return info;
}

// La consola de un juego, o nullptr si no lo es.
static const char *ConsoleOfGame(const Path &path) {
	if (const NintendoDisc disc = NintendoDiscOf(path); disc.type != NintendoDisc::NO) {
		return disc.type == NintendoDisc::WII ? "wii" : nullptr;
	}
	const char *console = ConsoleOf(InfoOf(path, GameInfoFlags::FILE_TYPE)->fileType, path.GetFileExtension());
	// PPSSPP no distingue los de PS1 por la carpeta, solo por el archivo de dentro.
	const Path eboot = path / "EBOOT.PBP";
	if (File::IsDirectory(path) && File::Exists(eboot) && InfoOf(eboot, GameInfoFlags::FILE_TYPE)->fileType == IdentifiedFileType::PSP_PS1_PBP) {
		return "ps1";
	}
	return console;
}

// El nombre sin "(Disc 2)" y parecidos, y el número de disco (0 si no lo dice). Así los discos de un
// mismo juego comparten partidas.
static std::string DiscName(const Path &path, int *number = nullptr) {
	std::string name = File::IsDirectory(path) ? path.GetFilename() : path.WithReplacedExtension("").GetFilename();
	static const std::regex disc(R"(\s*[\(\[]?\b(disc|disk|disco|cd)\s*([0-9])\b(\s*(of|de)\s*[0-9])?[\)\]]?)", std::regex::icase);
	std::smatch match;
	if (number) {
		*number = 0;
	}
	if (std::regex_search(name, match, disc)) {
		if (number) {
			*number = atoi(match[2].str().c_str());
		}
		name = match.prefix().str() + match.suffix().str();
	}
	return name;
}

static Path CoreSavePath(const std::string &profile, const System *system, const Path &game, const char *extension) {
	return ProfileDir(profile) / SystemFolder(system) / (DiscName(game) + extension);
}

static bool BelongsTo(const std::string &name, const std::string &discId) {
	return !discId.empty() && startsWith(name, discId);
}

// ---- Mods ----

// Los de cada juego, en su carpeta, con el nombre de su archivo.
static Path ModsDir(const Path &game) { return g_base / "Mods" / game.GetFilename(); }

struct Mods {
	std::vector<Path> patches;
	std::vector<std::string> cheats, cheatNames;
	bool textures = true;
	std::string tag;  // Un punto guardado con un parche no vale sin él.
};

// mods: { juego: { p: [parches encendidos], c: [{ n, code, on }], tex } }
static Mods ModsOf(const json::JsonGet &root, const std::string &gameId, const Path &game) {
	Mods mods;
	const json::JsonGet all = root.getDict("mods");
	const json::JsonGet mine = all ? all.getDict(gameId.c_str()) : json::JsonGet(JSON_NULL);
	if (!mine) {
		return mods;
	}
	mods.textures = mine.getBoolOr("tex", true);
	std::string names;
	if (const JsonNode *list = mine.getArray("p")) {
		for (const JsonNode *node : list->value) {
			if (node->value.getTag() != JSON_STRING) {
				continue;
			}
			const std::string name = node->value.toString();
			const Path file = ModsDir(game) / name;
			if (!name.empty() && name.find('/') == std::string::npos && File::Exists(file)) {
				mods.patches.push_back(file);
				names += name + "\n";
			}
		}
	}
	if (!names.empty()) {
		mods.tag = StringFromFormat(".m%08x", (uint32_t)crc32(0, (const Bytef *)names.data(), (uInt)names.size()));
	}
	if (const JsonNode *list = mine.getArray("c")) {
		for (const JsonNode *node : list->value) {
			std::string code;
			if (node->value.getTag() != JSON_OBJECT) {
				continue;
			}
			const json::JsonGet cheat(node->value);
			if (cheat.getBoolOr("on", false) && cheat.getString("code", &code) && !code.empty()) {
				mods.cheats.push_back(code);
				mods.cheatNames.push_back(cheat.getStringOr("n", "Truco"));
			}
		}
	}
	return mods;
}

static Path PointPath(const std::string &profile, const System *system, const Path &game, const std::string &tag, int point) {
	return CoreSavePath(profile, system, game, (tag + ".state" + (point ? std::to_string(point) : "")).c_str());
}

static std::string PointKey(const std::string &profile, const std::string &gameId, uint64_t time) {
	return profile + "\t" + gameId + "\t" + std::to_string(time);
}

// Los puntos de un juego, del más nuevo al más viejo. number es lo que hay que pasarle a Boot.
struct Point { uint64_t time; int number; };
static std::vector<Point> PointsOf(const std::string &profile, const Path &game, const std::string &discId, const System *system, const std::string &tag) {
	std::vector<Point> points;
	if (system) {
		for (int i = 0; i < POINTS; i++) {
			File::FileInfo file;
			if (File::GetFileInfo(PointPath(profile, system, game, tag, i), &file) && file.exists) {
				points.push_back({ (uint64_t)file.mtime, i });
			}
		}
		return points;
	}
	std::vector<File::FileInfo> files;
	File::GetFilesInDir(GetPSPFolderOf(ProfileDir(profile)) / "PPSSPP_STATE", &files, "ppst:");
	for (const auto &file : files) {
		// JUEGO_VERSION_HUECO.ppst
		const size_t line = file.name.rfind('_');
		if (BelongsTo(file.name, discId) && line != std::string::npos && isdigit((unsigned char)file.name[line + 1])) {
			points.push_back({ (uint64_t)file.mtime, atoi(file.name.c_str() + line + 1) });
		}
	}
	std::sort(points.begin(), points.end(), [](const Point &a, const Point &b) { return a.time > b.time; });
	return points;
}

// Las carpetas de partidas y los puntos de guardado de un juego.
static std::vector<File::FileInfo> SavesOf(const std::string &profile, const Path &game, const std::string &discId, const System *system) {
	std::vector<File::FileInfo> saves;
	if (system) {
		for (const char *extension : { ".srm", ".sav" }) {
			File::FileInfo file;
			if (File::GetFileInfo(CoreSavePath(profile, system, game, extension), &file) && file.exists) {
				file.name = CoreSavePath(profile, system, game, extension).GetFilename();
				saves.push_back(file);
			}
		}
		// Los puntos, también los de cuando había parches.
		const Path any = CoreSavePath(profile, system, game, "");
		std::vector<File::FileInfo> files;
		File::GetFilesInDir(any.NavigateUp(), &files);
		for (const auto &file : files) {
			const std::string rest = startsWith(file.name, any.GetFilename()) ? file.name.substr(any.GetFilename().size()) : "";
			const size_t dot = rest.rfind(".state");  // Y su foto, con .png detrás.
			if (dot != std::string::npos && (rest.size() <= dot + 7 || (rest.size() <= dot + 11 && endsWith(rest, ".png"))) && (dot == 0 || (startsWith(rest, ".m") && dot == 10))) {
				saves.push_back(file);
			}
		}
		return saves;
	}
	const Path psp = GetPSPFolderOf(ProfileDir(profile));
	for (const char *folder : { "SAVEDATA", "PPSSPP_STATE" }) {
		std::vector<File::FileInfo> files;
		File::GetFilesInDir(psp / folder, &files);
		for (const auto &file : files) {
			if (BelongsTo(file.name, discId)) {
				saves.push_back(file);
			}
		}
	}
	return saves;
}

static std::vector<std::string> ProfileIds() {
	const std::string state = GetState();
	std::vector<std::string> ids;
	json::JsonReader reader(state.data(), state.size());
	if (reader.ok()) {
		if (const JsonNode *list = reader.root().getArray("pr")) {
			for (const JsonNode *node : list->value) {
				std::string id;
				if (node->value.getTag() == JSON_OBJECT && json::JsonGet(node->value).getString("id", &id) && ValidProfile(id)) {
					ids.push_back(id);
				}
			}
		}
	}
	return ids;
}

std::string LibraryJSON() {
	std::vector<File::FileInfo> files;
	FindGames(GamesDir(), 2, &files);
	// PPSSPP deja aquí los juegos con carpeta que vienen en un .zip. Los ven todos los perfiles.
	std::vector<File::FileInfo> profiles;
	File::GetFilesInDir(g_base / "Perfiles", &profiles);
	for (const auto &profile : profiles) {
		if (profile.isDirectory) {
			FindGames(GetPSPFolderOf(profile.fullName) / "GAME", 1, &files);
		}
	}
	// Lo que se copie suelto en la carpeta de la app desde Archivos.
	std::vector<File::FileInfo> loose;
	File::GetFilesInDir(g_base, &loose, "iso:cso:chd:pbp:nes:sfc:smc:z64:n64:v64:gb:gbc:gba:nds:wbfs:rvz:wia:gcz:ciso:wad:dol:");
	for (const auto &file : loose) {
		if (!file.isDirectory) {
			files.push_back(file);
		}
	}

	struct Listed { std::string key; Path path; std::string code; const System *system; };
	std::vector<Listed> ids;
	json::JsonWriter w(json::JsonWriter::NORMAL);
	w.begin();
	w.pushArray("games");
	for (const auto &file : files) {
		const std::string key = GameKey(file.fullName);
		const auto info = InfoOf(file.fullName, GameInfoFlags::FILE_TYPE);
		const char *console = ConsoleOfGame(file.fullName);
		if (key.empty() || !console) {
			continue;
		}
		std::string title = file.isDirectory ? file.name : file.fullName.WithReplacedExtension("").GetFilename();
		std::string code;
		const bool pbp = info->fileType == IdentifiedFileType::PSP_PS1_PBP || info->fileType == IdentifiedFileType::PSP_PBP_DIRECTORY || info->fileType == IdentifiedFileType::PSP_PBP;
		if (equals(console, "psp") || pbp) {
			InfoOf(file.fullName, GameInfoFlags::PARAM_SFO);
			if (!info->GetTitle().empty()) {
				title = SanitizeString(info->GetTitle(), StringRestriction::NoLineBreaksOrSpecials, 0, 120);
			}
			code = info->id;
		}
		const bool wii = equals(console, "wii");
		if (wii) {
			code = NintendoDiscOf(file.fullName).code;
		}
		w.pushDict();
		w.writeString("id", key);
		w.writeString("t", title);
		w.writeString("c", console);
		w.writeString("code", code);
		if (wii) {
			w.writeInt("wm", DefaultWiiMode(code));
		}
		w.writeBool("pic", equals(console, "psp") || pbp);
		w.writeFloat("bytes", (double)info->GetSizeOnDiskInBytes());
		w.pop();
		ids.push_back({ key, file.fullName, code, FindSystem(console) });
	}
	w.pop();
	// Todo lo que hay en la carpeta, para poder ver qué pasa si un juego no sale.
	std::vector<File::FileInfo> all;
	File::GetFilesInDir(GamesDir(), &all);
	w.writeString("crash", ReportText());
	w.pushArray("files");
	for (const auto &file : all) {
		w.pushDict();
		w.writeString("n", file.name);
		w.writeFloat("bytes", file.isDirectory ? 0.0 : (double)file.size);
		w.pop();
	}
	w.pop();
	w.pushDict("saves");
	for (const std::string &profile : ProfileIds()) {
		w.pushDict(profile);
		for (const auto &[key, path, code, system] : ids) {
			uint64_t newest = 0;
			for (const auto &save : SavesOf(profile, path, code, system)) {
				newest = std::max(newest, (uint64_t)save.mtime);
			}
			if (newest) {
				w.writeFloat(key, (double)newest);
			}
		}
		w.pop();
	}
	w.pop();
	const std::string state = GetState();
	json::JsonReader reader(state.data(), state.size());
	const json::JsonGet root = reader.ok() ? reader.root() : json::JsonGet(JSON_NULL);
	// Los puntos desde los que se puede seguir, y si alguno bloqueó el juego.
	w.pushDict("cont");
	for (const std::string &profile : ProfileIds()) {
		w.pushDict(profile);
		for (const auto &[key, path, code, system] : ids) {
			const std::string tag = root && system ? ModsOf(root, key, path).tag : "";
			const std::vector<Point> points = PointsOf(profile, path, code, system, tag);
			if (points.empty()) {
				continue;
			}
			w.pushArray(key);
			for (const Point &point : points) {
				w.pushDict();
				w.writeFloat("t", (double)point.time);
				w.writeInt("n", point.number);
				w.writeBool("bad", PointIsBad(PointKey(profile, key, point.time)));
				w.pop();
			}
			w.pop();
		}
		w.pop();
	}
	w.pop();
	w.pushDict("mods");
	for (const auto &[key, path, code, system] : ids) {
		std::vector<File::FileInfo> files;
		File::GetFilesInDir(ModsDir(path), &files, "ips:ups:bps:");
		const bool textures = !system && !code.empty() && File::Exists(g_base / "Texturas" / code / "textures.ini");
		if (files.empty() && !textures) {
			continue;
		}
		w.pushDict(key);
		w.pushArray("p");
		for (const auto &file : files) {
			w.writeString(file.name);
		}
		w.pop();
		w.writeBool("tex", textures);
		w.pop();
	}
	w.pop();
	w.end();
	return w.str();
}

bool ReadIcon(const std::string &gameId, std::string *png) {
	Path path;
	if (!GamePath(gameId, &path)) {
		return false;
	}
	const auto info = InfoOf(path, GameInfoFlags::ICON);
	std::lock_guard<std::mutex> guard(info->lock);
	*png = info->icon.data;
	return !png->empty();
}

bool ReadArt(const std::string &gameId, std::string *png) {
	Path path;
	if (!GamePath(gameId, &path)) {
		return false;
	}
	const auto info = InfoOf(path, GameInfoFlags::PIC1);
	std::lock_guard<std::mutex> guard(info->lock);
	*png = info->pic1.data;
	return !png->empty();
}

static Path UniquePath(const Path &dir, const std::string &name) {
	Path path = dir / name;
	const size_t dot = name.rfind('.');
	for (int i = 2; File::Exists(path); i++) {
		path = dir / (name.substr(0, dot) + " (" + std::to_string(i) + ")" + (dot == std::string::npos ? "" : name.substr(dot)));
	}
	return path;
}

// Cuántos ha sacado, o -1 si alguno falló.
static int ExtractCartridges(const Path &archive, bool sevenZip) {
	std::unique_ptr<VFSBackend> reader;
	if (sevenZip) {
		reader.reset(SevenZipFileReader::Create(archive, ""));
	} else {
		reader.reset(ZipFileReader::Create(archive, ""));
	}
	int count = 0;
	bool failed = false;
	std::function<void(const std::string &, int)> look = [&](const std::string &dir, int depth) {
		std::vector<File::FileInfo> files;
		if (!reader->GetFileListing(dir, &files, nullptr)) {
			return;
		}
		for (const auto &file : files) {
			const std::string inside = dir.empty() ? file.name : dir + "/" + file.name;
			if (file.isDirectory) {
				if (depth < 3) {
					look(inside, depth + 1);
				}
				continue;
			}
			const char *console = ConsoleOf(IdentifiedFileType::UNKNOWN, Path(file.name).GetFileExtension());
			if (!console || !FindSystem(console) || equals(console, "ps1") || startsWith(file.name, "._")) {
				continue;
			}
			size_t size = 0;
			std::unique_ptr<uint8_t[]> data(reader->ReadFile(inside, &size));
			if (data && size && File::WriteDataToFile(false, data.get(), size, UniquePath(GamesDir(), file.name))) {
				count++;
			} else {
				failed = true;
			}
		}
	};
	if (reader) {
		look("", 0);
	}
	return failed ? -1 : count;
}

// Copia un archivo de dentro de un comprimido, a trozos: los de estos juegos son demasiado grandes para la memoria.
static bool ExtractOne(VFSBackend *reader, const std::string &inside, const Path &to) {
	VFSFileReference *reference = reader->GetFile(inside);
	if (!reference) {
		return false;
	}
	size_t size = 0, copied = 0;
	VFSOpenFile *open = reader->OpenFileForRead(reference, &size);
	FILE *out = open ? File::OpenCFile(to, "wb") : nullptr;
	bool ok = out != nullptr;
	std::vector<uint8_t> buffer(256 * 1024);
	while (ok && copied < size) {
		const size_t got = reader->Read(open, buffer.data(), std::min(buffer.size(), size - copied));
		ok = got > 0 && got <= buffer.size() && fwrite(buffer.data(), 1, got, out) == got;
		copied += got;
	}
	if (out) {
		ok = fclose(out) == 0 && ok;
	}
	if (open) {
		reader->CloseFile(open);
	}
	reader->ReleaseFile(reference);
	return ok;
}

static bool ExtractFolder(VFSBackend *reader, const std::string &dir, const Path &to, int depth = 0) {
	std::vector<File::FileInfo> files;
	if (depth > 12 || !reader->GetFileListing(dir, &files, nullptr) || !File::CreateFullPath(to)) {
		return false;
	}
	for (const auto &one : files) {
		if (one.name.empty() || HasParentDirComponent(one.name) || one.name.find('/') != std::string::npos || startsWith(one.name, "._")) {
			continue;
		}
		const std::string inside = dir.empty() ? one.name : dir + "/" + one.name;
		if (!(one.isDirectory ? ExtractFolder(reader, inside, to / one.name, depth + 1) : ExtractOne(reader, inside, to / one.name))) {
			return false;
		}
	}
	return true;
}

// Un disco de PSP desmontado, con su carpeta PSP_GAME. 1 si lo ha sacado, 0 si no hay ninguno y -1 si falló.
static int ExtractDisc(const Path &archive, bool sevenZip) {
	std::unique_ptr<VFSBackend> reader;
	if (sevenZip) {
		reader.reset(SevenZipFileReader::Create(archive, ""));
	} else {
		reader.reset(ZipFileReader::Create(archive, ""));
	}
	if (!reader) {
		return 0;
	}
	std::string root;
	std::function<bool(const std::string &, int)> look = [&](const std::string &dir, int depth) {
		std::vector<File::FileInfo> files;
		if (!reader->GetFileListing(dir, &files, nullptr)) {
			return false;
		}
		for (const auto &one : files) {
			if (one.isDirectory && one.name == "PSP_GAME") {
				root = dir;
				return true;
			}
		}
		return std::any_of(files.begin(), files.end(), [&](const File::FileInfo &one) {
			return one.isDirectory && depth < 4 && one.name != "__MACOSX" && look(dir.empty() ? one.name : dir + "/" + one.name, depth + 1);
		});
	};
	if (!look("", 0)) {
		return 0;
	}
	Path dest = GamesDir() / archive.WithReplacedExtension("").GetFilename();
	for (int i = 2; File::Exists(dest); i++) {
		dest = GamesDir() / (archive.WithReplacedExtension("").GetFilename() + " (" + std::to_string(i) + ")");
	}
	// Solo el disco. Lo que venga al lado son instrucciones y cosas así.
	bool ok = ExtractFolder(reader.get(), root.empty() ? "PSP_GAME" : root + "/PSP_GAME", dest / "PSP_GAME");
	const std::string umd = root.empty() ? "UMD_DATA.BIN" : root + "/UMD_DATA.BIN";
	if (ok && reader->Exists(umd)) {
		ok = ExtractOne(reader.get(), umd, dest / "UMD_DATA.BIN");
	}
	if (!ok || !File::Exists(dest / "PSP_GAME" / "PARAM.SFO")) {
		File::DeleteDirRecursively(dest);
		return -1;
	}
	return 1;
}

// Los juegos de Wii ocupan gigas, así que se sacan a trozos. Lo mismo: cuántos, o -1.
static int ExtractWii(const Path &archive, bool sevenZip) {
	std::unique_ptr<VFSBackend> reader;
	if (sevenZip) {
		reader.reset(SevenZipFileReader::Create(archive, ""));
	} else {
		reader.reset(ZipFileReader::Create(archive, ""));
	}
	int count = 0;
	bool failed = false;
	std::function<void(const std::string &, int)> look = [&](const std::string &dir, int depth) {
		std::vector<File::FileInfo> files;
		if (!reader->GetFileListing(dir, &files, nullptr)) {
			return;
		}
		for (const auto &file : files) {
			const std::string inside = dir.empty() ? file.name : dir + "/" + file.name;
			if (file.isDirectory) {
				if (depth < 3) {
					look(inside, depth + 1);
				}
				continue;
			}
			const std::string extension = Path(file.name).GetFileExtension();
			if (startsWith(file.name, "._") || (!MayBeNintendoDisc(extension) && extension != ".wbf1")) {
				continue;
			}
			if (extension != ".wbf1") {
				VFSFileReference *reference = reader->GetFile(inside);
				size_t size = 0, got = 0;
				std::vector<uint8_t> data(0x8020);
				if (VFSOpenFile *open = reference ? reader->OpenFileForRead(reference, &size) : nullptr) {
					got = reader->Read(open, data.data(), std::min(size, data.size()));
					reader->CloseFile(open);
				}
				if (reference) {
					reader->ReleaseFile(reference);
				}
				if (ReadNintendoDisc(extension, data.data(), got).type != NintendoDisc::WII) {
					continue;
				}
			}
			if (ExtractOne(reader.get(), inside, extension[1] == 'w' && extension[2] == 'b' ? GamesDir() / file.name : UniquePath(GamesDir(), file.name))) {
				count++;
			} else {
				failed = true;
			}
		}
	};
	if (reader) {
		look("", 0);
	}
	return failed ? -1 : count;
}

std::string ImportFile(const Path &file) {
	const std::string extension = file.GetFileExtension();
	const std::string name = file.GetFilename();
	static const std::set<std::string> games = { ".iso", ".cso", ".chd", ".pbp", ".cue", ".bin", ".img", ".ccd", ".sub", ".mds", ".mdf",
		".nes", ".sfc", ".smc", ".z64", ".n64", ".v64", ".gb", ".gbc", ".gba", ".nds", ".wbfs", ".wbf1", ".rvz", ".wia", ".gcz", ".ciso", ".gcm", ".wad", ".dol" };
	const bool archive = extension == ".zip" || extension == ".7z";
	if (extension == ".rar") {
		return "Nexus Emu no abre archivos .rar. Descomprímelo en Archivos y añade el juego.";
	}
	if (!archive && !games.count(extension)) {
		return name + " no es un juego que Nexus Emu reconozca.";
	}
	// El .cue nombra a su .bin, así que esos dos conservan el nombre.
	static const std::set<std::string> parts = { ".cue", ".bin", ".img", ".ccd", ".sub", ".mds", ".mdf", ".wbfs", ".wbf1" };
	const bool keepName = parts.count(extension) != 0;
	if (NintendoDiscOf(file).type == NintendoDisc::GAMECUBE) {
		return name + " es de GameCube, y de momento Nexus Emu no la emula.";
	}
	if (extension == ".iso" || extension == ".chd") {
		const IdentifiedFileType type = InfoOf(file, GameInfoFlags::FILE_TYPE)->fileType;
		if (type == IdentifiedFileType::PS2_ISO || type == IdentifiedFileType::PS3_ISO) {
			return name + " parece de PS2 o PS3, y Nexus Emu no las emula.";
		}
	}
	if (archive) {
		// PPSSPP no conoce los cartuchos, así que esos se sacan aquí.
		int found = ExtractWii(file, extension == ".7z");
		if (!found) {
			found = ExtractCartridges(file, extension == ".7z");
		}
		if (!found) {
			found = ExtractDisc(file, extension == ".7z");
		}
		if (found) {
			File::Delete(file, true);
			return found > 0 ? "" : "No se pudo sacar el juego de " + name + ". Mira si te queda espacio.";
		}
	}
	const Path dest = keepName ? GamesDir() / name : UniquePath(GamesDir(), name);
	if (keepName && File::Exists(dest)) {
		return name + " ya está en tu biblioteca.";
	}
	if (!File::Move(file, dest)) {
		return "No se pudo copiar " + name + ". Mira si te queda espacio.";
	}
	if (archive) {
		// Se espera a que termine, para no decir que está añadido antes de tiempo.
		auto done = std::make_shared<std::promise<std::string>>();
		std::future<std::string> result = done->get_future();
		ZipFileInfo info{};
		if (extension == ".7z") {
			std::unique_ptr<SevenZipFileReader> reader(SevenZipFileReader::Create(dest, ""));
			if (reader) {
				DetectArchiveContents(reader.get(), &info);
			}
		}
		RunOnUI([dest, done, info] {
			ZipFileTask task{};
			task.fileName = dest;
			if (info.contents != ZipFileContents::NOT_A_ZIP_FILE) {
				task.zipFileInfo = info;  // Los .7z solo se abren si ya se sabe qué llevan dentro.
			}
			task.destination = GamesDir();
			task.deleteAfter = true;
			g_GameManager.ResetInstallError();
			if (g_unpacking || !g_GameManager.InstallZipOnThread(task)) {
				done->set_value("Ya se está descomprimiendo otro juego.");
			} else {
				g_unpacking = done;
			}
		});
		if (result.wait_for(std::chrono::minutes(15)) != std::future_status::ready) {
			return name + " está tardando demasiado en descomprimirse.";
		}
		const std::string error = result.get();
		File::Delete(dest, true);  // El comprimido ya no hace falta, y los .7z no se borran solos.
		if (!error.empty()) {
			ERROR_LOG(Log::System, "Nexus: %s: %s", name.c_str(), error.c_str());
			return "No se encuentra ningún juego dentro de " + name + ", o no queda espacio.";
		}
	}
	return "";
}

// Los datos guardados que traen algunos mods de PSP (plantillas, ajustes): cada carpeta con su PARAM.SFO. Van al
// perfil elegido, y lo que hubiera con el mismo nombre se aparta en Copias. Cuántos ha puesto, o -1 si alguno falló.
static int ImportSaves(VFSBackend *reader) {
	std::string profile;
	{
		const std::string state = GetState();
		json::JsonReader json(state.data(), state.size());
		if (json.ok()) {
			json.root().getString("cur", &profile);
		}
	}
	if (!ValidProfile(profile)) {
		profile = "p1";
	}
	const Path saves = GetPSPFolderOf(ProfileDir(profile)) / "SAVEDATA";
	int count = 0;
	bool failed = false;
	std::function<void(const std::string &, int)> look = [&](const std::string &dir, int depth) {
		std::vector<File::FileInfo> files;
		if (!reader->GetFileListing(dir, &files, nullptr)) {
			return;
		}
		for (const auto &one : files) {
			if (!one.isDirectory || one.name.empty() || HasParentDirComponent(one.name) || one.name == "PSP_GAME" || one.name == "__MACOSX") {
				continue;
			}
			const std::string inside = dir.empty() ? one.name : dir + "/" + one.name;
			if (!reader->Exists(inside + "/PARAM.SFO")) {
				if (depth < 4) {
					look(inside, depth + 1);
				}
				continue;
			}
			// Primero aparte: si se corta a medias, lo que ya había sigue en su sitio.
			const Path temp = saves / (one.name + ".nuevo"), dest = saves / one.name;
			File::DeleteDirRecursively(temp);
			if (!ExtractFolder(reader, inside, temp)) {
				File::DeleteDirRecursively(temp);
				failed = true;
				continue;
			}
			if (File::Exists(dest)) {
				const Path copies = g_base / "Copias" / profile;
				File::CreateFullPath(copies);
				Path old = copies / one.name;
				for (int i = 2; File::Exists(old); i++) {
					old = copies / (one.name + " (" + std::to_string(i) + ")");
				}
				if (!File::Rename(dest, old)) {
					File::DeleteDirRecursively(temp);
					failed = true;
					continue;
				}
			}
			if (File::Rename(temp, dest)) {
				count++;
			} else {
				failed = true;
			}
		}
	};
	look("", 0);
	return failed ? -1 : count;
}

std::string ImportMod(const Path &file, const std::string &gameId) {
	Path game;
	if (!GamePath(gameId, &game)) {
		return "No se encuentra el juego.";
	}
	const std::string extension = file.GetFileExtension(), name = file.GetFilename();
	const char *console = ConsoleOfGame(game);
	if (console && equals(console, "wii")) {
		return "En Wii todavía no se pueden poner mods.";
	}
	const bool cartridge = console && FindSystem(console) && !equals(console, "ps1");
	if (extension == ".ips" || extension == ".ups" || extension == ".bps") {
		if (!cartridge) {
			return "Los parches solo valen para los juegos de Nintendo.";
		}
		// Se prueba antes de guardarlo, para decirlo aquí y no al jugar.
		std::string patch, rom;
		if (!File::ReadBinaryFileToString(file, &patch) || !File::ReadBinaryFileToString(game, &rom)) {
			return "No se pudo leer " + name + ".";
		}
		const std::string error = ApplyPatch(patch, &rom);
		if (!error.empty()) {
			return error;
		}
		File::CreateFullPath(ModsDir(game));
		const Path dest = ModsDir(game) / name;
		File::Delete(dest, true);
		return File::Move(file, dest) ? "" : "No se pudo guardar el parche. Mira si te queda espacio.";
	}
	if (extension != ".zip") {
		return cartridge ? "Los parches son archivos .ips, .ups o .bps." : "Las texturas vienen en un archivo .zip.";
	}
	if (!console || !equals(console, "psp")) {
		return "Las texturas solo valen para los juegos de PSP. Si el .zip lleva un parche, descomprímelo antes.";
	}
	const std::string code = InfoOf(game, GameInfoFlags::PARAM_SFO)->id;
	std::unique_ptr<VFSBackend> reader(ZipFileReader::Create(file, ""));
	if (code.empty() || !reader) {
		return "No se pudo abrir " + name + ".";
	}
	// La carpeta que tenga textures.ini es el paquete, esté donde esté dentro del .zip.
	std::string root;
	bool found = false;
	std::function<void(const std::string &, int)> look = [&](const std::string &dir, int depth) {
		std::vector<File::FileInfo> files;
		if (found || !reader->GetFileListing(dir, &files, nullptr)) {
			return;
		}
		for (const auto &one : files) {
			if (!one.isDirectory && equalsNoCase(one.name, "textures.ini")) {
				root = dir;
				found = true;
				return;
			}
		}
		for (const auto &one : files) {
			if (one.isDirectory && depth < 4) {
				look(dir.empty() ? one.name : dir + "/" + one.name, depth + 1);
			}
		}
	};
	look("", 0);
	if (!found) {
		// Sin él también valen, si la carpeta se llama como el código de un juego.
		static const std::regex id("[A-Z]{4}[0-9]{5}");
		std::function<void(const std::string &, int)> named = [&](const std::string &dir, int depth) {
			std::vector<File::FileInfo> files;
			if (found || !reader->GetFileListing(dir, &files, nullptr)) {
				return;
			}
			for (const auto &one : files) {
				if (one.isDirectory && !found && depth < 4) {
					root = dir.empty() ? one.name : dir + "/" + one.name;
					found = std::regex_match(one.name, id);
					named(std::string(root), depth + 1);
				}
			}
		};
		named("", 0);
	}
	const int saves = ImportSaves(reader.get());
	if (saves < 0) {
		return "No se pudieron poner los datos guardados del mod. Mira si te queda espacio.";
	}
	if (!found) {
		if (saves > 0) {
			File::Delete(file, true);
			return "";
		}
		return "Dentro de " + name + " no hay texturas ni datos guardados de PSP.";
	}
	const Path temp = g_base / "Texturas" / (code + ".nuevo"), dest = g_base / "Texturas" / code;
	File::DeleteDirRecursively(temp);
	bool ok = true;
	std::function<void(const std::string &, const Path &, int)> extract = [&](const std::string &dir, const Path &to, int depth) {
		std::vector<File::FileInfo> files;
		if (!ok || !reader->GetFileListing(dir, &files, nullptr)) {
			return;
		}
		File::CreateFullPath(to);
		for (const auto &one : files) {
			const std::string inside = dir.empty() ? one.name : dir + "/" + one.name;
			if (one.name.empty() || HasParentDirComponent(one.name) || one.name.find('/') != std::string::npos) {
				continue;
			}
			if (one.isDirectory) {
				if (depth < 12) {
					extract(inside, to / one.name, depth + 1);
				}
				continue;
			}
			ok = ok && ExtractOne(reader.get(), inside, to / one.name);
		}
	};
	extract(root, temp, 0);
	if (!ok) {
		File::DeleteDirRecursively(temp);
		return "No se pudo sacar el paquete. Mira si te queda espacio.";
	}
	File::DeleteDirRecursively(dest);
	File::Rename(temp, dest);
	File::Delete(file, true);
	return "";
}

bool DeleteMod(const std::string &gameId, const std::string &name) {
	Path game;
	if (!GamePath(gameId, &game) || name.empty() || name.find('/') != std::string::npos || HasParentDirComponent(name)) {
		return false;
	}
	if (name == "texturas") {
		const std::string code = InfoOf(game, GameInfoFlags::PARAM_SFO)->id;
		return !code.empty() && File::DeleteDirRecursively(g_base / "Texturas" / code);
	}
	return File::Delete(ModsDir(game) / name);
}

bool DeleteGame(const std::string &gameId) {
	Path path;
	const bool inProfile = startsWith(gameId, "Perfiles/") && gameId.find("/PSP/GAME/") != std::string::npos;
	if ((!startsWith(gameId, "Juegos/") && !inProfile) || !GamePath(gameId, &path)) {
		return false;
	}
	if (File::IsDirectory(path)) {
		return File::DeleteDirRecursively(path);
	}
	const std::string extension = path.GetFileExtension();
	if (extension == ".cue" || extension == ".ccd" || extension == ".mds") {
		// Con el .cue se van sus .bin, que son el juego de verdad. El menú solo enseña uno.
		const std::string sheet = path.WithReplacedExtension("").GetFilename();
		std::vector<File::FileInfo> files;
		File::GetFilesInDir(path.NavigateUp(), &files, "bin:img:mdf:sub:");
		for (const auto &file : files) {
			if (!file.isDirectory && startsWith(file.name, sheet)) {
				File::Delete(file.fullName);
			}
		}
	}
	return File::Delete(path);
}

bool DeleteSaves(const std::string &gameId, const std::string &profile) {
	Path path;
	if (!ValidProfile(profile) || !GamePath(gameId, &path)) {
		return false;
	}
	const char *console = ConsoleOfGame(path);
	const System *system = console ? FindSystem(console) : nullptr;
	const std::string code = system ? "" : InfoOf(path, GameInfoFlags::PARAM_SFO)->id;
	bool ok = true;
	for (const auto &save : SavesOf(profile, path, code, system)) {
		ok = (save.isDirectory ? File::DeleteDirRecursively(save.fullName) : File::Delete(save.fullName)) && ok;
	}
	return ok;
}

// ---- Jugar ----

// Donde haya puesto el jugador ese botón, o su sitio de siempre.
static void TouchPosition(const json::JsonGet &positions, const char *name, float x, float y, float xy[3], int *shape = nullptr, bool *gone = nullptr) {
	xy[0] = x;
	xy[1] = y;
	xy[2] = 1.0f;  // Su tamaño, aparte del general.
	const JsonNode *pos = positions ? positions.getArray(name) : nullptr;
	if (pos) {
		int i = 0;
		for (const JsonNode *value : pos->value) {
			if (i < 3 && value->value.getTag() == JSON_NUMBER) {
				const float number = (float)value->value.toNumber() / 100.0f;
				xy[i] = i < 2 ? std::clamp(number, 0.02f, 0.98f) : std::clamp(number, 0.5f, 2.0f);
				i++;
			} else if (i == 3 && shape && value->value.getTag() == JSON_NUMBER) {
				const int number = std::max(0, (int)value->value.toNumber());
				*shape = std::clamp(number % GONE, 0, SHAPE_COUNT - 1);
				if (gone) {
					*gone = number >= GONE;
				}
				i++;
			}
		}
	}
}

static std::string g_pspGame, g_pspProfile;
static constexpr float PSP_SCALE = 1.15f;
static float g_pspTouchSize = 1.0f;

static void ApplyTouch(const json::JsonGet &touch) {
	TouchControlConfig &config = g_Config.GetTouchControlsConfig(DeviceOrientation::Landscape);
	const float size = std::clamp(touch ? touch.getInt("size", 100) : 100, 60, 150) / 100.0f;
	g_Config.iTouchButtonOpacity = std::clamp(touch ? touch.getInt("op", 75) : 75, 10, 100);
	const json::JsonGet positions = touch ? touch.getDict("pos") : json::JsonGet(JSON_NULL);
	// Los mismos sitios que LAY.psp en assets/nexus/ajustes.js, para que el editor enseñe lo que habrá en el juego.
	struct Button { const char *name; ConfigTouchPos *pos; float x, y; };
	const Button buttons[] = {
		{ "l", &config.touchLKey, 0.10f, 0.08f }, { "r", &config.touchRKey, 0.90f, 0.08f },
		{ "dp", &config.touchDpad, 0.09f, 0.46f }, { "bt", &config.touchActionButtonCenter, 0.91f, 0.46f },
		{ "ls", &config.touchAnalogStick, 0.09f, 0.82f }, { "se", &config.touchSelectKey, 0.66f, 0.94f }, { "st", &config.touchStartKey, 0.74f, 0.94f },
	};
	for (const auto &[name, button, x, y] : buttons) {
		button->x = x;
		button->y = y;
		float xy[3];
		int shape = 0;
		bool gone = false;
		static std::set<std::string> hidden;
		TouchPosition(positions, name, x, y, xy, &shape, &gone);
		if (gone) {
			button->show = false;
			hidden.insert(name);
		} else if (hidden.erase(name)) {
			button->show = true;  // Solo se vuelve a poner lo que se quitó desde aquí.
		}
		button->x = xy[0];
		button->y = xy[1];
		button->scale = PSP_SCALE * size * xy[2];
	}
	g_pspTouchSize = size;
	SetDpadStick(touch && touch.getBoolOr("dps", false));
}

// El editor de PPSSPP, el que sale en la pausa de PSP.
void PSPTouchEdited(const TouchControlConfig &config) {
	if (!g_enabled) {
		return;
	}
	TouchEdit edit;
	edit.console = "psp";
	edit.game = g_pspGame;
	const std::pair<const char *, const ConfigTouchPos *> buttons[] = {
		{ "l", &config.touchLKey }, { "r", &config.touchRKey }, { "dp", &config.touchDpad }, { "bt", &config.touchActionButtonCenter },
		{ "ls", &config.touchAnalogStick }, { "se", &config.touchSelectKey }, { "st", &config.touchStartKey },
	};
	for (const auto &[name, pos] : buttons) {
		edit.buttons.push_back({ name, pos->x, pos->y, pos->scale / (PSP_SCALE * g_pspTouchSize), pos->show ? 0 : GONE });
	}
	TouchEdited(edit);
}

// Las demás consolas no pasan por la configuración de PPSSPP: tienen su propia pantalla.
static void ApplyPSPMods(const std::string &gameId, const Path &game, const std::string &code);
static CoreSettings CoreSettingsFor(const System *system, const char *console, const Path &game, const std::string &profile, std::string gameId) {
	CoreSettings core;
	const std::string playersKey = gameId;
	if (WiiMode(system) >= 0) {
		// wii: { m: { juego: cómo se coge el mando }, t: { manera: si gira con el iPhone } }
		int mode = DefaultWiiMode(NintendoDiscOf(game).code);
		const std::string state = GetState();
		json::JsonReader reader(state.data(), state.size());
		if (reader.ok()) {
			if (const json::JsonGet modes = ProfileConsole(reader, profile, "wii", "m")) {
				mode = std::clamp(modes.getInt(gameId.c_str(), mode), 0, (int)WII_MODES - 1);
			}
			system = WiiSystem(mode);
			console = SystemName(system);
			const json::JsonGet tilt = ProfileConsole(reader, profile, "wii", "t");
			core.tiltSpeed = std::clamp(tilt ? tilt.getInt("vel", 100) : 100, 25, 300) / 100.0f;
			core.tilt = tilt ? tilt.getBoolOr(console, mode == WII_SIDEWAYS) : mode == WII_SIDEWAYS;
		}
		// Los botones de un solo juego se guardan aparte para cada manera.
		gameId += std::string("|") + SystemName(system);
	}
	core.system = system;
	const auto discFile = [](const Path &path) {
		if (File::IsDirectory(path)) {
			return path / "EBOOT.PBP";
		}
		// El motor abre el disco, no la hoja que lo describe. La hoja la busca él al lado.
		const std::string extension = path.GetFileExtension();
		return extension == ".ccd" ? path.WithReplacedExtension(".img") : extension == ".mds" ? path.WithReplacedExtension(".mdf") : path;
	};
	core.game = discFile(game);
	core.memoryCard = CoreSavePath(profile, system, game, ".srm");
	core.biosDir = g_base / "BIOS";
	int number = 0;
	const std::string name = DiscName(game, &number);
	if (number) {
		std::vector<File::FileInfo> files;
		FindGames(game.NavigateUp(), 0, &files);
		std::map<int, Path> discs;
		for (const auto &file : files) {
			int other = 0;
			if (DiscName(file.fullName, &other) == name && other) {
				discs.emplace(other, discFile(file.fullName));
			}
		}
		if (discs.size() > 1) {
			for (const auto &[_, path] : discs) {
				core.discs.push_back(path);
			}
		}
	}

	const std::string state = GetState();
	json::JsonReader reader(state.data(), state.size());
	json::JsonGet touch(JSON_NULL), positions(JSON_NULL), upright(JSON_NULL);
	if (reader.ok()) {
		const json::JsonGet root = reader.root();
		core.language = GameLanguage(root);
		if (const json::JsonGet g = root.getDict("g")) {
			core.scale = std::clamp(atoi(g.getStringOr("res", "2x")), 1, 4);
			core.hires = core.scale > 1;
			const std::string filter = g.getStringOr("fil", "Suave");
			core.smooth = filter == "Suave";
			core.scanlines = filter == "CRT";
			const std::string aspect = g.getStringOr("asp", "Original");
			core.aspect = aspect == "Estirada" ? 1 : aspect == "Completa" ? 2 : 0;
			ApplyHud(g);
			core.crop = g.getBoolOr("crop", true);
			SetGlassButtons(strcmp(g.getStringOr("btn", "Cristal"), "Clásico") != 0);
		}
		if (const json::JsonGet a = root.getDict("a")) {
			core.volume = a.getBoolOr("mute", false) ? 0.0f : std::clamp(a.getInt("vol", 100), 0, 100) / 100.0f;
		}
		if (const json::JsonGet sys = root.getDict("sys")) {
			core.resume = sys.getBoolOr("resume", true);
			core.rotate = sys.getBoolOr("rot", true);
		}
		if (const json::JsonGet players = ProfileConsole(reader, profile, "jug", "g")) {
			core.players = std::clamp(players.getInt(playersKey.c_str(), 1), 1, MaxPlayers(system));
		}
		touch = ProfileTouch(reader, profile, console, gameId);
	}
	if (touch) {
		core.touchSize = std::clamp(touch.getInt("size", 100), 60, 150) / 100.0f;
		core.padStick = touch.getBoolOr("dps", false);
		core.touchOpacity = std::clamp(touch.getInt("op", 75), 10, 100) / 100.0f;
		positions = touch.getDict("pos");
		upright = touch.getDict("posv");
		if (const json::JsonGet screens = touch.getDict("scr")) {
			for (int i = 0; i < LAYOUTS; i++) {
				const JsonNode *list = screens.getArray(g_layoutNames[i]);
				int n = 0;
				for (const JsonNode *spot : list ? list->value : JsonValue(JSON_NULL)) {
					float place[3]{};
					int k = 0;
					if (n < 2 && spot->value.getTag() == JSON_ARRAY) {
						for (const JsonNode *value : spot->value) {
							if (k < 3 && value->value.getTag() == JSON_NUMBER) {
								place[k++] = (float)value->value.toNumber() / 100.0f;
							}
						}
					}
					if (k == 3) {
						core.screens[i][n] = { true, std::clamp(place[0], 0.0f, 1.0f), std::clamp(place[1], 0.0f, 1.0f), std::clamp(place[2], 0.0f, 1.3f) };
					}
					n++;
				}
			}
		}
	}
	for (int portrait = 0; portrait < 2; portrait++) {
		const TouchPlace *places = TouchPlaces(system, portrait != 0);
		for (int i = 0; i < TOUCH_BUTTONS; i++) {
			float place[3];
			TouchPosition(portrait ? upright : positions, places[i].name, places[i].x, places[i].y, place, &core.buttons[portrait].shape[i], &core.buttons[portrait].gone[i]);
			core.buttons[portrait].pos[i][0] = place[0];
			core.buttons[portrait].pos[i][1] = place[1];
			core.buttons[portrait].scale[i] = place[2];
		}
	}
	return core;
}

static void ApplySettings(const std::string &profile, const std::string &gameId) {
	const std::string state = GetState();
	json::JsonReader reader(state.data(), state.size());
	if (!reader.ok()) {
		return;
	}
	const json::JsonGet root = reader.root();
	g_Config.iLanguage = PSPLanguage(GameLanguage(root));
	if (const json::JsonGet g = root.getDict("g")) {
		SetGlassButtons(strcmp(g.getStringOr("btn", "Cristal"), "Clásico") != 0);
		g_Config.iTouchButtonStyle = GlassButtons() ? 2 : 1;  // El 2 se enciende al pulsar.
		g_Config.iInternalResolution = std::clamp(atoi(g.getStringOr("res", "2x")), 1, 4);
		DisplayLayoutConfig &display = g_Config.GetDisplayLayoutConfig(DeviceOrientation::Landscape);
		const std::string filter = g.getStringOr("fil", "Suave");
		display.iDisplayFilter = filter == "Suave" ? SCALE_LINEAR : SCALE_NEAREST;
		g_Config.vPostShaderNames.clear();
		if (filter == "CRT") {
			g_Config.vPostShaderNames.push_back("CRT");
		}
		const std::string aspect = g.getStringOr("asp", "Original");
		display.bDisplayStretch = aspect == "Estirada";
		// La pantalla de la PSP es 16:9 y la del iPhone 19,5:9: con esto llena el ancho y recorta arriba y abajo.
		display.fDisplayScale = aspect == "Completa" ? 1.22f : 1.0f;
		g_Config.bAutoFrameSkip = false;
		g_Config.iFrameSkip = g.getBoolOr("skip", false) ? 1 : 0;
		g_Config.bVSync = g.getBoolOr("smooth", true);
		ApplyHud(g);
		g_Config.iShowStatusFlags = HudOn() ? (int)ShowStatusFlags::FPS_COUNTER : 0;
	}
	if (const json::JsonGet a = root.getDict("a")) {
		g_Config.bEnableSound = !a.getBoolOr("mute", false);
		g_Config.iGameVolume = std::clamp(a.getInt("vol", 100), 0, 100);
	}
	if (const json::JsonGet s = root.getDict("sys")) {
		g_Config.iAutoLoadSaveState = (int)(s.getBoolOr("resume", true) ? AutoLoadSaveState::NEWEST : AutoLoadSaveState::OFF);
	}
	if (const json::JsonGet n = root.getDict("n")) {
		g_Config.bEnableWlan = n.getBoolOr("on", false);
		g_Config.sNickName = n.getStringOr("nick", "Jugador");
	}
	ApplyTouch(ProfileTouch(reader, profile, "psp", gameId));
}

static bool g_pspFromPoint;
static std::atomic<bool> g_portrait;

bool PortraitAllowed() { return g_portrait; }
void SetPortraitAllowed(bool allowed) {
	if (g_portrait.exchange(allowed) != allowed) {
		System_Notify(SystemNotification::ROTATE_UPDATED);
	}
}

void PSPCrashed() { PointFailed(); }
bool PSPFromPoint() { return g_pspFromPoint; }
void PSPRestartFresh() {
	g_Config.iAutoLoadSaveState = (int)AutoLoadSaveState::OFF;
	g_pspFromPoint = false;
	System_PostUIMessage(UIMessage::REQUEST_GAME_RESET, "confirm");
}

// Los trucos y las texturas de un juego de PSP. PPSSPP lee los trucos de un .ini con el código del juego.
static void ApplyPSPMods(const std::string &gameId, const Path &game, const std::string &code) {
	const std::string state = GetState();
	json::JsonReader reader(state.data(), state.size());
	const Mods mods = reader.ok() ? ModsOf(reader.root(), gameId, game) : Mods();
	g_Config.bReplaceTextures = mods.textures;
	g_Config.bEnableCheats = !mods.cheats.empty();
	if (mods.cheats.empty() || code.empty()) {
		return;
	}
	std::string text = "_S " + (code.size() == 9 ? code.substr(0, 4) + "-" + code.substr(4) : code) + "\n_G Nexus Emu\n";
	for (size_t i = 0; i < mods.cheats.size(); i++) {
		text += "_C1 " + SanitizeString(mods.cheatNames[i], StringRestriction::NoLineBreaksOrSpecials, 0, 60) + "\n";
		// Vale lo que se copie de internet: con _L o sin él, y con los nombres por medio.
		std::vector<std::string> lines;
		SplitString(ReplaceAll(mods.cheats[i], "\r", "\n"), '\n', lines);
		for (const std::string &line : lines) {
			unsigned a, b;
			const size_t at = line.find("0x");
			if (at != std::string::npos && line.compare(0, 2, "_C") && sscanf(line.c_str() + at, "0x%x 0x%x", &a, &b) == 2) {
				text += StringFromFormat("_L 0x%08X 0x%08X\n", a, b);
			}
		}
	}
	const Path folder = GetSysDirectory(DIRECTORY_CHEATS);
	File::CreateFullPath(folder);
	File::WriteStringToFile(true, text, folder / (code + ".ini"));
}

CoreSettings RefreshCoreSettings(const CoreSettings &old) {
	const size_t tab = old.pointKey.find('\t');
	const std::string profile = old.pointKey.substr(0, tab), gameId = tab == std::string::npos ? "" : old.pointKey.substr(tab + 1);
	Path path;
	const char *console = nullptr;
	if (!GamePath(gameId, &path) || !(console = ConsoleOfGame(path))) {
		return old;
	}
	CoreSettings settings = CoreSettingsFor(old.system, console, path, profile, gameId);
	settings.pointKey = old.pointKey;
	settings.patches = old.patches;
	settings.point = old.point;
	for (int i = 0; i < POINTS; i++) {
		settings.points[i] = old.points[i];
	}
	const std::string state = GetState();
	json::JsonReader reader(state.data(), state.size());
	if (reader.ok()) {
		settings.cheats = ModsOf(reader.root(), gameId, path).cheats;
	}
	ApplyRemap(profile, console);
	return settings;
}

PauseInfo PSPPauseInfo() {
	PauseInfo info;
	info.console = "psp";
	info.gameId = g_pspGame;
	info.profile = g_pspProfile;
	Path path;
	if (GamePath(g_pspGame, &path)) {
		const std::string code = InfoOf(path, GameInfoFlags::PARAM_SFO)->id;
		const std::string prefix = SaveState::GetGamePrefix(g_paramSFO);
		for (const Point &point : PointsOf(g_pspProfile, path, code, nullptr, "")) {
			info.points.push_back({ point.time, point.number, SaveState::GenerateSaveSlotPath(prefix, point.number, SaveState::SCREENSHOT_EXTENSION) });
		}
	}
	return info;
}

void PSPSettingsChanged() {
	Path path;
	if (!GamePath(g_pspGame, &path)) {
		return;
	}
	ApplySettings(g_pspProfile, g_pspGame);
	ApplyRemap(g_pspProfile, "psp");
	ApplyPSPMods(g_pspGame, path, InfoOf(path, GameInfoFlags::PARAM_SFO)->id);
	g_Config.bReloadCheats = true;
	System_PostUIMessage(UIMessage::GPU_RENDER_RESIZED);
	System_PostUIMessage(UIMessage::GPU_CONFIG_CHANGED);
}

void Boot(const std::string &gameId, const std::string &profile, int point) {
	RunOnUI([gameId, profile, point] {
		Path path;
		if (!ValidProfile(profile) || !GamePath(gameId, &path)) {
			ERROR_LOG(Log::System, "Nexus: no se puede abrir '%s'", gameId.c_str());
			return;
		}
		if (profile != g_profile) {
			g_Config.Save("Nexus::Boot");
			UseProfileFolder(profile);
			g_Config.SetSearchPath(GetSysDirectory(DIRECTORY_SYSTEM));
			g_Config.UpdateIniLocation();
			ReloadConfigInPlace();
		}
		LogrosProfile(profile);
		PadStartGame();
		const char *console = ConsoleOfGame(path);
		ApplyRemap(profile, console && FindSystem(console) ? console : "psp");
		if (const System *system = console ? FindSystem(console) : nullptr) {
			CoreSettings settings = CoreSettingsFor(system, console, path, profile, gameId);
			settings.point = point;
			settings.pointKey = profile + "\t" + gameId;
			std::string tag;
			const std::string state = GetState();
			json::JsonReader reader(state.data(), state.size());
			if (reader.ok()) {
				Mods mods = ModsOf(reader.root(), gameId, path);
				settings.patches = equals(console, "ps1") || equals(console, "wii") ? std::vector<Path>() : mods.patches;
				settings.cheats = mods.cheats;
				tag = mods.tag;
			}
			for (int i = 0; i < POINTS; i++) {
				settings.points[i] = PointPath(profile, system, path, tag, i);
			}
			g_openCore = [settings](ScreenManager *manager) { manager->push(CreateCoreScreen(settings)); };
			return;
		}
		ReportPlaying("psp: " + path.GetFilename());
		ApplySettings(profile, gameId);
		// 3 y siguientes: ese hueco en concreto.
		g_Config.iAutoLoadSaveState = point < 0 ? (int)AutoLoadSaveState::OFF : point + 3;
		g_pspGame = gameId;
		g_pspProfile = profile;
		const std::string code = InfoOf(path, GameInfoFlags::PARAM_SFO)->id;
		g_pspFromPoint = false;
		if (point >= 0) {
			for (const Point &one : PointsOf(profile, path, code, nullptr, "")) {
				if (one.number == point) {
					g_pspFromPoint = true;
					PointLoaded(PointKey(profile, gameId, one.time));
				}
			}
		}
		ApplyPSPMods(gameId, path, code);
		System_PostUIMessage(UIMessage::REQUEST_GAME_BOOT, path.ToString());
	});
}

}  // namespace Nexus
