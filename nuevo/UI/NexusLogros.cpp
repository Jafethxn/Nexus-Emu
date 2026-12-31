// Nexus Emu, por Jafeth.xn. GPL 2.0 o posterior.
#include "UI/NexusLogros.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

#include "Common/Data/Format/JSONWriter.h"
#include "Common/File/FileUtil.h"
#include "Common/Log.h"
#include "ppsspp_config.h"
#include "Core/Config.h"
#include "Core/RetroAchievements.h"

#include "ext/libchdr/include/libchdr/chd.h"
#include "ext/rcheevos/include/rc_client.h"
#include "ext/rcheevos/include/rc_consoles.h"
#include "ext/rcheevos/include/rc_hash.h"
#include "ext/rcheevos/src/libretro/rc_libretro.h"

namespace Nexus {

// ---- La memoria ----

static LogrosMotor g_motor{};
static std::vector<retro_memory_descriptor> g_descriptors;
static rc_libretro_memory_regions_t g_regions{};
static uint32_t g_console = 0;
static bool g_playing = false, g_mapReady = false;
static int g_frames = 0;
static uint64_t g_wiiFrame = 0;
static bool g_found = false;           // El motor ya tiene su memoria preparada.
static std::string g_hash, g_title;    // El juego, hasta que se le pueda pedir a RetroAchievements.
static std::mutex g_mapLock;  // rc_client también lee al cargar el juego, desde el hilo de la app.

static void CoreMemory(uint32_t id, rc_libretro_core_memory_info_t *info) {
	info->data = (uint8_t *)g_motor.data(id);
	info->size = info->data ? g_motor.size(id) : 0;
	g_found = g_found || info->size != 0;
}

static bool BuildMap() {
	rc_libretro_memory_destroy(&g_regions);
	g_regions = {};
	g_found = !g_descriptors.empty();
	retro_memory_map map{ g_descriptors.data(), (unsigned)g_descriptors.size() };
	return rc_libretro_memory_init(&g_regions, g_descriptors.empty() ? nullptr : &map, &CoreMemory, g_console) != 0;
}

static uint32_t Read(uint32_t address, uint8_t *buffer, uint32_t size) {
	std::lock_guard<std::mutex> guard(g_mapLock);
	if (!g_playing) {
		return 0;
	}
	if (g_motor.wii) {
		return g_motor.wii(address, buffer, size);
	}
	return g_mapReady ? rc_libretro_memory_read(&g_regions, address, buffer, size) : 0;
}

void LogrosMap(const retro_memory_map *map) {
	std::lock_guard<std::mutex> guard(g_mapLock);
	g_descriptors.assign(map->descriptors, map->descriptors + map->num_descriptors);
	g_mapReady = false;
	g_frames = 0;
}

// ---- La huella de cada juego ----

// Los .chd de PS1: rcheevos sabe leer .cue y .bin, pero no estos.
struct ChdTrack {
	chd_file *chd;
	std::vector<uint8_t> hunk;
	uint32_t hunkIndex = ~0u, unit, perHunk;
	int header;  // Lo que hay antes de los datos en cada sector.
};

static void *ChdOpen(const char *path, uint32_t track, const rc_hash_iterator *iterator) {
	const size_t length = strlen(path);
	if (length < 4 || strcasecmp(path + length - 4, ".chd")) {
		rc_hash_cdreader normal{};
		rc_hash_get_default_cdreader(&normal);
		void *handle = normal.open_track_iterator ? normal.open_track_iterator(path, track, iterator) : normal.open_track(path, track);
		return handle ? new std::pair<ChdTrack *, void *>(nullptr, handle) : nullptr;
	}
	if (track != 1 && track != RC_HASH_CDTRACK_FIRST_DATA) {
		return nullptr;
	}
	chd_file *chd = nullptr;
	if (chd_open(path, CHD_OPEN_READ, nullptr, &chd) != CHDERR_NONE) {
		return nullptr;
	}
	char meta[256]{}, type[32]{};
	uint32_t got = 0;
	int number = 0;
	if (chd_get_metadata(chd, CDROM_TRACK_METADATA2_TAG, 0, meta, sizeof(meta) - 1, &got, nullptr, nullptr) != CHDERR_NONE &&
		chd_get_metadata(chd, CDROM_TRACK_METADATA_TAG, 0, meta, sizeof(meta) - 1, &got, nullptr, nullptr) != CHDERR_NONE) {
		chd_close(chd);
		return nullptr;
	}
	sscanf(meta, "TRACK:%d TYPE:%31s", &number, type);
	auto *open = new ChdTrack;
	open->chd = chd;
	const chd_header *header = chd_get_header(chd);
	open->hunk.resize(header->hunkbytes);
	open->unit = header->unitbytes ? header->unitbytes : 2448;
	open->perHunk = std::max(1u, header->hunkbytes / open->unit);
	open->header = !strcmp(type, "MODE1_RAW") ? 16 : !strcmp(type, "MODE2_RAW") ? 24 : !strcmp(type, "MODE2_FORM_MIX") ? 8 : 0;
	return new std::pair<ChdTrack *, void *>(open, nullptr);
}

static size_t ChdRead(void *handle, uint32_t sector, void *buffer, size_t size) {
	auto *both = (std::pair<ChdTrack *, void *> *)handle;
	if (!both->first) {
		rc_hash_cdreader normal{};
		rc_hash_get_default_cdreader(&normal);
		return normal.read_sector(both->second, sector, buffer, size);
	}
	ChdTrack &track = *both->first;
	const uint32_t index = sector / track.perHunk;
	if (index != track.hunkIndex) {
		if (chd_read(track.chd, index, track.hunk.data()) != CHDERR_NONE) {
			return 0;
		}
		track.hunkIndex = index;
	}
	size = std::min(size, (size_t)2048);
	memcpy(buffer, track.hunk.data() + (size_t)(sector % track.perHunk) * track.unit + track.header, size);
	return size;
}

static void ChdClose(void *handle) {
	auto *both = (std::pair<ChdTrack *, void *> *)handle;
	if (both->first) {
		chd_close(both->first->chd);
		delete both->first;
	} else {
		rc_hash_cdreader normal{};
		rc_hash_get_default_cdreader(&normal);
		normal.close_track(both->second);
	}
	delete both;
}

static uint32_t ChdFirst(void *handle) {
	auto *both = (std::pair<ChdTrack *, void *> *)handle;
	if (both->first) {
		return 0;
	}
	rc_hash_cdreader normal{};
	rc_hash_get_default_cdreader(&normal);
	return normal.first_track_sector(both->second);
}

// Los discos de Wii los abre su motor, que entiende .rvz, .wbfs y los demás.
struct WiiDisc {
	void *disc;
	int64_t at;
};
static LogrosMotor g_hashMotor{};
static void *WiiOpen(const char *path) {
	void *disc = g_hashMotor.discOpen(path);
	return disc ? new WiiDisc{ disc, 0 } : nullptr;
}
static void WiiSeek(void *handle, int64_t offset, int origin) {
	auto *file = (WiiDisc *)handle;
	file->at = offset + (origin == SEEK_CUR ? file->at : origin == SEEK_END ? (int64_t)g_hashMotor.discSize(file->disc) : 0);
}
static int64_t WiiTell(void *handle) { return ((WiiDisc *)handle)->at; }
static size_t WiiRead(void *handle, void *buffer, size_t size) {
	auto *file = (WiiDisc *)handle;
	const size_t got = g_hashMotor.discRead(file->disc, file->at, buffer, size);
	file->at += got;
	return got;
}
static void WiiClose(void *handle) {
	g_hashMotor.discClose(((WiiDisc *)handle)->disc);
	delete (WiiDisc *)handle;
}

static uint32_t ConsoleId(const char *console, const void *rom, size_t size) {
	if (!strcmp(console, "gb")) {
		return size > 0x143 && (((const uint8_t *)rom)[0x143] & 0x80) ? RC_CONSOLE_GAMEBOY_COLOR : RC_CONSOLE_GAMEBOY;
	}
	static const std::pair<const char *, uint32_t> ids[] = {
		{ "ps1", RC_CONSOLE_PLAYSTATION }, { "nes", RC_CONSOLE_NINTENDO }, { "snes", RC_CONSOLE_SUPER_NINTENDO }, { "n64", RC_CONSOLE_NINTENDO_64 },
		{ "gba", RC_CONSOLE_GAMEBOY_ADVANCE }, { "nds", RC_CONSOLE_NINTENDO_DS },
	};
	for (const auto &[name, id] : ids) {
		if (!strcmp(console, name)) {
			return id;
		}
	}
	return !strncmp(console, "wii", 3) ? RC_CONSOLE_WII : 0;
}

void LogrosStart(const char *console, const Path &game, const void *rom, size_t romSize, const LogrosMotor &motor) {
	if (!Achievements::IsLoggedIn() && !Achievements::IsLoggingIn()) {
		return;  // Sin cuenta no se hace nada de esto.
	}
	const uint32_t id = ConsoleId(console, rom, romSize);
	const std::string path = game.ToString();
	char hash[33]{};
	rc_hash_iterator_t iterator{};
	rc_hash_initialize_iterator(&iterator, path.c_str(), (const uint8_t *)rom, romSize);
	if (id == RC_CONSOLE_PLAYSTATION) {
		iterator.callbacks.cdreader = { nullptr, &ChdRead, &ChdClose, &ChdFirst, &ChdOpen };
	} else if (id == RC_CONSOLE_WII && motor.discOpen) {
		g_hashMotor = motor;
		iterator.callbacks.filereader = { &WiiOpen, &WiiSeek, &WiiTell, &WiiRead, &WiiClose };
	}
	const bool ok = rc_hash_generate(hash, id, &iterator) != 0;
	rc_hash_destroy_iterator(&iterator);
	INFO_LOG(Log::Achievements, "Nexus: huella de '%s' (%s): %s", game.GetFilename().c_str(), console, ok ? hash : "no se pudo");
#if !PPSSPP_PLATFORM(IOS)
	if (!ok && getenv("NEXUS_RA")) {
		strcpy(hash, "00000000000000000000000000000000");  // Mis programas de prueba no son discos.
	} else
#endif
	if (!ok) {
		return;
	}
	{
		std::lock_guard<std::mutex> guard(g_mapLock);
		g_motor = motor;
		g_console = id;
		g_playing = true;
		g_mapReady = BuildMap();
		g_frames = 0;
	}
	g_hash = hash;
	g_title = game.WithReplacedExtension("").GetFilename();
}

void LogrosFrame() {
	if (!g_playing) {
		return;
	}
	g_frames++;
	if (!g_motor.wii && (g_frames <= 3 || (!g_found && g_frames < 600))) {
		// Algunos motores no tienen su memoria preparada hasta que el juego arranca.
		std::lock_guard<std::mutex> guard(g_mapLock);
		g_mapReady = BuildMap();
	}
	if (!g_hash.empty() && g_frames >= 3 && (g_motor.wii || g_found)) {
		// Ahora, y no antes: al cargarse, los logros que leen donde no hay memoria se apagan.
		Achievements::SetForeignGame(g_hash, g_title, &Read);
		g_hash.clear();
	}
	int times = 1;
	if (g_motor.wiiFrames) {
		// Su motor va por su cuenta: si va lento, aquí no se cuentan fotogramas de más.
		const uint64_t now = g_motor.wiiFrames();
		times = now > g_wiiFrame ? (int)std::min<uint64_t>(now - g_wiiFrame, 4) : 0;
		g_wiiFrame = now;
	}
	while (times-- > 0) {
		Achievements::FrameUpdate();
	}
}

void LogrosReset() {
	if (g_playing) {
		Achievements::SetProgress("");
	}
}

void LogrosStop() {
	{
		std::lock_guard<std::mutex> guard(g_mapLock);
		if (!g_playing) {
			g_descriptors.clear();
			return;
		}
		g_playing = g_mapReady = false;
		g_hash.clear();
		rc_libretro_memory_destroy(&g_regions);
		g_regions = {};
		g_descriptors.clear();
	}
	Achievements::UnloadGame();
}

void LogrosSave(const Path &file) {
	const std::string data = g_playing ? Achievements::Progress() : "";
	if (data.empty()) {
		File::Delete(file, true);
	} else {
		File::WriteDataToFile(false, data.data(), data.size(), file);
	}
}

void LogrosLoad(const Path &file) {
	if (g_playing) {
		std::string data;
		if (File::Exists(file)) {
			File::ReadBinaryFileToString(file, &data);
		}
		Achievements::SetProgress(data);
	}
}

// ---- El menú ----

void LogrosLogin(const std::string &user, const std::string &password) {
	Achievements::LoginAsync(user.c_str(), password.c_str());
}

void LogrosLogout() {
	if (Achievements::GetClient()) {
		Achievements::Logout();
	}
}

std::string LogrosJSON() {
	json::JsonWriter w;
	w.begin();
	rc_client_t *client = Achievements::GetClient();
	const rc_client_user_t *user = client ? rc_client_get_user_info(client) : nullptr;
	w.writeBool("busy", Achievements::IsLoggingIn());
	w.writeBool("token", Achievements::HasToken());
	w.writeString("err", Achievements::PasswordError());
	if (user) {
		w.writeString("user", user->display_name ? user->display_name : user->username);
		w.writeInt("pts", (int)user->score_casual);
	}
	const rc_client_game_t *game = user && Achievements::IsActive() ? rc_client_get_game_info(client) : nullptr;
	if (game) {
		rc_client_user_game_summary_t sum{};
		rc_client_get_user_game_summary(client, &sum);
		w.pushDict("game");
		w.writeString("t", game->title ? game->title : "");
		w.writeInt("n", (int)sum.num_unlocked_achievements);
		w.writeInt("of", (int)sum.num_promoted_achievements);
		w.writeInt("p", (int)sum.points_unlocked);
		w.writeInt("pof", (int)sum.points_available);
		w.pushArray("l");
		rc_client_achievement_list_t *list = rc_client_create_achievement_list(client, RC_CLIENT_ACHIEVEMENT_CATEGORY_PROMOTED, RC_CLIENT_ACHIEVEMENT_LIST_GROUPING_LOCK_STATE);
		for (uint32_t i = 0; list && i < list->num_buckets; i++) {
			for (uint32_t k = 0; k < list->buckets[i].num_achievements; k++) {
				const rc_client_achievement_t *one = list->buckets[i].achievements[k];
				const bool won = one->unlocked != 0;
				const char *badge = won ? one->badge_url : one->badge_locked_url;
				w.pushDict();
				w.writeString("t", one->title ? one->title : "");
				w.writeString("d", one->description ? one->description : "");
				w.writeInt("p", (int)one->points);
				w.writeBool("u", won);
				w.writeString("m", one->measured_progress);
				w.writeString("b", badge ? badge : "");
				w.pop();
			}
		}
		if (list) {
			rc_client_destroy_achievement_list(list);
		}
		w.pop();
		w.pop();
	}
	w.end();
	return w.str();
}

}  // namespace Nexus
