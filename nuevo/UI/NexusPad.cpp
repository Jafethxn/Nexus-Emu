// Nexus Emu, por Jafeth. GPL 2.0 o posterior.
#include "UI/NexusPad.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>

#include "Common/Data/Color/RGBAUtil.h"
#include "Common/Render/DrawBuffer.h"
#include "Common/TimeUtil.h"
#include "Common/UI/Context.h"
#include "Common/UI/View.h"

namespace Nexus {

enum { DOWN_FACE, RIGHT_FACE, LEFT_FACE, UP_FACE, L1, R1, L2, R2, SELECT, START, L3, R3, UP, DOWN, LEFT, RIGHT, BUTTONS };

static std::mutex g_lock;  // Protege el estado y los ajustes.
static PadState g_pad;
static std::string g_kind = "ps5";
static std::atomic<bool> g_inUse, g_show{ true };
static std::atomic<float> g_rumble{ 0.8f };
static std::function<void(float)> g_rumbler;

static int IndexOf(InputKeyCode code) {
	switch (code) {
	case NKCODE_BUTTON_2: return DOWN_FACE;
	case NKCODE_BUTTON_3: return RIGHT_FACE;
	case NKCODE_BUTTON_4: return LEFT_FACE;
	case NKCODE_BUTTON_1: return UP_FACE;
	case NKCODE_BUTTON_L1: return L1;
	case NKCODE_BUTTON_R1: return R1;
	case NKCODE_BUTTON_L2: return L2;
	case NKCODE_BUTTON_R2: return R2;
	case NKCODE_BUTTON_SELECT: return SELECT;
	case NKCODE_BUTTON_START: return START;
	case NKCODE_BUTTON_THUMBL: return L3;
	case NKCODE_BUTTON_THUMBR: return R3;
	case NKCODE_DPAD_UP: return UP;
	case NKCODE_DPAD_DOWN: return DOWN;
	case NKCODE_DPAD_LEFT: return LEFT;
	case NKCODE_DPAD_RIGHT: return RIGHT;
	default: return -1;
	}
}

static std::atomic<bool> g_wiiRemote, g_wiiGame;

void PadConnected(const std::string &name) {
	std::lock_guard<std::mutex> guard(g_lock);
	g_pad = PadState();
	g_pad.name = name;
	g_wiiRemote = name.find("RVL-CNT") != std::string::npos || name.find("Wii Remote") != std::string::npos;
	if (name.empty()) {
		g_inUse = false;
	}
}

bool PadKey(const KeyInput &key) {
	if (key.deviceId != DEVICE_ID_PAD_0 || !(key.flags & (KeyInputFlags::DOWN | KeyInputFlags::UP))) {
		return false;
	}
	const int index = IndexOf(key.keyCode);
	if (index < 0) {
		return false;
	}
	const bool down = (bool)(key.flags & KeyInputFlags::DOWN);
	const uint32_t both = (1u << SELECT) | (1u << START);
	std::lock_guard<std::mutex> guard(g_lock);
	const uint32_t before = g_pad.buttons;
	g_pad.buttons = down ? before | (1u << index) : before & ~(1u << index);
	if (down) {
		g_inUse = true;
	}
	return (before & both) != both && (g_pad.buttons & both) == both;
}

void PadAxis(const AxisInput &axis) {
	if (axis.deviceId != DEVICE_ID_PAD_0) {
		return;
	}
	std::lock_guard<std::mutex> guard(g_lock);
	const auto trigger = [&](int index) {
		g_pad.buttons = axis.value > 0.35f ? g_pad.buttons | (1u << index) : g_pad.buttons & ~(1u << index);
	};
	switch (axis.axisId) {
	case JOYSTICK_AXIS_X: g_pad.axes[0] = axis.value; break;
	case JOYSTICK_AXIS_Y: g_pad.axes[1] = axis.value; break;
	case JOYSTICK_AXIS_Z: g_pad.axes[2] = axis.value; break;
	case JOYSTICK_AXIS_RZ: g_pad.axes[3] = axis.value; break;
	case JOYSTICK_AXIS_LTRIGGER: trigger(L2); break;
	case JOYSTICK_AXIS_RTRIGGER: trigger(R2); break;
	default: return;
	}
	if (std::fabs(axis.value) > 0.5f) {
		g_inUse = true;
	}
}

PadState PadNow() {
	std::lock_guard<std::mutex> guard(g_lock);
	return g_pad;
}

static std::atomic<float> g_gravity[3];

void SetPadGravity(float x, float y, float z) {
	g_gravity[0] = x;
	g_gravity[1] = y;
	g_gravity[2] = z;
}
void PadGravity(float out[3]) {
	for (int i = 0; i < 3; i++) {
		out[i] = g_gravity[i];
	}
}

static PadState g_extra[EXTRA_PADS];
static std::atomic<bool> g_share;

void SetExtraPad(int index, const PadState &pad) {
	std::lock_guard<std::mutex> guard(g_lock);
	if (index >= 0 && index < EXTRA_PADS) {
		g_extra[index] = pad;
	}
}
PadState ExtraPad(int index) {
	std::lock_guard<std::mutex> guard(g_lock);
	return index >= 0 && index < EXTRA_PADS ? g_extra[index] : PadState();
}
int PadCount() {
	std::lock_guard<std::mutex> guard(g_lock);
	int count = g_pad.name.empty() ? 0 : 1;
	for (const PadState &pad : g_extra) {
		count += pad.name.empty() ? 0 : 1;
	}
	return count;
}
void PadShare(bool share) { g_share = share; }
bool PadShared() { return g_share; }

static std::mutex g_turnLock;
static float g_turn[2][2];       // El iPhone y el mando.
static double g_turnTime[2]{};

static void Turn(int who, float right, float up, double timestamp) {
	std::lock_guard<std::mutex> guard(g_turnLock);
	const double passed = timestamp - g_turnTime[who];
	g_turnTime[who] = timestamp;
	// Quieto en la mano nunca da cero justo: sin esto el puntero se iría solo.
	if (passed <= 0.0 || passed > 0.1 || std::hypot(right, up) < 0.02f) {
		return;
	}
	g_turn[who][0] += right * (float)passed;
	g_turn[who][1] += up * (float)passed;
}

void AddTurn(float x, float y, float z, double timestamp) {
	float up[3];
	PadGravity(up);
	const float length = std::sqrt(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]), flat = std::hypot(up[0], up[1]);
	if (length < 2.0f) {
		return;
	}
	// A los lados es girar alrededor de la vertical, y arriba o abajo alrededor del borde de abajo de la pantalla.
	// Sacándolo de la gravedad da igual cómo se tenga el iPhone: de pie, tumbado hacia un lado o hacia el otro.
	static float side[2] = { 1.0f, 0.0f };
	if (flat > 0.2f * length) {
		side[0] = up[1] / flat;
		side[1] = -up[0] / flat;
	}
	Turn(0, -(x * up[0] + y * up[1] + z * up[2]) / length, x * side[0] + y * side[1], timestamp);
}

void AddPadTurn(float right, float up, double timestamp) { Turn(1, right, up, timestamp); }

bool TakeTurn(float out[2]) {
	std::lock_guard<std::mutex> guard(g_turnLock);
	const int who = PadInUse() ? 1 : 0;
	memcpy(out, g_turn[who], sizeof(g_turn[who]));
	memset(g_turn, 0, sizeof(g_turn));
	return out[0] != 0.0f || out[1] != 0.0f;
}

void PadWiiGame(bool playing) { g_wiiGame = playing; }
bool PadBlocked() { return g_wiiRemote && !g_wiiGame; }

bool PadInUse() { return g_inUse && !g_share; }
void PadTouched() { g_inUse = false; }
static std::atomic<bool> g_dpadStick{false};
void SetDpadStick(bool stick) { g_dpadStick = stick; }
bool DpadStick() { return g_dpadStick; }

void PadStartGame() { g_inUse = !PadNow().name.empty(); }

void PadSettings(const std::string &kind, bool show, float rumble) {
	std::lock_guard<std::mutex> guard(g_lock);
	g_kind = kind;
	g_show = show;
	g_rumble = std::clamp(rumble, 0.0f, 1.0f);
}

void SetRumbler(std::function<void(float)> rumbler) { g_rumbler = std::move(rumbler); }

void Rumble(float strength) {
	// Los juegos lo piden en cada fotograma. Solo hay que avisar cuando cambia.
	static std::atomic<int> last{ 0 };
	const int level = (int)std::lround(std::clamp(strength, 0.0f, 1.0f) * g_rumble * 8.0f);
	if (last.exchange(level) != level && g_rumbler) {
		g_rumbler(level / 8.0f);
	}
}

// Una versión en pequeño del mando, arriba y en el centro. Lo pulsado se enciende.
void DrawPad(UIContext &dc, const Bounds &screen) {
	if (!g_show || !PadInUse()) {
		return;
	}
	const PadState pad = PadNow();
	std::string kind;
	{
		std::lock_guard<std::mutex> guard(g_lock);
		kind = g_kind;
	}
	static const char *const ps[BUTTONS] = { "Cruz", "Círculo", "Cuadrado", "Triángulo", "L1", "R1", "L2", "R2", "Select", "Start", "L3", "R3", "Arriba", "Abajo", "Izquierda", "Derecha" };
	static const char *const xbox[BUTTONS] = { "A", "B", "X", "Y", "LB", "RB", "LT", "RT", "Vista", "Menú", "LS", "RS", "Arriba", "Abajo", "Izquierda", "Derecha" };
	static const char *const nintendo[BUTTONS] = { "B", "A", "Y", "X", "L", "R", "ZL", "ZR", "Menos", "Más", "LS", "RS", "Arriba", "Abajo", "Izquierda", "Derecha" };
	const bool playStation = kind != "xbox" && kind != "sw";
	const char *const *names = kind == "xbox" ? xbox : kind == "sw" ? nintendo : ps;

	static double since = 0.0, last = 0.0;
	const double now = time_now_d();
	if (now - last > 1.0) {
		since = now;
	}
	last = now;
	const bool hint = now - since < 5.0;
	const float h = 34.0f, y = screen.y + 6.0f + h * 0.5f;
	const float width = 318.0f, left = screen.centerX() - width * 0.5f;
	const auto on = [&](int index) { return (pad.buttons & (1u << index)) != 0; };
	const auto back = [&](bool lit) { return lit ? 0xFF6BD98F : 0x66FFFFFF; };
	const auto ink = [&](bool lit) { return lit ? 0xFF0B1A10 : 0xE0FFFFFF; };
	const auto picture = [&](const char *name, float x, float cy, float size, uint32_t color, float angle = 0.0f) {
		float w = 0.0f, ih = 0.0f;
		dc.Draw()->MeasureImage(ImageID(name), &w, &ih);
		if (w > 0.0f) {
			dc.Draw()->DrawImageRotated(ImageID(name), x, cy, size / w, angle, color, false);
		}
	};
	struct Text { Bounds bounds; const char *text; uint32_t color; };
	std::vector<Text> texts;

	dc.Flush();
	dc.Begin();
	dc.FillRoundRect(UI::Drawable(0xB8000000), Bounds(left, y - h * 0.5f, width, hint ? h + 20.0f : h), 10.0f);
	const auto key = [&](int index, float x, float w) {
		const Bounds b(left + x, y - 9.0f, w, 18.0f);
		dc.FillRoundRect(UI::Drawable(back(on(index))), b, 6.0f);
		texts.push_back({ b, names[index], ink(on(index)) });
	};
	key(L2, 8.0f, 24.0f);
	key(L1, 35.0f, 24.0f);
	key(R1, 259.0f, 24.0f);
	key(R2, 286.0f, 24.0f);
	const float pi = 3.14159265f;
	static const struct { int index; float dx, dy, turn; } arrows[] = { { RIGHT, 1, 0, 0.0f }, { DOWN, 0, 1, 0.5f }, { LEFT, -1, 0, 1.0f }, { UP, 0, -1, 1.5f } };
	for (const auto &arrow : arrows) {
		picture("I_DIR", left + 80.0f + arrow.dx * 9.0f, y + arrow.dy * 9.0f, 13.0f, back(on(arrow.index)), arrow.turn * pi + pi);
	}
	static const struct { int index; float dx, dy; const char *image; } faces[] = {
		{ UP_FACE, 0, -1, "I_TRIANGLE" }, { RIGHT_FACE, 1, 0, "I_CIRCLE" }, { DOWN_FACE, 0, 1, "I_CROSS" }, { LEFT_FACE, -1, 0, "I_SQUARE" },
	};
	for (const auto &face : faces) {
		const float x = left + 238.0f + face.dx * 10.0f, cy = y + face.dy * 9.5f;
		picture("I_ROUND", x, cy, 13.0f, back(on(face.index)));
		if (playStation) {
			picture(face.image, x, cy, 7.0f, ink(on(face.index)));
		}
	}
	for (int i = 0; i < 2; i++) {
		const float x = left + (i ? 206.0f : 112.0f), dx = pad.axes[i * 2], dy = pad.axes[i * 2 + 1];
		const bool moved = on(i ? R3 : L3) || std::fabs(dx) > 0.3f || std::fabs(dy) > 0.3f;
		picture("I_STICK_BG", x, y, 26.0f, 0x99FFFFFF);
		picture("I_ROUND", x + dx * 7.0f, y + dy * 7.0f, 13.0f, back(moved));
	}
	key(SELECT, 130.0f, 28.0f);
	key(START, 160.0f, 28.0f);
	// En ese hueco no cabe el nombre entero.
	texts[texts.size() - 2].text = "SEL";
	texts[texts.size() - 1].text = "ST";
	dc.Flush();
	const FontStyle &small = dc.GetTheme().uiFontSmall;
	for (const Text &text : texts) {
		dc.DrawTextRectSqueeze(small, text.text, text.bounds.Inset(3.0f, 0.0f), text.color, ALIGN_CENTER);
	}

	// Cómo abrir la pausa, solo al empezar.
	if (hint) {
		const char *line = kind == "xbox" ? "Vista + Menú: pausa" : kind == "sw" ? "Menos + Más: pausa" : "Select + Start: pausa";
		dc.DrawTextShadow(small, line, screen.centerX(), y + h * 0.5f, 0xCCFFFFFF, ALIGN_HCENTER | ALIGN_TOP);
	}
	dc.Flush();
}

}  // namespace Nexus
