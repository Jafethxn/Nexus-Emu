// Nexus Emu, por Jafeth.xn. GPL 2.0 o posterior.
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
#include "UI/NexusPad.h"
#include "UI/NexusReport.h"

#include "ext/nexus/libretro.h"

namespace Nexus {

// ---- Las consolas ----

enum TouchButton { TB_L1, TB_L2, TB_R1, TB_R2, TB_DPAD, TB_FACE, TB_LEFT, TB_RIGHT, TB_SELECT, TB_START, TB_MENU, TB_COUNT };
static constexpr uint32_t Bit(int id) { return 1u << id; }

enum class Faces { SHAPES, FOUR, TWO };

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
};

static constexpr uint32_t BASIC = Bit(TB_DPAD) | Bit(TB_FACE) | Bit(TB_SELECT) | Bit(TB_START);
static constexpr uint32_t SHOULDERS = BASIC | Bit(TB_L1) | Bit(TB_R1);

// Los sitios son los mismos que LAY en assets/nexus/ajustes.js.
#define PLACES(l, r, dp, bt, y) { { "l", l, 0.08f }, { "l2", 0.17f, 0.08f }, { "r", r, 0.08f }, { "r2", 0.83f, 0.08f }, { "dp", dp, y }, \
	{ "bt", bt, y }, { "ls", 0.09f, 0.82f }, { "rs", 0.91f, 0.82f }, { "se", 0.24f, 0.94f }, { "st", 0.76f, 0.94f } }

static const System g_systems[] = {
	{ "ps1", "PS1", "pcsx_rearmed_libretro", Bit(TB_MENU) - 1, Faces::SHAPES, 4.0f / 3.0f, false, {
		{ "pcsx_rearmed_rgb32_output", "enabled" }, { "pcsx_rearmed_memcard2", "none" }, { "pcsx_rearmed_vibration", "disabled" },
		{ "pcsx_rearmed_display_fps_v2", "disabled" }, { "pcsx_rearmed_frameskip_type", "disabled" }, { "pcsx_rearmed_drc", "disabled" },
	}, PLACES(0.07f, 0.93f, 0.09f, 0.91f, 0.46f) },
	{ "nes", "NES", "fceumm_libretro", BASIC, Faces::TWO, 4.0f / 3.0f, false, {}, PLACES(0.10f, 0.90f, 0.10f, 0.90f, 0.60f) },
	{ "snes", "SNES", "bsnes_libretro", SHOULDERS, Faces::FOUR, 4.0f / 3.0f, false, {}, PLACES(0.10f, 0.90f, 0.10f, 0.90f, 0.55f) },
	{ "gb", "GB", "mgba_libretro", BASIC, Faces::TWO, 10.0f / 9.0f, false, {}, PLACES(0.10f, 0.90f, 0.10f, 0.90f, 0.60f) },
	{ "gba", "GBA", "mgba_libretro", SHOULDERS, Faces::TWO, 3.0f / 2.0f, false, {}, PLACES(0.10f, 0.90f, 0.10f, 0.90f, 0.60f) },
	{ "nds", "NDS", "melonds_libretro", SHOULDERS, Faces::FOUR, 4.0f / 3.0f, true, {
		{ "melonds_console_mode", "DS" }, { "melonds_boot_directly", "enabled" }, { "melonds_screen_layout", "Top/Bottom" }, { "melonds_screen_gap", "0" },
		{ "melonds_touch_mode", "Touch" }, { "melonds_threaded_renderer", "enabled" }, { "melonds_jit_enable", "disabled" }, { "melonds_opengl_renderer", "disabled" },
	}, PLACES(0.07f, 0.93f, 0.08f, 0.92f, 0.62f) },
};

const System *FindSystem(std::string_view name) {
	for (const System &system : g_systems) {
		if (name == system.name) {
			return &system;
		}
	}
	return nullptr;
}

const char *SystemFolder(const System *system) { return system->folder; }
const TouchPlace *TouchPlaces(const System *system) { return system->places; }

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
		found = loaded.emplace(library, api).first;
	}
	*out = &found->second;
	return "";
}

enum class Order { NONE, SAVE, LOAD, RESET, DISC };

// Solo puede haber uno: los motores guardan su estado en variables globales.
class Core {
public:
	explicit Core(const CoreSettings &settings) : settings_(settings) {}
	~Core() { Stop(); }

	void Start() {
		pthread_attr_t attr;
		pthread_attr_init(&attr);
		pthread_attr_setstacksize(&attr, 8 * 1024 * 1024);  // En iOS los hilos traen solo medio mega.
		started_ = pthread_create(&thread_, &attr, [](void *self) -> void * {
			SetCurrentThreadName("NexusCore");
			((Core *)self)->Run();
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

	void Give(Order order, int disc = 0) {
		orderDisc_ = disc;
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
		if (!strcmp(variable->key, "pcsx_rearmed_neon_enhancement_enable")) {
			variable->value = settings_.hires ? "enabled" : "disabled";
			return true;
		}
		for (const auto &[key, value] : settings_.system->options) {
			if (!strcmp(variable->key, key)) {
				variable->value = value;
				return true;
			}
		}
		return false;  // El resto, como venga de serie.
	}

	static bool OnRumble(unsigned port, enum retro_rumble_effect effect, uint16_t strength) {
		if (port == 0) {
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
		case RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE:
			((retro_rumble_interface *)data)->set_rumble_state = &OnRumble;
			return true;
		case RETRO_ENVIRONMENT_SET_GEOMETRY:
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
		out.resize((size_t)width * height);
		for (unsigned y = 0; y < height; y++) {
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
			return 0;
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
		std::vector<uint8_t> state(api_->retro_serialize_size());
		return !state.empty() && api_->retro_serialize(state.data(), state.size()) && WriteFile(settings_.saveState, state.data(), state.size());
	}

	bool LoadState() {
		std::string state;
		return File::ReadBinaryFileToString(settings_.saveState, &state) && api_->retro_unserialize(state.data(), state.size());
	}

	void Obey(Order order) {
		switch (order) {
		case Order::SAVE:
			Notice(SaveState() ? "Punto guardado" : "No se pudo guardar");
			break;
		case Order::LOAD:
			Notice(LoadState() ? "Punto cargado" : "No hay ningún punto guardado");
			break;
		case Order::RESET:
			api_->retro_reset();
			break;
		case Order::DISC: {
			const int disc = orderDisc_;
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

	void Run() {
		self_ = this;
		saveDir_ = settings_.memoryCard.NavigateUp().ToString();
		File::CreateFullPath(settings_.memoryCard.NavigateUp());
		const std::string problem = LoadLibrary(settings_.system->library, &api_);
		if (!problem.empty()) {
			SetError(problem);
			return;
		}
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
		const bool ps1 = !strcmp(settings_.system->name, "ps1");
		if (!ps1) {
			// Los discos se leen poco a poco. Los cartuchos, de una vez.
			File::ReadBinaryFileToString(settings_.game, &rom);
			info.data = rom.data();
			info.size = rom.size();
		}
		if (!api_->retro_load_game(&info)) {
			SetError(ps1 ? "Este disco no se puede abrir. Si es un .cue, su .bin tiene que estar también en la biblioteca." : "Este juego no se puede abrir. Puede que el archivo esté incompleto.");
			api_->retro_deinit();
			return;
		}
		if (ps1) {
			api_->retro_set_controller_port_device(0, RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_ANALOG, 1));  // DualShock
		}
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
		rate_ = av.timing.fps;
		soundRate_ = av.timing.sample_rate;
		System_AudioPushSamples(nullptr, 0, 0.0f);

		bool resume = settings_.resume && !settings_.fresh && File::Exists(settings_.saveState);
		double next = time_now_d(), second = next;
		int count = 0, total = 0;
		bool waiting = false;
		while (!quit_) {
			const Order order = order_.exchange(Order::NONE);
			if (order != Order::NONE) {
				Obey(order);
			}
			if (paused || time_now_d() - lastSeen > 0.5) {
				if (!waiting) {
					waiting = true;
					Rumble(0.0f);
					SaveCard();  // Por si iOS cierra la app mientras está detrás.
				}
				std::this_thread::sleep_for(std::chrono::milliseconds(8));
				next = second = time_now_d();
				count = 0;
				continue;
			}
			if (waiting || total == 0) {
				// Una reserva de unos 40 ms, para que el sonido no se corte mientras se llena sola.
				static const int32_t silence[SOUND_BLOCK * 2]{};
				for (int i = 0; i < 4; i++) {
					System_AudioPushSamples(silence, 440, 1.0f);
				}
			}
			waiting = false;
			api_->retro_run();
			PushSound();
			frames = ++total;
			if (resume && total == 2) {
				resume = false;  // El motor necesita haber arrancado antes de cargar.
				if (!LoadState()) {
					WARN_LOG(Log::System, "Motor: el punto guardado no vale");
				}
			}
			if (total % 300 == 0) {
				ReportTick();
				SaveCard();
			}
			double now = time_now_d();
			count++;
			if (now - second >= 1.0) {
				fps = (int)std::lround(count / (now - second));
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
		SaveCard();
		LogLine(RETRO_LOG_INFO, "fin, %d fotogramas, sonido hasta %d\n", total, peak_);
		Rumble(0.0f);
		api_->retro_unload_game();
		api_->retro_deinit();
		System_AudioPushSamples(nullptr, 0, 0.0f);
	}

	const CoreSettings settings_;
	std::string saveDir_;
	pthread_t thread_{};
	bool started_ = false;
	std::atomic<bool> quit_{};
	std::atomic<Order> order_{ Order::NONE };
	std::atomic<int> orderDisc_{};

	// Solo en el hilo del motor.
	std::vector<uint32_t> drawing_;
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
	int frameWidth_ = 0;
	int frameHeight_ = 0;
	bool frameNew_ = false;
	std::string error_;
	std::string notice_;
};

Core *Core::self_;

// ---- La pantalla ----

// Anchos en partes de la pantalla. Los mismos que TB en assets/nexus/ajustes.js.
static const float g_widths[TB_COUNT] = { 0.11f, 0.11f, 0.11f, 0.11f, 0.15f, 0.16f, 0.12f, 0.12f, 0.08f, 0.08f, 0.06f };
static const float g_ratios[TB_COUNT] = { 0.467f, 0.467f, 0.467f, 0.467f, 1.0f, 1.0f, 1.0f, 1.0f, 0.4f, 0.4f, 0.7f };

class CoreScreen : public UIScreen {
public:
	explicit CoreScreen(const CoreSettings &settings) : settings_(settings), core_(settings) {
		SetCorePlaying(true);
		ReportPlaying(std::string(settings.system->name) + ": " + settings.game.GetFilename());
		core_.lastSeen = time_now_d();
		core_.Start();
	}
	~CoreScreen() override {
		core_.Stop();
		SetCorePlaying(false);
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

	void sendMessage(UIMessage message, const char *value) override {
		UIScreen::sendMessage(message, value);
		if (message == UIMessage::REQUEST_GAME_STOP) {
			TriggerFinish(DR_OK);
		} else if (message == UIMessage::LOST_FOCUS || message == UIMessage::APP_RESUMED) {
			ReleaseAll();
		}
	}

	void update() override {
		UpdateUIState(menu_ ? UISTATE_PAUSEMENU : UISTATE_INGAME);
		core_.lastSeen = time_now_d();
		if (!failed_ && !core_.Error().empty()) {
			failed_ = true;
			SetMenu(true);
		}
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
			if (settings_.system->twoScreens && !OnButton(touch.x, touch.y) && lower_.Contains(touch.x, touch.y)) {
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
			if (finger.button != TB_LEFT && finger.button != TB_RIGHT && finger.button != TB_DPAD && finger.button != STYLUS) {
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
		LinearLayout *list = root_->Add(new LinearLayout(ORIENT_VERTICAL, new AnchorLayoutParams(340.0f, WRAP_CONTENT, g_display.dp_xres * 0.5f, g_display.dp_yres * 0.5f, NONE, NONE, Centering::Both)));
		list->SetSpacing(6.0f);
		if (failed_) {
			list->Add(new TextView(core_.Error(), ALIGN_CENTER | FLAG_WRAP_TEXT, true, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT)));
		} else {
			list->Add(new Choice("Seguir jugando"))->OnClick.Add([this](EventParams &) { SetMenu(false); });
			list->Add(new Choice("Guardar punto"))->OnClick.Add([this](EventParams &) { core_.Give(Order::SAVE); SetMenu(false); });
			list->Add(new Choice("Cargar punto"))->OnClick.Add([this](EventParams &) { core_.Give(Order::LOAD); SetMenu(false); });
			for (int i = 0; i < (int)settings_.discs.size(); i++) {
				list->Add(new Choice("Poner el disco " + std::to_string(i + 1)))->OnClick.Add([this, i](EventParams &) { core_.Give(Order::DISC, i); SetMenu(false); });
			}
			list->Add(new Choice("Mover los botones"))->OnClick.Add([this](EventParams &) { StartEdit(); });
			list->Add(new Choice("Reiniciar"))->OnClick.Add([this](EventParams &) { core_.Give(Order::RESET); SetMenu(false); });
		}
		list->Add(new Choice("Salir al menú"))->OnClick.Add([this](EventParams &) { TriggerFinish(DR_OK); });
	}

	void DrawBackground(UIContext &dc) override {
		const Bounds screen = dc.GetBounds();
		screen_ = screen;
		dc.Flush();
		dc.FillRect(UI::Drawable(0xFF000000), screen);
		dc.Flush();
		DrawGame(dc, screen);
		if (editing_) {
			dc.FillRect(UI::Drawable(0x90000000), screen);
			dc.Flush();
			DrawTouch(dc);
			return;
		}
		if (menu_) {
			dc.FillRect(UI::Drawable(0xC0000000), screen);
			dc.Flush();
			return;
		}
		if (PadInUse()) {
			DrawPad(dc, screen);
		} else {
			DrawTouch(dc);
		}
		const FontStyle &font = dc.GetTheme().uiFont;
		if (settings_.showFps) {
			dc.DrawTextShadow(font, std::to_string(core_.fps) + " FPS", screen.x + screen.w * 0.24f, screen.y + 8.0f, 0xFFFFFFFF);
		}
		if (time_now_d() < noticeUntil_) {
			dc.DrawTextShadow(font, notice_, screen.centerX(), screen.y2() - 40.0f, 0xFFFFFFFF, ALIGN_CENTER);
		}
		dc.Flush();
	}

private:
	static constexpr int MAX_FINGERS = 10;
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

	Bounds BoundsOf(int button) const {
		// El botón del menú no se mueve: tiene que encontrarse siempre.
		const float cx = button == TB_MENU ? 0.5f : settings_.touchPos[button][0], cy = button == TB_MENU ? 0.06f : settings_.touchPos[button][1];
		const float w = g_widths[button] * screen_.w * (button == TB_MENU ? 1.0f : settings_.touchSize * settings_.touchScale[button]);
		const float h = w * g_ratios[button];
		return Bounds::FromCenterWH(screen_.x + cx * screen_.w, screen_.y + cy * screen_.h, w, h);
	}

	bool Has(int button) const { return button == TB_MENU || (settings_.system->touch & Bit(button)); }

	int Hit(float x, float y) const {
		int best = -1;
		float bestDistance = 1.0f;
		for (int i = 0; i < TB_COUNT; i++) {
			if (!Has(i)) {
				continue;
			}
			const Bounds b = BoundsOf(i);
			const float grow = i == TB_MENU ? 1.0f : 1.3f;  // Un poco más de lo que se ve, que el dedo tapa.
			const float distance = std::max(std::fabs(x - b.centerX()) / (b.w * 0.5f * grow), std::fabs(y - b.centerY()) / (b.h * 0.5f * grow));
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

	// ---- Mover los botones en medio de la partida ----

	void StartEdit() {
		editing_ = true;
		selected_ = -1;
		dragging_ = false;
		RecreateViews();
	}

	void FinishEdit() {
		TouchEdit edit;
		edit.console = settings_.system->name;
		for (int i = 0; i < TOUCH_BUTTONS; i++) {
			if (Has(i)) {
				edit.buttons.push_back({ TouchPlaces(settings_.system)[i].name, settings_.touchPos[i][0], settings_.touchPos[i][1], settings_.touchScale[i] });
			}
		}
		TouchEdited(edit);
		editing_ = false;
		SetMenu(false);
	}

	void CreateEditViews() {
		using namespace UI;
		LinearLayout *bar = root_->Add(new LinearLayout(ORIENT_VERTICAL, new AnchorLayoutParams(330.0f, WRAP_CONTENT, g_display.dp_xres * 0.5f, g_display.dp_yres * 0.5f, NONE, NONE, Centering::Both)));
		bar->SetSpacing(6.0f);
		bar->Add(new TextView("Arrastra cada botón. Toca uno para cambiar su tamaño.", ALIGN_CENTER | FLAG_WRAP_TEXT, true, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT)));
		LinearLayout *sizes = bar->Add(new LinearLayout(ORIENT_HORIZONTAL, new LinearLayoutParams(FILL_PARENT, WRAP_CONTENT)));
		sizes->SetSpacing(6.0f);
		const auto resize = [this](float by) {
			if (selected_ >= 0) {
				settings_.touchScale[selected_] = std::clamp(settings_.touchScale[selected_] + by, 0.5f, 2.0f);
			}
		};
		sizes->Add(new Choice("Más pequeño", new LinearLayoutParams(1.0f)))->OnClick.Add([resize](EventParams &) { resize(-0.1f); });
		sizes->Add(new Choice("Más grande", new LinearLayoutParams(1.0f)))->OnClick.Add([resize](EventParams &) { resize(0.1f); });
		bar->Add(new Choice("Volver al diseño original"))->OnClick.Add([this](EventParams &) {
			for (int i = 0; i < TOUCH_BUTTONS; i++) {
				settings_.touchPos[i][0] = TouchPlaces(settings_.system)[i].x;
				settings_.touchPos[i][1] = TouchPlaces(settings_.system)[i].y;
				settings_.touchScale[i] = 1.0f;
			}
		});
		bar->Add(new Choice("Listo"))->OnClick.Add([this](EventParams &) { FinishEdit(); });
	}

	bool EditTouch(const TouchInput &touch) {
		if (touch.flags & (TouchInputFlags::RELEASE_ALL | TouchInputFlags::CANCEL)) {
			dragging_ = false;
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
				settings_.touchPos[selected_][0] = std::clamp((touch.x - grabX_ - screen_.x) / screen_.w, 0.02f, 0.98f);
				settings_.touchPos[selected_][1] = std::clamp((touch.y - grabY_ - screen_.y) / screen_.h, 0.02f, 0.98f);
			}
			if (touch.flags & TouchInputFlags::UP) {
				dragging_ = false;
			}
			return true;
		}
		return UIScreen::touch(touch);
	}

	void Send() {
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
			case TB_SELECT: buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_SELECT); break;
			case TB_START: buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_START); break;
			case TB_DPAD:
				if (length > 0.15f) {
					// Ocho direcciones: en las diagonales cuentan las dos.
					if (dx < -0.38f * length) buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_LEFT);
					if (dx > 0.38f * length) buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_RIGHT);
					if (dy < -0.38f * length) buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_UP);
					if (dy > 0.38f * length) buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_DOWN);
				}
				break;
			case TB_FACE:
				if (settings_.system->faces == Faces::TWO) {
					if (dx < 0.12f) buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_B);
					if (dx > -0.12f) buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_A);
				} else if (length > 0.15f) {
					// Entre dos botones se pulsan los dos.
					if (dx < -0.45f * length) buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_Y);
					if (dx > 0.45f * length) buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_A);
					if (dy < -0.45f * length) buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_X);
					if (dy > 0.45f * length) buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_B);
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
				break;
			}
		}
		if (!Has(TB_LEFT)) {
			// En las consolas sin palanca, la del mando hace de cruceta.
			if (sticks[0][0] < -0.5f) buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_LEFT);
			if (sticks[0][0] > 0.5f) buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_RIGHT);
			if (sticks[0][1] < -0.5f) buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_UP);
			if (sticks[0][1] > 0.5f) buttons |= Bit(RETRO_DEVICE_ID_JOYPAD_DOWN);
		}
		if (menu_) {
			buttons = 0;
		}
		shown_ = buttons;
		core_.buttons = buttons;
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
		}
		if (!texture_) {
			return;
		}
		if (settings_.system->twoScreens) {
			// Una al lado de la otra: en horizontal se ven mucho más grandes que una encima de otra.
			const float w = std::min(screen.w * 0.345f * (settings_.aspect == 2 ? 1.2f : 1.0f), screen.h * 4.0f / 3.0f), h = w * 0.75f;
			const float y = screen.centerY() - h * 0.5f, gap = 3.0f;
			lower_ = Bounds(screen.centerX() + gap, y, w, h);
			DrawPart(dc, Bounds(screen.centerX() - gap - w, y, w, h), 0.0f, 0.5f);
			DrawPart(dc, lower_, 0.5f, 1.0f);
			return;
		}
		// Las teles de la época eran 4:3, sin importar los píxeles que dibuje el juego.
		const float aspect = settings_.system->aspect;
		float w = screen.h * aspect, h = screen.h;
		if (w > screen.w) {
			w = screen.w;
			h = w / aspect;
		}
		if (settings_.aspect == 1) {
			w = screen.w;
			h = screen.h;
		} else if (settings_.aspect == 2) {
			const float zoom = std::min(screen.w / w, 1.22f);
			w *= zoom;
			h *= zoom;
		}
		DrawPart(dc, Bounds::FromCenterWH(screen.centerX(), screen.centerY(), w, h), 0.0f, 1.0f);
	}

	void DrawPart(UIContext &dc, const Bounds &area, float v1, float v2) {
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
		dc.Draw()->DrawTexRect(area, 0.0f, v1, 1.0f, v2, 0xFFFFFFFF);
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
		const auto shade = [opacity](bool on) { return colorAlpha(0xFFFFFF, std::min(1.0f, opacity * (on ? 1.0f : 0.55f))); };
		const auto on = [this](int id) { return (shown_ & Bit(id)) != 0; };
		dc.Begin();
		struct Label { int button; int id; const char *text; };
		static const Label labels[] = {
			{ TB_L1, RETRO_DEVICE_ID_JOYPAD_L, "L1" }, { TB_L2, RETRO_DEVICE_ID_JOYPAD_L2, "L2" }, { TB_R1, RETRO_DEVICE_ID_JOYPAD_R, "R1" }, { TB_R2, RETRO_DEVICE_ID_JOYPAD_R2, "R2" },
			{ TB_SELECT, RETRO_DEVICE_ID_JOYPAD_SELECT, "SELECT" }, { TB_START, RETRO_DEVICE_ID_JOYPAD_START, "START" },
		};
		for (const Label &label : labels) {
			if (!Has(label.button)) {
				continue;
			}
			const Bounds b = BoundsOf(label.button);
			dc.FillRoundRect(UI::Drawable(colorAlpha(on(label.id) ? 0xFFFFFF : 0x808080, opacity * 0.6f)), b, b.h * 0.4f);
		}
		if (editing_ && selected_ >= 0) {
			const Bounds chosen = BoundsOf(selected_).Expand(4.0f);
			dc.FillRoundRect(UI::Drawable(colorAlpha(0x6BD98F, 0.35f)), chosen, 8.0f);
		}
		const Bounds menu = BoundsOf(TB_MENU);
		if (!editing_) {
			dc.FillRoundRect(UI::Drawable(colorAlpha(0x000000, 0.35f)), menu, menu.h * 0.4f);
			Picture(dc, "I_HAMBURGER", menu.centerX(), menu.centerY(), menu.h * 0.55f, shade(true));
		}

		const Bounds dpad = BoundsOf(TB_DPAD);
		static const struct { int id; float dx, dy, angle; } arrows[] = {
			{ RETRO_DEVICE_ID_JOYPAD_RIGHT, 1, 0, 0.0f }, { RETRO_DEVICE_ID_JOYPAD_DOWN, 0, 1, 0.5f }, { RETRO_DEVICE_ID_JOYPAD_LEFT, -1, 0, 1.0f }, { RETRO_DEVICE_ID_JOYPAD_UP, 0, -1, 1.5f },
		};
		const float pi = 3.14159265f;
		for (const auto &arrow : arrows) {
			const float x = dpad.centerX() + arrow.dx * dpad.w * 0.30f, y = dpad.centerY() + arrow.dy * dpad.h * 0.30f;
			Picture(dc, "I_DIR", x, y, dpad.w * 0.40f, shade(on(arrow.id)), arrow.angle * pi + pi);
			Picture(dc, "I_ARROW", x, y, dpad.w * 0.13f, shade(true), arrow.angle * pi + pi);
		}
		const Bounds face = BoundsOf(TB_FACE);
		static const struct { int id; float dx, dy; const char *image; } faces[] = {
			{ RETRO_DEVICE_ID_JOYPAD_X, 0, -1, "I_TRIANGLE" }, { RETRO_DEVICE_ID_JOYPAD_A, 1, 0, "I_CIRCLE" }, { RETRO_DEVICE_ID_JOYPAD_B, 0, 1, "I_CROSS" }, { RETRO_DEVICE_ID_JOYPAD_Y, -1, 0, "I_SQUARE" },
		};
		static const struct { int id; float dx, dy; const char *text; } letters[] = {
			{ RETRO_DEVICE_ID_JOYPAD_X, 0, -1, "X" }, { RETRO_DEVICE_ID_JOYPAD_A, 1, 0, "A" }, { RETRO_DEVICE_ID_JOYPAD_B, 0, 1, "B" }, { RETRO_DEVICE_ID_JOYPAD_Y, -1, 0, "Y" },
		}, two[] = { { RETRO_DEVICE_ID_JOYPAD_B, -0.8f, 0.45f, "B" }, { RETRO_DEVICE_ID_JOYPAD_A, 0.8f, -0.45f, "A" } };
		std::vector<std::pair<Bounds, const char *>> texts;
		const auto letter = [&](const auto &button, float size) {
			const float x = face.centerX() + button.dx * face.w * 0.32f, y = face.centerY() + button.dy * face.h * 0.32f;
			Picture(dc, "I_ROUND", x, y, face.w * size, shade(on(button.id)));
			texts.emplace_back(Bounds::FromCenterWH(x, y, face.w * 0.3f, face.w * 0.3f), button.text);
		};
		if (settings_.system->faces == Faces::FOUR) {
			for (const auto &button : letters) letter(button, 0.33f);
		} else if (settings_.system->faces == Faces::TWO) {
			for (const auto &button : two) letter(button, 0.42f);
		} else for (const auto &button : faces) {
			const float x = face.centerX() + button.dx * face.w * 0.32f, y = face.centerY() + button.dy * face.h * 0.32f;
			Picture(dc, "I_ROUND", x, y, face.w * 0.33f, shade(on(button.id)));
			Picture(dc, button.image, x, y, face.w * 0.16f, shade(true));
		}
		for (int i = 0; i < 2; i++) {
			if (!Has(i ? TB_RIGHT : TB_LEFT)) {
				continue;
			}
			const Bounds stick = BoundsOf(i ? TB_RIGHT : TB_LEFT);
			Picture(dc, "I_STICK_BG", stick.centerX(), stick.centerY(), stick.w, shade(false));
			Picture(dc, "I_STICK", stick.centerX() + shownSticks_[i][0] * stick.w * 0.3f, stick.centerY() + shownSticks_[i][1] * stick.h * 0.3f, stick.w * 0.55f, shade(true));
		}
		dc.Flush();
		for (const Label &label : labels) {
			if (!Has(label.button)) {
				continue;
			}
			const Bounds b = BoundsOf(label.button);
			// Solo la PlayStation tiene dos a cada lado.
			const std::string text = Has(TB_L2) || strlen(label.text) > 2 ? label.text : std::string(label.text, 1);
			dc.DrawTextRectSqueeze(dc.GetTheme().uiFontSmall, text, b, shade(true), ALIGN_CENTER);
		}
		for (const auto &[place, text] : texts) {
			dc.DrawTextRect(dc.GetTheme().uiFont, text, place, shade(true), ALIGN_CENTER);
		}
		dc.Flush();
	}

	CoreSettings settings_;
	Core core_;
	Bounds screen_{ 0.0f, 0.0f, 1.0f, 1.0f };
	Bounds lower_{ 0.0f, 0.0f, 0.0f, 0.0f };
	Draw::Texture *texture_ = nullptr;
	Draw::SamplerState *nearest_ = nullptr;
	std::vector<uint32_t> pixels_;
	int width_ = 0, height_ = 0;

	bool menu_ = false;
	bool failed_ = false;
	bool editing_ = false;
	int selected_ = -1;     // El botón que se está moviendo.
	bool dragging_ = false;
	float grabX_ = 0.0f, grabY_ = 0.0f;
	int finger_ = 0;
	std::string notice_;
	double noticeUntil_ = 0.0;

	Finger fingers_[MAX_FINGERS];
	uint32_t pad_ = 0;
	float padSticks_[2][2]{};
	uint32_t shown_ = 0;
	float shownSticks_[2][2]{};
};

Screen *CreateCoreScreen(const CoreSettings &settings) {
	return new CoreScreen(settings);
}

}  // namespace Nexus
