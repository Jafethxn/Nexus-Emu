// Nexus Emu, por Jafeth.xn. GPL 2.0 o posterior.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <vector>

#include "Common/Render/AtlasGen.h"
#include "Common/Render/DrawBuffer.h"
#include "Common/UI/Context.h"
#include "UI/NexusGlass.h"

namespace Nexus {

static std::atomic<bool> g_glass{ true };
static std::atomic<bool> g_changed{ false };

void SetGlassButtons(bool glass) {
	if (g_glass.exchange(glass) != glass) {
		g_changed = true;
	}
}
bool GlassButtons() { return g_glass; }
bool GlassButtonsChanged() { return g_changed.exchange(false); }

static constexpr float MARGIN = 9.0f;  // Para la sombra y el brillo.
struct Art { const char *names[2]; float w, h, radius; };
static const Art g_art[ART_COUNT] = {
	{ { "N_NONE", "N_NONE_ON" }, 4, 4, 1 },
	{ { "N_ROUND", "N_ROUND_ON" }, 64, 64, 32 },
	{ { "N_SQUARE", "N_SQUARE_ON" }, 60, 60, 15 },
	{ { "N_RECT", "N_RECT_ON" }, 90, 54, 14 },
	{ { "N_PILL", "N_PILL_ON" }, 100, 46, 23 },
	{ { "N_TALL", "N_TALL_ON" }, 46, 86, 16 },
	{ { "N_DPAD", "N_DPAD_ON" }, 132, 132, 8 },
	{ { "N_RING", "N_RING_ON" }, 110, 110, 55 },
	{ { "N_GLOW", "N_GLOW_ON" }, 40, 40, 20 },
};

std::string_view ArtName(int index) { return g_art[index / 2].names[index % 2]; }
float ShapeRatio(int shape) { return g_art[shape].h / g_art[shape].w; }

static float Box(float x, float y, float w, float h, float r) {
	const float dx = std::fabs(x) - w + r, dy = std::fabs(y) - h + r;
	return std::hypot(std::max(dx, 0.0f), std::max(dy, 0.0f)) + std::min(std::max(dx, dy), 0.0f) - r;
}

static float Distance(int art, float x, float y) {
	const Art &a = g_art[art];
	if (art != ART_DPAD) {
		return Box(x, y, a.w * 0.5f, a.h * 0.5f, a.radius);
	}
	// Una cruz de una pieza, con las esquinas de dentro redondeadas.
	const float one = Box(x, y, a.w * 0.5f, a.w * 0.145f, a.radius), two = Box(x, y, a.w * 0.145f, a.w * 0.5f, a.radius), k = 5.0f;
	const float h = std::clamp(0.5f + 0.5f * (two - one) / k, 0.0f, 1.0f);
	return two + (one - two) * h - k * h * (1.0f - h);
}

static float Smooth(float a, float b, float x) {
	x = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
	return x * x * (3.0f - 2.0f * x);
}

static uint32_t Pixel(float light, float alpha) {
	alpha = std::clamp(alpha, 0.0f, 1.0f);
	const uint32_t c = (uint32_t)(std::clamp(light, 0.0f, alpha) * 255.0f + 0.5f), a = (uint32_t)(alpha * 255.0f + 0.5f);
	return c | c << 8 | c << 16 | a << 24;
}

void MakeArt(int index, float dpiScale, Image &image) {
	const int art = index / 2;
	const bool on = index % 2 != 0, glass = g_glass;
	const Art &a = g_art[art];
	const int w = (int)std::ceil((a.w + MARGIN * 2.0f) * dpiScale), h = (int)std::ceil((a.h + MARGIN * 2.0f) * dpiScale);
	image.resize(w, h);
	image.scale = dpiScale;
	for (int py = 0; py < h; py++) {
		for (int px = 0; px < w; px++) {
			const float x = (px + 0.5f) / dpiScale - a.w * 0.5f - MARGIN, y = (py + 0.5f) / dpiScale - a.h * 0.5f - MARGIN;
			if (art == ART_GLOW) {
				const float g = std::max(0.0f, 1.0f - std::hypot(x, y) / (a.w * 0.5f + MARGIN));
				image.set1(px, py, Pixel(g * g * (3.0f - 2.0f * g), g * g * (3.0f - 2.0f * g)));
				continue;
			}
			const float d = Distance(art, x, y), inside = std::clamp(0.5f - d * dpiScale, 0.0f, 1.0f);
			const bool ring = art == ART_RING;
			float light, alpha;
			if (glass) {
				float gx = Distance(art, x + 0.5f, y) - Distance(art, x - 0.5f, y), gy = Distance(art, x, y + 0.5f) - Distance(art, x, y - 0.5f);
				const float length = std::max(0.001f, std::hypot(gx, gy));
				gx /= length;
				gy /= length;
				// La luz viene de arriba a la izquierda, y sale un poco por el lado contrario.
				const float toLight = -(gx * 0.5f + gy * 0.86f), lit = std::pow(std::fabs(toLight), 1.6f) * (toLight > 0.0f ? 1.0f : 0.72f);
				const float rim = std::exp(-std::pow((d + 1.0f) / 0.85f, 2.0f)), soft = std::exp(d / 5.0f), v = y / a.h + 0.5f;
				light = ring ? 0.04f : 0.05f + 0.20f * (1.0f - Smooth(0.0f, 0.62f, v)) + 0.09f * Smooth(0.6f, 1.0f, v);
				light += rim * (ring ? 0.30f + 0.25f * lit : 0.38f + 0.60f * lit) + (ring ? 0.0f : soft * 0.12f * (0.4f + lit));
				if (on) {
					light = std::max(light, 0.62f) + rim * 0.5f;
				}
				alpha = std::min(1.0f, light + (ring ? 0.05f : 0.30f));  // Algo de sombra por debajo, que se lea en juegos claros.
			} else {
				const float border = Smooth(-3.0f, -2.0f, d);
				light = ring ? 0.12f : on ? 0.85f : 0.36f + 0.14f * border;
				alpha = ring ? 0.35f : on ? 0.9f : 0.75f;
			}
			light = std::min(light, 1.0f) * inside;
			alpha *= inside;
			if (glass && d > -1.0f) {
				const float out = (1.0f - inside) * Smooth(MARGIN - 0.5f, MARGIN - 4.0f, d) * std::exp(-std::max(d, 0.0f) / (on ? 3.2f : 2.6f));
				alpha += out * (on ? 0.55f : ring ? 0.12f : 0.34f);
				light += on ? out * 0.55f : 0.0f;
			}
			image.set1(px, py, Pixel(light, alpha));
		}
	}
}

void MakeGlass(std::string_view id, Image &image) {
	static const std::string_view lines[] = { "I_ROUND_LINE", "I_RECT_LINE", "I_SHOULDER_LINE", "I_DIR_LINE", "I_SQUARE_SHAPE_LINE", "I_STICK_LINE", "I_STICK_BG_LINE" };
	if (!g_glass || std::find(std::begin(lines), std::end(lines), id) == std::end(lines)) {
		return;
	}
	const int w = image.width(), h = image.height();
	if (w < 4 || h < 4) {
		return;
	}
	// Lo de fuera es adonde se llega desde el borde sin cruzar la línea.
	std::vector<uint8_t> outside((size_t)w * h);
	std::vector<int> next;
	const auto visit = [&](int x, int y) {
		if (x >= 0 && y >= 0 && x < w && y < h && !outside[(size_t)y * w + x] && (image.get1(x, y) >> 24) < 90) {
			outside[(size_t)y * w + x] = 1;
			next.push_back(y * w + x);
		}
	};
	for (int x = 0; x < w; x++) {
		visit(x, 0);
		visit(x, h - 1);
	}
	for (int y = 0; y < h; y++) {
		visit(0, y);
		visit(w - 1, y);
	}
	while (!next.empty()) {
		const int at = next.back();
		next.pop_back();
		visit(at % w - 1, at / w);
		visit(at % w + 1, at / w);
		visit(at % w, at / w - 1);
		visit(at % w, at / w + 1);
	}
	const bool ring = id == "I_STICK_BG_LINE";
	for (int y = 0; y < h; y++) {
		const float v = (y + 0.5f) / h;
		for (int x = 0; x < w; x++) {
			const float line = (image.get1(x, y) >> 24) / 255.0f, side = std::fabs(v * 0.86f + (x + 0.5f) / w * 0.5f - 0.68f) / 0.68f;
			float light = line * (ring ? 0.55f : 0.45f + 0.55f * side), alpha = light;
			if (!outside[(size_t)y * w + x]) {
				const float fill = ring ? 0.04f : 0.05f + 0.20f * (1.0f - Smooth(0.0f, 0.62f, v)) + 0.09f * Smooth(0.6f, 1.0f, v);
				light = std::max(light, fill);
				alpha = std::max(alpha, light + (ring ? 0.05f : 0.30f) * (1.0f - line));
			}
			image.set1(x, y, Pixel(light, alpha));
		}
	}
}

void DrawArt(UIContext &dc, int art, bool pressed, const Bounds &body, uint32_t color) {
	const Art &a = g_art[art];
	const float mx = MARGIN * body.w / a.w, my = MARGIN * body.h / a.h;
	dc.Draw()->DrawImageStretch(ImageID(a.names[pressed]), body.x - mx, body.y - my, body.x2() + mx, body.y2() + my, color);
}

}  // namespace Nexus
