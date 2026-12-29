// Nexus Emu, por Jafeth.xn y ItsKroxz. Basado en PPSSPP. GPL 2.0 o posterior.
#include "ppsspp_config.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <vector>

#include "Common/Data/Format/JSONReader.h"
#include "Common/Data/Format/JSONWriter.h"
#include "Common/File/DirListing.h"
#include "Common/File/FileUtil.h"
#include "Common/Input/InputState.h"
#include "Common/Input/KeyCodes.h"
#include "Common/Log.h"
#include "Common/StringUtils.h"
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

namespace Nexus {

static bool g_enabled;
static Path g_base;
static std::string g_profile;
static std::atomic<bool> g_menuVisible{};
static std::function<void(bool)> g_listener;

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
		} else if (part[1] == "import") {
			printf("NEXUS import='%s'\n", ImportFile(Path(part[2])).c_str());
		} else if (part[1] == "boot") {
			Boot(part[2], part[3]);
		} else if (part[1] == "stop") {
			System_PostUIMessage(UIMessage::REQUEST_GAME_STOP);
		} else if (part[1] == "delsave") {
			printf("NEXUS delsave=%d\n", DeleteSaves(part[2], part[3]));
		} else if (part[1] == "delgame") {
			printf("NEXUS delgame=%d\n", DeleteGame(part[2]));
		} else if (part[1] == "cfg") {
			const auto &t = g_Config.GetTouchControlsConfig(DeviceOrientation::Landscape);
			printf("NEXUS dir=%s res=%d vol=%d fps=%d nick=%s dpad=%.2f,%.2f x%.2f op=%d\n", g_Config.memStickDirectory.c_str(), g_Config.iInternalResolution, g_Config.iGameVolume, g_Config.iShowStatusFlags, g_Config.sNickName.c_str(), t.touchDpad.x, t.touchDpad.y, t.touchDpad.scale, g_Config.iTouchButtonOpacity);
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
#if !PPSSPP_PLATFORM(IOS)
	RunTest();
#endif
	const Screen *top = screenManager->topScreen();
	const bool visible = !top || equals(top->tag(), "Main") || equals(top->tag(), "Logo");
	if (visible != g_menuVisible) {
		g_menuVisible = visible;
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
	// Los botones, en el orden estándar que usa el menú. L2 y R2 son gatillos y no se cambian.
	static const InputKeyCode codes[16] = {
		NKCODE_BUTTON_2, NKCODE_BUTTON_3, NKCODE_BUTTON_4, NKCODE_BUTTON_1, NKCODE_BUTTON_L1, NKCODE_BUTTON_R1, NKCODE_UNKNOWN, NKCODE_UNKNOWN,
		NKCODE_BUTTON_SELECT, NKCODE_BUTTON_START, NKCODE_BUTTON_THUMBL, NKCODE_BUTTON_THUMBR, NKCODE_DPAD_UP, NKCODE_DPAD_DOWN, NKCODE_DPAD_LEFT, NKCODE_DPAD_RIGHT,
	};
	std::map<int, InputKeyCode> remap;
	const json::JsonGet map = reader.root().getDict("map");
	for (int target = 0; map && target < 16; target++) {
		const int physical = map.getInt(std::to_string(target).c_str(), -1);
		if (physical >= 0 && physical < 16 && codes[physical] != NKCODE_UNKNOWN && codes[target] != NKCODE_UNKNOWN) {
			remap[codes[physical]] = codes[target];
		}
	}
	{
		std::lock_guard<std::mutex> guard(g_lock);
		g_remap = remap;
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

std::string GetState() {
	std::lock_guard<std::mutex> guard(g_lock);
	return g_state;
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
	if (extension == ".vpk") {
		return "vita";
	}
	if (extension == ".cue" || extension == ".bin" || extension == ".img" || extension == ".chd") {
		return "ps1";
	}
	return nullptr;
}

static void FindGames(const Path &dir, int depth, std::vector<File::FileInfo> *out) {
	std::vector<File::FileInfo> files;
	File::GetFilesInDir(dir, &files, "iso:cso:chd:pbp:vpk:cue:bin:img:");
	std::set<std::string> cues;
	for (const auto &file : files) {
		if (!file.isDirectory && file.fullName.GetFileExtension() == ".cue") {
			cues.insert(file.name.substr(0, file.name.size() - 4));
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
		// El .bin es parte del disco que describe su .cue.
		if (file.fullName.GetFileExtension() == ".bin") {
			const bool hasCue = std::any_of(cues.begin(), cues.end(), [&](const std::string &cue) { return startsWith(file.name, cue); });
			if (hasCue) {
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

static bool BelongsTo(const std::string &name, const std::string &discId) {
	return !discId.empty() && startsWith(name, discId);
}

// Las carpetas de partidas y los puntos de guardado de un juego.
static std::vector<File::FileInfo> SavesOf(const std::string &profile, const std::string &discId) {
	std::vector<File::FileInfo> saves;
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
	// Lo que se copie suelto en la carpeta de la app desde Archivos.
	std::vector<File::FileInfo> loose;
	File::GetFilesInDir(g_base, &loose, "iso:cso:chd:pbp:");
	for (const auto &file : loose) {
		if (!file.isDirectory) {
			files.push_back(file);
		}
	}

	std::vector<std::pair<std::string, std::string>> ids;  // clave, código del disco
	json::JsonWriter w(json::JsonWriter::NORMAL);
	w.begin();
	w.pushArray("games");
	for (const auto &file : files) {
		const std::string key = GameKey(file.fullName);
		const auto info = InfoOf(file.fullName, GameInfoFlags::FILE_TYPE);
		const char *console = ConsoleOf(info->fileType, file.fullName.GetFileExtension());
		if (key.empty() || !console) {
			continue;
		}
		std::string title = file.isDirectory ? file.name : file.fullName.WithReplacedExtension("").GetFilename();
		std::string code;
		if (equals(console, "psp")) {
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
		w.writeFloat("bytes", (double)info->GetSizeOnDiskInBytes());
		w.pop();
		ids.emplace_back(key, code);
	}
	w.pop();
	w.pushDict("saves");
	for (const std::string &profile : ProfileIds()) {
		w.pushDict(profile);
		for (const auto &[key, code] : ids) {
			uint64_t newest = 0;
			for (const auto &save : SavesOf(profile, code)) {
				newest = std::max(newest, (uint64_t)save.mtime);
			}
			if (newest) {
				w.writeFloat(key, (double)newest);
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

static Path UniquePath(const Path &dir, const std::string &name) {
	Path path = dir / name;
	const size_t dot = name.rfind('.');
	for (int i = 2; File::Exists(path); i++) {
		path = dir / (name.substr(0, dot) + " (" + std::to_string(i) + ")" + (dot == std::string::npos ? "" : name.substr(dot)));
	}
	return path;
}

std::string ImportFile(const Path &file) {
	const std::string extension = file.GetFileExtension();
	const std::string name = file.GetFilename();
	static const std::set<std::string> games = { ".iso", ".cso", ".chd", ".pbp", ".vpk", ".cue", ".bin", ".img" };
	const bool archive = extension == ".zip" || extension == ".7z";
	if (!archive && !games.count(extension)) {
		return name + " no es un juego que Nexus Emu reconozca.";
	}
	// El .cue nombra a su .bin, así que esos dos conservan el nombre.
	const bool keepName = extension == ".cue" || extension == ".bin" || extension == ".img";
	const Path dest = keepName ? GamesDir() / name : UniquePath(GamesDir(), name);
	if (keepName && File::Exists(dest)) {
		return name + " ya está en tu biblioteca.";
	}
	if (!File::Move(file, dest)) {
		return "No se pudo copiar " + name + ". Mira si te queda espacio.";
	}
	if (archive) {
		RunOnUI([dest] {
			ZipFileTask task{};
			task.fileName = dest;
			task.destination = GamesDir();
			task.deleteAfter = true;
			g_GameManager.InstallZipOnThread(task);
		});
	}
	return "";
}

bool DeleteGame(const std::string &gameId) {
	Path path;
	if (!startsWith(gameId, "Juegos/") || !GamePath(gameId, &path)) {
		return false;
	}
	return File::IsDirectory(path) ? File::DeleteDirRecursively(path) : File::Delete(path);
}

bool DeleteSaves(const std::string &gameId, const std::string &profile) {
	Path path;
	if (!ValidProfile(profile) || !GamePath(gameId, &path)) {
		return false;
	}
	const std::string code = InfoOf(path, GameInfoFlags::PARAM_SFO)->id;
	bool ok = true;
	for (const auto &save : SavesOf(profile, code)) {
		ok = (save.isDirectory ? File::DeleteDirRecursively(save.fullName) : File::Delete(save.fullName)) && ok;
	}
	return ok;
}

// ---- Jugar ----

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
		button->scale = 1.15f * size;
		button->x = x;
		button->y = y;
		const JsonNode *pos = positions ? positions.getArray(name) : nullptr;
		if (pos) {
			float xy[2]{ x, y };
			int i = 0;
			for (const JsonNode *value : pos->value) {
				if (i < 2 && value->value.getTag() == JSON_NUMBER) {
					xy[i++] = std::clamp((float)value->value.toNumber() / 100.0f, 0.02f, 0.98f);
				}
			}
			button->x = xy[0];
			button->y = xy[1];
		}
	}
}

static void ApplySettings() {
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
	const json::JsonGet touch = root.getDict("touch");
	ApplyTouch(touch ? touch.getDict("psp") : json::JsonGet(JSON_NULL));
}

void Boot(const std::string &gameId, const std::string &profile) {
	RunOnUI([gameId, profile] {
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
		ApplySettings();
		System_PostUIMessage(UIMessage::REQUEST_GAME_BOOT, path.ToString());
	});
}

}  // namespace Nexus
