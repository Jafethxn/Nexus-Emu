// Nexus Emu, por Jafeth. GPL 2.0 o posterior.
// Los dibujos de los botones de la pantalla. Se crean con las demás imágenes de la app (UIAtlas.cpp), una vez.
#pragma once

#include <cstdint>
#include <string_view>

#include "Common/Math/geom2d.h"

struct Image;
class UIContext;

namespace Nexus {

// Las formas que se pueden elegir. ORIGINAL es la que trae cada botón.
enum TouchShape { SHAPE_ORIGINAL, SHAPE_ROUND, SHAPE_SQUARE, SHAPE_RECT, SHAPE_PILL, SHAPE_TALL, SHAPE_COUNT };
enum TouchArt { ART_ROUND = SHAPE_ROUND, ART_SQUARE, ART_RECT, ART_PILL, ART_TALL, ART_DPAD, ART_RING, ART_GLOW, ART_COUNT };

// De cristal, o lisos como antes.
void SetGlassButtons(bool glass);
bool GlassButtons();
bool GlassButtonsChanged();  // Hay que volver a crear las imágenes.

constexpr int ART_IMAGES = ART_COUNT * 2;  // Cada uno, suelto y pulsado.
std::string_view ArtName(int index);
void MakeArt(int index, float dpiScale, Image &image);
// Los botones de PPSSPP son solo una línea. Esto los rellena de cristal.
void MakeGlass(std::string_view id, Image &image);

// Alto entre ancho.
float ShapeRatio(int shape);
// body es el botón, sin la sombra.
void DrawArt(UIContext &dc, int art, bool pressed, const Bounds &body, uint32_t color);

// El contador de fotogramas y de memoria, juntos en un mismo fondo: de cristal, o liso con los botones clásicos.
enum HudPlace { HUD_TOP_LEFT, HUD_TOP_RIGHT, HUD_CORNER_LEFT, HUD_CORNER_RIGHT, HUD_BOTTOM_LEFT, HUD_BOTTOM, HUD_BOTTOM_RIGHT, HUD_PLACES };
void SetHud(bool fps, bool ram, int place);
bool HudOn();
void DrawHud(UIContext &dc, const Bounds &screen, int fps);

}  // namespace Nexus
