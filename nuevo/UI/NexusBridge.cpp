// Nexus Emu, por Jafeth.xn. Basado en PPSSPP. GPL 2.0 o posterior.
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
#include "Core/Util/PathUtil.h"
#include "UI/GameInfoCache.h"
#include "UI/NexusBridge.h"
#include "UI/NexusCore.h"
#include "UI/NexusPad.h"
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
			Boot(part[2], part[3], part.size() > 4);
		} else if (part[1] == "stop") {
			System_PostUIMessage(UIMessage::REQUEST_GAME_STOP);
		} else if (part[1] == "delsave") {
			printf("NEXUS delsave=%d\n", DeleteSaves(part[2], part[3]));
		} else if (part[1] == "delgame") {
			printf("NEXUS delgame=%d\n", DeleteGame(part[2]));
		} else if (part[1] == "cfg") {
			const auto &t = g_Config.GetTouchControlsConfig(DeviceOrientation::Landscape);
			printf("NEXUS dir=%s res=%d vol=%d fps=%d nick=%s dpad=%.2f,%.2f x%.2f op=%d\n", g_Config.memStickDirectory.c_str(), g_Config.iInternalResolution, g_Config.iGameVolume, g_Config.iShowStatusFlags, g_Config.sNickName.c_str(), t.touchDpad.x, t.touchDpad.y, t.touchDpad.scale, g_Config.iTouchButtonOpacity);
		} else if (part[1] == "key" || part[1] == "unkey") {
			NativeKey(KeyInput(DEVICE_ID_KEYBOARD, (InputKeyCode)atoi(part[2].c_str()), part[1] == "key" ? KeyInputFlags::DOWN : KeyInputFlags::UP));
		} else if (part[1] == "pad" || part[1] == "unpad") {
			if (PadNow().name.empty()) {
				PadConnected("DualSense");
			}
			NativeKey(KeyInput(DEVICE_ID_PAD_0, (InputKeyCode)atoi(part[2].c_str()), part[1] == "pad" ? KeyInputFlags::DOWN : KeyInputFlags::UP));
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
	json.pushDict("pos");
	for (const auto &button : edit.buttons) {
		json.pushArray(button.name);
		json.writeFloat(std::round(button.x * 1000.0f) / 10.0f);
		json.writeFloat(std::round(button.y * 1000.0f) / 10.0f);
		json.writeFloat(std::round(button.scale * 100.0f));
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

// Los botones del mando que ha cambiado este perfil en esta consola.
static void ApplyRemap(const std::string &profile, const char *console) {
	const std::string state = GetState();
	json::JsonReader reader(state.data(), state.size());
	if (!reader.ok()) {
		return;
	}
	// Los botones, en el orden estándar que usa el menú. L2 y R2 son gatillos y no se cambian.
	static const InputKeyCode codes[16] = {
		NKCODE_BUTTON_2, NKCODE_BUTTON_3, NKCODE_BUTTON_4, NKCODE_BUTTON_1, NKCODE_BUTTON_L1, NKCODE_BUTTON_R1, NKCODE_UNKNOWN, NKCODE_UNKNOWN,
		NKCODE_BUTTON_SELECT, NKCODE_BUTTON_START, NKCODE_BUTTON_THUMBL, NKCODE_BUTTON_THUMBR, NKCODE_DPAD_UP, NKCODE_DPAD_DOWN, NKCODE_DPAD_LEFT, NKCODE_DPAD_RIGHT,
	};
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
		{ ".vpk", "vita" }, { ".nes", "nes" }, { ".sfc", "snes" }, { ".smc", "snes" }, { ".gb", "gb" }, { ".gbc", "gb" }, { ".gba", "gba" }, { ".nds", "nds" },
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
	File::GetFilesInDir(dir, &files, "iso:cso:chd:pbp:vpk:cue:bin:img:ccd:mds:mdf:nes:sfc:smc:gb:gbc:gba:nds:");
	std::set<std::string> sheets;  // Los archivos que describen un disco, sin la extensión.
	for (const auto &file : files) {
		const std::string extension = file.fullName.GetFileExtension();
		if (!file.isDirectory && (extension == ".cue" || extension == ".ccd" || extension == ".mds")) {
			sheets.insert(file.name.substr(0, file.name.size() - 4));
		}
	}
	for (const auto &file : files) {
		if (file.isDirectory) {
			if (File::Exists(file.fullName / "EBOOT.PBP")) {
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

// Las carpetas de partidas y los puntos de guardado de un juego.
static std::vector<File::FileInfo> SavesOf(const std::string &profile, const Path &game, const std::string &discId, const System *system) {
	std::vector<File::FileInfo> saves;
	if (system) {
		for (const char *extension : { ".srm", ".sav", ".state" }) {
			File::FileInfo file;
			if (File::GetFileInfo(CoreSavePath(profile, system, game, extension), &file) && file.exists) {
				file.name = CoreSavePath(profile, system, game, extension).GetFilename();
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
	File::GetFilesInDir(g_base, &loose, "iso:cso:chd:pbp:nes:sfc:smc:gb:gbc:gba:nds:");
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
		w.pushDict();
		w.writeString("id", key);
		w.writeString("t", title);
		w.writeString("c", console);
		w.writeString("code", code);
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
	// Los que tienen un punto desde el que seguir.
	w.pushDict("cont");
	for (const std::string &profile : ProfileIds()) {
		w.pushDict(profile);
		for (const auto &[key, path, code, system] : ids) {
			for (const auto &save : SavesOf(profile, path, code, system)) {
				if (endsWith(save.name, system ? ".state" : ".ppst")) {
					w.writeBool(key, true);
					break;
				}
			}
		}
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

std::string ImportFile(const Path &file) {
	const std::string extension = file.GetFileExtension();
	const std::string name = file.GetFilename();
	static const std::set<std::string> games = { ".iso", ".cso", ".chd", ".pbp", ".vpk", ".cue", ".bin", ".img", ".ccd", ".sub", ".mds", ".mdf",
		".nes", ".sfc", ".smc", ".gb", ".gbc", ".gba", ".nds" };
	const bool archive = extension == ".zip" || extension == ".7z";
	if (extension == ".rar") {
		return "Nexus Emu no abre archivos .rar. Descomprímelo en Archivos y añade el juego.";
	}
	if (!archive && !games.count(extension)) {
		return name + " no es un juego que Nexus Emu reconozca.";
	}
	// El .cue nombra a su .bin, así que esos dos conservan el nombre.
	static const std::set<std::string> parts = { ".cue", ".bin", ".img", ".ccd", ".sub", ".mds", ".mdf" };
	const bool keepName = parts.count(extension) != 0;
	if (extension == ".iso" || extension == ".chd") {
		const IdentifiedFileType type = InfoOf(file, GameInfoFlags::FILE_TYPE)->fileType;
		if (type == IdentifiedFileType::PS2_ISO || type == IdentifiedFileType::PS3_ISO) {
			return name + " parece de PS2 o PS3, y Nexus Emu no las emula.";
		}
	}
	if (archive) {
		// PPSSPP no conoce los cartuchos, así que esos se sacan aquí.
		const int found = ExtractCartridges(file, extension == ".7z");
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
			return "No se pudo sacar el juego de " + name + ". Descomprímelo en Archivos y añade lo que hay dentro.";
		}
	}
	return "";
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
static void TouchPosition(const json::JsonGet &positions, const char *name, float x, float y, float xy[3]) {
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
			}
		}
	}
}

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
		TouchPosition(positions, name, x, y, xy);
		button->x = xy[0];
		button->y = xy[1];
		button->scale = PSP_SCALE * size * xy[2];
	}
	g_pspTouchSize = size;
}

// El editor de PPSSPP, el que sale en la pausa de PSP.
void PSPTouchEdited(const TouchControlConfig &config) {
	if (!g_enabled) {
		return;
	}
	TouchEdit edit;
	edit.console = "psp";
	const std::pair<const char *, const ConfigTouchPos *> buttons[] = {
		{ "l", &config.touchLKey }, { "r", &config.touchRKey }, { "dp", &config.touchDpad }, { "bt", &config.touchActionButtonCenter },
		{ "ls", &config.touchAnalogStick }, { "se", &config.touchSelectKey }, { "st", &config.touchStartKey },
	};
	for (const auto &[name, pos] : buttons) {
		edit.buttons.push_back({ name, pos->x, pos->y, pos->scale / (PSP_SCALE * g_pspTouchSize) });
	}
	TouchEdited(edit);
}

// Las demás consolas no pasan por la configuración de PPSSPP: tienen su propia pantalla.
static CoreSettings CoreSettingsFor(const System *system, const char *console, const Path &game, const std::string &profile) {
	CoreSettings core;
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
	core.saveState = CoreSavePath(profile, system, game, ".state");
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
	json::JsonGet touch(JSON_NULL), positions(JSON_NULL);
	if (reader.ok()) {
		const json::JsonGet root = reader.root();
		if (const json::JsonGet g = root.getDict("g")) {
			core.hires = atoi(g.getStringOr("res", "2x")) > 1;
			const std::string filter = g.getStringOr("fil", "Suave");
			core.smooth = filter == "Suave";
			core.scanlines = filter == "CRT";
			const std::string aspect = g.getStringOr("asp", "Original");
			core.aspect = aspect == "Estirada" ? 1 : aspect == "Completa" ? 2 : 0;
			core.showFps = g.getBoolOr("fps", false);
		}
		if (const json::JsonGet a = root.getDict("a")) {
			core.volume = a.getBoolOr("mute", false) ? 0.0f : std::clamp(a.getInt("vol", 100), 0, 100) / 100.0f;
		}
		if (const json::JsonGet sys = root.getDict("sys")) {
			core.resume = sys.getBoolOr("resume", true);
		}
		touch = ProfileConsole(reader, profile, "touch", console);
	}
	if (touch) {
		core.touchSize = std::clamp(touch.getInt("size", 100), 60, 150) / 100.0f;
		core.touchOpacity = std::clamp(touch.getInt("op", 75), 10, 100) / 100.0f;
		positions = touch.getDict("pos");
	}
	const TouchPlace *places = TouchPlaces(system);
	for (int i = 0; i < TOUCH_BUTTONS; i++) {
		float place[3];
		TouchPosition(positions, places[i].name, places[i].x, places[i].y, place);
		core.touchPos[i][0] = place[0];
		core.touchPos[i][1] = place[1];
		core.touchScale[i] = place[2];
	}
	return core;
}

static void ApplySettings(const std::string &profile) {
	const std::string state = GetState();
	json::JsonReader reader(state.data(), state.size());
	if (!reader.ok()) {
		return;
	}
	const json::JsonGet root = reader.root();
	if (const json::JsonGet g = root.getDict("g")) {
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
		g_Config.iShowStatusFlags = g.getBoolOr("fps", false) ? (int)ShowStatusFlags::FPS_COUNTER : 0;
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
	ApplyTouch(ProfileConsole(reader, profile, "touch", "psp"));
}

void Boot(const std::string &gameId, const std::string &profile, bool fresh) {
	RunOnUI([gameId, profile, fresh] {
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
		PadStartGame();
		const char *console = ConsoleOfGame(path);
		ApplyRemap(profile, console && FindSystem(console) ? console : "psp");
		if (const System *system = console ? FindSystem(console) : nullptr) {
			CoreSettings settings = CoreSettingsFor(system, console, path, profile);
			settings.fresh = fresh;
			g_openCore = [settings](ScreenManager *manager) { manager->push(CreateCoreScreen(settings)); };
			return;
		}
		ReportPlaying("psp: " + path.GetFilename());
		ApplySettings(profile);
		if (fresh) {
			g_Config.iAutoLoadSaveState = (int)AutoLoadSaveState::OFF;
		}
		System_PostUIMessage(UIMessage::REQUEST_GAME_BOOT, path.ToString());
	});
}

}  // namespace Nexus
