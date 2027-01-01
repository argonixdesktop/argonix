/* SPDX-License-Identifier: MIT */
// GPU-backed WLD renderer for PureDarwin's native Radeon scanout.
#define _DARWIN_C_SOURCE 1
#define _GNU_SOURCE 1
#define GL_GLEXT_PROTOTYPES 1
#ifdef __linux__
#include <errno.h>
#include <fcntl.h>
#include <linux/dma-buf.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#endif
#include "wld-private.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <math.h>
#include <string.h>
#include <stdarg.h>
#include <strings.h>
#ifdef __linux__
#include "drm.h"
#include <unistd.h>
#else
#include <sys/sysctl.h>
#endif

// EGL and GL load on first use: libgallium is large, and a CPU-composited session must not wait for it at launch
#define GL_FUNCS(X) \
	X(eglBindAPI) \
	X(eglChooseConfig) \
	X(eglCreateContext) \
	X(eglCreatePbufferSurface) \
	X(eglDestroyContext) \
	X(eglDestroySurface) \
	X(eglGetError) \
	X(eglGetPlatformDisplay) \
	X(eglGetProcAddress) \
	X(eglInitialize) \
	X(eglMakeCurrent) \
	X(eglQueryString) \
	X(eglTerminate) \
	X(glActiveTexture) \
	X(glAttachShader) \
	X(glBindAttribLocation) \
	X(glBindBuffer) \
	X(glBindFramebuffer) \
	X(glBindRenderbuffer) \
	X(glBindTexture) \
	X(glBindVertexArray) \
	X(glBlendFunc) \
	X(glBlitFramebuffer) \
	X(glBufferData) \
	X(glCheckFramebufferStatus) \
	X(glClientWaitSync) \
	X(glClear) \
	X(glClearColor) \
	X(glCompileShader) \
	X(glCreateProgram) \
	X(glCreateShader) \
	X(glDeleteBuffers) \
	X(glDeleteFramebuffers) \
	X(glDeleteProgram) \
	X(glDeleteRenderbuffers) \
	X(glDeleteShader) \
	X(glDeleteSync) \
	X(glDeleteTextures) \
	X(glDeleteVertexArrays) \
	X(glDisable) \
	X(glDrawArrays) \
	X(glEnable) \
	X(glEnableVertexAttribArray) \
	X(glFenceSync) \
	X(glFinish) \
	X(glFlush) \
	X(glFramebufferRenderbuffer) \
	X(glFramebufferTexture2D) \
	X(glGenBuffers) \
	X(glGenFramebuffers) \
	X(glGenRenderbuffers) \
	X(glGenTextures) \
	X(glGenVertexArrays) \
	X(glGetError) \
	X(glGetProgramiv) \
	X(glGetShaderiv) \
	X(glGetString) \
	X(glGetUniformLocation) \
	X(glLinkProgram) \
	X(glMapBufferRange) \
	X(glPixelStorei) \
	X(glReadBuffer) \
	X(glReadPixels) \
	X(glScissor) \
	X(glShaderSource) \
	X(glTexImage2D) \
	X(glTexParameteri) \
	X(glTexSubImage2D) \
	X(glUniform1f) \
	X(glUniform1i) \
	X(glUniform2f) \
	X(glUniform4f) \
	X(glUnmapBuffer) \
	X(glUseProgram) \
	X(glVertexAttribPointer) \
	X(glViewport) \

#define GL_DECLARE(name) static __typeof__(name) *p_##name;
GL_FUNCS(GL_DECLARE)

static bool load_gl(void)
{
	static int state;
	if(state) return state>0;
	state=-1;
#ifdef __linux__
	void *egl=dlopen("libEGL.so.1",RTLD_NOW|RTLD_GLOBAL);
	// glvnd's GL without GLX, which would bring Xlib into the compositor
	void *gl=dlopen("libOpenGL.so.0",RTLD_NOW|RTLD_GLOBAL);
	if(!gl) gl=dlopen("libGL.so.1",RTLD_NOW|RTLD_GLOBAL);
#else
	void *egl=dlopen("/usr/lib/libEGL.1.dylib",RTLD_NOW|RTLD_GLOBAL);
	void *gl=dlopen("/usr/lib/libGL.1.dylib",RTLD_NOW|RTLD_GLOBAL);
#endif
	if(!egl || !gl) {
		fprintf(stderr,"neuwld: no GL libraries: %s\n",dlerror());
		return false;
	}
#define GL_LOAD(name) \
	if(!(p_##name=dlsym(gl,#name)) && !(p_##name=dlsym(egl,#name))) { \
		fprintf(stderr,"neuwld: no %s\n",#name); \
		return false; \
	}
	GL_FUNCS(GL_LOAD)
	state=1;
	return true;
}

#define eglBindAPI p_eglBindAPI
#define eglChooseConfig p_eglChooseConfig
#define eglCreateContext p_eglCreateContext
#define eglCreatePbufferSurface p_eglCreatePbufferSurface
#define eglDestroyContext p_eglDestroyContext
#define eglDestroySurface p_eglDestroySurface
#define eglGetError p_eglGetError
#define eglGetPlatformDisplay p_eglGetPlatformDisplay
#define eglGetProcAddress p_eglGetProcAddress
#define eglInitialize p_eglInitialize
#define eglMakeCurrent p_eglMakeCurrent
#define eglTerminate p_eglTerminate
#define glActiveTexture p_glActiveTexture
#define glAttachShader p_glAttachShader
#define glBindAttribLocation p_glBindAttribLocation
#define glBindBuffer p_glBindBuffer
#define glBindFramebuffer p_glBindFramebuffer
#define glBindRenderbuffer p_glBindRenderbuffer
#define glBindTexture p_glBindTexture
#define glBindVertexArray p_glBindVertexArray
#define glBlendFunc p_glBlendFunc
#define glBlitFramebuffer p_glBlitFramebuffer
#define glBufferData p_glBufferData
#define glCheckFramebufferStatus p_glCheckFramebufferStatus
#define glClientWaitSync p_glClientWaitSync
#define glClear p_glClear
#define glClearColor p_glClearColor
#define glCompileShader p_glCompileShader
#define glCreateProgram p_glCreateProgram
#define glCreateShader p_glCreateShader
#define glDeleteBuffers p_glDeleteBuffers
#define glDeleteFramebuffers p_glDeleteFramebuffers
#define glDeleteProgram p_glDeleteProgram
#define glDeleteRenderbuffers p_glDeleteRenderbuffers
#define glDeleteShader p_glDeleteShader
#define glDeleteSync p_glDeleteSync
#define glDeleteTextures p_glDeleteTextures
#define glDeleteVertexArrays p_glDeleteVertexArrays
#define glDisable p_glDisable
#define glDrawArrays p_glDrawArrays
#define glEnable p_glEnable
#define glEnableVertexAttribArray p_glEnableVertexAttribArray
#define glFenceSync p_glFenceSync
#define glFinish p_glFinish
#define glFlush p_glFlush
#define glFramebufferRenderbuffer p_glFramebufferRenderbuffer
#define glFramebufferTexture2D p_glFramebufferTexture2D
#define glGenBuffers p_glGenBuffers
#define glGenFramebuffers p_glGenFramebuffers
#define glGenRenderbuffers p_glGenRenderbuffers
#define glGenTextures p_glGenTextures
#define glGenVertexArrays p_glGenVertexArrays
#define glGetError p_glGetError
#define glGetProgramiv p_glGetProgramiv
#define glGetShaderiv p_glGetShaderiv
#define glGetString p_glGetString
#define glGetUniformLocation p_glGetUniformLocation
#define glLinkProgram p_glLinkProgram
#define glMapBufferRange p_glMapBufferRange
#define glPixelStorei p_glPixelStorei
#define glReadBuffer p_glReadBuffer
#define glReadPixels p_glReadPixels
#define glScissor p_glScissor
#define glShaderSource p_glShaderSource
#define glTexImage2D p_glTexImage2D
#define glTexParameteri p_glTexParameteri
#define glTexSubImage2D p_glTexSubImage2D
#define glUniform1f p_glUniform1f
#define glUniform1i p_glUniform1i
#define glUniform2f p_glUniform2f
#define glUniform4f p_glUniform4f
#define glUnmapBuffer p_glUnmapBuffer
#define glUseProgram p_glUseProgram
#define glVertexAttribPointer p_glVertexAttribPointer
#define glViewport p_glViewport

struct gl_target {
	struct wld_buffer *buffer;
	GLuint texture, fbo;
	// the memory the display reads, when the buffer is one of DRM's: flush copies what was drawn into it
	EGLImageKHR scanout_image;
	GLuint scanout_rb, scanout_fbo;
	// the display's buffer is no render target here, flush copies the frame into it. It stays mapped while it is a
	// target: the mapping can be a shadow that wld_flush brings to the display afterwards
	bool read_back, mapped;
	// the memory the display reads when another card shows it, and the pack buffer the frames get there through
	uint8_t *memory;
	GLuint pack;
	const uint8_t *packed;
	bool pack_refused;
	// or how the other card fetches them by itself
	struct gl_arrival *arrival;
};

struct gl_copy;

struct gl_upload {
	struct wld_buffer *buffer;
	GLuint texture;
	uint32_t width, height;
	uint64_t used;
	bool valid;
};

// what a window shows, kept from frame to frame
struct gl_content {
	struct gl_content *next;
	const void *owner;
	struct gl_upload upload;
	// where the texture is behind the buffer
	pixman_region32_t stale;
#ifdef __linux__
	// memory the GPU takes pixels from by itself. A thread fills one as soon as the window has a new picture, the other can
	// still be in the GPU's hands. Laid out as the window without a gap between rows
	struct gl_stage {
		GLuint buffer;
		uint8_t *memory;
		GLsync taken;
	} stages[2];
	uint32_t stage_width, stage_height;
	int stage;
	bool stage_refused;
	// what the stage holds of the picture in this buffer, and the copy that may still be under way
	pixman_region32_t staged;
	const struct wld_buffer *staged_from;
	struct gl_fill *fill;
#endif
};

struct gl_renderer {
	struct wld_renderer base;
	EGLDisplay display;
	EGLSurface surface;
	EGLContext context;
	GLuint program, vao, vbo, upload;
	GLuint active_upload;
	struct gl_upload uploads[12];
	struct gl_content *contents;
	uint64_t upload_serial;
	GLuint present_texture, present_fbo;
	uint32_t present_width, present_height;
	// reads back go through their own copy, so a second display never touches what the first scans out
	GLuint readback_texture, readback_fbo;
	uint32_t readback_width, readback_height;
	bool readback_new;
	// the pack buffer read backs go through, kept so its storage and cpu mapping outlive a frame
	GLuint pack_buffer;
	size_t pack_size;
	GLint use_texture, opaque, color;
	GLint u_masked, u_mask_rect, u_target_height;
	// the a8 masks for texture unit 1 while masked draws run, and which generation each holds. A window has one for its
	// corners and one for its shadow, so they stay from frame to frame
	struct gl_mask {
		GLuint texture;
		unsigned generation;
		uint64_t used;
	} masks[16];
	uint64_t mask_serial;
	bool mask_active;
	// blur: a gaussian program and two half-size ping-pong textures
	GLuint blur_program, blur_tex[2], blur_fbo[2];
	GLint blur_dir;
	int blur_w, blur_h;
	// the magnifier's program, made when it is first used
	GLuint scale_program;
	GLint scale_size, scale_factor;
	bool scale_failed;
	// two for each display, and two more for one that is zoomed or turned
	struct gl_target targets[4 + 4 * WLD_GL_MAX_OUTPUTS];
	struct gl_target *target;
	// the scanout copy changed size, so the next present is whole and its resource id is new
	bool present_new;
	uint32_t present_resource;
	// the display's own buffers imported from dma-bufs, the composite is blitted straight into one
	// one pair per display, output 0 is the first display, the others are extra displays
	struct gl_scanout {
		EGLImageKHR image[2];
		GLuint rb[2], fbo[2];
		int count;
		uint32_t width, height;
	} scanout[WLD_GL_MAX_OUTPUTS];
	bool failed, software;
	unsigned presents, fail_after;
	// a robust context reports a GPU reset instead of Mesa aborting the compositor, reset_after simulates one
	GLenum (*reset_status)(void);
	unsigned reset_after;
	// the display waits for the GPU by itself (implicit fences), so a frame need not be finished before the flip
	bool implicit_sync;
	// a fence can leave GL as a sync file
	bool native_fence;
	// whoever draws takes a fence before the display gets the frame, so flush does not wait for the GPU
	bool fenced;
	// frames for another card that wait for the fence of this one
	struct gl_copy *copies;
	// what the next flush brings that the picture of this owner does not have yet, see wld_gl_set_changed
	const void *changed_owner;
	const pixman_region32_t *changed;
	// the device the display was opened on, for the log
	char device[96];
};

static const char vertex_source[] =
    "#version 150\n"
    "in vec2 position; in vec2 texcoord; out vec2 uv;\n"
    "void main(){ uv=texcoord; gl_Position=vec4(position,0,1); }\n";
// mask_rect places an a8 mask on the target in top-left pixels, for shadows and rounded corners
static const char fragment_source[] =
    "#version 150\n"
    "in vec2 uv; out vec4 pixel; uniform sampler2D image; uniform sampler2D mask;\n"
    "uniform vec4 tint; uniform int textured; uniform int force_opaque;\n"
    "uniform int masked; uniform vec4 mask_rect; uniform float target_height;\n"
    "void main(){ pixel=textured!=0 ? texture(image,uv)*tint : tint;"
    " if(force_opaque!=0) pixel.a=textured!=0 ? tint.a : 1.0;"
    " if(masked!=0) pixel*=texture(mask,(vec2(gl_FragCoord.x,target_height-gl_FragCoord.y)-mask_rect.xy)/mask_rect.zw).r; }\n";

// 9 taps along dir, the weights of a gaussian with sigma about 2 texels
static const char blur_source[] =
    "#version 150\n"
    "in vec2 uv; out vec4 pixel; uniform sampler2D image; uniform vec2 dir;\n"
    "void main(){ vec4 c=texture(image,uv)*0.2270270270;\n"
    " c+=(texture(image,uv+dir*1.3846153846)+texture(image,uv-dir*1.3846153846))*0.3162162162;\n"
    " c+=(texture(image,uv+dir*3.2307692308)+texture(image,uv-dir*3.2307692308))*0.0702702703;\n"
    " pixel=c; }\n";

// uv in pixels of the image: one sample, moved onto the pixel's centre except where the target pixel straddles two
static const char scale_source[] =
    "#version 150\n"
    "in vec2 uv; out vec4 pixel; uniform sampler2D image; uniform vec2 size; uniform float factor;\n"
    "void main(){ vec2 t=uv-0.5; vec2 i=floor(t);\n"
    " vec2 f=clamp((t-i-0.5)*factor+0.5,0.0,1.0);\n"
    " pixel=texture(image,clamp(i+f+0.5,vec2(0.5),size-0.5)/size); }\n";

// ARGON_GFX_TRACE: each renderer call, to find one that stalls
static int gl_trace(void)
{
	// ARGON_GFX_TRACE=2 also traces each fill and blit, any other value is level 1
	static int on=-1;
	if(on<0) {
		const char *v=getenv("ARGON_GFX_TRACE");
		on=v ? (atoi(v)>1 ? atoi(v) : 1) : 0;
	}
	return on;
}

static inline struct gl_renderer *gl_renderer(struct wld_renderer *base)
{
	return (struct gl_renderer *)base;
}

// on a gl 3.1 context the same shaders compile as glsl 1.40, nothing in them needs 1.50
static bool glsl_140;
// a gl 2.1 context (nv30 and nv40 under nouveau) takes them rewritten as glsl 1.20
static bool glsl_120;

// copies src into out with every from replaced by to
static void replace_all(char *out, size_t size, const char *src, const char *from, const char *to)
{
	size_t n = 0, from_len = strlen(from), to_len = strlen(to);

	while (*src && n + 1 < size) {
		if (!strncmp(src, from, from_len) && n + to_len < size) {
			memcpy(out + n, to, to_len);
			n += to_len;
			src += from_len;
		} else
			out[n++] = *src++;
	}
	out[n] = 0;
}

// the 1.50 sources as glsl 1.20: attribute and varying, gl_FragColor and texture2D
static void glsl_120_source(GLenum kind, const char *source, char *out, size_t size)
{
	char a[2048], b[2048];
	const char *body = source + sizeof("#version 150\n") - 1;

	if (kind == GL_VERTEX_SHADER) {
		replace_all(a, sizeof(a), body, "in vec2", "attribute vec2");
		replace_all(b, sizeof(b), a, "out vec2", "varying vec2");
	} else {
		replace_all(a, sizeof(a), body, "in vec2", "varying vec2");
		replace_all(b, sizeof(b), a, " out vec4 pixel;", "");
	}
	replace_all(a, sizeof(a), b, "texture(", "texture2D(");
	snprintf(out, size, "#version 120\n%s%s", kind == GL_FRAGMENT_SHADER ? "#define pixel gl_FragColor\n" : "", a);
}

static GLuint compile(GLenum kind, const char *source)
{
	GLuint shader = glCreateShader(kind);
	GLint ok = 0;
	const char *sources[2] = { "#version 140\n", source + sizeof("#version 150\n") - 1 };
	char rewritten[2304];
	const char *source_120 = rewritten;

	if (glsl_120) {
		glsl_120_source(kind, source, rewritten, sizeof(rewritten));
		glShaderSource(shader, 1, &source_120, NULL);
	} else if (glsl_140)
		glShaderSource(shader, 2, sources, NULL);
	else
		glShaderSource(shader, 1, &source, NULL);
	glCompileShader(shader);
	glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
	if (!ok) { glDeleteShader(shader); return 0; }
	return shader;
}

static bool make_current(struct gl_renderer *r)
{
	return eglMakeCurrent(r->display, r->surface, r->surface, r->context);
}

// the render node of a pci device from kern.pd_dri.devices, by "vvvv:dddd" or its bus id "pci:..."
static bool pci_render_node(const char *want, char *path, size_t size)
{
#ifdef __linux__
	// udev names them by bus id, pci-0000:00:02.0-render
	char link[128];

	snprintf(link, sizeof(link), "/dev/dri/by-path/pci-%s-render", strncmp(want, "pci:", 4) ? want : want + 4);
	char *real = realpath(link, NULL);
	if (!real) return false;
	snprintf(path, size, "%s", real);
	free(real);
	return true;
#else
	char *text, *line, *next;
	size_t len = 0;
	bool found = false;

	if (sysctlbyname("kern.pd_dri.devices", NULL, &len, NULL, 0) != 0 || !len) return false;
	text = malloc(len + 1);
	if (!text) return false;
	if (sysctlbyname("kern.pd_dri.devices", text, &len, NULL, 0) != 0) { free(text); return false; }
	text[len] = 0;
	for (line = text; line && *line && !found; line = next) {
		unsigned minor, vendor, device;
		char id[64], pair[16];

		next = strchr(line, '\n');
		if (next) *next++ = 0;
		if (sscanf(line, "%u %63s %x %x", &minor, id, &vendor, &device) != 4 || minor < 128) continue;
		snprintf(pair, sizeof(pair), "%04x:%04x", vendor, device);
		if (strcasecmp(want, pair) && strcmp(want, id)) continue;
		snprintf(path, size, "/dev/dri/renderD%u", minor);
		found = true;
	}
	free(text);
	return found;
#endif
}

EXPORT bool wld_gl_pci_render_node(const char *pci, char *path, size_t size)
{
	return pci && pci_render_node(pci, path, size);
}

// an egl device by its render node or primary node path, or the software one
static EGLDeviceEXT find_device(const char *node, bool software)
{
	PFNEGLQUERYDEVICESEXTPROC query_devices = (void *)eglGetProcAddress("eglQueryDevicesEXT");
	PFNEGLQUERYDEVICESTRINGEXTPROC query_string = (void *)eglGetProcAddress("eglQueryDeviceStringEXT");
	EGLDeviceEXT devices[16];
	EGLint count = 0;

	if (!query_devices || !query_string || !query_devices(16, devices, &count)) return EGL_NO_DEVICE_EXT;
	for (EGLint i = 0; i < count; i++) {
		const char *ext = query_string(devices[i], EGL_EXTENSIONS);
		const char *file;

		if (software) {
			if (ext && strstr(ext, "EGL_MESA_device_software")) return devices[i];
			continue;
		}
		if (ext && strstr(ext, "EGL_EXT_device_drm_render_node")) {
			file = query_string(devices[i], EGL_DRM_RENDER_NODE_FILE_EXT);
			if (file && !strcmp(file, node)) return devices[i];
		}
		if (ext && strstr(ext, "EGL_EXT_device_drm")) {
			file = query_string(devices[i], EGL_DRM_DEVICE_FILE_EXT);
			if (file && !strcmp(file, node)) return devices[i];
		}
	}
	return EGL_NO_DEVICE_EXT;
}

// ARGON_GPU: auto (mesa's default), soft (llvmpipe), a render node, a pci id, or a gallium driver name
static bool software_forced;

static EGLDisplay open_display(struct gl_renderer *r, const char *gpu)
{
	char node[64];
	EGLDeviceEXT device;
	EGLDisplay display;

	if (!gpu || !*gpu || !strcmp(gpu, "auto")) {
		snprintf(r->device, sizeof(r->device), "auto");
		return eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
	}
	if (!strcmp(gpu, "soft") || !strcmp(gpu, "llvmpipe")) {
		// the device platform's software device, and llvmpipe ahead of virpipe in mesa's sw list
		if (!getenv("LIBGL_ALWAYS_SOFTWARE") && !getenv("GALLIUM_DRIVER")) software_forced = true;
		setenv("GALLIUM_DRIVER", "llvmpipe", 1);
		setenv("LIBGL_ALWAYS_SOFTWARE", "1", 1);
		device = find_device(NULL, true);
		snprintf(r->device, sizeof(r->device), "soft (%s)", device ? "egl software device" : "surfaceless");
		if (device) {
			display = eglGetPlatformDisplay(EGL_PLATFORM_DEVICE_EXT, device, NULL);
			if (display != EGL_NO_DISPLAY) return display;
		}
		return eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
	}
	if (!strncmp(gpu, "/dev/", 5))
		snprintf(node, sizeof(node), "%s", gpu);
	else if (!strncmp(gpu, "renderD", 7) || !strncmp(gpu, "card", 4))
		snprintf(node, sizeof(node), "/dev/dri/%s", gpu);
	else if (!pci_render_node(gpu, node, sizeof(node))) {
		if (strchr(gpu, ':')) {
			fprintf(stderr, "neuwld: ARGON_GPU %s: no such pci device in kern.pd_dri.devices\n", gpu);
			return EGL_NO_DISPLAY;
		}
		// virpipe, zink and the other sw-winsys drivers have no node
		setenv("GALLIUM_DRIVER", gpu, 1);
		if (!strcmp(gpu, "zink")) {
			setenv("MESA_LOADER_DRIVER_OVERRIDE", "zink", 1);
			device = find_device(NULL, true);
			snprintf(r->device, sizeof(r->device), "gallium zink (%s)", device ? "egl software device" : "surfaceless");
			if (device) {
				display = eglGetPlatformDisplay(EGL_PLATFORM_DEVICE_EXT, device, NULL);
				if (display != EGL_NO_DISPLAY) return display;
			}
		} else {
			snprintf(r->device, sizeof(r->device), "gallium %s", gpu);
		}
		return eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
	}
	device = find_device(node, false);
	if (!device) {
		fprintf(stderr, "neuwld: ARGON_GPU %s: no egl device for %s\n", gpu, node);
		return EGL_NO_DISPLAY;
	}
	snprintf(r->device, sizeof(r->device), "%s", node);
	return eglGetPlatformDisplay(EGL_PLATFORM_DEVICE_EXT, device, NULL);
}

static bool initialize_gl(struct gl_renderer *r, const char *gpu)
{
	EGLConfig config;
	EGLint count;
	const EGLint config_attr[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
		EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_NONE };
	const EGLint surface_attr[] = { EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE };
	const EGLint context_attr[] = { EGL_CONTEXT_MAJOR_VERSION, 3,
		EGL_CONTEXT_MINOR_VERSION, 2, EGL_CONTEXT_OPENGL_PROFILE_MASK,
		EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE };
	r->display = open_display(r, gpu);
	// each step says why it failed, so a machine that falls back to the CPU leaves the reason in the log
	if (r->display == EGL_NO_DISPLAY) {
		fprintf(stderr, "neuwld: no EGL display, error 0x%x\n", eglGetError());
		return false;
	}
	if (!eglInitialize(r->display, NULL, NULL)) {
		fprintf(stderr, "neuwld: eglInitialize failed, error 0x%x\n", eglGetError());
		return false;
	}
	if (!eglBindAPI(EGL_OPENGL_API) || !eglChooseConfig(r->display, config_attr, &config, 1, &count) || !count) {
		fprintf(stderr, "neuwld: no EGL config for desktop GL, error 0x%x\n", eglGetError());
		return false;
	}
	r->surface = eglCreatePbufferSurface(r->display, config, surface_attr);
	// asked for first with reset notification: a non-robust radeonsi context aborts the process when the GPU is reset
	// (amdgpu_ctx_set_sw_reset_status), a robust one reports it and the compositor falls back to the CPU
	if (!getenv("ARGON_GFX_NO_ROBUST")) {
		const EGLint robust_attr[] = { EGL_CONTEXT_MAJOR_VERSION, 3,
			EGL_CONTEXT_MINOR_VERSION, 2, EGL_CONTEXT_OPENGL_PROFILE_MASK,
			EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_CONTEXT_OPENGL_RESET_NOTIFICATION_STRATEGY,
			EGL_LOSE_CONTEXT_ON_RESET, EGL_NONE };
		r->context = eglCreateContext(r->display, config, EGL_NO_CONTEXT, robust_attr);
	}
	if (r->context == EGL_NO_CONTEXT)
		r->context = eglCreateContext(r->display, config, EGL_NO_CONTEXT, context_attr);
	else
		fprintf(stderr, "neuwld: robust context, a GPU reset is reported\n");
	// a gpu with core 3.1 but not 3.2 (freedreno's a3xx): the same renderer, glsl 1.40
	if (r->context == EGL_NO_CONTEXT) {
		const EGLint context_31[] = { EGL_CONTEXT_MAJOR_VERSION, 3,
			EGL_CONTEXT_MINOR_VERSION, 1, EGL_CONTEXT_OPENGL_PROFILE_MASK,
			EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE };
		r->context = eglCreateContext(r->display, config, EGL_NO_CONTEXT, context_31);
		glsl_140 = r->context != EGL_NO_CONTEXT;
	}
	// no core profile at all: mesa's compatibility context, 2.1 on nv30, with its fbo, blit and vao extensions
	if (r->context == EGL_NO_CONTEXT) {
		const EGLint context_21[] = { EGL_CONTEXT_MAJOR_VERSION, 2, EGL_CONTEXT_MINOR_VERSION, 1, EGL_NONE };
		r->context = eglCreateContext(r->display, config, EGL_NO_CONTEXT, context_21);
		glsl_120 = r->context != EGL_NO_CONTEXT;
		if (glsl_120)
			fprintf(stderr, "neuwld: no gl 3.1, compositing on a gl 2.1 context with glsl 1.20\n");
	}
	if (r->surface == EGL_NO_SURFACE || r->context == EGL_NO_CONTEXT || !make_current(r)) {
		fprintf(stderr, "neuwld: no GL %s, error 0x%x\n", r->surface == EGL_NO_SURFACE ? "surface" :
		        r->context == EGL_NO_CONTEXT ? "context" : "current context", eglGetError());
		return false;
	}
	GLuint vs = compile(GL_VERTEX_SHADER, vertex_source);
	GLuint fs = compile(GL_FRAGMENT_SHADER, fragment_source);
	if (!vs || !fs) return false;
	r->program = glCreateProgram();
	glAttachShader(r->program, vs);
	glAttachShader(r->program, fs);
	glBindAttribLocation(r->program, 0, "position");
	glBindAttribLocation(r->program, 1, "texcoord");
	glLinkProgram(r->program);
	glDeleteShader(vs); glDeleteShader(fs);
	GLint linked = 0;
	glGetProgramiv(r->program, GL_LINK_STATUS, &linked);
	if (!linked) return false;
	vs = compile(GL_VERTEX_SHADER, vertex_source);
	fs = compile(GL_FRAGMENT_SHADER, blur_source);
	if (!vs || !fs) return false;
	r->blur_program = glCreateProgram();
	glAttachShader(r->blur_program, vs);
	glAttachShader(r->blur_program, fs);
	glBindAttribLocation(r->blur_program, 0, "position");
	glBindAttribLocation(r->blur_program, 1, "texcoord");
	glLinkProgram(r->blur_program);
	glDeleteShader(vs); glDeleteShader(fs);
	glGetProgramiv(r->blur_program, GL_LINK_STATUS, &linked);
	if (!linked) return false;
	r->blur_dir = glGetUniformLocation(r->blur_program, "dir");
	glUseProgram(r->blur_program);
	glUniform1i(glGetUniformLocation(r->blur_program, "image"), 0);
	r->use_texture = glGetUniformLocation(r->program, "textured");
	r->opaque = glGetUniformLocation(r->program, "force_opaque");
	r->color = glGetUniformLocation(r->program, "tint");
	r->u_masked = glGetUniformLocation(r->program, "masked");
	r->u_mask_rect = glGetUniformLocation(r->program, "mask_rect");
	r->u_target_height = glGetUniformLocation(r->program, "target_height");
	glUseProgram(r->program);
	glUniform1i(glGetUniformLocation(r->program, "image"), 0);
	glUniform1i(glGetUniformLocation(r->program, "mask"), 1);
	glUniform1i(r->u_masked, 0);
	glGenVertexArrays(1, &r->vao);
	glBindVertexArray(r->vao);
	glGenBuffers(1, &r->vbo);
	glBindBuffer(GL_ARRAY_BUFFER, r->vbo);
	glEnableVertexAttribArray(0); glEnableVertexAttribArray(1);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void *)0);
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void *)(2*sizeof(float)));
	glGenTextures(1, &r->upload);
	glBindTexture(GL_TEXTURE_2D, r->upload);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glDisable(GL_DEPTH_TEST);
	return glGetError() == GL_NO_ERROR;
}

static bool initialize(struct gl_renderer *r, const char *gpu)
{
	// another renderer before this one may have been on a GPU of less
	glsl_140=glsl_120=software_forced=false;
	bool ok=initialize_gl(r,gpu);
	// or no GPU opens after llvmpipe has
	if(software_forced) { unsetenv("GALLIUM_DRIVER"); unsetenv("LIBGL_ALWAYS_SOFTWARE"); }
	return ok;
}

// the edge of a unit in target pixels. Edges are rounded, not sizes, so boxes that touch still do
static int px(struct gl_renderer *r, int v)
{
	return r->base.density==1 ? v : (int)floorf(v*r->base.density+0.5f);
}

static void draw_pixels(struct gl_renderer *r, int x, int y, int width, int height,
                 float u0, float v0, float u1, float v1, GLuint texture,
                 uint32_t color, bool opaque, bool blend)
{
	if (!r->target || width <= 0 || height <= 0) return;
	int tw = (int)r->target->buffer->width;
	int th = (int)r->target->buffer->height;
	float x0 = 2.f*x/tw - 1.f, x1 = 2.f*(x+width)/tw - 1.f;
	float y0 = 1.f - 2.f*y/th, y1 = 1.f - 2.f*(y+height)/th;
	float vertices[] = { x0,y0,u0,v0, x0,y1,u0,v1,
	                     x1,y0,u1,v0, x1,y1,u1,v1 };
	glBindFramebuffer(GL_FRAMEBUFFER, r->target->fbo);
	glViewport(0, 0, tw, th);
	glUseProgram(r->program);
	glUniform1i(r->use_texture, texture != 0);
	glUniform1i(r->opaque, opaque);
	glUniform1i(r->u_masked, r->mask_active);
	glUniform1f(r->u_target_height, (float)th);
	glUniform4f(r->color, ((color>>16)&255)/255.f, ((color>>8)&255)/255.f,
	            (color&255)/255.f, (color>>24)/255.f);
	glBindTexture(GL_TEXTURE_2D, texture);
	glBindVertexArray(r->vao);
	glBindBuffer(GL_ARRAY_BUFFER, r->vbo);
	glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STREAM_DRAW);
	if (blend) { glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); }
	else glDisable(GL_BLEND);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static void draw(struct gl_renderer *r, int x, int y, int width, int height,
                 float u0, float v0, float u1, float v1, GLuint texture,
                 uint32_t color, bool opaque, bool blend)
{
	int x0=px(r,x), y0=px(r,y);

	draw_pixels(r,x0,y0,px(r,x+width)-x0,px(r,y+height)-y0,u0,v0,u1,v1,texture,color,opaque,blend);
}

// uploads only the boxes about to be drawn (buffer coordinates, NULL for all of it): anything
// drawn from a client buffer is damage, so what the texture holds outside them is never shown
static bool upload_buffer(struct gl_renderer *r, struct wld_buffer *src, const pixman_box32_t *boxes, int count);

extern bool wld_nvgl_is(struct wld_renderer *base);
// ARGON_GFX_TRACE: each upload's size and time
static bool upload(struct gl_renderer *r, struct wld_buffer *src, const pixman_box32_t *boxes, int count)
{
	struct timespec t0,t1;
	bool ok;

	if(!gl_trace()) return upload_buffer(r,src,boxes,count);
	clock_gettime(CLOCK_MONOTONIC,&t0);
	ok=upload_buffer(r,src,boxes,count);
	clock_gettime(CLOCK_MONOTONIC,&t1);
	fprintf(stderr,"ARGON-GL upload %ux%u boxes %d, %ld us\n",src?src->width:0,src?src->height:0,boxes?count:-1,
	        (long)((t1.tv_sec-t0.tv_sec)*1000000+(t1.tv_nsec-t0.tv_nsec)/1000));
	return ok;
}


// the dma-buf import steps and failures, on stderr
static void dmabuf_trace(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
}

// a client's dma-buf, a texture of the renderer's own context: drawn from in place, nothing is uploaded. It keeps the
// descriptor, so another renderer can take it over when this one is lost, and the CPU can read it when it is linear
struct gl_dmabuf {
	struct buffer base;
	int fd;
	uint32_t offset;
	// the planes after the first, with descriptors of their own
	struct wld_dmabuf_plane more[WLD_DMABUF_MAX_PLANES-1];
	int more_count;
	uint64_t modifier;
	void *mapping;
	size_t mapped;
	struct gl_renderer *renderer;
	// this one cannot draw from it in place, it is copied like shared memory
	struct gl_renderer *refused;
	EGLImageKHR image;
	GLuint texture;
	struct gl_dmabuf *next, **link;
};

static struct gl_dmabuf *dmabufs;

#ifdef __linux__
static void dmabuf_sync(struct gl_dmabuf *d, uint64_t flags)
{
	struct dma_buf_sync sync={ .flags=flags };
	while(ioctl(d->fd,DMA_BUF_IOCTL_SYNC,&sync)<0 && (errno==EINTR || errno==EAGAIN));
}
#endif

static bool dmabuf_map(struct buffer *buffer)
{
#ifdef __linux__
	struct gl_dmabuf *d=(struct gl_dmabuf *)buffer;

	// read by the CPU a buffer goes on as four bytes a pixel
	if(d->modifier!=0 || format_bytes_per_pixel(buffer->base.format)!=4) return false;
	if(!d->mapping) {
		size_t size=d->offset+(size_t)buffer->base.pitch*buffer->base.height;
		void *p=mmap(NULL,size,PROT_READ,MAP_SHARED,d->fd,0);
		if(p==MAP_FAILED) return false;
		d->mapping=p; d->mapped=size;
	}
	dmabuf_sync(d,DMA_BUF_SYNC_START|DMA_BUF_SYNC_READ);
	buffer->base.map=(uint8_t *)d->mapping+d->offset;
	return true;
#else
	return false;
#endif
}

static bool dmabuf_unmap(struct buffer *buffer)
{
#ifdef __linux__
	dmabuf_sync((struct gl_dmabuf *)buffer,DMA_BUF_SYNC_END|DMA_BUF_SYNC_READ);
#endif
	buffer->base.map=NULL;
	return true;
}

// the texture goes, the buffer stays. The renderer's context has to be current
static void dmabuf_detach(struct gl_dmabuf *d)
{
	PFNEGLDESTROYIMAGEKHRPROC destroy_image=(PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");

	if(!d->renderer) return;
	if(d->texture) glDeleteTextures(1,&d->texture);
	if(d->image!=EGL_NO_IMAGE_KHR && destroy_image) destroy_image(d->renderer->display,d->image);
	d->texture=0; d->image=EGL_NO_IMAGE_KHR; d->renderer=NULL;
}

static void dmabuf_destroy(struct buffer *buffer)
{
	struct gl_dmabuf *d=(struct gl_dmabuf *)buffer;
	struct gl_renderer *r=d->renderer;

	if(r && make_current(r)) {
		dmabuf_detach(d);
		eglMakeCurrent(r->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
	}
	if((*d->link=d->next)) d->next->link=d->link;
#ifdef __linux__
	if(d->mapping) munmap(d->mapping,d->mapped);
#endif
	if(d->fd>=0) close(d->fd);
	for(int i=0;i<d->more_count;i++) close(d->more[i].fd);
	free(d);
}

// how a client's pixels lie in memory, for what is sent to a texture
static GLenum pixel_order(const struct wld_buffer *b)
{
	return b->format==WLD_FORMAT_ABGR8888 || b->format==WLD_FORMAT_XBGR8888 ? GL_RGBA : GL_BGRA;
}

static bool dmabuf_attach(struct gl_renderer *r, struct gl_dmabuf *d);
static bool is_software(void);
static void check_drawing(struct gl_renderer *r);

static const struct wld_buffer_impl gl_dmabuf_impl={ .map=dmabuf_map, .unmap=dmabuf_unmap, .destroy=dmabuf_destroy };

static void size_upload(struct gl_upload *u, struct wld_buffer *src)
{
	if(u->texture) glDeleteTextures(1,&u->texture);
	glGenTextures(1,&u->texture);
	glBindTexture(GL_TEXTURE_2D,u->texture);
	glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
	glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,src->width,src->height,0,GL_BGRA,GL_UNSIGNED_BYTE,NULL);
	u->width=src->width; u->height=src->height;
}

#ifdef __linux__
// A window's new pixels on their way to a stage. The driver takes them from a program's memory at a few GB/s while the caller
// waits, which is milliseconds for a large window, so a thread brings them to memory the GPU reads by itself
struct gl_fill {
	struct gl_fill *next;
	struct wld_buffer *buffer;
	const uint8_t *from;
	uint8_t *to;
	uint32_t pitch, width;
	bool done;
	int count;
	pixman_box32_t boxes[];
};

static struct {
	pthread_mutex_t lock;
	pthread_cond_t more, less;
	struct gl_fill *first;
	bool running;
} filler={ .lock=PTHREAD_MUTEX_INITIALIZER, .more=PTHREAD_COND_INITIALIZER, .less=PTHREAD_COND_INITIALIZER };

static void run_fill(const struct gl_fill *f)
{
	for(int i=0;i<f->count;i++) {
		const pixman_box32_t *b=&f->boxes[i];
		for(int y=b->y1;y<b->y2;y++)
			memcpy(f->to+((size_t)y*f->width+(size_t)b->x1)*4,f->from+(size_t)y*f->pitch+(size_t)b->x1*4,(size_t)(b->x2-b->x1)*4);
	}
	__sync_synchronize();
}

static void *fill_stages(void *data)
{
	(void)data;
	pthread_mutex_lock(&filler.lock);
	for(;;) {
		struct gl_fill *f=filler.first;

		if(!f) { pthread_cond_wait(&filler.more,&filler.lock); continue; }
		filler.first=f->next;
		pthread_mutex_unlock(&filler.lock);
		run_fill(f);
		pthread_mutex_lock(&filler.lock);
		f->done=true;
		pthread_cond_broadcast(&filler.less);
	}
	return NULL;
}

static void start_fill(struct gl_fill *f)
{
	pthread_mutex_lock(&filler.lock);
	if(!filler.running) {
		pthread_t thread;
		sigset_t all, was;

		// the signals are the compositor's, but for the one a program causes that cuts its memory short
		sigfillset(&all);
		sigdelset(&all,SIGBUS);
		pthread_sigmask(SIG_SETMASK,&all,&was);
		if(pthread_create(&thread,NULL,fill_stages,NULL)==0) { filler.running=true; pthread_detach(thread); }
		pthread_sigmask(SIG_SETMASK,&was,NULL);
	}
	if(filler.running) {
		struct gl_fill **last=&filler.first;
		while(*last) last=&(*last)->next;
		*last=f;
		pthread_cond_signal(&filler.more);
	} else { run_fill(f); f->done=true; }
	pthread_mutex_unlock(&filler.lock);
}

static void finish_fill(struct gl_content *c)
{
	struct gl_fill *f=c->fill;

	if(!f) return;
	pthread_mutex_lock(&filler.lock);
	while(!f->done) pthread_cond_wait(&filler.less,&filler.lock);
	pthread_mutex_unlock(&filler.lock);
	c->fill=NULL;
	wld_unmap(f->buffer);
	wld_buffer_unreference(f->buffer);
	free(f);
}

static void drop_stages(struct gl_content *c, bool current)
{
	finish_fill(c);
	for(unsigned i=0;i<ARRAY_LENGTH(c->stages);i++) {
		if(current && c->stages[i].taken) glDeleteSync(c->stages[i].taken);
		if(current && c->stages[i].buffer) glDeleteBuffers(1,&c->stages[i].buffer);
		c->stages[i]=(struct gl_stage){ 0 };
	}
	c->stage_width=c->stage_height=0;
	pixman_region32_clear(&c->staged);
	c->staged_from=NULL;
}

static bool make_stage(struct gl_renderer *r, struct gl_stage *stage, const struct wld_buffer *buffer)
{
	static PFNGLBUFFERSTORAGEPROC storage;
	const GLsizeiptr size=(GLsizeiptr)buffer->width*buffer->height*4;
	const GLbitfield how=GL_MAP_WRITE_BIT|GL_MAP_PERSISTENT_BIT|GL_MAP_COHERENT_BIT;

	if(stage->memory) return true;
	if(!storage && !(storage=(PFNGLBUFFERSTORAGEPROC)eglGetProcAddress("glBufferStorage"))) return false;
	check_drawing(r);
	glGenBuffers(1,&stage->buffer);
	glBindBuffer(GL_PIXEL_UNPACK_BUFFER,stage->buffer);
	storage(GL_PIXEL_UNPACK_BUFFER,size,NULL,how|GL_CLIENT_STORAGE_BIT);
	if(glGetError()==GL_NO_ERROR) stage->memory=glMapBufferRange(GL_PIXEL_UNPACK_BUFFER,0,size,how);
	glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
	while(glGetError()!=GL_NO_ERROR);
	if(!stage->memory) { glDeleteBuffers(1,&stage->buffer); stage->buffer=0; }
	return stage->memory!=NULL;
}

// has the GPU take what the stage holds of the texture's stale parts, the texture is bound
static void take_stage(struct gl_content *c)
{
	struct gl_stage *stage=&c->stages[c->stage];
	pixman_region32_t ready;
	pixman_box32_t *b;
	int n;

	if(!pixman_region32_not_empty(&c->staged)) return;
	if(c->staged_from!=c->upload.buffer || c->stage_width!=c->upload.width || c->stage_height!=c->upload.height) {
		finish_fill(c);
		pixman_region32_clear(&c->staged);
		return;
	}
	pixman_region32_init(&ready);
	pixman_region32_intersect(&ready,&c->staged,&c->stale);
	b=pixman_region32_rectangles(&ready,&n);
	if(n) {
		finish_fill(c);
		glBindBuffer(GL_PIXEL_UNPACK_BUFFER,stage->buffer);
		glPixelStorei(GL_UNPACK_ROW_LENGTH,(GLint)c->stage_width);
		for(int i=0;i<n;i++)
			glTexSubImage2D(GL_TEXTURE_2D,0,b[i].x1,b[i].y1,b[i].x2-b[i].x1,b[i].y2-b[i].y1,pixel_order(c->upload.buffer),GL_UNSIGNED_BYTE,
			                (const void *)(((size_t)b[i].y1*c->stage_width+(size_t)b[i].x1)*4));
		glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
		glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
		if(stage->taken) glDeleteSync(stage->taken);
		stage->taken=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
		c->stage=(c->stage+1)%(int)ARRAY_LENGTH(c->stages);
		pixman_region32_subtract(&c->stale,&c->stale,&ready);
		pixman_region32_clear(&c->staged);
	}
	pixman_region32_fini(&ready);
}
#endif

// the parts of a window that are drawn now and changed since they were last sent
static bool upload_content(struct gl_renderer *r, struct gl_content *c, const pixman_box32_t *boxes, int count)
{
	struct wld_buffer *src=c->upload.buffer;
	pixman_region32_t wanted;
	pixman_box32_t *b;
	int n;

	if(!c->upload.texture || c->upload.width!=src->width || c->upload.height!=src->height) {
		size_upload(&c->upload,src);
		pixman_region32_fini(&c->stale);
		pixman_region32_init_rect(&c->stale,0,0,src->width,src->height);
	} else glBindTexture(GL_TEXTURE_2D,c->upload.texture);
	r->active_upload=c->upload.texture;
	if(!pixman_region32_not_empty(&c->stale)) return true;
#ifdef __linux__
	take_stage(c);
#endif
	if(boxes) {
		pixman_region32_init(&wanted);
		for(int i=0;i<count;i++)
			if(boxes[i].x2>boxes[i].x1 && boxes[i].y2>boxes[i].y1)
				pixman_region32_union_rect(&wanted,&wanted,boxes[i].x1,boxes[i].y1,(unsigned)(boxes[i].x2-boxes[i].x1),(unsigned)(boxes[i].y2-boxes[i].y1));
	} else pixman_region32_init_rect(&wanted,0,0,src->width,src->height);
	pixman_region32_intersect(&wanted,&wanted,&c->stale);
	pixman_region32_intersect_rect(&wanted,&wanted,0,0,src->width,src->height);
	b=pixman_region32_rectangles(&wanted,&n);
	if(n) {
		if(!wld_map(src)) { pixman_region32_fini(&wanted); return false; }
		glPixelStorei(GL_UNPACK_ROW_LENGTH,src->pitch/4);
		for(int i=0;i<n;i++)
			glTexSubImage2D(GL_TEXTURE_2D,0,b[i].x1,b[i].y1,b[i].x2-b[i].x1,b[i].y2-b[i].y1,pixel_order(src),GL_UNSIGNED_BYTE,
			                (const uint8_t *)src->map+(size_t)b[i].y1*src->pitch+(size_t)b[i].x1*4);
		glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
		wld_unmap(src);
		pixman_region32_subtract(&c->stale,&c->stale,&wanted);
	}
	check_drawing(r);
	pixman_region32_fini(&wanted);
	return !r->failed;
}

static void drop_content(struct gl_content *c, bool current)
{
#ifdef __linux__
	drop_stages(c,current);
	pixman_region32_fini(&c->staged);
#endif
	if(current && c->upload.texture) glDeleteTextures(1,&c->upload.texture);
	wld_buffer_unreference(c->upload.buffer);
	pixman_region32_fini(&c->stale);
	free(c);
}

EXPORT void wld_gl_set_content(struct wld_renderer *base, const void *owner, struct wld_buffer *buffer, const pixman_region32_t *changed)
{
	if(!wld_is_gl(base)) return;
	struct gl_renderer *r=gl_renderer(base);
	struct gl_content **at=&r->contents, *c;

	while(*at && (*at)->owner!=owner) at=&(*at)->next;
	c=*at;
	// a program's GPU buffers are drawn from in place, as long as the driver takes them
	if(!buffer || (buffer->impl==&gl_dmabuf_impl && ((struct gl_dmabuf *)buffer)->refused!=r) || !buffer->width || !buffer->height ||
	   buffer->width>UINT32_MAX/4 || buffer->pitch<buffer->width*4) {
		if(c && make_current(r)) { *at=c->next; drop_content(c,true); }
		return;
	}
	if(!c) {
		if(!(c=calloc(1,sizeof(*c)))) return;
		c->owner=owner;
		pixman_region32_init(&c->stale);
#ifdef __linux__
		pixman_region32_init(&c->staged);
#endif
		*at=c;
		changed=NULL;
	}
	if(c->upload.buffer!=buffer) {
		wld_buffer_reference(buffer);
		if(c->upload.buffer) wld_buffer_unreference(c->upload.buffer);
		c->upload.buffer=buffer;
	}
	// the same buffer can be what another shows too
	for(struct gl_content *o=r->contents;o;o=o->next) {
		if(o->upload.buffer!=buffer) continue;
		if(changed) pixman_region32_union(&o->stale,&o->stale,(pixman_region32_t *)changed);
		else pixman_region32_union_rect(&o->stale,&o->stale,0,0,buffer->width,buffer->height);
	}
}

EXPORT void wld_gl_prepare_content(struct wld_renderer *base, const void *owner, struct wld_buffer *buffer, const pixman_region32_t *changed, bool soon)
{
#ifdef __linux__
	if(!wld_is_gl(base) || !buffer) return;
	struct gl_renderer *r=gl_renderer(base);
	struct gl_content *c=r->contents;
	struct gl_stage *stage;
	struct gl_fill *f;
	pixman_box32_t *b;
	size_t pixels=0;
	int n;

	while(c && c->owner!=owner) c=c->next;
	if(!c) return;
	finish_fill(c);
	// what it held there is no longer what the window shows
	pixman_region32_subtract(&c->staged,&c->staged,(pixman_region32_t *)changed);
	c->staged_from=buffer;
	if(r->failed || c->stage_refused || buffer->impl==&gl_dmabuf_impl || buffer->width!=c->upload.width ||
	   buffer->height!=c->upload.height || buffer->pitch<buffer->width*4) { pixman_region32_clear(&c->staged); return; }
	b=pixman_region32_rectangles((pixman_region32_t *)changed,&n);
	for(int i=0;i<n;i++) {
		if(b[i].x1<0 || b[i].y1<0 || b[i].x2>(int)buffer->width || b[i].y2>(int)buffer->height) return;
		pixels+=(size_t)(b[i].x2-b[i].x1)*(size_t)(b[i].y2-b[i].y1);
	}
	// a little is sent faster than a thread wakes up
	if(!soon || pixels<128*128 || !make_current(r)) return;
	if(c->stage_width!=buffer->width || c->stage_height!=buffer->height) {
		drop_stages(c,true);
		c->stage_width=buffer->width; c->stage_height=buffer->height;
		c->staged_from=buffer;
	}
	stage=&c->stages[c->stage];
	if(stage->taken) {
		// the GPU is behind, it gets these when they are drawn
		if(glClientWaitSync(stage->taken,0,0)==GL_TIMEOUT_EXPIRED) return;
		glDeleteSync(stage->taken); stage->taken=NULL;
	}
	if(!make_stage(r,stage,buffer)) {
		c->stage_refused=true;
		drop_stages(c,true);
		return;
	}
	if(!(f=calloc(1,sizeof(*f)+(size_t)n*sizeof(f->boxes[0])))) return;
	if(!wld_map(buffer)) { free(f); return; }
	wld_buffer_reference(buffer);
	f->buffer=buffer;
	f->from=buffer->map; f->to=stage->memory;
	f->pitch=buffer->pitch; f->width=buffer->width;
	f->count=n;
	memcpy(f->boxes,b,(size_t)n*sizeof(*b));
	c->fill=f;
	pixman_region32_union(&c->staged,&c->staged,(pixman_region32_t *)changed);
	start_fill(f);
#endif
}

EXPORT void wld_gl_finish_content(struct wld_renderer *base, struct wld_buffer *buffer)
{
#ifdef __linux__
	if(!wld_is_gl(base)) return;
	for(struct gl_content *c=gl_renderer(base)->contents;c;c=c->next)
		if(c->fill && c->fill->buffer==buffer) finish_fill(c);
#endif
}

static bool upload_buffer(struct gl_renderer *r, struct wld_buffer *src, const pixman_box32_t *boxes, int count)
{
	if (src && src->impl==&gl_dmabuf_impl) {
		struct gl_dmabuf *d=(struct gl_dmabuf *)src;
		if(d->renderer==r || (d->refused!=r && dmabuf_attach(r,d))) {
			r->active_upload=d->texture;
			return true;
		}
		d->refused=r;
	}
	for (struct gl_content *c=r->contents; src && c; c=c->next)
		if (c->upload.buffer==src) return upload_content(r,c,boxes,count);
	if (!src || !src->width || !src->height || src->width > UINT32_MAX/4 ||
	    src->pitch < src->width*4 ||
	    !wld_map(src)) return false;
	struct gl_upload *slot = NULL;
	for (unsigned i=0; i<ARRAY_LENGTH(r->uploads); i++) {
		if (r->uploads[i].buffer == src) {
			slot=&r->uploads[i]; break;
		}
		if (!r->uploads[i].buffer && !slot) slot=&r->uploads[i];
	}
	if (!slot) {
		slot=&r->uploads[0];
		for (unsigned i=1; i<ARRAY_LENGTH(r->uploads); i++)
			if (r->uploads[i].used < slot->used) slot=&r->uploads[i];
	}
	if (slot->buffer != src || slot->width != src->width || slot->height != src->height) {
		if (slot->buffer) wld_buffer_unreference(slot->buffer);
		slot->buffer=src;
		slot->valid=false;
		wld_buffer_reference(src);
		size_upload(slot,src);
	} else glBindTexture(GL_TEXTURE_2D,slot->texture);
	slot->used=++r->upload_serial;
	r->active_upload=slot->texture;
	glPixelStorei(GL_UNPACK_ROW_LENGTH, src->pitch / 4);
	if (!slot->valid || !boxes) {
		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, src->width, src->height,
		                pixel_order(src), GL_UNSIGNED_BYTE, src->map);
		slot->valid=true;
	} else {
		for (int i=0; i<count; i++) {
			int x1=boxes[i].x1<0?0:boxes[i].x1, y1=boxes[i].y1<0?0:boxes[i].y1;
			int x2=boxes[i].x2>(int)src->width?(int)src->width:boxes[i].x2;
			int y2=boxes[i].y2>(int)src->height?(int)src->height:boxes[i].y2;
			if (x2<=x1 || y2<=y1) continue;
			glTexSubImage2D(GL_TEXTURE_2D, 0, x1, y1, x2-x1, y2-y1, pixel_order(src), GL_UNSIGNED_BYTE,
			                (const uint8_t *)src->map + (size_t)y1*src->pitch + (size_t)x1*4);
		}
	}
	glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
	wld_unmap(src);
	GLenum err=glGetError();
	if (err != GL_NO_ERROR) {
		fprintf(stderr,"neuwld: upload failed, gl 0x%x\n",err);
		r->failed=true;
		return false;
	}
	return true;
}

// how the buffer's pixels fall on the target's: as they are, or mixed where the two have different sizes
struct mapping {
	float x, y, sx, sy; // buffer pixels to a target pixel, and the buffer pixel at the drawn origin
	bool mixed;
};

static struct mapping source_mapping(struct gl_renderer *r, struct wld_buffer *src)
{
	const struct wld_source *s=&r->base.source;
	float d=r->base.density;
	struct mapping m={ s->x, s->y, s->sx/d, s->sy/d, false };

	// a program that rounds its buffer to whole pixels drew it for this density all the same
	if(m.sx!=1 && fabsf(src->width/m.sx-src->width)<1) m.sx=1;
	if(m.sy!=1 && fabsf(src->height/m.sy-src->height)<1) m.sy=1;
	m.mixed=m.sx!=1 || m.sy!=1 || m.x!=floorf(m.x) || m.y!=floorf(m.y);
	return m;
}

// uploads what the boxes, in units, show of the buffer and binds it. The filter also reads the pixels next to them
static bool upload_units(struct gl_renderer *r, struct wld_buffer *src, const pixman_box32_t *boxes, int count, struct mapping *m)
{
	const struct wld_source *s=&r->base.source;
	pixman_box32_t few[16], *b=few;
	bool ok;

	*m=source_mapping(r,src);
	if(!m->mixed && m->x==0 && m->y==0 && s->sx==1 && s->sy==1) return upload(r,src,boxes,count);
	if(count>(int)ARRAY_LENGTH(few) && !(b=malloc((size_t)count*sizeof(*b)))) return upload(r,src,NULL,0);
	for(int i=0;i<count;i++) {
		b[i].x1=(int)floorf(s->x+boxes[i].x1*s->sx)-2; b[i].y1=(int)floorf(s->y+boxes[i].y1*s->sy)-2;
		b[i].x2=(int)ceilf(s->x+boxes[i].x2*s->sx)+2; b[i].y2=(int)ceilf(s->y+boxes[i].y2*s->sy)+2;
	}
	ok=upload(r,src,b,count);
	if(b!=few) free(b);
	return ok;
}

static void filter(GLuint texture, bool mixed)
{
	glBindTexture(GL_TEXTURE_2D,texture);
	glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,mixed?GL_LINEAR:GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,mixed?GL_LINEAR:GL_NEAREST);
}

// a premultiplied color with only the renderer's opacity left of it
static uint32_t faded(struct gl_renderer *r, uint32_t color)
{
	uint32_t out=0;

	if(r->base.opacity>=1) return color;
	for(int i=0;i<32;i+=8) out|=(uint32_t)(((color>>i)&255)*r->base.opacity+0.5f)<<i;
	return out;
}

static void copy_box(struct gl_renderer *r, struct wld_buffer *src,
                     int32_t dx, int32_t dy, pixman_box32_t b, const struct mapping *m, bool blend)
{
	if (b.x2 <= b.x1 || b.y2 <= b.y1) return;
	int tw = (int)r->target->buffer->width, th = (int)r->target->buffer->height;
	int ox = px(r,dx), oy = px(r,dy);
	int x0 = px(r,b.x1+dx), y0 = px(r,b.y1+dy);
	int x1 = px(r,b.x2+dx), y1 = px(r,b.y2+dy);
	if (x1<=0 || y1<=0 || x0>=tw || y0>=th || x1<=x0 || y1<=y0) return;
	int sx=x0<0?0:x0, sy=y0<0?0:y0;
	int ex=x1>tw?tw:x1, ey=y1>th?th:y1;
	glEnable(GL_SCISSOR_TEST);
	glScissor(sx, th-ey, ex-sx, ey-sy);
	draw_pixels(r, x0,y0,x1-x0,y1-y0, (m->x+(x0-ox)*m->sx)/src->width, (m->y+(y0-oy)*m->sy)/src->height,
	            (m->x+(x1-ox)*m->sx)/src->width, (m->y+(y1-oy)*m->sy)/src->height,
	            r->active_upload, blend?faded(r,0xffffffffu):0xffffffffu, !wld_format_has_alpha(src->format), blend);
	glDisable(GL_SCISSOR_TEST);
}

static void copy_boxes(struct gl_renderer *r, struct wld_buffer *src, int32_t dx, int32_t dy,
                       const pixman_box32_t *boxes, int count, const struct mapping *m, bool blend)
{
	if(m->mixed) filter(r->active_upload,true);
	for(int i=0;i<count;i++) copy_box(r,src,dx,dy,boxes[i],m,blend);
	if(m->mixed) filter(r->active_upload,false);
}

static uint32_t capabilities(struct wld_renderer *base, struct buffer *buffer)
{
	(void)base; (void)buffer;
	return WLD_CAPABILITY_READ;
}

static void drop_target_scanout(struct gl_renderer *r, struct gl_target *t)
{
	PFNEGLDESTROYIMAGEKHRPROC destroy_image=(PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");

	if(t->scanout_fbo) glDeleteFramebuffers(1,&t->scanout_fbo);
	if(t->scanout_rb) glDeleteRenderbuffers(1,&t->scanout_rb);
	if(t->scanout_image && destroy_image) destroy_image(r->display,t->scanout_image);
	t->scanout_fbo=t->scanout_rb=0;
	t->scanout_image=EGL_NO_IMAGE_KHR;
}

// a buffer of DRM's is what a display shows: its memory becomes a framebuffer flush can copy into. True for any other buffer
// llvmpipe takes imports, and then crashes on memory it may only read
static bool is_software_name(const char *name)
{
	return name && (strstr(name,"llvmpipe") || strstr(name,"softpipe"));
}

static bool is_software(void)
{
	return is_software_name((const char *)glGetString(GL_RENDERER));
}

static bool attach_target_scanout(struct gl_renderer *r, struct gl_target *t)
{
#ifdef __linux__
	PFNEGLCREATEIMAGEKHRPROC create_image=(PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
	PFNGLEGLIMAGETARGETRENDERBUFFERSTORAGEOESPROC target_storage=
		(PFNGLEGLIMAGETARGETRENDERBUFFERSTORAGEOESPROC)eglGetProcAddress("glEGLImageTargetRenderbufferStorageOES");
	union wld_object object={ .i=-1 }, layout;
	uint64_t modifier=0;

	if(is_software()) return false;
	if(wld_export(t->buffer,WLD_DRM_OBJECT_MODIFIER,&layout)) modifier=*(uint64_t *)layout.ptr;
	if(!wld_export(t->buffer,WLD_DRM_OBJECT_PRIME_FD,&object)) return true;
	EGLint attr[]={ EGL_WIDTH,(EGLint)t->buffer->width, EGL_HEIGHT,(EGLint)t->buffer->height,
		EGL_LINUX_DRM_FOURCC_EXT,0x34325258, // XR24
		EGL_DMA_BUF_PLANE0_FD_EXT,object.i, EGL_DMA_BUF_PLANE0_OFFSET_EXT,0,
		EGL_DMA_BUF_PLANE0_PITCH_EXT,(EGLint)t->buffer->pitch,
		EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT,(EGLint)(modifier&0xffffffffu),
		EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT,(EGLint)(modifier>>32), EGL_NONE };
	// the driver knows the layout of a buffer it made without naming it
	if(modifier==0x00ffffffffffffffull) attr[12]=EGL_NONE;
	if(create_image && target_storage) {
		t->scanout_image=create_image(r->display,EGL_NO_CONTEXT,EGL_LINUX_DMA_BUF_EXT,NULL,attr);
		if(t->scanout_image==EGL_NO_IMAGE_KHR && modifier==0) {
			// a driver without modifiers takes the buffer's own layout, which is linear
			attr[12]=EGL_NONE;
			eglGetError();
			t->scanout_image=create_image(r->display,EGL_NO_CONTEXT,EGL_LINUX_DMA_BUF_EXT,NULL,attr);
		}
	}
	close(object.i);
	if(t->scanout_image==EGL_NO_IMAGE_KHR) {
		fprintf(stderr,"neuwld: the display's buffer does not import, egl 0x%x\n",eglGetError());
		return false;
	}
	glGenRenderbuffers(1,&t->scanout_rb);
	glBindRenderbuffer(GL_RENDERBUFFER,t->scanout_rb);
	target_storage(GL_RENDERBUFFER,t->scanout_image);
	glGenFramebuffers(1,&t->scanout_fbo);
	glBindFramebuffer(GL_FRAMEBUFFER,t->scanout_fbo);
	glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,t->scanout_rb);
	GLenum status=glCheckFramebufferStatus(GL_FRAMEBUFFER), err=glGetError();
	if(status!=GL_FRAMEBUFFER_COMPLETE || err!=GL_NO_ERROR) {
		fprintf(stderr,"neuwld: the display's buffer is no render target, fbo 0x%x gl 0x%x\n",status,err);
		drop_target_scanout(r,t);
		return false;
	}
#else
	(void)r; (void)t;
#endif
	return true;
}

#ifdef __linux__
// Frames for a display on another card. The GPU puts what changed into a pack buffer, and a thread of its own takes it from
// there to the card once the GPU's fence is reached: a slow slot takes most of a refresh for a whole frame, which input must
// not wait for. Only the thread's loop runs outside of the compositor's thread
enum gl_job { GL_JOB_COPY, GL_JOB_FETCH, GL_JOB_FORGET_ARRIVAL, GL_JOB_FORGET_PICTURE, GL_JOB_CLOSE };

struct gl_copy {
	struct gl_copy *next;
	enum gl_job job;
	struct gl_renderer *renderer;
	struct wld_buffer *buffer;
	const uint8_t *from;
	uint8_t *to;
	uint32_t pitch;
	// a sync file to wait for, and an eventfd to tell with, or -1
	int fence, told;
	bool done;
	// for GL_JOB_FETCH: all of the buffer that is behind, which follows the boxes that are brought over
	struct gl_courier *courier;
	struct gl_arrival *arrival;
	struct gl_picture *picture;
	size_t size;
	int shown;
	int count;
	struct gl_box { int x, y, w, h; size_t at; } boxes[];
};

static struct {
	pthread_mutex_t lock;
	pthread_cond_t more, less;
	// in the order they came, the done ones wait for the compositor's thread to drop them
	struct gl_copy *first;
	bool running;
} copier={ .lock=PTHREAD_MUTEX_INITIALIZER, .more=PTHREAD_COND_INITIALIZER, .less=PTHREAD_COND_INITIALIZER };

// A card that shows what another one draws fetches the frames by itself. The CPU only moves what changed from the memory of the
// one driver to that of the other, which is several times faster than writing it through a slow slot. The card keeps the whole
// picture, so each change comes over once and not once for every buffer of the display. The context belongs to the copying
// thread. What the compositor's thread keeps of it is marked
struct gl_courier {
	struct gl_courier *next;
	char node[64];
	// the compositor's: open, and refused for good
	bool open, refused;
	// the thread's word that it does not work
	int failed;
	// a new one for each context, objects of an old one are gone with it
	unsigned generation;
	EGLDisplay display;
	EGLContext context;
	EGLSurface surface;
	bool native_fence;
	GLenum (*reset_status)(void);
	struct gl_picture {
		struct gl_picture *next;
		// the compositor's
		const void *owner;
		uint32_t width, height;
		uint64_t used;
		bool filled;
		// the thread's
		GLuint texture, fbo, buffer;
		uint8_t *memory;
	} *pictures;
};

// a buffer of the display, on the card it hangs on
struct gl_arrival {
	struct gl_courier *courier;
	unsigned generation;
	int fd;
	uint32_t width, height, pitch;
	uint64_t modifier;
	EGLImageKHR image;
	GLuint rb, fbo;
};

#define MOST_PICTURES 8
static struct gl_courier *couriers;

static void wait_fence(int fence)
{
	struct pollfd reached={ .fd=fence, .events=POLLIN };

	while(poll(&reached,1,1000)<0 && errno==EINTR);
	close(fence);
}

static bool courier_current(struct gl_courier *k)
{
	return k->context!=EGL_NO_CONTEXT && eglMakeCurrent(k->display,k->surface,k->surface,k->context);
}

static bool open_arrival(struct gl_courier *k, struct gl_arrival *a)
{
	PFNEGLCREATEIMAGEKHRPROC create_image=(PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
	PFNGLEGLIMAGETARGETRENDERBUFFERSTORAGEOESPROC target_storage=
		(PFNGLEGLIMAGETARGETRENDERBUFFERSTORAGEOESPROC)eglGetProcAddress("glEGLImageTargetRenderbufferStorageOES");
	EGLint attr[]={ EGL_WIDTH,(EGLint)a->width, EGL_HEIGHT,(EGLint)a->height,
		EGL_LINUX_DRM_FOURCC_EXT,0x34325258, // XR24
		EGL_DMA_BUF_PLANE0_FD_EXT,a->fd, EGL_DMA_BUF_PLANE0_OFFSET_EXT,0,
		EGL_DMA_BUF_PLANE0_PITCH_EXT,(EGLint)a->pitch,
		EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT,(EGLint)(a->modifier&0xffffffffu),
		EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT,(EGLint)(a->modifier>>32), EGL_NONE };

	if(a->fbo && a->generation==k->generation) return true;
	if(!create_image || !target_storage || a->fd<0) return false;
	if(a->modifier==0x00ffffffffffffffull) attr[12]=EGL_NONE;
	a->image=create_image(k->display,EGL_NO_CONTEXT,EGL_LINUX_DMA_BUF_EXT,NULL,attr);
	if(a->image==EGL_NO_IMAGE_KHR) return false;
	a->generation=k->generation;
	glGenRenderbuffers(1,&a->rb);
	glBindRenderbuffer(GL_RENDERBUFFER,a->rb);
	target_storage(GL_RENDERBUFFER,a->image);
	glGenFramebuffers(1,&a->fbo);
	glBindFramebuffer(GL_FRAMEBUFFER,a->fbo);
	glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,a->rb);
	return glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
}

static void drop_arrival(struct gl_courier *k, struct gl_arrival *a)
{
	PFNEGLDESTROYIMAGEKHRPROC destroy_image=(PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");

	if(a->image!=EGL_NO_IMAGE_KHR && a->generation==k->generation && courier_current(k)) {
		if(a->fbo) glDeleteFramebuffers(1,&a->fbo);
		if(a->rb) glDeleteRenderbuffers(1,&a->rb);
		if(destroy_image) destroy_image(k->display,a->image);
	}
	if(a->fd>=0) close(a->fd);
	free(a);
}

static bool open_picture(struct gl_picture *p)
{
	PFNGLBUFFERSTORAGEPROC storage=(PFNGLBUFFERSTORAGEPROC)eglGetProcAddress("glBufferStorage");
	const GLsizeiptr size=(GLsizeiptr)p->width*p->height*4;
	const GLbitfield how=GL_MAP_WRITE_BIT|GL_MAP_PERSISTENT_BIT|GL_MAP_COHERENT_BIT;

	if(p->memory) return true;
	if(!storage) return false;
	glGenTextures(1,&p->texture);
	glBindTexture(GL_TEXTURE_2D,p->texture);
	glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
	glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,(GLsizei)p->width,(GLsizei)p->height,0,GL_BGRA,GL_UNSIGNED_BYTE,NULL);
	glGenFramebuffers(1,&p->fbo);
	glBindFramebuffer(GL_FRAMEBUFFER,p->fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,p->texture,0);
	if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) return false;
	glGenBuffers(1,&p->buffer);
	glBindBuffer(GL_PIXEL_UNPACK_BUFFER,p->buffer);
	storage(GL_PIXEL_UNPACK_BUFFER,size,NULL,how|GL_CLIENT_STORAGE_BIT);
	if(glGetError()==GL_NO_ERROR) p->memory=glMapBufferRange(GL_PIXEL_UNPACK_BUFFER,0,size,how);
	glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
	return p->memory!=NULL;
}

static void drop_picture(struct gl_courier *k, struct gl_picture *p)
{
	if(p->texture && courier_current(k)) {
		if(p->buffer) glDeleteBuffers(1,&p->buffer);
		if(p->fbo) glDeleteFramebuffers(1,&p->fbo);
		glDeleteTextures(1,&p->texture);
	}
	free(p);
}

// returns when the frame is in the display's buffer
static bool fetch(struct gl_copy *c)
{
	static PFNEGLCREATESYNCKHRPROC create;
	static PFNEGLDESTROYSYNCKHRPROC destroy_sync;
	static PFNEGLDUPNATIVEFENCEFDANDROIDPROC dup_fence;
	struct gl_courier *k=c->courier;
	struct gl_picture *p=c->picture;
	const int h=(int)p->height;
	int fence=-1;

	// ARGON_GFX_FETCH_FAIL_AFTER=N: the card refuses after N frames, to test the way back to the CPU
	static unsigned frames, fail_after=UINT32_MAX;
	if(fail_after==UINT32_MAX) fail_after=getenv("ARGON_GFX_FETCH_FAIL_AFTER")?(unsigned)atoi(getenv("ARGON_GFX_FETCH_FAIL_AFTER")):0;
	if(fail_after && ++frames>fail_after) return false;
	if(!courier_current(k) || !open_arrival(k,c->arrival) || !open_picture(p)) return false;
	memcpy(p->memory,c->from,c->size);
	// both sides keep GL's rows, bottom up, and only the display's buffer runs top down
	glBindBuffer(GL_PIXEL_UNPACK_BUFFER,p->buffer);
	glBindTexture(GL_TEXTURE_2D,p->texture);
	for(int i=0;i<c->count;i++) {
		const struct gl_box *b=&c->boxes[i];
		glTexSubImage2D(GL_TEXTURE_2D,0,b->x,h-b->y-b->h,b->w,b->h,GL_BGRA,GL_UNSIGNED_BYTE,(const void *)b->at);
	}
	glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
	glBindFramebuffer(GL_READ_FRAMEBUFFER,p->fbo);
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER,c->arrival->fbo);
	for(int i=c->count;i<c->count+c->shown;i++) {
		const struct gl_box *b=&c->boxes[i];
		glBlitFramebuffer(b->x,h-b->y-b->h,b->x+b->w,h-b->y, b->x,b->y+b->h,b->x+b->w,b->y, GL_COLOR_BUFFER_BIT,GL_NEAREST);
	}
	if(!create) {
		create=(PFNEGLCREATESYNCKHRPROC)eglGetProcAddress("eglCreateSyncKHR");
		destroy_sync=(PFNEGLDESTROYSYNCKHRPROC)eglGetProcAddress("eglDestroySyncKHR");
		dup_fence=(PFNEGLDUPNATIVEFENCEFDANDROIDPROC)eglGetProcAddress("eglDupNativeFenceFDANDROID");
	}
	// a thread that sleeps until then, glFinish can spin
	if(k->native_fence && create && destroy_sync && dup_fence) {
		EGLSyncKHR sync=create(k->display,EGL_SYNC_NATIVE_FENCE_ANDROID,NULL);
		if(sync!=EGL_NO_SYNC_KHR) {
			glFlush();
			fence=dup_fence(k->display,sync);
			destroy_sync(k->display,sync);
		}
	}
	if(fence>=0) wait_fence(fence);
	else glFinish();
	GLenum err=glGetError(), status=k->reset_status?k->reset_status():GL_NO_ERROR;
	if(err!=GL_NO_ERROR || status!=GL_NO_ERROR) {
		fprintf(stderr,"neuwld: %s fetches no frame, gl 0x%x reset 0x%x\n",k->node,err,status);
		return false;
	}
	return true;
}

static void close_courier(struct gl_courier *k)
{
	if(k->display==EGL_NO_DISPLAY) return;
	if(courier_current(k)) eglMakeCurrent(k->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
	if(k->context!=EGL_NO_CONTEXT) eglDestroyContext(k->display,k->context);
	if(k->surface!=EGL_NO_SURFACE) eglDestroySurface(k->display,k->surface);
	eglTerminate(k->display);
	k->display=EGL_NO_DISPLAY; k->context=EGL_NO_CONTEXT; k->surface=EGL_NO_SURFACE;
}

static void run_copy(struct gl_copy *c)
{
	if(c->fence>=0) wait_fence(c->fence);
	switch(c->job) {
	case GL_JOB_COPY:
		// GL's rows run bottom up
		for(int i=0;i<c->count;i++)
			for(int y=0;y<c->boxes[i].h;y++)
				memcpy(c->to+(size_t)(c->boxes[i].y+y)*c->pitch+(size_t)c->boxes[i].x*4,
				       c->from+c->boxes[i].at+(size_t)(c->boxes[i].h-1-y)*(size_t)c->boxes[i].w*4,(size_t)c->boxes[i].w*4);
		__sync_synchronize();
		break;
	case GL_JOB_FETCH:
		if(!__atomic_load_n(&c->courier->failed,__ATOMIC_ACQUIRE) && !fetch(c)) {
			fprintf(stderr,"neuwld: %s does not fetch its frames, the CPU brings them\n",c->courier->node);
			__atomic_store_n(&c->courier->failed,1,__ATOMIC_RELEASE);
		}
		break;
	case GL_JOB_FORGET_ARRIVAL: drop_arrival(c->courier,c->arrival); break;
	case GL_JOB_FORGET_PICTURE: drop_picture(c->courier,c->picture); break;
	case GL_JOB_CLOSE: close_courier(c->courier); break;
	}
	if(c->told>=0) {
		if(eventfd_write(c->told,1)!=0) fprintf(stderr,"neuwld: a copied frame is not told of: %s\n",strerror(errno));
		close(c->told);
	}
}

static void *copy_frames(void *data)
{
	(void)data;
	eglBindAPI(EGL_OPENGL_API);
	pthread_mutex_lock(&copier.lock);
	for(;;) {
		struct gl_copy *c=copier.first;

		while(c && c->done) c=c->next;
		if(!c) { pthread_cond_wait(&copier.more,&copier.lock); continue; }
		pthread_mutex_unlock(&copier.lock);
		run_copy(c);
		pthread_mutex_lock(&copier.lock);
		c->done=true;
		pthread_cond_broadcast(&copier.less);
	}
	return NULL;
}

static void start_copy(struct gl_copy *c)
{
	pthread_mutex_lock(&copier.lock);
	if(!copier.running) {
		pthread_t thread;
		sigset_t all, was;

		// the signals are the compositor's
		sigfillset(&all);
		pthread_sigmask(SIG_SETMASK,&all,&was);
		if(pthread_create(&thread,NULL,copy_frames,NULL)==0) { copier.running=true; pthread_detach(thread); }
		pthread_sigmask(SIG_SETMASK,&was,NULL);
	}
	struct gl_copy **last=&copier.first;
	while(*last) last=&(*last)->next;
	c->next=NULL;
	if(!copier.running) { run_copy(c); c->done=true; }
	*last=c;
	pthread_cond_signal(&copier.more);
	pthread_mutex_unlock(&copier.lock);
}

// waits for the copies into a buffer, or for all of a renderer's
static void finish_copies(struct gl_renderer *r, struct wld_buffer *buffer)
{
	pthread_mutex_lock(&copier.lock);
	for(struct gl_copy *c=copier.first;c;c=c->next)
		while((buffer ? c->buffer==buffer : c->renderer==r) && !c->done) pthread_cond_wait(&copier.less,&copier.lock);
	pthread_mutex_unlock(&copier.lock);
}

static void drop_done_copies(void)
{
	struct gl_copy *done=NULL;

	pthread_mutex_lock(&copier.lock);
	for(struct gl_copy **at=&copier.first;*at;) {
		struct gl_copy *c=*at;
		if(!c->done) { at=&c->next; continue; }
		*at=c->next;
		c->next=done; done=c;
	}
	pthread_mutex_unlock(&copier.lock);
	while(done) {
		struct gl_copy *next=done->next;
		if(done->buffer) wld_buffer_unreference(done->buffer);
		free(done);
		done=next;
	}
}

static void send_job(enum gl_job job, struct gl_courier *k, struct gl_arrival *a, struct gl_picture *p)
{
	struct gl_copy *c=calloc(1,sizeof(*c));

	if(!c) return;
	c->job=job; c->courier=k; c->arrival=a; c->picture=p;
	c->fence=c->told=-1;
	start_copy(c);
}

static void destroy(struct wld_renderer *base);

static struct gl_courier *courier_for(const char *node)
{
	struct gl_courier *k=couriers;

	while(k && strcmp(k->node,node)) k=k->next;
	return k;
}

EXPORT bool wld_gl_fetches(struct wld_renderer *base, const char *node)
{
	// the second GPU of a virtual machine has only llvmpipe
	const bool test=getenv("ARGON_GPU_TEST")!=NULL;
	struct gl_courier *k;
	struct gl_renderer *r;

	if(!wld_is_gl(base) || !node || !*node || getenv("ARGON_GFX_NO_FETCH")) return false;
	r=gl_renderer(base);
	// the card that draws has these buffers itself, and without fences nothing waits for the thread
	if(r->failed || !r->native_fence || !strcmp(r->device,node) || (r->software && !test)) return false;
	if(!(k=courier_for(node))) {
		if(!(k=calloc(1,sizeof(*k)))) return false;
		snprintf(k->node,sizeof(k->node),"%s",node);
		k->next=couriers; couriers=k;
	}
	if(__atomic_load_n(&k->failed,__ATOMIC_ACQUIRE)) k->refused=true;
	if(k->open || k->refused) return !k->refused;
	// an earlier close may still be on its way
	pthread_mutex_lock(&copier.lock);
	for(struct gl_copy *c=copier.first;c;c=c->next)
		while(c->courier==k && !c->done) pthread_cond_wait(&copier.less,&copier.lock);
	pthread_mutex_unlock(&copier.lock);

	// what the shaders of the renderer in use are written in stays
	const bool was_140=glsl_140, was_120=glsl_120;
	struct gl_renderer *made=(struct gl_renderer *)wld_gl_create_renderer_on(node);
	glsl_140=was_140; glsl_120=was_120;
	k->refused=true;
	if(!made) return false;
	if(made->native_fence && (!made->software || test)) {
		// its context and nothing else is wanted
		k->display=made->display; k->context=made->context; k->surface=made->surface;
		k->native_fence=made->native_fence; k->reset_status=made->reset_status;
		k->generation++;
		k->open=true; k->refused=false;
		fprintf(stderr,"neuwld: %s fetches its frames by itself\n",node);
		free(made);
	} else destroy(&made->base);
	return k->open;
}

EXPORT void wld_gl_stop_fetching(const char *node)
{
	struct gl_courier *k=courier_for(node);

	if(!k) return;
	k->refused=false;
	if(!k->open) return;
	k->open=false;
	while(k->pictures) {
		struct gl_picture *p=k->pictures;
		k->pictures=p->next;
		send_job(GL_JOB_FORGET_PICTURE,k,NULL,p);
	}
	send_job(GL_JOB_CLOSE,k,NULL,NULL);
	// a new try begins afresh
	pthread_mutex_lock(&copier.lock);
	for(struct gl_copy *c=copier.first;c;c=c->next)
		while(c->courier==k && !c->done) pthread_cond_wait(&copier.less,&copier.lock);
	pthread_mutex_unlock(&copier.lock);
	__atomic_store_n(&k->failed,0,__ATOMIC_RELEASE);
}

EXPORT void wld_gl_set_changed(struct wld_renderer *base, const void *owner, const pixman_region32_t *changed)
{
	if(!wld_is_gl(base)) return;
	gl_renderer(base)->changed_owner=owner;
	gl_renderer(base)->changed=changed;
}

// what the card has of this owner's picture. A new one is not filled
static struct gl_picture *picture_for(struct gl_courier *k, const void *owner, uint32_t width, uint32_t height)
{
	static uint64_t serial;
	struct gl_picture **at, **oldest=NULL, *p;
	int count=0;

	for(at=&k->pictures;(p=*at);at=&p->next) {
		if(p->owner==owner) break;
		if(!oldest || p->used<(*oldest)->used) oldest=at;
		count++;
	}
	if(p && (p->width!=width || p->height!=height)) oldest=at;
	else if(p) { p->used=++serial; return p; }
	if(p || count>=MOST_PICTURES) {
		p=*oldest;
		*oldest=p->next;
		send_job(GL_JOB_FORGET_PICTURE,k,NULL,p);
	}
	if(!(p=calloc(1,sizeof(*p)))) return NULL;
	p->owner=owner; p->width=width; p->height=height; p->used=++serial;
	p->next=k->pictures; k->pictures=p;
	return p;
}

static void forget_pictures(void)
{
	for(struct gl_courier *k=couriers;k;k=k->next)
		for(struct gl_picture *p=k->pictures;p;p=p->next) p->filled=false;
}

static struct gl_arrival *new_arrival(struct wld_buffer *buffer, const char *node)
{
	struct gl_courier *k=courier_for(node);
	union wld_object layout, object;
	struct gl_arrival *a;

	if(!k || !k->open || !(a=calloc(1,sizeof(*a)))) return NULL;
	a->courier=k;
	a->width=buffer->width; a->height=buffer->height; a->pitch=buffer->pitch;
	a->fd=wld_export(buffer,WLD_DRM_OBJECT_PRIME_FD,&object)?object.i:-1;
	if(wld_export(buffer,WLD_DRM_OBJECT_MODIFIER,&layout)) a->modifier=*(uint64_t *)layout.ptr;
	return a;
}

static bool pack_target(struct gl_renderer *r, struct gl_target *t)
{
	static PFNGLBUFFERSTORAGEPROC storage;
	const GLsizeiptr size=(GLsizeiptr)t->buffer->width*t->buffer->height*4;
	const GLbitfield how=GL_MAP_READ_BIT|GL_MAP_PERSISTENT_BIT|GL_MAP_COHERENT_BIT;

	if(t->packed || t->pack_refused) return t->packed!=NULL;
	if(!storage) storage=(PFNGLBUFFERSTORAGEPROC)eglGetProcAddress("glBufferStorage");
	check_drawing(r);
	if(storage) {
		glGenBuffers(1,&t->pack);
		glBindBuffer(GL_PIXEL_PACK_BUFFER,t->pack);
		storage(GL_PIXEL_PACK_BUFFER,size,NULL,how|GL_CLIENT_STORAGE_BIT);
		if(glGetError()==GL_NO_ERROR) t->packed=glMapBufferRange(GL_PIXEL_PACK_BUFFER,0,size,how);
		glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
		while(glGetError()!=GL_NO_ERROR);
	}
	t->pack_refused=t->packed==NULL;
	if(t->pack_refused) fprintf(stderr,"neuwld: frames for the other card are copied while input waits\n");
	return t->packed!=NULL;
}

// has the GPU put the damaged parts where the thread takes them from. wld_gl_fence sends that off
static bool read_back_later(struct gl_renderer *r, struct gl_target *t)
{
	int w=(int)t->buffer->width, h=(int)t->buffer->height, count=0, total=0;
	const void *owner=r->changed ? r->changed_owner : t->buffer;
	const pixman_region32_t *region=r->changed && t->arrival ? r->changed : &t->buffer->damage;
	pixman_box32_t whole={ 0,0,w,h }, *b=pixman_region32_rectangles((pixman_region32_t *)region,&count);
	pixman_box32_t *all=pixman_region32_rectangles(&t->buffer->damage,&total);
	struct gl_picture *picture=NULL;
	struct gl_copy *c;
	size_t at=0;

	r->changed=NULL; r->changed_owner=NULL;
	if(!r->fenced || (!t->memory && !t->arrival) || !pack_target(r,t)) return false;
	if(t->arrival) {
		if(!t->arrival->courier->open || !(picture=picture_for(t->arrival->courier,owner,t->buffer->width,t->buffer->height))) return false;
		if(!picture->filled) { b=&whole; count=1; }
	}
	if(!(c=calloc(1,sizeof(*c)+(size_t)(count+total)*sizeof(c->boxes[0])))) return false;
	finish_copies(r,t->buffer);
	glBindFramebuffer(GL_READ_FRAMEBUFFER,t->fbo);
	glBindBuffer(GL_PIXEL_PACK_BUFFER,t->pack);
	for(int i=0;i<count;i++) {
		int x1=b[i].x1<0?0:b[i].x1, y1=b[i].y1<0?0:b[i].y1;
		int x2=b[i].x2>w?w:b[i].x2, y2=b[i].y2>h?h:b[i].y2;
		if(x2<=x1 || y2<=y1) continue;
		glReadPixels(x1,h-y2,x2-x1,y2-y1,GL_BGRA,GL_UNSIGNED_BYTE,(void *)at);
		c->boxes[c->count++]=(struct gl_box){ x1,y1,x2-x1,y2-y1,at };
		at+=(size_t)(x2-x1)*(size_t)(y2-y1)*4;
	}
	glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
	if(picture) {
		for(int i=0;i<total;i++) {
			int x1=all[i].x1<0?0:all[i].x1, y1=all[i].y1<0?0:all[i].y1;
			int x2=all[i].x2>w?w:all[i].x2, y2=all[i].y2>h?h:all[i].y2;
			if(x2>x1 && y2>y1) c->boxes[c->count+c->shown++]=(struct gl_box){ x1,y1,x2-x1,y2-y1,0 };
		}
		c->job=GL_JOB_FETCH;
		c->courier=t->arrival->courier; c->arrival=t->arrival; c->picture=picture;
		picture->filled=true;
	}
	c->size=at;
	c->renderer=r;
	c->buffer=t->buffer;
	wld_buffer_reference(c->buffer);
	c->from=t->packed; c->to=t->memory; c->pitch=t->buffer->pitch;
	c->fence=c->told=-1;
	struct gl_copy **last=&r->copies;
	while(*last) last=&(*last)->next;
	*last=c;
	return true;
}

// the thread takes over what waits. The fd is readable when all of it is on the other card, -1 when it is already
static int send_copies(struct gl_renderer *r, int fence)
{
	int told=eventfd(0,EFD_CLOEXEC|EFD_NONBLOCK);
	bool wait=told<0;

	while(r->copies) {
		struct gl_copy *c=r->copies;

		r->copies=c->next;
		c->fence=fence<0?-1:fcntl(fence,F_DUPFD_CLOEXEC,3);
		// a copy without its fence would take a frame that is not drawn yet
		if(fence>=0 && c->fence<0) glFinish();
		if(!r->copies && told>=0 && (c->told=fcntl(told,F_DUPFD_CLOEXEC,3))<0) wait=true;
		start_copy(c);
	}
	if(fence>=0) close(fence);
	if(!wait) return told;
	finish_copies(r,NULL);
	if(told>=0) close(told);
	return -1;
}

static void drop_waiting_copies(struct gl_renderer *r)
{
	if(r->copies) forget_pictures();
	while(r->copies) {
		struct gl_copy *c=r->copies;
		r->copies=c->next;
		wld_buffer_unreference(c->buffer);
		free(c);
	}
}
#endif

static void free_target(struct gl_renderer *r, struct gl_target *t)
{
	if (r->target==t) r->target=NULL;
	if(t->pack) glDeleteBuffers(1,&t->pack);
	t->pack=0; t->packed=NULL; t->memory=NULL; t->pack_refused=false;
#ifdef __linux__
	if(t->arrival) send_job(GL_JOB_FORGET_ARRIVAL,t->arrival->courier,t->arrival,NULL);
#endif
	t->arrival=NULL;
	drop_target_scanout(r,t);
	glDeleteFramebuffers(1,&t->fbo); glDeleteTextures(1,&t->texture);
	if(t->mapped) wld_unmap(t->buffer);
	wld_buffer_unreference(t->buffer);
	t->buffer=NULL; t->fbo=t->texture=0; t->mapped=t->read_back=false;
}

// a target whose buffer only the renderer still holds belongs to a surface that is gone, as after a mode
// switch, so its slot, texture and buffer are freed
static void drop_orphaned_targets(struct gl_renderer *r)
{
	for (unsigned i=0;i<ARRAY_LENGTH(r->targets);i++) {
		struct gl_target *t=&r->targets[i];
		if (t->buffer && ((struct buffer *)t->buffer)->ref==1) free_target(r,t);
	}
}

static bool set_target(struct wld_renderer *base, struct buffer *buffer)
{
	struct gl_renderer *r=gl_renderer(base);
	if (!make_current(r)) { r->failed=true; r->target=NULL; return false; }
	if (!buffer) { r->target=NULL; return true; }
#ifdef __linux__
	drop_done_copies();
#endif
	drop_orphaned_targets(r);
	// freed slots leave holes, so a buffer already in a later slot has to be found before an empty one is taken
	for (unsigned i=0;i<ARRAY_LENGTH(r->targets);i++)
		if (r->targets[i].buffer == &buffer->base) { r->target=&r->targets[i]; return true; }
	for (unsigned i=0;i<ARRAY_LENGTH(r->targets);i++) {
		struct gl_target *t=&r->targets[i];
		if (t->buffer) continue;
		t->buffer=&buffer->base;
		wld_buffer_reference(t->buffer);
		glGenTextures(1,&t->texture);
		glBindTexture(GL_TEXTURE_2D,t->texture);
		glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
		glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,buffer->base.width,
		             buffer->base.height,0,GL_BGRA,GL_UNSIGNED_BYTE,NULL);
		glGenFramebuffers(1,&t->fbo);
		glBindFramebuffer(GL_FRAMEBUFFER,t->fbo);
		glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,t->texture,0);
		if (glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) {
			free_target(r,t);
			r->target=NULL;
			r->failed=true;
			return false;
		}
		// a GPU the display does not hang on often cannot draw there: its frames are read back and copied
#ifdef __linux__
		union wld_object memory;
		if(wld_export(t->buffer,WLD_DRM_OBJECT_FETCHED_BY,&memory)) {
			t->read_back=true;
			t->arrival=new_arrival(t->buffer,memory.ptr);
		} else
		if(wld_export(t->buffer,WLD_DRM_OBJECT_MEMORY,&memory)) {
			t->read_back=true;
			t->mapped=wld_map(t->buffer);
			t->memory=wld_export(t->buffer,WLD_DRM_OBJECT_MEMORY,&memory)?memory.ptr:NULL;
		} else
#endif
		t->read_back=!attach_target_scanout(r,t);
		glBindFramebuffer(GL_FRAMEBUFFER,t->fbo);
		glViewport(0,0,buffer->base.width,buffer->base.height);
		glClearColor(0,0,0,1); glClear(GL_COLOR_BUFFER_BIT);
		r->target=t;
		return true;
	}
	r->target=NULL;
	return false;
}

static void fill_rectangle(struct wld_renderer *base, uint32_t color,
                           int32_t x,int32_t y,uint32_t w,uint32_t h)
{
	if(gl_trace()>1) fprintf(stderr,"ARGON-GL fill\n");
	draw(gl_renderer(base),x,y,w,h,0,0,0,0,0,color,false,false);
}

static void fill_region(struct wld_renderer *base,uint32_t color,pixman_region32_t *region)
{
	int count;
	pixman_box32_t *boxes=pixman_region32_rectangles(region,&count);
	for(int i=0;i<count;i++) fill_rectangle(base,color,boxes[i].x1,boxes[i].y1,
	                                     boxes[i].x2-boxes[i].x1,boxes[i].y2-boxes[i].y1);
}

static void copy_rectangle(struct wld_renderer *base,struct buffer *buffer,
                           int32_t dx,int32_t dy,int32_t sx,int32_t sy,uint32_t w,uint32_t h)
{
	struct gl_renderer *r=gl_renderer(base);
	pixman_box32_t box={sx,sy,sx+(int32_t)w,sy+(int32_t)h};
	struct mapping m;
	if (!r->target || !upload_units(r,&buffer->base,&box,1,&m)) return;
	copy_boxes(r,&buffer->base,dx-sx,dy-sy,&box,1,&m,false);
}

static void copy_region(struct wld_renderer *base,struct buffer *buffer,
                        int32_t dx,int32_t dy,pixman_region32_t *region)
{
	struct gl_renderer *r=gl_renderer(base);
	int count;
	pixman_box32_t *boxes=pixman_region32_rectangles(region,&count);
	struct mapping m;
	if (!r->target || !upload_units(r,&buffer->base,boxes,count,&m)) return;
	copy_boxes(r,&buffer->base,dx,dy,boxes,count,&m,false);
}

static void blend_region(struct wld_renderer *base,struct buffer *buffer,
                         int32_t dx,int32_t dy,pixman_region32_t *region)
{
	struct gl_renderer *r=gl_renderer(base);
	int count;
	pixman_box32_t *boxes=pixman_region32_rectangles(region,&count);
	struct mapping m;
	if (!r->target || !upload_units(r,&buffer->base,boxes,count,&m)) return;
	copy_boxes(r,&buffer->base,dx,dy,boxes,count,&m,true);
}

// draws a textured quad with the bound program into an fbo of the given size, top-left pixel coordinates
// uv holds the top left, bottom left, top right and bottom right corner
static void quad_corners(struct gl_renderer *r, GLuint fbo, int fw, int fh, int x, int y, int w, int h,
                         const float *uv, GLuint texture, bool blend)
{
	float x0 = 2.f*x/fw - 1.f, x1 = 2.f*(x+w)/fw - 1.f;
	float y0 = 1.f - 2.f*y/fh, y1 = 1.f - 2.f*(y+h)/fh;
	float vertices[] = { x0,y0,uv[0],uv[1], x0,y1,uv[2],uv[3], x1,y0,uv[4],uv[5], x1,y1,uv[6],uv[7] };

	glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	glViewport(0, 0, fw, fh);
	glBindTexture(GL_TEXTURE_2D, texture);
	glBindVertexArray(r->vao);
	glBindBuffer(GL_ARRAY_BUFFER, r->vbo);
	glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STREAM_DRAW);
	if (blend) { glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); }
	else glDisable(GL_BLEND);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static void quad(struct gl_renderer *r, GLuint fbo, int fw, int fh, int x, int y, int w, int h,
                 float u0, float v0, float u1, float v1, GLuint texture, bool blend)
{
	quad_corners(r,fbo,fw,fh,x,y,w,h,(const float[]){ u0,v0, u0,v1, u1,v0, u1,v1 },texture,blend);
}

// the ping-pong textures grow to the largest blurred area seen
static bool blur_scratch(struct gl_renderer *r, int w, int h)
{
	if (w <= r->blur_w && h <= r->blur_h)
		return true;
	w = w > r->blur_w ? w : r->blur_w, h = h > r->blur_h ? h : r->blur_h;
	for (int i = 0; i < 2; i++) {
		if (!r->blur_tex[i]) {
			glGenTextures(1, &r->blur_tex[i]);
			glGenFramebuffers(1, &r->blur_fbo[i]);
		}
		glBindTexture(GL_TEXTURE_2D, r->blur_tex[i]);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
		glBindFramebuffer(GL_FRAMEBUFFER, r->blur_fbo[i]);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, r->blur_tex[i], 0);
		if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
			return false;
	}
	r->blur_w = w, r->blur_h = h;
	return true;
}

// downsample the padded area to half size, gaussian across then down, upsample back inside the region
static bool bind_mask(struct gl_renderer *r, pixman_image_t *mask, unsigned generation, float x, float y, float scale);

static void blur_region_mask(struct wld_renderer *base, pixman_region32_t *region, uint32_t radius,
                             pixman_image_t *mask, unsigned generation, int32_t mask_x, int32_t mask_y)
{
	if(gl_trace()) fprintf(stderr,"ARGON-GL blur radius %u\n",radius);
	struct gl_renderer *r = gl_renderer(base);
	int tw, th, x0, y0, x1, y1, w, h, sw, sh, count;
	pixman_box32_t *e, *boxes;
	float spread;

	if (!r->target || !pixman_region32_not_empty(region))
		return;
	tw = (int)r->target->buffer->width, th = (int)r->target->buffer->height;
	e = pixman_region32_extents(region);
	radius = (uint32_t)lroundf(radius * r->base.density);
	x0 = px(r, e->x1) - (int)radius, y0 = px(r, e->y1) - (int)radius;
	x1 = px(r, e->x2) + (int)radius, y1 = px(r, e->y2) + (int)radius;
	x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0;
	x1 = x1 > tw ? tw : x1, y1 = y1 > th ? th : y1;
	w = x1 - x0, h = y1 - y0;
	sw = (w + 1) / 2, sh = (h + 1) / 2;
	if (w <= 0 || h <= 0 || !blur_scratch(r, sw, sh))
		return;

	// one tap step at half size covers radius/4 full-size pixels per side
	spread = radius / 8.f;
	glDisable(GL_SCISSOR_TEST);
	glUseProgram(r->blur_program);
	glUniform2f(r->blur_dir, 0, 0);
	quad(r, r->blur_fbo[0], r->blur_w, r->blur_h, 0, 0, sw, sh,
	     (float)x0/tw, 1.f - (float)y0/th, (float)x1/tw, 1.f - (float)y1/th, r->target->texture, false);
	// from narrow to wide: wide taps alone leave steps along hard edges, together they spread as far as two full ones
	static const float widths[] = { 0.4f, 0.67f, 0.7f, 0.95f };
	for (int pass = 0; pass < 4; pass++) {
		float step = spread * widths[pass];

		glUniform2f(r->blur_dir, step / r->blur_w, 0);
		quad(r, r->blur_fbo[1], r->blur_w, r->blur_h, 0, 0, sw, sh,
		     0, 1, (float)sw/r->blur_w, 1.f - (float)sh/r->blur_h, r->blur_tex[0], false);
		glUniform2f(r->blur_dir, 0, step / r->blur_h);
		quad(r, r->blur_fbo[0], r->blur_w, r->blur_h, 0, 0, sw, sh,
		     0, 1, (float)sw/r->blur_w, 1.f - (float)sh/r->blur_h, r->blur_tex[1], false);
	}

	if (mask && bind_mask(r, mask, generation, mask_x, mask_y, 1)) {
		// blended through the shape, so its edge fades out over a pixel
		glUniform1i(r->use_texture, 1);
		glUniform1i(r->opaque, 1);
		glUniform1i(r->u_masked, 1);
		glUniform1f(r->u_target_height, (float)th);
		glUniform4f(r->color, base->opacity, base->opacity, base->opacity, base->opacity);
	} else if (base->opacity < 1) {
		mask = NULL;
		glUseProgram(r->program);
		glUniform1i(r->use_texture, 1);
		glUniform1i(r->opaque, 1);
		glUniform1i(r->u_masked, 0);
		glUniform4f(r->color, base->opacity, base->opacity, base->opacity, base->opacity);
	} else {
		mask = NULL;
		glUseProgram(r->blur_program);
		glUniform2f(r->blur_dir, 0, 0);
	}
	r->mask_active = false;
	glEnable(GL_SCISSOR_TEST);
	boxes = pixman_region32_rectangles(region, &count);
	for (int i = 0; i < count; i++) {
		int bx = px(r, boxes[i].x1), by = px(r, boxes[i].y2);

		glScissor(bx, th - by, px(r, boxes[i].x2) - bx, by - px(r, boxes[i].y1));
		quad(r, r->target->fbo, tw, th, x0, y0, w, h,
		     0, 1, (float)sw/r->blur_w, 1.f - (float)sh/r->blur_h, r->blur_tex[0], mask != NULL || base->opacity < 1);
	}
	glDisable(GL_SCISSOR_TEST);
	glUseProgram(r->program);
}

static void blur_region(struct wld_renderer *base, pixman_region32_t *region, uint32_t radius)
{
	blur_region_mask(base, region, radius, NULL, 0, 0, 0);
}

static bool scale_program(struct gl_renderer *r)
{
	GLuint vs, fs;
	GLint linked = 0;

	if (r->scale_program || r->scale_failed)
		return !r->scale_failed;
	r->scale_failed = true;
	vs = compile(GL_VERTEX_SHADER, vertex_source);
	fs = compile(GL_FRAGMENT_SHADER, scale_source);
	if (vs && fs) {
		r->scale_program = glCreateProgram();
		glAttachShader(r->scale_program, vs);
		glAttachShader(r->scale_program, fs);
		glBindAttribLocation(r->scale_program, 0, "position");
		glBindAttribLocation(r->scale_program, 1, "texcoord");
		glLinkProgram(r->scale_program);
		glGetProgramiv(r->scale_program, GL_LINK_STATUS, &linked);
	}
	if (vs) glDeleteShader(vs);
	if (fs) glDeleteShader(fs);
	if (!linked) {
		fprintf(stderr, "neuwld: no magnifier shader, the screen cannot zoom\n");
		return false;
	}
	r->scale_size = glGetUniformLocation(r->scale_program, "size");
	r->scale_factor = glGetUniformLocation(r->scale_program, "factor");
	glUseProgram(r->scale_program);
	glUniform1i(glGetUniformLocation(r->scale_program, "image"), 0);
	r->scale_failed = false;
	return true;
}

static bool draw_scaled(struct wld_renderer *base, struct buffer *src, float scale, int32_t offset_x, int32_t offset_y,
                        pixman_region32_t *region, bool blend, int transform)
{
	struct gl_renderer *r = gl_renderer(base);
	uint32_t w = src->base.width, h = src->base.height;
	GLuint texture = 0;
	bool composite = false;
	pixman_box32_t *boxes;
	int tw, th, uw, uh, count;

	if (!r->target || r->failed || !scale_program(r))
		return false;
	// a composite is already a texture, with its rows bottom up
	for (unsigned i = 0; i < ARRAY_LENGTH(r->targets); i++)
		if (r->targets[i].buffer == &src->base) {
			texture = r->targets[i].texture;
			composite = true;
		}
	if (!texture) {
		if (!upload(r, &src->base, NULL, 0))
			return false;
		texture = r->active_upload;
	}
	tw = (int)r->target->buffer->width, th = (int)r->target->buffer->height;
	// the upright picture's size
	uw = transform & 1 ? th : tw, uh = transform & 1 ? tw : th;
	glUseProgram(r->scale_program);
	glUniform2f(r->scale_size, w, h);
	glUniform1f(r->scale_factor, scale);
	glBindTexture(GL_TEXTURE_2D, texture);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glEnable(GL_SCISSOR_TEST);
	boxes = pixman_region32_rectangles(region, &count);
	for (int i = 0; i < count; i++) {
		pixman_box32_t b = { boxes[i].x1 < 0 ? 0 : boxes[i].x1, boxes[i].y1 < 0 ? 0 : boxes[i].y1,
		                     boxes[i].x2 > uw ? uw : boxes[i].x2, boxes[i].y2 > uh ? uh : boxes[i].y2 };
		float uv[8];

		if (b.x2 <= b.x1 || b.y2 <= b.y1)
			continue;
		b = wld_turn_box(b, transform, uw, uh);
		for (int k = 0; k < 4; k++) {
			float x = k & 2 ? b.x2 : b.x1, y = k & 1 ? b.y2 : b.y1;

			wld_unturn_point(&x, &y, transform, uw, uh);
			uv[2 * k] = (x + offset_x) / scale;
			uv[2 * k + 1] = composite ? h - (y + offset_y) / scale : (y + offset_y) / scale;
		}
		glScissor(b.x1, th - b.y2, b.x2 - b.x1, b.y2 - b.y1);
		quad_corners(r, r->target->fbo, tw, th, b.x1, b.y1, b.x2 - b.x1, b.y2 - b.y1, uv, texture, blend);
	}
	glDisable(GL_SCISSOR_TEST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glUseProgram(r->program);
	return true;
}

static void draw_text(struct wld_renderer *base,struct font *font,uint32_t color,
                      int32_t x,int32_t y,const char *text,uint32_t length,
                      struct wld_extents *extents)
{
	struct gl_renderer *r=gl_renderer(base);
	uint32_t advance=0;
	if(r->base.density!=1) filter(r->upload,true);
	if (length==(uint32_t)-1) length=strlen(text);
	while(length) {
		uint32_t codepoint;
		int used=FcUtf8ToUcs4((const FcChar8 *)text,&codepoint,length);
		if(used<=0 || !codepoint) break;
		text+=used; length-=used;
		FT_UInt index=FT_Get_Char_Index(font->face,codepoint);
		if(!font_ensure_glyph(font,index)) continue;
		struct glyph *g=font->glyphs[index];
		FT_Bitmap *bitmap=&g->bitmap;
		if(bitmap->width && bitmap->rows && bitmap->width<=256 && bitmap->rows<=256) {
			size_t pixels=(size_t)bitmap->width*bitmap->rows;
			uint32_t *argb=malloc(pixels*4);
			if(argb) {
				for(unsigned yy=0;yy<bitmap->rows;yy++) for(unsigned xx=0;xx<bitmap->width;xx++) {
					uint8_t alpha=bitmap->pixel_mode==FT_PIXEL_MODE_GRAY ?
						bitmap->buffer[yy*bitmap->pitch+xx] :
						bitmap->pixel_mode==FT_PIXEL_MODE_MONO ?
						((bitmap->buffer[yy*bitmap->pitch+xx/8]>>(7-xx%8))&1)*255 : 0;
					uint32_t a=alpha*(color>>24)/255;
					argb[yy*bitmap->width+xx]=(a<<24)|
						((((color>>16)&255)*a/255)<<16)|
						((((color>>8)&255)*a/255)<<8)|((color&255)*a/255);
				}
				glBindTexture(GL_TEXTURE_2D,r->upload);
				glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,bitmap->width,bitmap->rows,
				             0,GL_BGRA,GL_UNSIGNED_BYTE,argb);
				draw(r,x+advance+g->x,y+g->y,bitmap->width,bitmap->rows,
				     0,0,1,1,r->upload,0xffffffffu,false,true);
				free(argb);
			}
		}
		advance+=g->advance;
	}
	if(r->base.density!=1) filter(r->upload,false);
	if(extents) extents->advance=advance;
}

// the mask into texture unit 1 at a place on the target, scale target pixels to each of its own, uploaded again only when its pixels changed
static bool bind_mask(struct gl_renderer *r, pixman_image_t *mask, unsigned generation, float x, float y, float scale)
{
	int w=pixman_image_get_width(mask), h=pixman_image_get_height(mask);
	struct gl_mask *m=&r->masks[0];
	for(unsigned i=0;i<ARRAY_LENGTH(r->masks);i++) {
		if(r->masks[i].texture && r->masks[i].generation==generation) { m=&r->masks[i]; break; }
		if(r->masks[i].used<m->used) m=&r->masks[i];
	}
	m->used=++r->mask_serial;
	glActiveTexture(GL_TEXTURE1);
	if(!m->texture) {
		glGenTextures(1,&m->texture);
		glBindTexture(GL_TEXTURE_2D,m->texture);
		glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
		m->generation=0;
	} else glBindTexture(GL_TEXTURE_2D,m->texture);
	if(m->generation!=generation) {
		glPixelStorei(GL_UNPACK_ROW_LENGTH,pixman_image_get_stride(mask));
		// gl 2.1 has no red-only textures, luminance samples as (l,l,l,1) so the shader's .r still reads it
		if(glsl_120)
			glTexImage2D(GL_TEXTURE_2D,0,GL_LUMINANCE,w,h,0,GL_LUMINANCE,GL_UNSIGNED_BYTE,pixman_image_get_data(mask));
		else
			glTexImage2D(GL_TEXTURE_2D,0,GL_R8,w,h,0,GL_RED,GL_UNSIGNED_BYTE,pixman_image_get_data(mask));
		glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
		m->generation=generation;
	}
	glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,scale==1?GL_NEAREST:GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,scale==1?GL_NEAREST:GL_LINEAR);
	glActiveTexture(GL_TEXTURE0);
	glUseProgram(r->program);
	glUniform4f(r->u_mask_rect,x,y,w*scale,h*scale);
	r->mask_active=true;
	return glGetError()==GL_NO_ERROR;
}

// a window's rounded corners, its buffer through the corner mask
static void blend_region_mask(struct wld_renderer *base, struct buffer *buffer, int32_t dst_x, int32_t dst_y,
                              pixman_region32_t *region, pixman_image_t *mask, unsigned generation,
                              int32_t mask_x, int32_t mask_y)
{
	struct gl_renderer *r=gl_renderer(base);
	int count;
	pixman_box32_t *boxes=pixman_region32_rectangles(region,&count);
	struct mapping m;
	if(!r->target || !upload_units(r,&buffer->base,boxes,count,&m) || !bind_mask(r,mask,generation,mask_x,mask_y,1)) {
		r->mask_active=false;
		return;
	}
	copy_boxes(r,&buffer->base,dst_x,dst_y,boxes,count,&m,true);
	r->mask_active=false;
}

// a window's shadow, black through the soft shadow mask
static void fill_region_mask(struct wld_renderer *base, uint32_t color, pixman_region32_t *region,
                             pixman_image_t *mask, unsigned generation, float mask_x, float mask_y, float scale)
{
	struct gl_renderer *r=gl_renderer(base);
	int count;
	pixman_box32_t *boxes=pixman_region32_rectangles(region,&count);
	// without a mask all of the region gets the colour
	if(!r->target || (mask && !bind_mask(r,mask,generation,mask_x,mask_y,scale))) {
		r->mask_active=false;
		return;
	}
	for(int i=0;i<count;i++)
		draw(r,boxes[i].x1,boxes[i].y1,boxes[i].x2-boxes[i].x1,boxes[i].y2-boxes[i].y1,0,0,0,0,0,faded(r,color),false,true);
	r->mask_active=false;
}

static void check_drawing(struct gl_renderer *r)
{
	GLenum status=r->reset_status?r->reset_status():GL_NO_ERROR, err=glGetError();

	if(!r->failed && (status!=GL_NO_ERROR || err!=GL_NO_ERROR)) {
		fprintf(stderr,"neuwld: drawing failed, gl 0x%x reset 0x%x\n",err,status);
		r->failed=true;
	}
}

// the damaged parts of a frame into the display's buffer through memory
static void read_back(struct gl_renderer *r, struct gl_target *t)
{
	int w=(int)t->buffer->width, h=(int)t->buffer->height, count=0;
	pixman_box32_t *b=pixman_region32_rectangles(&t->buffer->damage,&count);

	if(!count) return;
	if(!t->mapped && !(t->mapped=wld_map(t->buffer))) { r->failed=true; return; }
	glBindFramebuffer(GL_READ_FRAMEBUFFER,t->fbo);
	for(int i=0;i<count;i++) {
		int x1=b[i].x1<0?0:b[i].x1, y1=b[i].y1<0?0:b[i].y1;
		int x2=b[i].x2>w?w:b[i].x2, y2=b[i].y2>h?h:b[i].y2;
		if(x2<=x1 || y2<=y1) continue;
		size_t row=(size_t)(x2-x1)*4;
		uint8_t *pixels=malloc(row*(size_t)(y2-y1));
		if(!pixels) { r->failed=true; break; }
		glReadPixels(x1,h-y2,x2-x1,y2-y1,GL_BGRA,GL_UNSIGNED_BYTE,pixels);
		for(int y=y1;y<y2;y++)
			memcpy((uint8_t *)t->buffer->map+(size_t)y*t->buffer->pitch+(size_t)x1*4,pixels+(size_t)(y2-1-y)*row,row);
		free(pixels);
	}
}

static void flush(struct wld_renderer *base)
{
	struct gl_renderer *r=gl_renderer(base);
	struct gl_target *t=r->target;

	if(t && t->read_back) {
#ifdef __linux__
		if(read_back_later(r,t)) {
			check_drawing(r);
			// it goes past the CPU's copy of the buffer
			base->target=NULL;
			return;
		}
#endif
#ifdef __linux__
		// nothing else reaches such a buffer: the display keeps its picture until the compositor has made plain ones
		if(t->arrival) {
			__atomic_store_n(&t->arrival->courier->failed,1,__ATOMIC_RELEASE);
			base->target=NULL;
			return;
		}
#endif
		read_back(r,t);
		check_drawing(r);
		return;
	}

	if(t && t->scanout_fbo) {
		int w=(int)t->buffer->width, h=(int)t->buffer->height, count=0;
		pixman_box32_t *b=pixman_region32_rectangles(&t->buffer->damage,&count);

		// the composite's rows run bottom up like any GL framebuffer, the display reads them top down
		glDisable(GL_SCISSOR_TEST);
		glBindFramebuffer(GL_READ_FRAMEBUFFER,t->fbo);
		glBindFramebuffer(GL_DRAW_FRAMEBUFFER,t->scanout_fbo);
		for(int i=0;i<count;i++) {
			int x1=b[i].x1<0?0:b[i].x1, y1=b[i].y1<0?0:b[i].y1;
			int x2=b[i].x2>w?w:b[i].x2, y2=b[i].y2>h?h:b[i].y2;
			if(x2>x1 && y2>y1)
				glBlitFramebuffer(x1,h-y2,x2,h-y1, x1,y2,x2,y1, GL_COLOR_BUFFER_BIT,GL_NEAREST);
		}
		check_drawing(r);
		// drawn in place: a shadow left by the CPU renderer is older than this and must not be copied over it
		base->target=NULL;
		if(!r->implicit_sync && !r->fenced) { glFinish(); return; }
	}
	// the frame's fence comes next and flushes, a submission of its own costs up to milliseconds
	if(!r->fenced) glFlush();
}

EXPORT bool wld_gl_failed(struct wld_renderer *base)
{
	return wld_is_gl(base) && gl_renderer(base)->failed;
}

EXPORT int wld_gl_fence(struct wld_renderer *base)
{
	struct gl_renderer *r=gl_renderer(base);
	static PFNEGLCREATESYNCKHRPROC create;
	static PFNEGLDESTROYSYNCKHRPROC destroy;
	static PFNEGLDUPNATIVEFENCEFDANDROIDPROC dup_fence;
	int fd=-1;

	if(r->failed || !make_current(r)) return -1;
	if(!create) {
		create=(PFNEGLCREATESYNCKHRPROC)eglGetProcAddress("eglCreateSyncKHR");
		destroy=(PFNEGLDESTROYSYNCKHRPROC)eglGetProcAddress("eglDestroySyncKHR");
		dup_fence=(PFNEGLDUPNATIVEFENCEFDANDROIDPROC)eglGetProcAddress("eglDupNativeFenceFDANDROID");
	}
	if(create && destroy && dup_fence && r->native_fence) {
		EGLSyncKHR sync=create(r->display,EGL_SYNC_NATIVE_FENCE_ANDROID,NULL);
		if(sync!=EGL_NO_SYNC_KHR) {
			glFlush();
			fd=dup_fence(r->display,sync);
			destroy(r->display,sync);
		}
	}
	if(fd<0) glFinish();
#ifdef __linux__
	if(r->copies) return send_copies(r,fd);
#endif
	return fd;
}

EXPORT bool wld_gl_set_fenced(struct wld_renderer *base, bool fenced)
{
	if(!wld_is_gl(base)) return false;
	struct gl_renderer *r=gl_renderer(base);
	r->fenced=fenced && r->native_fence;
	return r->fenced;
}

EXPORT bool wld_gl_has_fences(struct wld_renderer *base)
{
	return !wld_is_gl(base) || gl_renderer(base)->software || gl_renderer(base)->native_fence;
}

EXPORT void wld_gl_finish_reading(struct wld_renderer *base, struct wld_buffer *buffer)
{
	if(!wld_is_gl(base) || !buffer || buffer->impl!=&gl_dmabuf_impl) return;
	struct gl_renderer *r=gl_renderer(base);
	if(((struct gl_dmabuf *)buffer)->renderer==r && !r->implicit_sync && !r->failed && make_current(r)) glFinish();
}

EXPORT void wld_gl_lose(struct wld_renderer *base)
{
	if(wld_is_gl(base)) gl_renderer(base)->failed=true;
}

static void drop_scanout(struct gl_renderer *r);

static void destroy(struct wld_renderer *base)
{
	struct gl_renderer *r=gl_renderer(base);
#ifdef __linux__
	drop_waiting_copies(r);
	finish_copies(r,NULL);
	drop_done_copies();
#endif
	if(r->context!=EGL_NO_CONTEXT) make_current(r);
	// clients' buffers wait for the next renderer
	for(struct gl_dmabuf *d=dmabufs;d;d=d->next) {
		if(d->renderer==r) dmabuf_detach(d);
		if(d->refused==r) d->refused=NULL;
	}
	bool current=r->context!=EGL_NO_CONTEXT && make_current(r);
	while(r->contents) {
		struct gl_content *c=r->contents;
		r->contents=c->next;
		drop_content(c,current);
	}
	if(current) {
		drop_scanout(r);
		for(unsigned i=0;i<ARRAY_LENGTH(r->targets);i++) {
			struct gl_target *t=&r->targets[i];
			if(!t->buffer) continue;
#ifdef __linux__
			if(t->arrival) send_job(GL_JOB_FORGET_ARRIVAL,t->arrival->courier,t->arrival,NULL);
#endif
			drop_target_scanout(r,t);
			if(t->pack) glDeleteBuffers(1,&t->pack);
			glDeleteFramebuffers(1,&t->fbo); glDeleteTextures(1,&t->texture);
			if(t->mapped) wld_unmap(t->buffer);
			wld_buffer_unreference(t->buffer);
		}
		glDeleteTextures(1,&r->upload);
		for(unsigned i=0;i<ARRAY_LENGTH(r->masks);i++)
			if(r->masks[i].texture) glDeleteTextures(1,&r->masks[i].texture);
		for (unsigned i=0;i<ARRAY_LENGTH(r->uploads);i++) {
			if(r->uploads[i].texture) glDeleteTextures(1,&r->uploads[i].texture);
			if(r->uploads[i].buffer) wld_buffer_unreference(r->uploads[i].buffer);
		}
		if(r->present_fbo) glDeleteFramebuffers(1,&r->present_fbo);
		if(r->present_texture) glDeleteTextures(1,&r->present_texture);
		if(r->readback_fbo) glDeleteFramebuffers(1,&r->readback_fbo);
		if(r->readback_texture) glDeleteTextures(1,&r->readback_texture);
		if(r->pack_buffer) glDeleteBuffers(1,&r->pack_buffer);
		for (int i=0;i<2;i++) {
			if(r->blur_fbo[i]) glDeleteFramebuffers(1,&r->blur_fbo[i]);
			if(r->blur_tex[i]) glDeleteTextures(1,&r->blur_tex[i]);
		}
		if(r->blur_program) glDeleteProgram(r->blur_program);
		if(r->scale_program) glDeleteProgram(r->scale_program);
		glDeleteBuffers(1,&r->vbo);
		glDeleteVertexArrays(1,&r->vao); glDeleteProgram(r->program);
		eglMakeCurrent(r->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
	}
	if(r->context!=EGL_NO_CONTEXT) eglDestroyContext(r->display,r->context);
	if(r->surface!=EGL_NO_SURFACE) eglDestroySurface(r->display,r->surface);
	if(r->display!=EGL_NO_DISPLAY) eglTerminate(r->display);
	free(r);
}

static const struct wld_renderer_impl gl_impl={
	.scales=true, .capabilities=capabilities, .set_target=set_target,
	.fill_rectangle=fill_rectangle, .fill_region=fill_region,
	.copy_rectangle=copy_rectangle, .copy_region=copy_region,
	.blend_region=blend_region, .blur_region=blur_region, .blur_region_mask=blur_region_mask, .draw_scaled=draw_scaled, .draw_circle=wld_draw_circle,
	.draw_line=wld_draw_line, .draw_text=draw_text,
	.flush=flush, .destroy=destroy,
	.blend_region_mask=blend_region_mask, .fill_region_mask=fill_region_mask,
};

EXPORT bool wld_is_gl(struct wld_renderer *base)
{
	return base && base->impl==&gl_impl;
}

EXPORT struct wld_renderer *wld_gl_create_renderer(void)
{
	return wld_gl_create_renderer_on(getenv("ARGON_GPU"));
}

EXPORT struct wld_renderer *wld_gl_create_renderer_on(const char *gpu)
{
	if(!load_gl()) return NULL;
	struct gl_renderer *r=calloc(1,sizeof(*r));
	if(!r) return NULL;
	r->display=EGL_NO_DISPLAY; r->surface=EGL_NO_SURFACE;
	r->context=EGL_NO_CONTEXT;
	if(!initialize(r,gpu)) {
		fprintf(stderr,"neuwld: gpu %s: no GL context on %s\n",gpu&&*gpu?gpu:"auto",r->device[0]?r->device:"any device");
		destroy(&r->base);
		return NULL;
	}
	fprintf(stderr,"neuwld: gpu %s on %s, GL_RENDERER %s\n",gpu&&*gpu?gpu:"auto",r->device,(const char *)glGetString(GL_RENDERER));
	const char *fail_after=getenv("ARGON_GFX_FAIL_AFTER");
	r->fail_after=fail_after?(unsigned)atoi(fail_after):0;
	const char *reset_after=getenv("ARGON_GFX_RESET_AFTER");
	r->reset_after=reset_after?(unsigned)atoi(reset_after):0;
	r->reset_status=(GLenum (*)(void))eglGetProcAddress("glGetGraphicsResetStatus");
	if(!r->reset_status) r->reset_status=(GLenum (*)(void))eglGetProcAddress("glGetGraphicsResetStatusARB");
	if(!r->reset_status) r->reset_status=(GLenum (*)(void))eglGetProcAddress("glGetGraphicsResetStatusKHR");
	// Mesa's drivers put a fence on every shared buffer they draw to and the kernel's flip waits for it, NVIDIA's do not
	r->software=is_software();
	const char *vendor=(const char *)glGetString(GL_VENDOR);
	r->implicit_sync=vendor && !strstr(vendor,"NVIDIA");
	const char *egl_extensions=p_eglQueryString ? p_eglQueryString(r->display,EGL_EXTENSIONS) : NULL;
	r->native_fence=egl_extensions && strstr(egl_extensions,"EGL_ANDROID_native_fence_sync");
	renderer_initialize(&r->base,&gl_impl);
	eglMakeCurrent(r->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
	return &r->base;
}

EXPORT bool wld_gl_read_target(struct wld_renderer *base, struct wld_buffer *buffer, int32_t x, int32_t y, uint32_t width, uint32_t height,
                               void *pixels, size_t stride)
{
	if (base->impl!=&gl_impl || stride%4 || stride/4<width) return false;
	struct gl_renderer *r=gl_renderer(base);
	struct gl_target *t=NULL;

	if (r->failed || !make_current(r)) return false;
	for (unsigned i=0;i<ARRAY_LENGTH(r->targets);i++)
		if (r->targets[i].buffer==buffer) t=&r->targets[i];
	if (!t) return false;
	glBindFramebuffer(GL_READ_FRAMEBUFFER,t->fbo);
	glReadBuffer(GL_COLOR_ATTACHMENT0);
	glGetError();
	// GL's rows run bottom up: read the block as it is, then turn it over in place
	glPixelStorei(GL_PACK_ROW_LENGTH,(GLint)(stride/4));
	glReadPixels(x,(int)buffer->height-y-(int)height,(int)width,(int)height,GL_BGRA,GL_UNSIGNED_BYTE,pixels);
	glPixelStorei(GL_PACK_ROW_LENGTH,0);
	bool ok=glGetError()==GL_NO_ERROR;
	uint8_t *line=malloc((size_t)width*4);
	for (uint32_t i=0;ok && line && i<height/2;i++) {
		uint8_t *a=(uint8_t *)pixels+i*stride, *b=(uint8_t *)pixels+(height-1-i)*stride;
		memcpy(line,a,(size_t)width*4); memcpy(a,b,(size_t)width*4); memcpy(b,line,(size_t)width*4);
	}
	ok=ok && line;
	free(line);
	return ok;
}

struct wld_gl_reading {
	struct gl_renderer *renderer;
	GLuint pixels;
	GLsync done;
	uint32_t width, height, row;
	const uint8_t *map;
};

EXPORT struct wld_gl_reading *wld_gl_start_reading(struct wld_renderer *base, struct wld_buffer *buffer, int32_t x, int32_t y,
                                                   uint32_t width, uint32_t height)
{
	if (!base || base->impl!=&gl_impl) return NULL;
	struct gl_renderer *r=gl_renderer(base);
	struct gl_target *t=NULL;
	struct wld_gl_reading *reading;

	if (r->failed || !make_current(r)) return NULL;
	for (unsigned i=0;i<ARRAY_LENGTH(r->targets);i++)
		if (r->targets[i].buffer==buffer) t=&r->targets[i];
	if (!t || !(reading=calloc(1,sizeof(*reading)))) return NULL;
	reading->renderer=r; reading->width=width; reading->height=height;
	glGetError();
	glBindFramebuffer(GL_READ_FRAMEBUFFER,t->fbo);
	glReadBuffer(GL_COLOR_ATTACHMENT0);
	glGenBuffers(1,&reading->pixels);
	glBindBuffer(GL_PIXEL_PACK_BUFFER,reading->pixels);
	glBufferData(GL_PIXEL_PACK_BUFFER,(GLsizeiptr)width*height*4,NULL,GL_STREAM_READ);
	glReadPixels(x,(int)buffer->height-y-(int)height,(int)width,(int)height,GL_BGRA,GL_UNSIGNED_BYTE,NULL);
	glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
	reading->done=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
	glFlush();
	if (glGetError()==GL_NO_ERROR && reading->done) return reading;
	wld_gl_end_reading(base,reading);
	return NULL;
}

EXPORT int wld_gl_continue_reading(struct wld_gl_reading *reading, void *pixels, size_t stride, uint32_t rows)
{
	struct gl_renderer *r=reading->renderer;
	size_t row=(size_t)reading->width*4;

	if (r->failed || stride<row || !make_current(r)) return -1;
	if (reading->done) {
		GLenum state=glClientWaitSync(reading->done,0,0);
		if (state==GL_TIMEOUT_EXPIRED) return 0;
		if (state==GL_WAIT_FAILED) return -1;
		glDeleteSync(reading->done);
		reading->done=NULL;
		glBindBuffer(GL_PIXEL_PACK_BUFFER,reading->pixels);
		reading->map=glMapBufferRange(GL_PIXEL_PACK_BUFFER,0,(GLsizeiptr)(row*reading->height),GL_MAP_READ_BIT);
		glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
		if (!reading->map) return -1;
	}
	// GL's rows run bottom up
	for (;rows>0 && reading->row<reading->height;rows--,reading->row++)
		memcpy((uint8_t *)pixels+reading->row*stride,reading->map+(reading->height-1-reading->row)*row,row);
	return reading->row==reading->height;
}

EXPORT void wld_gl_end_reading(struct wld_renderer *base, struct wld_gl_reading *reading)
{
	if (base && base->impl==&gl_impl && gl_renderer(base)==reading->renderer && make_current(reading->renderer)) {
		if (reading->done) glDeleteSync(reading->done);
		// a mapped one is let go with it
		glDeleteBuffers(1,&reading->pixels);
	}
	free(reading);
}

// composite one screen and its cursor into the scanout copy, inside damage only (NULL for all)
// with pixels the damaged rows are read back too, for a framebuffer the GPU can not scan out
static enum wld_gl_present_result present_to_scanout(struct wld_renderer *base, struct wld_buffer *buffer,
                                                     struct wld_buffer *cursor, int32_t cursor_x, int32_t cursor_y,
                                                     const pixman_region32_t *damage,
                                                     uint32_t *pixels, size_t pitch, bool top_down,
                                                     GLuint into)
{
	struct gl_renderer *r=gl_renderer(base);
	if(!buffer || r->failed || !make_current(r)) {
		fprintf(stderr,"neuwld: present failed, buffer %p failed %d egl 0x%x\n",(void *)buffer,r->failed,eglGetError());
		return WLD_GL_PRESENT_FAILED;
	}
	// ARGON_GFX_FAIL_AFTER=N: lose the context after N presents, to test the fallback
	if(++r->presents > r->fail_after && r->fail_after) r->failed=true;
	// a GPU reset: nothing this context holds is valid any more, neuswc composites on the CPU from here
	// ARGON_GFX_RESET_AFTER=N reports one after N presents, to test this path where no reset can be forced
	if(!r->failed) {
		GLenum status=r->reset_status ? r->reset_status() : GL_NO_ERROR;
		if(status==GL_NO_ERROR && r->reset_after && r->presents > r->reset_after) status=GL_UNKNOWN_CONTEXT_RESET;
		if(status!=GL_NO_ERROR) {
			fprintf(stderr,"neuwld: the GPU was reset (status 0x%x), the GL context is lost\n",status);
			r->failed=true;
			return WLD_GL_PRESENT_FAILED;
		}
	}
	for(unsigned i=0;i<ARRAY_LENGTH(r->targets) && !r->failed;i++) {
		struct gl_target *t=&r->targets[i];
		if(t->buffer!=buffer) continue;
		// a read back lands in its own copy, the present copy is what direct scanout shows
		bool readback=pixels && !into;
		GLuint *copy_fbo=readback?&r->readback_fbo:&r->present_fbo;
		GLuint *copy_texture=readback?&r->readback_texture:&r->present_texture;
		uint32_t *copy_width=readback?&r->readback_width:&r->present_width;
		uint32_t *copy_height=readback?&r->readback_height:&r->present_height;
		bool *copy_new=readback?&r->readback_new:&r->present_new;
		if(!into && (!*copy_fbo || *copy_width!=buffer->width || *copy_height!=buffer->height)) {
			if(*copy_fbo) glDeleteFramebuffers(1,copy_fbo);
			if(*copy_texture) glDeleteTextures(1,copy_texture);
			glGenTextures(1,copy_texture);
			glBindTexture(GL_TEXTURE_2D,*copy_texture);
			glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,buffer->width,buffer->height,
			             0,GL_BGRA,GL_UNSIGNED_BYTE,NULL);
			glGenFramebuffers(1,copy_fbo);
			glBindFramebuffer(GL_FRAMEBUFFER,*copy_fbo);
			glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,
			                       GL_TEXTURE_2D,*copy_texture,0);
			if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) break;
			*copy_width=buffer->width; *copy_height=buffer->height;
			*copy_new=true;
			if(!readback) r->present_resource=0;
		}
		int w=(int)buffer->width, h=(int)buffer->height;
		int x1=0, y1=0, x2=w, y2=h;
		bool use_damage=damage && (into || !*copy_new);
		if(use_damage) {
			const pixman_box32_t *e=pixman_region32_extents((pixman_region32_t *)damage);
			if(!pixman_region32_not_empty((pixman_region32_t *)damage)) x2=y2=0;
			else {
				x1=e->x1<0?0:e->x1; y1=e->y1<0?0:e->y1;
				x2=e->x2>w?w:e->x2; y2=e->y2>h?h:e->y2;
			}
		}
		if(!into) *copy_new=false;
		GLuint dst=into?into:*copy_fbo;
		// ARGON_GFX_TRACE: the damage boxes, the box drawn and how long the blit and the read take
		struct timespec ts0,ts1,ts2;
		int nboxes=0;
		if(gl_trace()) {
			if(damage) pixman_region32_rectangles((pixman_region32_t *)damage,&nboxes);
			clock_gettime(CLOCK_MONOTONIC,&ts0);
		}
		if(x2>x1 && y2>y1) {
			// the composite's rows run bottom up like any GL framebuffer, the scanout copy's top down
			// as the display reads memory, so the blit flips them
			if(gl_trace()>1) fprintf(stderr,"ARGON-GL blit %d,%d-%d,%d from fbo %u to %u\n",x1,y1,x2,y2,t->fbo,dst);
			glBindFramebuffer(GL_READ_FRAMEBUFFER,t->fbo);
			glBindFramebuffer(GL_DRAW_FRAMEBUFFER,dst);
			if(top_down)
				glBlitFramebuffer(x1,h-y2,x2,h-y1, x1,y2,x2,y1, GL_COLOR_BUFFER_BIT,GL_NEAREST);
			else
				glBlitFramebuffer(x1,h-y2,x2,h-y1, x1,h-y2,x2,h-y1, GL_COLOR_BUFFER_BIT,GL_NEAREST);
			GLenum blit_err=glGetError();
			if(blit_err!=GL_NO_ERROR) {
				fprintf(stderr,"neuwld: blit to %s failed, gl 0x%x\n",into?"scanout":"present copy",blit_err);
				r->failed=true;
			}
			if(cursor && upload(r,cursor,NULL,0)) {
				struct wld_buffer dummy={.width=buffer->width,.height=buffer->height};
				struct gl_target overlay={.buffer=&dummy,.fbo=dst};
				struct gl_target *saved=r->target;
				r->target=&overlay;
				// draw() places top-left coordinates for a bottom-up target, so mirror the cursor too
				if(top_down)
					draw(r,cursor_x,h-cursor_y-(int)cursor->height,cursor->width,cursor->height,
					     0,1,1,0,r->active_upload,0xffffffffu,false,true);
				else
					draw(r,cursor_x,cursor_y,cursor->width,cursor->height,
					     0,0,1,1,r->active_upload,0xffffffffu,false,true);
				r->target=saved;
			}
			if(gl_trace()) { glFinish(); clock_gettime(CLOCK_MONOTONIC,&ts1); }
			if(gl_trace()>1) fprintf(stderr,"ARGON-GL blitted, cursor done, reading %d\n",pixels!=NULL);
			if(pixels) {
				glBindFramebuffer(GL_READ_FRAMEBUFFER,*copy_fbo);
				glReadBuffer(GL_COLOR_ATTACHMENT0);
				// each damage box through one pack buffer that lives as long as the renderer: a fresh
				// staging buffer per read costs a new cpu mapping, which is slow on some drivers
				int n=1;
				pixman_box32_t whole={x1,y1,x2,y2};
				const pixman_box32_t *boxes=&whole;
				if(use_damage && pixman_region32_not_empty((pixman_region32_t *)damage))
					boxes=pixman_region32_rectangles((pixman_region32_t *)damage,&n);
				if(!r->pack_buffer) glGenBuffers(1,&r->pack_buffer);
				glBindBuffer(GL_PIXEL_PACK_BUFFER,r->pack_buffer);
				for(int b=0;b<n;b++) {
					int bx1=boxes[b].x1<x1?x1:boxes[b].x1, by1=boxes[b].y1<y1?y1:boxes[b].y1;
					int bx2=boxes[b].x2>x2?x2:boxes[b].x2, by2=boxes[b].y2>y2?y2:boxes[b].y2;
					if(bx2<=bx1 || by2<=by1) continue;
					size_t row=(size_t)(bx2-bx1)*4, size=row*(size_t)(by2-by1);
					if(size>r->pack_size) {
						glBufferData(GL_PIXEL_PACK_BUFFER,(GLsizeiptr)size,NULL,GL_STREAM_READ);
						r->pack_size=size;
					}
					// the present copy's rows run top down when top_down, bottom up otherwise
					int ry=top_down?by1:h-by2;
					glReadPixels(bx1,ry,bx2-bx1,by2-by1,GL_BGRA,GL_UNSIGNED_BYTE,NULL);
					const uint8_t *src=glMapBufferRange(GL_PIXEL_PACK_BUFFER,0,(GLsizeiptr)size,GL_MAP_READ_BIT);
					if(!src) {
						fprintf(stderr,"neuwld: pack buffer map failed, gl 0x%x\n",glGetError());
						r->failed=true;
						break;
					}
					for(int y=by1;y<by2;y++) {
						const uint8_t *line=src+(size_t)(top_down?y-by1:by2-1-y)*row;
						memcpy((uint8_t *)pixels+(size_t)y*pitch+(size_t)bx1*4,line,row);
					}
					glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
				}
				glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
				if(gl_trace()>1) fprintf(stderr,"ARGON-GL read back\n");
				if(gl_trace()) {
					clock_gettime(CLOCK_MONOTONIC,&ts2);
					fprintf(stderr,"ARGON-GL readback %d boxes, box %dx%d, blit %ld us, read %ld us\n",nboxes,x2-x1,y2-y1,
					        (long)((ts1.tv_sec-ts0.tv_sec)*1000000+(ts1.tv_nsec-ts0.tv_nsec)/1000),
					        (long)((ts2.tv_sec-ts1.tv_sec)*1000000+(ts2.tv_nsec-ts1.tv_nsec)/1000));
				}
			} else if(into) {
				struct timespec t0,t1;
				if(gl_trace()) clock_gettime(CLOCK_MONOTONIC,&t0);
				glFinish();
				if(gl_trace()) {
					clock_gettime(CLOCK_MONOTONIC,&t1);
					fprintf(stderr,"ARGON-GL scanout finish %ld us\n",
					        (long)((t1.tv_sec-t0.tv_sec)*1000000+(t1.tv_nsec-t0.tv_nsec)/1000));
				}
			} else glFlush();
		}
		GLenum err=glGetError();
		if(err!=GL_NO_ERROR) {
			fprintf(stderr,"neuwld: present failed, gl 0x%x\n",err);
			r->failed=true;
		}
		eglMakeCurrent(r->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
		if(r->failed) return WLD_GL_PRESENT_FAILED;
		return pixels ? WLD_GL_PRESENT_READ_BACK : WLD_GL_PRESENT_ON_GPU;
	}
	fprintf(stderr,"neuwld: present failed, %s\n",r->failed?"context lost":"buffer is no render target");
	eglMakeCurrent(r->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
	return WLD_GL_PRESENT_FAILED;
}

extern bool wld_nvgl_is(struct wld_renderer *base);
extern bool wld_nvgl_set_scanout_dmabufs(struct wld_renderer *base, const int *fds, int count,
                                         uint32_t width, uint32_t height, uint32_t pitch);
extern enum wld_gl_present_result wld_nvgl_present_damage(struct wld_renderer *base, struct wld_buffer *buffer,
                                                          struct wld_buffer *cursor, int32_t cursor_x, int32_t cursor_y,
                                                          const pixman_region32_t *damage, uint32_t *pixels, size_t pitch);
extern enum wld_gl_present_result wld_nvgl_present_scanout(struct wld_renderer *base, struct wld_buffer *buffer,
                                                           struct wld_buffer *cursor, int32_t cursor_x, int32_t cursor_y,
                                                           const pixman_region32_t *damage, int index);
extern const char *wld_nvgl_renderer_name(struct wld_renderer *base);

EXPORT enum wld_gl_present_result wld_gl_present_damage(struct wld_renderer *base, struct wld_buffer *buffer,
                                                       struct wld_buffer *cursor, int32_t cursor_x, int32_t cursor_y,
                                                       const pixman_region32_t *damage,
                                                       uint32_t *pixels, size_t pitch)
{
	if (wld_nvgl_is(base)) return wld_nvgl_present_damage(base, buffer, cursor, cursor_x, cursor_y, damage, pixels, pitch);
	return present_to_scanout(base,buffer,cursor,cursor_x,cursor_y,damage,pixels,pitch,true,0);
}

static void drop_output(struct gl_renderer *r, int output)
{
	PFNEGLDESTROYIMAGEKHRPROC destroy_image=(PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
	struct gl_scanout *o=&r->scanout[output];

	for(int i=0;i<o->count;i++) {
		if(o->fbo[i]) glDeleteFramebuffers(1,&o->fbo[i]);
		if(o->rb[i]) glDeleteRenderbuffers(1,&o->rb[i]);
		if(o->image[i]!=EGL_NO_IMAGE_KHR && destroy_image) destroy_image(r->display,o->image[i]);
		o->fbo[i]=o->rb[i]=0;
		o->image[i]=EGL_NO_IMAGE_KHR;
	}
	o->count=0;
}

static void drop_scanout(struct gl_renderer *r)
{
	for(int i=0;i<WLD_GL_MAX_OUTPUTS;i++)
		drop_output(r,i);
}

// the display's XRGB8888 linear buffers as render targets, count 0 drops them again
// output names the display, 0 the first one
EXPORT bool wld_gl_set_output_dmabufs(struct wld_renderer *base, int output, const int *fds, int count,
                                      uint32_t width, uint32_t height, uint32_t pitch)
{
	if (wld_nvgl_is(base))
		return output==0 && wld_nvgl_set_scanout_dmabufs(base, fds, count, width, height, pitch);
	if (output<0 || output>=WLD_GL_MAX_OUTPUTS) return false;
	struct gl_renderer *r=gl_renderer(base);
	struct gl_scanout *o=&r->scanout[output];
	PFNEGLCREATEIMAGEKHRPROC create_image=(PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
	PFNGLEGLIMAGETARGETRENDERBUFFERSTORAGEOESPROC target_storage=
		(PFNGLEGLIMAGETARGETRENDERBUFFERSTORAGEOESPROC)eglGetProcAddress("glEGLImageTargetRenderbufferStorageOES");
	bool ok=true;
	GLenum status=0,glerr=GL_NO_ERROR;

	if(!make_current(r)) return false;
	drop_output(r,output);
	if(count>2 || (count && (!create_image || !target_storage))) ok=false;
	for(int i=0;i<count && ok;i++) {
		const EGLint attr[]={ EGL_WIDTH,(EGLint)width, EGL_HEIGHT,(EGLint)height,
			EGL_LINUX_DRM_FOURCC_EXT,0x34325258, // XR24
			EGL_DMA_BUF_PLANE0_FD_EXT,fds[i], EGL_DMA_BUF_PLANE0_OFFSET_EXT,0,
			EGL_DMA_BUF_PLANE0_PITCH_EXT,(EGLint)pitch,
			EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT,0, EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT,0, EGL_NONE };
		o->count=i+1;
		o->image[i]=create_image(r->display,EGL_NO_CONTEXT,EGL_LINUX_DMA_BUF_EXT,NULL,attr);
		if(o->image[i]==EGL_NO_IMAGE_KHR) {
			// without a modifier the driver takes the buffer's own layout, linear here
			EGLint plain[ARRAY_LENGTH(attr)];
			memcpy(plain,attr,sizeof(attr));
			plain[12]=EGL_NONE;
			fprintf(stderr,"neuwld: dma-buf import with a linear modifier failed (egl 0x%x), trying without\n",eglGetError());
			o->image[i]=create_image(r->display,EGL_NO_CONTEXT,EGL_LINUX_DMA_BUF_EXT,NULL,plain);
		}
		if(o->image[i]==EGL_NO_IMAGE_KHR) { ok=false; break; }
		glGenRenderbuffers(1,&o->rb[i]);
		glBindRenderbuffer(GL_RENDERBUFFER,o->rb[i]);
		target_storage(GL_RENDERBUFFER,o->image[i]);
		glGenFramebuffers(1,&o->fbo[i]);
		glBindFramebuffer(GL_FRAMEBUFFER,o->fbo[i]);
		glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,o->rb[i]);
		status=glCheckFramebufferStatus(GL_FRAMEBUFFER);
		glerr=glGetError();
		ok=status==GL_FRAMEBUFFER_COMPLETE && glerr==GL_NO_ERROR;
	}
	if(!ok) {
		fprintf(stderr,"neuwld: dma-buf import failed, egl 0x%x gl 0x%x fbo 0x%x\n",eglGetError(),glerr,status);
		drop_output(r,output);
	}
	o->width=width; o->height=height;
	eglMakeCurrent(r->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
	return ok;
}

EXPORT bool wld_gl_set_scanout_dmabufs(struct wld_renderer *base, const int *fds, int count,
                                       uint32_t width, uint32_t height, uint32_t pitch)
{
	return wld_gl_set_output_dmabufs(base,0,fds,count,width,height,pitch);
}

// a dma-buf of another process as a buffer drawn from in place. NULL when the driver will not import it (a layout it cannot sample)
// draws from the buffer through r's context, which is current
static bool dmabuf_attach(struct gl_renderer *r, struct gl_dmabuf *d)
{
	PFNEGLCREATEIMAGEKHRPROC create_image=(PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
	PFNGLEGLIMAGETARGETTEXTURE2DOESPROC target=(PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");
	const struct wld_buffer *b=&d->base.base;
	// the driver takes the layout it made the buffer with when the modifier is not named
	const bool named=d->modifier!=0x00ffffffffffffffull;
	static const EGLint names[WLD_DMABUF_MAX_PLANES][5]={
		{ EGL_DMA_BUF_PLANE0_FD_EXT, EGL_DMA_BUF_PLANE0_OFFSET_EXT, EGL_DMA_BUF_PLANE0_PITCH_EXT, EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT },
		{ EGL_DMA_BUF_PLANE1_FD_EXT, EGL_DMA_BUF_PLANE1_OFFSET_EXT, EGL_DMA_BUF_PLANE1_PITCH_EXT, EGL_DMA_BUF_PLANE1_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE1_MODIFIER_HI_EXT },
		{ EGL_DMA_BUF_PLANE2_FD_EXT, EGL_DMA_BUF_PLANE2_OFFSET_EXT, EGL_DMA_BUF_PLANE2_PITCH_EXT, EGL_DMA_BUF_PLANE2_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE2_MODIFIER_HI_EXT },
		{ EGL_DMA_BUF_PLANE3_FD_EXT, EGL_DMA_BUF_PLANE3_OFFSET_EXT, EGL_DMA_BUF_PLANE3_PITCH_EXT, EGL_DMA_BUF_PLANE3_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE3_MODIFIER_HI_EXT } };
	EGLint attr[6+10*WLD_DMABUF_MAX_PLANES+1], *a=attr;

	*a++=EGL_WIDTH; *a++=(EGLint)b->width; *a++=EGL_HEIGHT; *a++=(EGLint)b->height;
	*a++=EGL_LINUX_DRM_FOURCC_EXT; *a++=(EGLint)b->format;
	// without a layout's name only the first plane means anything, the driver knows the rest from the buffer itself
	for(int i=0;i<(named ? 1+d->more_count : 1);i++) {
		*a++=names[i][0]; *a++=i ? d->more[i-1].fd : d->fd;
		*a++=names[i][1]; *a++=(EGLint)(i ? d->more[i-1].offset : d->offset);
		*a++=names[i][2]; *a++=(EGLint)(i ? d->more[i-1].pitch : b->pitch);
		if(!named) continue;
		*a++=names[i][3]; *a++=(EGLint)(d->modifier&0xffffffffu);
		*a++=names[i][4]; *a++=(EGLint)(d->modifier>>32);
	}
	*a=EGL_NONE;

	if(!create_image || !target || is_software()) return false;
	if(d->renderer) {
		// a buffer drawn by another renderer that is still there
		struct gl_renderer *old=d->renderer;
		if(make_current(old)) dmabuf_detach(d);
		if(d->renderer || !make_current(r)) return false;
	}
	EGLImageKHR image=create_image(r->display,EGL_NO_CONTEXT,EGL_LINUX_DMA_BUF_EXT,NULL,attr);
	if(image==EGL_NO_IMAGE_KHR) {
		dmabuf_trace("neuwld: no EGLImage for a client dma-buf %ux%u of %d planes fourcc %x modifier %llx pitch %u offset %u, egl 0x%x\n",b->width,b->height,1+d->more_count,
		        b->format,(unsigned long long)d->modifier,b->pitch,d->offset,eglGetError());
		return false;
	}
	d->renderer=r;
	d->image=image;
	glGetError();
	glGenTextures(1,&d->texture);
	glBindTexture(GL_TEXTURE_2D,d->texture);
	glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
	target(GL_TEXTURE_2D,d->image);
	if(glGetError()!=GL_NO_ERROR) {
		dmabuf_trace("neuwld: a client dma-buf image does not bind as a texture\n");
		dmabuf_detach(d);
		return false;
	}
	return true;
}

EXPORT size_t wld_gl_own_layouts(struct wld_renderer *base, uint64_t *modifiers, size_t size, bool *plain)
{
	PFNEGLQUERYDMABUFMODIFIERSEXTPROC query=(PFNEGLQUERYDMABUFMODIFIERSEXTPROC)eglGetProcAddress("eglQueryDmaBufModifiersEXT");
	struct gl_renderer *r=wld_is_gl(base) ? gl_renderer(base) : NULL;
	EGLuint64KHR found[128];
	EGLBoolean external[128];
	EGLint count=0;
	size_t n=0;

	*plain=true;
	if(!r || !query || !query(r->display,WLD_FORMAT_ARGB8888,ARRAY_LENGTH(found),found,external,&count)) return 0;
	for(EGLint i=0;i<count;i++) {
		if(found[i]==0) *plain=!external[i];
		else if(!external[i] && n<size) modifiers[n++]=found[i];
	}
	return n;
}

EXPORT struct wld_buffer *wld_gl_import_dmabuf(struct wld_renderer *base, const struct wld_dmabuf_plane *planes, int count, uint32_t width,
                                               uint32_t height, uint32_t format, uint64_t modifier)
{
	struct gl_renderer *r=wld_is_gl(base) ? gl_renderer(base) : NULL;
	struct gl_dmabuf *d;

	if(count<1 || count>WLD_DMABUF_MAX_PLANES) return NULL;
	const uint32_t pitch=planes[0].pitch;
	const uint32_t bytes=format_bytes_per_pixel(format);
	if(!width || !height || !bytes || pitch/bytes<width || (d=calloc(1,sizeof(*d)))==NULL) return NULL;
	d->fd=fcntl(planes[0].fd,F_DUPFD_CLOEXEC,3);
	d->offset=planes[0].offset; d->modifier=modifier; d->image=EGL_NO_IMAGE_KHR;
	buffer_initialize(&d->base,&gl_dmabuf_impl,width,height,format,pitch);
	d->next=dmabufs; d->link=&dmabufs;
	if(dmabufs) dmabufs->link=&d->next;
	dmabufs=d;
	bool ok=d->fd>=0;
	for(int i=1;ok && i<count;i++) {
		struct wld_dmabuf_plane *p=&d->more[i-1];
		*p=planes[i];
		p->fd=fcntl(planes[i].fd,F_DUPFD_CLOEXEC,3);
		if((ok=p->fd>=0)) d->more_count++;
	}
	if(ok && r) {
		ok=make_current(r) && dmabuf_attach(r,d);
		if(!ok) {
			// another GPU than the one it came from often cannot use it, the memory can still be read
			d->refused=r;
			ok=wld_map(&d->base.base);
			if(ok) wld_unmap(&d->base.base);
		}
		eglMakeCurrent(r->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
	} else if(ok) {
		// the CPU draws: only what it can read
		ok=wld_map(&d->base.base);
		if(ok) wld_unmap(&d->base.base);
	}
	if(!ok) { wld_buffer_unreference(&d->base.base); return NULL; }
	return &d->base.base;
}

// composites into scanout buffer index, finished on the GPU when this returns so it can be flipped
EXPORT enum wld_gl_present_result wld_gl_present_output(struct wld_renderer *base, int output, struct wld_buffer *buffer,
                                                        struct wld_buffer *cursor, int32_t cursor_x, int32_t cursor_y,
                                                        const pixman_region32_t *damage, int index)
{
	if (wld_nvgl_is(base))
		return output==0 ? wld_nvgl_present_scanout(base, buffer, cursor, cursor_x, cursor_y, damage, index) : WLD_GL_PRESENT_FAILED;
	struct gl_renderer *r=gl_renderer(base);
	struct gl_scanout *o=output>=0 && output<WLD_GL_MAX_OUTPUTS ? &r->scanout[output] : NULL;

	if(!o || index<0 || index>=o->count || buffer->width!=o->width || buffer->height!=o->height) {
		fprintf(stderr,"neuwld: no scanout target %d of output %d for %ux%u\n",index,output,buffer->width,buffer->height);
		return WLD_GL_PRESENT_FAILED;
	}
	return present_to_scanout(base,buffer,cursor,cursor_x,cursor_y,damage,NULL,0,true,o->fbo[index]);
}

EXPORT enum wld_gl_present_result wld_gl_present_scanout(struct wld_renderer *base, struct wld_buffer *buffer,
                                                         struct wld_buffer *cursor, int32_t cursor_x, int32_t cursor_y,
                                                         const pixman_region32_t *damage, int index)
{
	return wld_gl_present_output(base,0,buffer,cursor,cursor_x,cursor_y,damage,index);
}

// GL interop's view of a texture, version 2 of Mesa's mesa_glinterop.h, which Mesa does not install
struct gl_interop_in {
	uint32_t version;
	unsigned target, obj, miplevel;
	uint32_t access, out_driver_data_size;
	void *out_driver_data;
};
struct gl_interop_out {
	uint32_t version;
	int dmabuf_fd;
	unsigned internal_format;
	ptrdiff_t buf_offset, buf_size;
	unsigned view_minlevel, view_numlevels, view_minlayer, view_numlayers;
	uint32_t out_driver_data_written, width, height, depth, stride;
	uint64_t modifier;
};

// the virtio-gpu resource behind the scanout copy, 0 when the driver can not say (not virgl)
EXPORT uint32_t wld_gl_scanout_resource(struct wld_renderer *base)
{
	if (wld_nvgl_is(base)) return 0;
	struct gl_renderer *r=gl_renderer(base);
	int (*export_object)(EGLDisplay, EGLContext, struct gl_interop_in *, struct gl_interop_out *);
	uint32_t resource=0;

	if(r->present_resource || !r->present_texture)
		return r->present_resource;
	// libEGL exports it, eglGetProcAddress may hand back a dispatch stub for an unknown name instead
	export_object=dlsym(RTLD_DEFAULT,"MesaGLInteropEGLExportObject");
	if(!export_object || !make_current(r))
		return 0;
	struct gl_interop_in in={ .version=2, .target=GL_TEXTURE_2D, .obj=r->present_texture,
	                          .access=0, .out_driver_data_size=sizeof(resource), .out_driver_data=&resource };
	struct gl_interop_out out={ .version=2, .dmabuf_fd=-1 };
	if(export_object(r->display,r->context,&in,&out)!=0 || out.out_driver_data_written<sizeof(resource))
		resource=0;
	eglMakeCurrent(r->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
	r->present_resource=resource;
	return resource;
}

// the render node the renderer draws on, so clients can draw on the same GPU: the node ARGON_GPU or the display named,
// else the one EGL reports for the display (EGL_EXT_device_query), NULL with no node (software, vtest)
EXPORT const char *wld_gl_renderer_render_node(struct wld_renderer *base)
{
	static char node[96];
	// pdnvgl draws in its own process on the NVIDIA blob, there is no render node to hand clients
	if (wld_nvgl_is(base)) return NULL;
	struct gl_renderer *r=gl_renderer(base);
	PFNEGLQUERYDISPLAYATTRIBEXTPROC query_display=(void *)eglGetProcAddress("eglQueryDisplayAttribEXT");
	PFNEGLQUERYDEVICESTRINGEXTPROC query_string=(void *)eglGetProcAddress("eglQueryDeviceStringEXT");
	EGLAttrib device=0;

	if(!strncmp(r->device,"/dev/dri/renderD",16)) return r->device;
	if(query_display && query_string && query_display(r->display,EGL_DEVICE_EXT,&device) && device) {
		const char *ext=query_string((EGLDeviceEXT)device,EGL_EXTENSIONS);
		const char *file=ext && strstr(ext,"EGL_EXT_device_drm_render_node") ?
			query_string((EGLDeviceEXT)device,EGL_DRM_RENDER_NODE_FILE_EXT) : NULL;

		if(file && !strncmp(file,"/dev/dri/renderD",16)) {
			snprintf(node,sizeof(node),"%s",file);
			return node;
		}
	}
	return NULL;
}

// what the renderer runs on, for the log and to turn down software rasterisers
EXPORT const char *wld_gl_renderer_name(struct wld_renderer *base)
{
	if (wld_nvgl_is(base)) return wld_nvgl_renderer_name(base);
	static char name[128];
	struct gl_renderer *r=gl_renderer(base);

	if(!make_current(r)) return "";
	snprintf(name,sizeof(name),"%s",(const char *)glGetString(GL_RENDERER));
	eglMakeCurrent(r->display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
	return name;
}

