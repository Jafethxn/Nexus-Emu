// Nexus Emu, por Jafeth. GPL 2.0 o posterior.
#include "ppsspp_config.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <execinfo.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>

#if PPSSPP_PLATFORM(IOS)
#include <mach/mach.h>
#endif

#include "Common/File/FileUtil.h"
#include "UI/NexusReport.h"

namespace Nexus {

// Todo en memoria fija: dentro de una señal no se puede reservar ni usar std::string.
static char g_file[1024];
static Path g_pointFile, g_badFile;
static std::string g_point;
static time_t g_pointTime;
static constexpr int POINT_MINUTES = 10;
static char g_marker[1024];
static char g_game[256];
static constexpr int LINES = 16;
static char g_lines[LINES][200];
static std::atomic<unsigned> g_nextLine;
static std::atomic<bool> g_handling;

static const int g_signals[] = { SIGSEGV, SIGBUS, SIGILL, SIGABRT, SIGFPE, SIGTRAP, SIGSYS };
static struct sigaction g_old[7];

int MemoryMB() {
#if PPSSPP_PLATFORM(IOS)
	task_vm_info_data_t info;
	mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
	if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&info, &count) == KERN_SUCCESS) {
		return (int)(info.phys_footprint >> 20);
	}
#endif
#if PPSSPP_PLATFORM(LINUX)
	long pages = 0;
	if (FILE *file = fopen("/proc/self/statm", "r")) {
		if (fscanf(file, "%*s %ld", &pages) != 1) {
			pages = 0;
		}
		fclose(file);
	}
	return (int)(pages >> 8);
#endif
	return 0;
}

static void Put(int fd, const char *text) {
	if (write(fd, text, strlen(text)) < 0) {
		return;
	}
}

static void PutNumber(int fd, unsigned long long number, unsigned base) {
	char digits[24];
	int at = sizeof(digits) - 1;
	digits[at] = 0;
	do {
		digits[--at] = "0123456789abcdef"[number % base];
		number /= base;
	} while (number && at > 0);
	Put(fd, digits + at);
}

static void OnSignal(int sig, siginfo_t *info, void *context) {
	int index = 0;
	while (index < 6 && g_signals[index] != sig) {
		index++;
	}
	if (g_file[0] && !g_handling.exchange(true)) {
		const int fd = open(g_file, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (fd >= 0) {
			Put(fd, "Nexus Emu se cerro por un fallo. Señal ");
			PutNumber(fd, (unsigned)sig, 10);
			Put(fd, " en 0x");
			PutNumber(fd, (unsigned long long)(uintptr_t)(info ? info->si_addr : nullptr), 16);
			Put(fd, "\nHora: ");
			PutNumber(fd, (unsigned long long)time(nullptr), 10);
			Put(fd, "\nJuego: ");
			Put(fd, g_game[0] ? g_game : "ninguno");
			Put(fd, "\nMemoria: ");
			PutNumber(fd, (unsigned)MemoryMB(), 10);
			Put(fd, " MB\n\nDonde:\n");
			void *frames[40];
			backtrace_symbols_fd(frames, backtrace(frames, 40), fd);
			Put(fd, "\nLo ultimo del motor:\n");
			const unsigned next = g_nextLine;
			for (unsigned i = next > LINES ? next - LINES : 0; i < next; i++) {
				Put(fd, g_lines[i % LINES]);
			}
			close(fd);
		}
		unlink(g_marker);
	}
	// Y ahora que siga su curso, para que el iPhone guarde también el suyo.
	sigaction(sig, &g_old[index], nullptr);
	if (sig == SIGABRT || !info || info->si_code <= 0) {
		raise(sig);
	}
}

void ReportInit(const Path &folder) {
	snprintf(g_file, sizeof(g_file), "%s", (folder / "Informe.txt").c_str());
	snprintf(g_marker, sizeof(g_marker), "%s", (folder / ".jugando").c_str());
	g_pointFile = folder / ".punto";
	g_badFile = folder / "Puntos malos.txt";
	// Con .jugando, a la app la cerró el iPhone o el jugador. Sin él, se cerró por un fallo, y ese punto es sospechoso.
	if (File::ReadTextFileToString(g_pointFile, &g_point) && !g_point.empty() && access(g_marker, F_OK) != 0) {
		g_pointTime = time(nullptr);
		PointFailed();
	}
	g_point.clear();
	File::Delete(g_pointFile, true);
	std::string last;
	if (File::ReadTextFileToString(Path(std::string(g_marker)), &last)) {
		File::WriteStringToFile(true, "Nexus Emu se cerro en medio de un juego y no fue por un fallo del programa.\nSuele ser el iPhone, por memoria, o que se cerro la app a mano.\n" + last, Path(std::string(g_file)));
		unlink(g_marker);
	}
	struct sigaction action{};
	action.sa_sigaction = &OnSignal;
	action.sa_flags = SA_SIGINFO | SA_ONSTACK;
	sigemptyset(&action.sa_mask);
	for (int i = 0; i < 7; i++) {
		sigaction(g_signals[i], &action, &g_old[i]);
	}
	// La primera llamada carga cosas. Mejor ahora que dentro de una señal.
	void *frame[2];
	backtrace(frame, 2);
}

// Memoria al empezar y cada minuto: dice si crece sola o si el juego ya la pide de golpe.
static std::string g_trail;
static time_t g_startTime;
static int g_minutes;  // Los que ya están apuntados.

void ReportPlaying(const std::string &game) {
	snprintf(g_game, sizeof(g_game), "%s", game.c_str());
	g_nextLine = 0;
	g_trail.clear();
	g_startTime = time(nullptr);
	g_minutes = -1;
	if (game.empty()) {
		unlink(g_marker);
		if (!g_point.empty()) {
			g_point.clear();
			File::Delete(g_pointFile, true);
		}
	} else {
		ReportTick();
	}
}

void ReportTick() {
	if (!g_marker[0] || !g_game[0]) {
		return;
	}
	const time_t now = time(nullptr);
	const int minutes = (int)((now - g_startTime) / 60);
	if (!g_point.empty() && now - g_pointTime > POINT_MINUTES * 60) {
		g_point.clear();  // Lleva un rato jugando bien.
		File::Delete(g_pointFile, true);
	}
	if (minutes > g_minutes && minutes <= 60) {
		g_minutes = minutes;
		g_trail += "Minuto " + std::to_string(minutes) + ": " + std::to_string(MemoryMB()) + " MB\n";
	}
	char hour[64];
	struct tm local{};
	strftime(hour, sizeof(hour), "%Y-%m-%d %H:%M:%S", localtime_r(&now, &local));
	File::WriteStringToFile(true, std::string("Juego: ") + g_game + "\nMemoria: " + std::to_string(MemoryMB()) + " MB\n" + g_trail + "Ultima señal de vida: " + hour + "\n", Path(std::string(g_marker)));
}

void ReportLog(const char *line) {
	const unsigned at = g_nextLine++;
	snprintf(g_lines[at % LINES], sizeof(g_lines[0]), "%s", line);
}

void PointLoaded(const std::string &key) {
	g_point = key;
	g_pointTime = time(nullptr);
	File::WriteStringToFile(true, key, g_pointFile);
}

void PointFailed() {
	if (g_point.empty() || time(nullptr) - g_pointTime > POINT_MINUTES * 60) {
		return;
	}
	std::string all;
	File::ReadTextFileToString(g_badFile, &all);
	if (all.size() > 20000) {
		all.clear();
	}
	File::WriteStringToFile(true, all + g_point + "\n", g_badFile);
	g_point.clear();
	File::Delete(g_pointFile, true);
}

bool PointIsBad(const std::string &key) {
	std::string all;
	return File::ReadTextFileToString(g_badFile, &all) && ("\n" + all).find("\n" + key + "\n") != std::string::npos;
}

std::string ReportText() {
	std::string text;
	if (g_file[0]) {
		File::ReadTextFileToString(Path(std::string(g_file)), &text);
	}
	return text.substr(0, 6000);
}

}  // namespace Nexus
