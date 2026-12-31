// Nexus Emu, por Jafeth.xn. GPL 2.0 o posterior.
// Un sitio aparte donde los motores 3D (Nintendo 64) dibujan con OpenGL ES, sin mezclarse con el dibujo de la app.
#pragma once

#include <cstdint>
#include <vector>

namespace Nexus {

// Todo en el mismo hilo, el del motor.
class OffscreenGL {
public:
	~OffscreenGL() { Stop(); }
	bool Start();  // false: este iPhone no lo tiene.
	void Stop();
	bool Frame(int maxWidth, int maxHeight);  // Crea la imagen donde se dibuja.
	uintptr_t Framebuffer() const { return framebuffer_; }
	static void *Proc(const char *name);
	// Lo dibujado, con la primera línea arriba. Es lo de la vez anterior: así no hay que esperar a que termine.
	bool Read(int width, int height, std::vector<uint32_t> *out);
	void Finish();  // Espera a que no quede nada por dibujar.

private:
	void *context_ = nullptr;
	void *display_ = nullptr;
	unsigned framebuffer_ = 0, color_ = 0, depth_ = 0;
	unsigned buffers_[2]{};
	int sizes_[2][2]{};
	int next_ = 0;
	int width_ = 0, height_ = 0;
};

}  // namespace Nexus
