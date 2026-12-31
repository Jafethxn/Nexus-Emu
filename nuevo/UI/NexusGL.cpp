// Nexus Emu, por Jafeth.xn. GPL 2.0 o posterior.
#include "ppsspp_config.h"

#include <cstdlib>
#include <cstring>
#include <dlfcn.h>

#if PPSSPP_PLATFORM(IOS)
#include <objc/message.h>
#include <objc/runtime.h>
#endif

#include "Common/Log.h"
#include "UI/NexusGL.h"

namespace Nexus {

// Solo lo que se usa. Se busca al abrir, para no depender de OpenGL al compilar.
typedef unsigned int U;
enum : U {
	COLOR_ATTACHMENT0 = 0x8CE0, DEPTH_STENCIL_ATTACHMENT = 0x821A, DEPTH24_STENCIL8 = 0x88F0, FRAMEBUFFER = 0x8D40, READ_FRAMEBUFFER = 0x8CA8,
	FRAMEBUFFER_BINDING = 0x8CA6, READ_FRAMEBUFFER_BINDING = 0x8CAA, FRAMEBUFFER_COMPLETE = 0x8CD5, RENDERBUFFER = 0x8D41, TEXTURE_2D = 0x0DE1,
	TEXTURE_BINDING_2D = 0x8069, RGBA8 = 0x8058, RGBA = 0x1908, UNSIGNED_BYTE = 0x1401, PIXEL_PACK_BUFFER = 0x88EB, PIXEL_PACK_BUFFER_BINDING = 0x88ED,
	STREAM_READ = 0x88E1, MAP_READ_BIT = 1, PACK_ALIGNMENT = 0x0D05, PACK_ROW_LENGTH = 0x0D02,
};
static struct Gl {
	void (*GenFramebuffers)(int, U *);
	void (*BindFramebuffer)(U, U);
	void (*DeleteFramebuffers)(int, const U *);
	void (*GenRenderbuffers)(int, U *);
	void (*BindRenderbuffer)(U, U);
	void (*RenderbufferStorage)(U, U, int, int);
	void (*DeleteRenderbuffers)(int, const U *);
	void (*FramebufferRenderbuffer)(U, U, U, U);
	void (*FramebufferTexture2D)(U, U, U, U, int);
	U (*CheckFramebufferStatus)(U);
	void (*GenTextures)(int, U *);
	void (*BindTexture)(U, U);
	void (*TexStorage2D)(U, int, U, int, int);
	void (*DeleteTextures)(int, const U *);
	void (*GenBuffers)(int, U *);
	void (*BindBuffer)(U, U);
	void (*BufferData)(U, intptr_t, const void *, U);
	void (*DeleteBuffers)(int, const U *);
	void *(*MapBufferRange)(U, intptr_t, intptr_t, U);
	unsigned char (*UnmapBuffer)(U);
	void (*ReadPixels)(int, int, int, int, U, U, void *);
	void (*GetIntegerv)(U, int *);
	void (*PixelStorei)(U, int);
	void (*Flush)();
	void (*Finish)();
} gl;

#if PPSSPP_PLATFORM(IOS)
static void *Library() {
	static void *library = dlopen("/System/Library/Frameworks/OpenGLES.framework/OpenGLES", RTLD_NOW | RTLD_GLOBAL);
	return library;
}
void *OffscreenGL::Proc(const char *name) { return Library() ? dlsym(Library(), name) : nullptr; }

static bool Current(id context) {
	const Class type = objc_getClass("EAGLContext");
	return type && ((BOOL (*)(id, SEL, id))objc_msgSend)((id)type, sel_registerName("setCurrentContext:"), context);
}
static bool MakeContext(void **context, void **) {
	const Class type = Library() ? objc_getClass("EAGLContext") : nullptr;
	if (!type) {
		return false;
	}
	id fresh = ((id (*)(id, SEL))objc_msgSend)((id)type, sel_registerName("alloc"));
	fresh = ((id (*)(id, SEL, unsigned long))objc_msgSend)(fresh, sel_registerName("initWithAPI:"), 3ul);  // OpenGL ES 3
	if (!fresh || !Current(fresh)) {
		return false;
	}
	*context = (void *)fresh;
	return true;
}
static void DropContext(void *context, void *) {
	Current(nullptr);
	((void (*)(id, SEL))objc_msgSend)((id)context, sel_registerName("release"));
}
#else
// Para probarlo en el ordenador.
static void *Egl(const char *name) {
	static void *library = dlopen("libEGL.so.1", RTLD_NOW | RTLD_GLOBAL);
	return library ? dlsym(library, name) : nullptr;
}
void *OffscreenGL::Proc(const char *name) {
	const auto get = (void *(*)(const char *))Egl("eglGetProcAddress");
	return get ? get(name) : nullptr;
}
static bool MakeContext(void **context, void **display) {
	if (getenv("NEXUS_NOGL")) {
		return false;
	}
	const auto get = (void *(*)(U, void *, const intptr_t *))Egl("eglGetPlatformDisplay");
	const auto start = (U (*)(void *, int *, int *))Egl("eglInitialize");
	const auto choose = (U (*)(void *, const int *, void **, int, int *))Egl("eglChooseConfig");
	const auto bind = (U (*)(U))Egl("eglBindAPI");
	const auto create = (void *(*)(void *, void *, void *, const int *))Egl("eglCreateContext");
	const auto use = (U (*)(void *, void *, void *, void *))Egl("eglMakeCurrent");
	if (!get || !start || !choose || !bind || !create || !use) {
		return false;
	}
	*display = get(0x31DD, nullptr, nullptr);  // Sin pantalla.
	const int want[] = { 0x3040, 0x40, 0x3033, 0, 0x3038 }, version[] = { 0x3098, 3, 0x3038 };
	void *config = nullptr;
	int count = 0;
	if (!*display || !start(*display, nullptr, nullptr) || !choose(*display, want, &config, 1, &count) || !count) {
		return false;
	}
	bind(0x30A0);
	*context = create(*display, config, nullptr, version);
	return *context && use(*display, nullptr, nullptr, *context);
}
static void DropContext(void *context, void *display) {
	((U (*)(void *, void *, void *, void *))Egl("eglMakeCurrent"))(display, nullptr, nullptr, nullptr);
	((U (*)(void *, void *))Egl("eglDestroyContext"))(display, context);
}
#endif

bool OffscreenGL::Start() {
	if (context_) {
		return true;
	}
	void *context = nullptr;
	if (!MakeContext(&context, &display_)) {
		ERROR_LOG(Log::System, "Motor: no hay OpenGL ES 3");
		return false;
	}
	context_ = context;
#define GET(name) if (!(gl.name = (decltype(gl.name))Proc("gl" #name))) { ERROR_LOG(Log::System, "Motor: falta gl" #name); Stop(); return false; }
	GET(GenFramebuffers) GET(BindFramebuffer) GET(DeleteFramebuffers) GET(GenRenderbuffers) GET(BindRenderbuffer) GET(RenderbufferStorage)
	GET(DeleteRenderbuffers) GET(FramebufferRenderbuffer) GET(FramebufferTexture2D) GET(CheckFramebufferStatus) GET(GenTextures) GET(BindTexture)
	GET(TexStorage2D) GET(DeleteTextures) GET(GenBuffers) GET(BindBuffer) GET(BufferData) GET(DeleteBuffers) GET(MapBufferRange) GET(UnmapBuffer)
	GET(ReadPixels) GET(GetIntegerv) GET(PixelStorei) GET(Flush) GET(Finish)
#undef GET
	return true;
}

bool OffscreenGL::Frame(int maxWidth, int maxHeight) {
	if (!context_ || maxWidth <= 0 || maxHeight <= 0) {
		return false;
	}
	width_ = maxWidth;
	height_ = maxHeight;
	gl.GenTextures(1, &color_);
	gl.BindTexture(TEXTURE_2D, color_);
	gl.TexStorage2D(TEXTURE_2D, 1, RGBA8, width_, height_);
	gl.BindTexture(TEXTURE_2D, 0);
	gl.GenRenderbuffers(1, &depth_);
	gl.BindRenderbuffer(RENDERBUFFER, depth_);
	gl.RenderbufferStorage(RENDERBUFFER, DEPTH24_STENCIL8, width_, height_);
	gl.BindRenderbuffer(RENDERBUFFER, 0);
	gl.GenFramebuffers(1, &framebuffer_);
	gl.BindFramebuffer(FRAMEBUFFER, framebuffer_);
	gl.FramebufferTexture2D(FRAMEBUFFER, COLOR_ATTACHMENT0, TEXTURE_2D, color_, 0);
	gl.FramebufferRenderbuffer(FRAMEBUFFER, DEPTH_STENCIL_ATTACHMENT, RENDERBUFFER, depth_);
	const bool ok = gl.CheckFramebufferStatus(FRAMEBUFFER) == FRAMEBUFFER_COMPLETE;
	gl.GenBuffers(2, buffers_);
	return ok;
}

bool OffscreenGL::Read(int width, int height, std::vector<uint32_t> *out) {
	if (!framebuffer_ || width <= 0 || height <= 0 || width > width_ || height > height_) {
		return false;
	}
	// El motor recuerda lo que tenía puesto, así que hay que dejarlo todo como estaba.
	int readBefore = 0, packBefore = 0, alignBefore = 4, rowBefore = 0;
	gl.GetIntegerv(READ_FRAMEBUFFER_BINDING, &readBefore);
	gl.GetIntegerv(PIXEL_PACK_BUFFER_BINDING, &packBefore);
	gl.GetIntegerv(PACK_ALIGNMENT, &alignBefore);
	gl.GetIntegerv(PACK_ROW_LENGTH, &rowBefore);
	gl.BindFramebuffer(READ_FRAMEBUFFER, framebuffer_);
	gl.PixelStorei(PACK_ALIGNMENT, 4);
	gl.PixelStorei(PACK_ROW_LENGTH, 0);

	const int now = next_, last = !next_;
	gl.BindBuffer(PIXEL_PACK_BUFFER, buffers_[now]);
	if (sizes_[now][0] != width || sizes_[now][1] != height) {
		gl.BufferData(PIXEL_PACK_BUFFER, (intptr_t)width * height * 4, nullptr, STREAM_READ);
		sizes_[now][0] = width;
		sizes_[now][1] = height;
	}
	gl.ReadPixels(0, 0, width, height, RGBA, UNSIGNED_BYTE, nullptr);
	gl.Flush();
	next_ = last;

	bool ok = false;
	if (sizes_[last][0] == width && sizes_[last][1] == height) {
		gl.BindBuffer(PIXEL_PACK_BUFFER, buffers_[last]);
		const uint32_t *data = (const uint32_t *)gl.MapBufferRange(PIXEL_PACK_BUFFER, 0, (intptr_t)width * height * 4, MAP_READ_BIT);
		if (data) {
			out->resize((size_t)width * height);
			for (int y = 0; y < height; y++) {
				const uint32_t *from = data + (size_t)(height - 1 - y) * width;  // OpenGL empieza por abajo.
				uint32_t *to = out->data() + (size_t)y * width;
				for (int x = 0; x < width; x++) {
					to[x] = from[x] | 0xFF000000;
				}
			}
			gl.UnmapBuffer(PIXEL_PACK_BUFFER);
			ok = true;
		}
	}
	gl.BindBuffer(PIXEL_PACK_BUFFER, packBefore);
	gl.PixelStorei(PACK_ALIGNMENT, alignBefore);
	gl.PixelStorei(PACK_ROW_LENGTH, rowBefore);
	gl.BindFramebuffer(READ_FRAMEBUFFER, readBefore);
	return ok;
}

void OffscreenGL::Finish() {
	if (context_ && gl.Finish) {
		gl.Finish();
	}
}

void OffscreenGL::Stop() {
	if (!context_) {
		return;
	}
	if (framebuffer_) {
		gl.BindFramebuffer(FRAMEBUFFER, 0);
		gl.DeleteFramebuffers(1, &framebuffer_);
		gl.DeleteTextures(1, &color_);
		gl.DeleteRenderbuffers(1, &depth_);
		gl.DeleteBuffers(2, buffers_);
	}
	DropContext(context_, display_);
	context_ = nullptr;
	framebuffer_ = color_ = depth_ = 0;
	memset(sizes_, 0, sizeof(sizes_));
}

}  // namespace Nexus
