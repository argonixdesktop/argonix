// argonix-mic - the microphone without the computer's fans, for every program
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// A LADSPA plugin with two inputs and one output at 48 kHz, run by PipeWire (argonix-mic.conf) only while something records.
// Both microphones are weighed against the noise. What is left is taken out by the network that came with the assistant's
// voice files, or without them by turning down what is only noise.
#define FFT 1024
#define HOP 256
#define VOICE_LOW 5
#define VOICE_HIGH 85
#include "argonix-mics.h"
#include "sherpa-onnx.h"
#include <dlfcn.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdatomic.h>
#include <unistd.h>

#define RATE 48000
#define RING 16384

// the interface of LADSPA, as far as it is used
typedef struct ladspa {
	unsigned long id;
	const char *label;
	int properties;
	const char *name, *maker, *copyright;
	unsigned long ports;
	const int *port_kinds;
	const char *const *port_names;
	const struct { int kind; float low, high; } *port_hints;
	void *data;
	void *(*make)(const struct ladspa *, unsigned long rate);
	void (*connect)(void *, unsigned long port, float *);
	void (*activate)(void *);
	void (*run)(void *, unsigned long n);
	void (*run_adding)(void *, unsigned long n);
	void (*set_gain)(void *, float);
	void (*deactivate)(void *);
	void (*cleanup)(void *);
} ladspa;

// sample N of what came in is sample N + LATE of what the network gives, and goes out AHEAD after that
#define LATE 1920
#define AHEAD 4800
static struct {
	float *port[3], left[HOP], right[HOP];
	int n;
	unsigned long read;
	float share;                       // of the network in what goes out
	int rests;                         // after it was late the light one goes on for a while
	float ask[RING], light[RING], out[RING];
	atomic_ulong asked, wrote;         // the network has a thread of its own: sound does not wait for it
	sem_t more;
	atomic_bool ends;
	pthread_t cleans;
	const SherpaOnnxOnlineSpeechDenoiser *cleaner;
	__typeof__(SherpaOnnxOnlineSpeechDenoiserRun) *clean;
	__typeof__(SherpaOnnxDestroyDenoisedAudio) *done;
} mic;

static void open_cleaner(void)
{
	const char *home = getenv("HOME"), *data = getenv("XDG_DATA_HOME");
	__typeof__(SherpaOnnxCreateOnlineSpeechDenoiser) *create;
	SherpaOnnxOnlineSpeechDenoiserConfig c = { 0 };
	char folder[3000], path[3100];
	void *lib;

	snprintf(folder, sizeof(folder), "%s%s/argonix/voice", data && *data ? data : home ? home : "", data && *data ? "" : "/.local/share");
	snprintf(path, sizeof(path), "%s/lib/libsherpa-onnx-c-api.so", folder);
	if (!(lib = dlopen(path, RTLD_NOW | RTLD_LOCAL)))
		return;
	create = (__typeof__(create))dlsym(lib, "SherpaOnnxCreateOnlineSpeechDenoiser");
	mic.clean = (__typeof__(mic.clean))dlsym(lib, "SherpaOnnxOnlineSpeechDenoiserRun");
	mic.done = (__typeof__(mic.done))dlsym(lib, "SherpaOnnxDestroyDenoisedAudio");
	snprintf(path, sizeof(path), "%s/mic.onnx", folder);
	c.model.dpdfnet.model = path;
	c.model.num_threads = 1;
	c.model.provider = "cpu";
	if (create && mic.clean && mic.done && access(path, R_OK) == 0)
		mic.cleaner = create(&c);
}

static void give(const float *s, int n)
{
	unsigned long at = atomic_load_explicit(&mic.wrote, memory_order_relaxed);

	for (int i = 0; i < n; i++)
		mic.out[(at + i) % RING] = s[i];
	atomic_store_explicit(&mic.wrote, at + n, memory_order_release);
}

static void *cleaning(void *unused)
{
	unsigned long done = 0;

	(void)unused;
	for (;;) {
		float s[HOP];
		const SherpaOnnxDenoisedAudio *a;

		while (sem_wait(&mic.more) != 0) {}
		if (atomic_load(&mic.ends))
			return NULL;
		// far too slow, some is left out. Nobody hears that, the light one is heard then
		if (atomic_load_explicit(&mic.asked, memory_order_acquire) - done > RING / 2) {
			done += HOP;
			atomic_fetch_add(&mic.wrote, HOP);
			continue;
		}
		for (int i = 0; i < HOP; i++)
			s[i] = mic.ask[(done + i) % RING];
		done += HOP;
		if ((a = mic.clean(mic.cleaner, s, HOP, RATE)) != NULL) {
			give(a->samples, a->n);
			mic.done(a);
		}
	}
	return NULL;
}

// before the library of the network puts away what it needs
static void end(void)
{
	atomic_store(&mic.ends, true);
	sem_post(&mic.more);
	pthread_join(mic.cleans, NULL);
}

static void *make(const ladspa *l, unsigned long rate)
{
	(void)l;
	static bool ready;

	if (rate != RATE)
		return NULL;
	// PipeWire has one of it, and makes that anew when the sound changes
	if (ready)
		return &mic;
	ready = true;
	// the network wants half a processor of today
	if (sysconf(_SC_NPROCESSORS_ONLN) >= 8)
		open_cleaner();
	sem_init(&mic.more, 0, 0);
	if (mic.cleaner && pthread_create(&mic.cleans, NULL, cleaning, NULL) != 0)
		mic.cleaner = NULL;
	if (mic.cleaner)
		atexit(end);
	return &mic;
}

static void connect(void *m, unsigned long port, float *at)
{
	(void)m;
	if (port < 3)
		mic.port[port] = at;
}

static void run(void *m, unsigned long n)
{
	unsigned long wrote = atomic_load_explicit(&mic.wrote, memory_order_acquire);

	(void)m;
	for (unsigned long i = 0; i < n; i++) {
		// input and output may be the same memory
		mic.left[mic.n] = mic.port[0][i];
		mic.right[mic.n] = mic.port[1][i];
		if (++mic.n == HOP) {
			unsigned long at = atomic_load_explicit(&mic.asked, memory_order_relaxed);
			float s[HOP], light[HOP];

			mic.n = 0;
			beam_step(mic.left, mic.right, s, light);
			for (int j = 0; j < HOP; j++) {
				mic.ask[(at + j) % RING] = s[j];
				mic.light[(at + j) % RING] = light[j];
			}
			atomic_store_explicit(&mic.asked, at + HOP, memory_order_release);
			if (mic.cleaner)
				sem_post(&mic.more);
		}
		// of the network as long as it is well in time, with a soft change to the light one and back
		float light, out = 0;
		unsigned long at = mic.read++, late = mic.cleaner ? LATE + AHEAD : HOP;

		if (at < late) {
			mic.port[2][i] = 0;
			continue;
		}
		light = mic.light[(at - late) % RING];
		at -= AHEAD;
		if (mic.cleaner) {
			bool ready = wrote > at + 480;

			mic.rests = !ready ? RATE * 2 : mic.rests ? mic.rests - 1 : 0;
			ready = !mic.rests;
			mic.share += ready ? 1.f / 480 : -1.f / 240;
			mic.share = mic.share > 1 ? 1 : mic.share < 0 || wrote <= at ? 0 : mic.share;
			out = mic.share > 0 ? mic.out[at % RING] : 0;
		}
		mic.port[2][i] = light + mic.share * (out - light);
	}
}

// PipeWire calls this without asking whether there is one, at every change of the sound. The one there is stays, see make()
static void cleanup(void *m)
{
	(void)m;
}

static const int kinds[] = { 1 | 8, 1 | 8, 2 | 8 };       // sound in, sound in, sound out
static const char *const names[] = { "Left", "Right", "Out" };
static const struct { int kind; float low, high; } hints[3];
static const ladspa self = { .id = 0x41524d, .label = "mic", .properties = 0, .name = "Argonix microphone", .maker = "Argonix", .copyright = "MPL-2.0 OR BSD-2-Clause",
	.ports = 3, .port_kinds = kinds, .port_names = names, .port_hints = (const void *)hints, .make = make, .connect = connect, .run = run, .cleanup = cleanup };

__attribute__((visibility("default"))) const ladspa *ladspa_descriptor(unsigned long i)
{
	return i ? NULL : &self;
}
