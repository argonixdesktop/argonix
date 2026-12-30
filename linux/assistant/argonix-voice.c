// argonix-voice - the ears and the voice of the assistant, all of it on this computer
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// usage: argonix-voice MODELS                     lines in and out, below
//        argonix-voice MODELS say TEXT OUT.wav [VOICE]   speaks into a file
//        argonix-voice MODELS hear IN.wav [now | over]   listens to a file of 16 kHz as if it were the microphone
//
// in    wake on|off     listen for "Hey Argonix". The microphone is only open for this or while listening
//       listen          take down what is said now       cancel    forget it
//       over on|off     listen while it speaks itself too, for somebody who talks over it. Only while wake is on
//       say TEXT        speak, one after the other       quiet     stop speaking
//       voice N SPEED   another voice
//       guest PROGRAM   the voice of another program, below. Without one it is its own again
//       known A,B,...   the voice of the person, as "learned" gave it. Without numbers none is
//       learn on|off    what is said is not for anything but to learn the voice
//       take FROM       what began there was for it, FROM comes with "named"
// out   ready | wake | listening | level 0..1 | hearing TEXT | heard TEXT | nothing | speaking | spoken | failed TEXT
//       named FROM ALIKE            the name was heard, ALIKE is how much the voice is the known one. Without one it is "wake" at once
//       learned A,B,...             how the voice sounded that said the name
//       by ALIKE                    before "heard", when a voice is known: how much this one was it
//       over FROM N TEXT            what is heard while it speaks, its own words too. N samples from FROM on, which "take" understands
//       loud FLOOR                  the microphone roars even when nobody speaks
//
// The models are only in memory while they are used. What waits for its name is small, see argonix-mics.h.
#include "argonix-mics.h"
#include "sherpa-onnx.h"
#include <ctype.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <pulse/simple.h>
#include <pulse/error.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <spawn.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <malloc.h>
#include <time.h>
#include <unistd.h>

#define RATE 16000
#define STEP 512                   // samples at a time, 32 ms, what the detector of speech takes
#define KEPT (RATE * 7)            // of the last seconds, for words said in one breath with the name
#define LONGEST (RATE * 40)
#define WAITING (RATE * 6)         // for a first word
#define PAUSE (RATE * 7 / 10)      // ends what is said
#define SURE 2.5f                 // from this on what was said was its name
#define SAID (RATE / 10)            // it is noticed so long after its end
#define NAMED (RATE * 14 / 10)     // so long saying it takes
#define IDLE 120                   // seconds until the big models are let go

static const char *models;

// the library that runs the models comes with them, see argonix-ears.py. Without them this program is not started
#define SHERPA(X) \
	X(AcceptWaveformOffline) \
	X(CreateOfflineRecognizer) \
	X(CreateOnlineSpeechDenoiser) \
	X(DestroyDenoisedAudio) \
	X(OnlineSpeechDenoiserFlush) \
	X(OnlineSpeechDenoiserRun) \
	X(CreateOfflineStream) \
	X(CreateOfflineTts) \
	X(CreateVoiceActivityDetector) \
	X(DecodeOfflineStream) \
	X(DestroyOfflineRecognizer) \
	X(DestroyOfflineRecognizerResult) \
	X(DestroyOfflineStream) \
	X(DestroyOfflineTts) \
	X(DestroyOfflineTtsGeneratedAudio) \
	X(DestroyOnlineStream) \
	X(GetOfflineStreamResult) \
	X(CreateSpeakerEmbeddingExtractor) \
	X(SpeakerEmbeddingExtractorDim) \
	X(SpeakerEmbeddingExtractorCreateStream) \
	X(SpeakerEmbeddingExtractorComputeEmbedding) \
	X(SpeakerEmbeddingExtractorDestroyEmbedding) \
	X(OnlineStreamInputFinished) \
	X(OfflineTtsGenerateWithConfig) \
	X(OfflineTtsNumSpeakers) \
	X(OfflineTtsSampleRate) \
	X(OnlineStreamAcceptWaveform) \
	X(VoiceActivityDetectorAcceptWaveform) \
	X(VoiceActivityDetectorEmpty) \
	X(VoiceActivityDetectorPop) \
	X(VoiceActivityDetectorClear) \
	X(VoiceActivityDetectorDetected) \
	X(VoiceActivityDetectorReset) \
	X(WriteWave)
#define X(name) static __typeof__(&SherpaOnnx##name) sherpa_##name;
SHERPA(X)
#undef X

static bool open_sherpa(const char *folder)
{
	char path[4096];
	void *lib;

	snprintf(path, sizeof(path), "%s/lib/libsherpa-onnx-c-api.so", folder);
	if (!(lib = dlopen(path, RTLD_NOW | RTLD_LOCAL))) {
		fprintf(stderr, "argonix-voice: %s\n", dlerror());
		return false;
	}
#define X(name) if (!(sherpa_##name = (__typeof__(sherpa_##name))dlsym(lib, "SherpaOnnx" #name))) return false;
	SHERPA(X)
#undef X
	return true;
}

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;

// what is asked for, under the lock
static char beside[4096];              // the folder of this program
static bool warm;                     // something is asked, the voice is needed soon
static bool want_wake, want_listen, want_cancel, want_over, making;
static volatile bool aloud;                    // it is heard now
static long want_from = -1;           // what began there was for it, the service found the name in its words
static struct line { struct line *next; char text[]; } *lines, **last = &lines;
// what was made of them and is not played yet. The next sentence is made while one is heard, so nothing waits between them.
// hush counts how often it was told to be quiet: what was begun before is over
static struct sound { struct sound *next; int n; bool end; float samples[]; } *made, **newest = &made;
static long ahead;
static int hush, rate;
static int voice = 0;
static char guest[4096];              // the program of another voice
static float speed = 1;

static void tell(const char *format, ...)
{
	static pthread_mutex_t out = PTHREAD_MUTEX_INITIALIZER;
	va_list a;

	pthread_mutex_lock(&out);
	va_start(a, format);
	vprintf(format, a);
	va_end(a);
	putchar('\n');
	fflush(stdout);
	pthread_mutex_unlock(&out);
}

static char *in_models(const char *name)
{
	char *p;

	if (asprintf(&p, "%s/%s", models, name) < 0)
		abort();
	return p;
}

static int threads(void)
{
	long n = sysconf(_SC_NPROCESSORS_ONLN);

	return n >= 8 ? 4 : n >= 4 ? 2 : 1;
}

// --- where speech begins and ends, and its words

static const SherpaOnnxVoiceActivityDetector *open_detector(void)
{
	SherpaOnnxVadModelConfig c = { 0 };

	c.silero_vad.model = in_models("silero_vad.onnx");
	c.silero_vad.threshold = 0.5f;
	c.silero_vad.min_silence_duration = 0.25f;
	c.silero_vad.min_speech_duration = 0.1f;
	c.silero_vad.window_size = STEP;
	c.silero_vad.max_speech_duration = 60;
	c.sample_rate = RATE;
	c.num_threads = 1;
	c.provider = "cpu";
	return sherpa_CreateVoiceActivityDetector(&c, 60);
}

static const SherpaOnnxVoiceActivityDetector *detector;
static const SherpaOnnxOfflineRecognizer *recognizer;
static const SherpaOnnxOnlineSpeechDenoiser *cleaner;
static time_t recognizer_used;

static bool open_recognizer(void)
{
	if (!detector)
		detector = open_detector();
	if (!cleaner) {
		SherpaOnnxOnlineSpeechDenoiserConfig c = { 0 };

		c.model.dpdfnet.model = in_models("clean.onnx");
		c.model.num_threads = 1;
		c.model.provider = "cpu";
		if (access(c.model.dpdfnet.model, R_OK) == 0)
			cleaner = sherpa_CreateOnlineSpeechDenoiser(&c);
	}
	if (!recognizer) {
		SherpaOnnxOfflineRecognizerConfig c = { 0 };

		c.feat_config.sample_rate = RATE;
		c.feat_config.feature_dim = 80;
		if (access(in_models("hear/encoder_model.ort"), R_OK) == 0) {
			c.model_config.moonshine.encoder = in_models("hear/encoder_model.ort");
			c.model_config.moonshine.merged_decoder = in_models("hear/decoder_model_merged.ort");
		} else
			c.model_config.nemo_ctc.model = in_models("hear/model.int8.onnx");
		c.model_config.tokens = in_models("hear/tokens.txt");
		c.model_config.num_threads = threads();
		c.model_config.provider = "cpu";
		c.decoding_method = "greedy_search";
		recognizer = sherpa_CreateOfflineRecognizer(&c);
	}
	recognizer_used = time(NULL);
	return detector && recognizer;
}

static bool begins_word(const char *piece)
{
	return *piece == ' ' || !strncmp(piece, "\xe2\x96\x81", 3);
}

// only words that begin after CUT samples, with CUT the ones before are the name
static void words(const float *samples, int n, int cut, char *text, size_t size)
{
	const SherpaOnnxOfflineStream *s = sherpa_CreateOfflineStream(recognizer);
	const SherpaOnnxOfflineRecognizerResult *r;

	text[0] = 0;
	sherpa_AcceptWaveformOffline(s, RATE, samples, n);
	sherpa_DecodeOfflineStream(recognizer, s);
	if ((r = sherpa_GetOfflineStreamResult(s)) != NULL) {
		const char *t = r->text + strspn(r->text, " \t\n");

		if (cut && r->timestamps && r->tokens_arr) {
			bool in = false;
			size_t l = 0;

			for (int i = 0; i < r->count; i++) {
				const char *k = r->tokens_arr[i], *before = i ? r->tokens_arr[i - 1] : "", *next = i + 1 < r->count ? r->tokens_arr[i + 1] : " ";
				bool begins = begins_word(k);

				// it hears the end of some short words twice: "turnurn"
				if (!begins && begins_word(before) && strlen(k) > 1 && !strcmp(before + (*before == ' ' ? 2 : 4), k) && !isalpha((unsigned char)*next))
					continue;
				if (begins || i == 0)
					in = r->timestamps[i] * RATE >= cut;
				if (in && l < size - 1)
					l += snprintf(text + l, size - l, "%s%s", begins ? " " : "", k + (*k == ' ' ? 1 : begins ? 3 : 0));
			}
			memmove(text, text + strspn(text, " "), strlen(text + strspn(text, " ")) + 1);
		} else
			snprintf(text, size, "%s", t);
		for (char *p = text; *p; p++)
			if (*p == '\n' || *p == '\r')
				*p = ' ';
		for (size_t l = strlen(text); l > 0 && text[l - 1] == ' '; l--)
			text[l - 1] = 0;
		sherpa_DestroyOfflineRecognizerResult(r);
	}
	sherpa_DestroyOfflineStream(s);
	recognizer_used = time(NULL);
}

// --- who speaks: a voice as a row of numbers. Two rows of one person point the same way

#define PRINT 512
static const SherpaOnnxSpeakerEmbeddingExtractor *knower;
static float known[PRINT];         // under the lock, of length one
static int known_n;

static int voice_print(const float *samples, int n, float *into)
{
	const SherpaOnnxOnlineStream *s;
	const float *v;
	float sum = 0;
	int d;

	if (!knower) {
		SherpaOnnxSpeakerEmbeddingExtractorConfig c = { .model = in_models("who.onnx"), .num_threads = 1, .provider = "cpu" };

		if (access(c.model, R_OK) != 0 || !(knower = sherpa_CreateSpeakerEmbeddingExtractor(&c)))
			return 0;
	}
	if ((d = sherpa_SpeakerEmbeddingExtractorDim(knower)) > PRINT)
		return 0;
	s = sherpa_SpeakerEmbeddingExtractorCreateStream(knower);
	sherpa_OnlineStreamAcceptWaveform(s, RATE, samples, n);
	sherpa_OnlineStreamInputFinished(s);
	if ((v = sherpa_SpeakerEmbeddingExtractorComputeEmbedding(knower, s)) != NULL) {
		for (int i = 0; i < d; i++)
			sum += v[i] * v[i];
		for (int i = 0; i < d; i++)
			into[i] = sum > 0 ? v[i] / sqrtf(sum) : 0;
		sherpa_SpeakerEmbeddingExtractorDestroyEmbedding(v);
	} else
		d = 0;
	sherpa_DestroyOnlineStream(s);
	return d;
}

// how much a voice is the known one, 2 when none is known
static float alike(const float *samples, int n)
{
	float v[PRINT], a = 0;
	int k, d;

	pthread_mutex_lock(&lock);
	k = known_n;
	pthread_mutex_unlock(&lock);
	if (k == 0 || (d = voice_print(samples, n, v)) == 0)
		return 2;
	pthread_mutex_lock(&lock);
	for (int i = 0; i < d && d == known_n; i++)
		a += v[i] * known[i];
	pthread_mutex_unlock(&lock);
	return a;
}

static double now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

// what is said is decoded once in a while as it comes, beside the microphone, so that it can be shown
static struct {
	pthread_mutex_t lock;
	pthread_cond_t cond;
	float *samples;
	int n;
	bool last, busy, stale;
	char aside;                    // no question, but whose voice said the name: 'n', or a voice to learn: 'l', or words beside its own: 'o'
	long from;
	int cut;                       // the name ends there
} job = { .lock = PTHREAD_MUTEX_INITIALIZER, .cond = PTHREAD_COND_INITIALIZER };

static void *decoding(void *unused)
{
	float *mine = malloc(LONGEST * sizeof(float));
	char text[8192];

	(void)unused;
	for (;;) {
		int n;
		bool final;
		int cut;
		char aside;
		long from;

		pthread_mutex_lock(&job.lock);
		while (job.n == 0) {
			struct timespec t;

			clock_gettime(CLOCK_REALTIME, &t);
			t.tv_sec += 20;
			if (pthread_cond_timedwait(&job.cond, &job.lock, &t) == ETIMEDOUT && recognizer && time(NULL) - recognizer_used > IDLE) {
				sherpa_DestroyOfflineRecognizer(recognizer);
				recognizer = NULL;
				malloc_trim(0);
			}
		}
		n = job.n;
		final = job.last;
		aside = job.aside;
		from = job.from;
		cut = job.cut;
		memcpy(mine, job.samples, n * sizeof(float));
		job.n = 0;
		job.busy = true;
		job.stale = false;
		if ((!aside || aside == 'o') && !open_recognizer()) {
			tell("failed The speech model could not be opened.");
			job.busy = false;
			pthread_mutex_unlock(&job.lock);
			continue;
		}
		pthread_mutex_unlock(&job.lock);
		if (!aside || aside == 'o') {
			// quiet speech is understood better when it is as loud as other
			float top = 0.01f, is = !aside && final ? alike(mine, n) : 2;

			if (is < 1.5f)
				tell("by %.3f", is);

			for (int i = 0; i < n; i++)
				top = fabsf(mine[i]) > top ? fabsf(mine[i]) : top;
			for (int i = 0; i < n; i++)
				mine[i] *= 0.8f / top;
			words(mine, n, cut, text, sizeof(text));
		} else if (aside == 'n')
			tell("named %ld %.3f", from, alike(mine, n));
		else {
			float v[PRINT];
			int d = voice_print(mine, n, v);
			char *line = NULL;
			size_t size;
			FILE *f = open_memstream(&line, &size);

			for (int i = 0; i < d; i++)
				fprintf(f, "%s%.5f", i ? "," : "", v[i]);
			fclose(f);
			tell("learned %s", d ? line : "-");
			free(line);
		}
		pthread_mutex_lock(&job.lock);
		if (!aside && !job.stale && (final || !job.last)) {
			// a sound that is no word gives a dot or nothing
			if (strspn(text, " .,!?") == strlen(text)) {
				if (final)
					tell("nothing");
			} else
				tell("%s %s", final ? "heard" : "hearing", text);
		}
		if (aside == 'o' && !job.stale && strspn(text, " .,!?") != strlen(text))
			tell("over %ld %d %s", from, n, text);
		job.busy = false;
		pthread_cond_broadcast(&job.cond);
		pthread_mutex_unlock(&job.lock);
	}
	return NULL;
}

static void decode(const float *samples, int n, int cut, bool final)
{
	pthread_mutex_lock(&job.lock);
	if (final || (!job.busy && job.n == 0)) {
		if (!job.samples)
			job.samples = malloc(LONGEST * sizeof(float));
		memcpy(job.samples, samples, n * sizeof(float));
		job.n = n;
		job.cut = cut;
		job.last = final;
		job.aside = 0;
		pthread_cond_broadcast(&job.cond);
	}
	pthread_mutex_unlock(&job.lock);
}

// --- the microphone, in steps. All times are counted in samples, so a file goes through as fast as it can

static struct {
	float kept[KEPT];              // a ring
	long at;                       // samples ever heard
	bool listening;
	bool over_it, beside;          // whether to listen beside its own voice, and whether it does
	long asked;                    // when that was last decoded
	float part[160];               // for the ear
	int parts, over;
	long named;                    // when the name was heard last
	volatile bool learning;
	float floor, sum;              // the quietest quarter second of late
	int quarters, summed;
	float *said;
	int n, shown, cut;             // what is before the cut is the name
	long first, silent;            // when the first word came, since when nobody speaks
	float level;
} mic;

// what is said goes through a filter that knows voices, to the detector of speech and into what is taken down. A little of the
// unfiltered sound is mixed in again, words are understood better so. The filter is LATE samples behind
#define LATE 640
static float raw[RATE];
static long raw_in, raw_out;

static void clean(const float *s, int n)
{
	const SherpaOnnxDenoisedAudio *a = NULL;

	if (!s)
		raw_in = raw_out = 0;
	for (int i = 0; i < n; i++)
		raw[raw_in++ % RATE] = s[i];
	if (cleaner)
		a = s ? sherpa_OnlineSpeechDenoiserRun(cleaner, s, n, RATE) : sherpa_OnlineSpeechDenoiserFlush(cleaner);
	if (s && (a || !cleaner)) {
		const float *from = a ? a->samples : s;
		int m = a ? a->n : n;
		float *to = mic.said + mic.n, sum = 0;

		if (mic.n + m > LONGEST)
			m = LONGEST - mic.n;
		for (int i = 0; i < m; i++) {
			float v = a && raw_out >= LATE ? from[i] * 0.88f + raw[(raw_out - LATE) % RATE] * 0.12f : from[i];

			raw_out++;
			v *= 3;

			sum += v * v;
			to[i] = v > 1 ? 1 : v < -1 ? -1 : v;
		}
		if (m > 0) {
			sum = sqrtf(sum / m) * 3;
			mic.level = mic.level * 0.6f + (sum > 1 ? 1 : sum) * 0.4f;
			mic.n += m;
			sherpa_VoiceActivityDetectorAcceptWaveform(detector, to, m);
		}
	}
	if (a)
		sherpa_DestroyDenoisedAudio(a);
}

// the name itself is not counted, nor the moment the detector holds on after it
static bool speaks(void)
{
	return sherpa_VoiceActivityDetectorDetected(detector) && (!mic.cut || mic.n > mic.cut + RATE * 4 / 10);
}

static void listen_from(long from, long cut)
{
	pthread_mutex_lock(&lock);
	warm = true;
	pthread_cond_broadcast(&changed);
	pthread_mutex_unlock(&lock);
	long oldest = mic.at > KEPT ? mic.at - KEPT : 0, lead;

	if (from < oldest)
		from = oldest;
	lead = from - RATE < oldest ? oldest : from - RATE;
	if (!mic.said)
		mic.said = malloc(LONGEST * sizeof(float));
	mic.n = mic.shown = 0;
	mic.cut = cut > from ? cut - from : 0;
	mic.first = mic.silent = 0;
	pthread_mutex_lock(&job.lock);
	job.n = 0;
	job.last = false;
	job.stale = true;
	pthread_mutex_unlock(&job.lock);
	sherpa_VoiceActivityDetectorReset(detector);
	sherpa_VoiceActivityDetectorClear(detector);
	mic.listening = true;
	// it hears a moment of what is around first, that is noise
	clean(NULL, 0);
	for (float s[STEP]; lead < mic.at; ) {
		int n = 0;

		while (n < STEP && lead < mic.at && !(n && lead == from))
			s[n++] = mic.kept[lead++ % KEPT];
		if (lead <= from) {
			clean(s, n);
			mic.n = 0;
			sherpa_VoiceActivityDetectorReset(detector);
		} else {
			clean(s, n);
			// what was said in one breath counts as begun
			if (speaks() && !mic.first)
				mic.first = mic.at;
		}
	}
	tell("listening");
}

// what was said, without the silence before it, which the recognizer takes badly
static void understand(bool final)
{
	int from = mic.cut ? 0 : mic.n - (int)(mic.at - mic.first) - RATE / 2;

	from = from < 0 || !mic.first ? 0 : from;
	decode(mic.said + from, mic.n - from, mic.cut, final);
}

static bool patient;               // a file waits for every look, a microphone does not

// how the name was said goes to the model that knows voices, beside the microphone
static void look(char kind, long began)
{
	long from = mic.at > NAMED ? mic.at - NAMED : 0;

	pthread_mutex_lock(&job.lock);
	if (job.n == 0) {
		if (!job.samples)
			job.samples = malloc(LONGEST * sizeof(float));
		for (long i = from; i < mic.at; i++)
			job.samples[i - from] = mic.kept[i % KEPT];
		job.n = mic.at - from;
		job.last = false;
		job.aside = kind;
		job.from = began;
		pthread_cond_broadcast(&job.cond);
	}
	while (patient && (job.n || job.busy))
		pthread_cond_wait(&job.cond, &job.lock);
	pthread_mutex_unlock(&job.lock);
}

// true when the name was just said
static bool name_in(const float *s)
{
	bool yes = false;

	for (int i = 0; i < STEP; i++) {
		mic.part[mic.parts++] = s[i];
		if (mic.parts < 160)
			continue;
		mic.parts = 0;
		mic.over = ear_step(mic.part) > SURE ? mic.over + 1 : 0;
		if (mic.over == 2 && (!mic.named || mic.at - mic.named > RATE)) {
			mic.named = mic.at;
			yes = true;
		}
	}
	return yes;
}

// a microphone turned up so far that a quiet room roars drowns every word. The service turns it down
static void judge_level(const float *s)
{
	for (int i = 0; i < STEP; i++)
		mic.sum += s[i] * s[i];
	if ((mic.summed += STEP) < RATE / 4)
		return;
	float now = sqrtf(mic.sum / mic.summed);

	mic.sum = mic.summed = 0;
	mic.floor = mic.quarters++ == 0 || now < mic.floor ? now : mic.floor;
	if (mic.quarters < 12)
		return;
	mic.quarters = 0;
	if (mic.floor > 0.035f)
		tell("loud %.3f", mic.floor);
}

// Its own voice comes out of the loudspeaker into the microphone, so there is no silence to wait for. What was heard of late is
// decoded again and again, and the service, which knows what is being said, finds what somebody else says
static void overhear(const float *s)
{
	if (!mic.beside) {
		if (!mic.said)
			mic.said = malloc(LONGEST * sizeof(float));
		mic.n = mic.cut = 0;
		clean(NULL, 0);
		sherpa_VoiceActivityDetectorReset(detector);
		sherpa_VoiceActivityDetectorClear(detector);
		mic.beside = true;
		mic.asked = mic.at;
	}
	clean(s, STEP);
	sherpa_VoiceActivityDetectorClear(detector);
	if (mic.n > RATE * 4) {
		mic.n -= RATE;
		memmove(mic.said, mic.said + RATE, mic.n * sizeof(float));
	}
	if (mic.at - mic.asked < RATE / 2 || mic.n < RATE * 8 / 10 || !speaks())
		return;
	pthread_mutex_lock(&job.lock);
	if (job.n == 0 && !job.busy) {
		mic.asked = mic.at;
		if (!job.samples)
			job.samples = malloc(LONGEST * sizeof(float));
		memcpy(job.samples, mic.said, mic.n * sizeof(float));
		job.n = mic.n;
		job.cut = 0;
		job.last = false;
		job.aside = 'o';
		job.from = mic.at - mic.n;
		pthread_cond_broadcast(&job.cond);
	}
	while (patient && (job.n || job.busy))
		pthread_cond_wait(&job.cond, &job.lock);
	pthread_mutex_unlock(&job.lock);
}

static void step(const float *s)
{
	bool named = name_in(s);

	judge_level(s);
	for (int i = 0; i < STEP; i++)
		mic.kept[(mic.at + i) % KEPT] = s[i];
	mic.at += STEP;
	if (mic.over_it && !mic.listening && !mic.learning)
		overhear(s);
	else
		mic.beside = false;

	if (mic.listening) {
		clean(s, STEP);
		tell("level %.2f", mic.level);
		if (speaks()) {
			if (!mic.first)
				mic.first = mic.at;
			mic.silent = 0;
		} else if (!mic.silent)
			mic.silent = mic.at;
		if (mic.first && (mic.at - mic.silent > PAUSE) && mic.silent) {
			mic.listening = false;
			understand(true);
		} else if (mic.n + STEP * 4 > LONGEST) {
			mic.listening = false;
			understand(true);
		} else if (!mic.first && mic.n > WAITING) {
			mic.listening = false;
			tell("nothing");
		} else if (mic.first && mic.n - mic.shown > RATE / 2) {
			mic.shown = mic.n;
			understand(false);
		}
	} else if (named && mic.learning)
		look('l', mic.at);
	else if (named && known_n)
		look('n', mic.at - SAID);   // the service is told how much like the known voice it was, and decides
	else if (named) {
		tell("wake");
		listen_from(mic.at - NAMED, mic.at - SAID);
	}
}

// the default microphone may be the one of argonix-mic, which is cleaned already and has lost what two microphones tell
static void which(char name[256])
{
	char path[4200];
	FILE *f;

	name[0] = 0;
	snprintf(path, sizeof(path), "'%s/argonix-mic' which 2> /dev/null", beside);
	if (strchr(beside, '\'') || !(f = popen(path, "re")))
		return;
	if (!fgets(name, 256, f))
		name[0] = 0;
	name[strcspn(name, "\n")] = 0;
	pclose(f);
}

static pa_simple *sound(bool in, int rate, const char *from, int *error)
{
	pa_sample_spec spec = { .format = PA_SAMPLE_FLOAT32LE, .rate = rate, .channels = in ? 2 : 1 };
	pa_buffer_attr a = { .maxlength = -1, .tlength = rate / 5 * 4, .prebuf = -1, .minreq = -1, .fragsize = STEP * 2 * sizeof(float) };

	return pa_simple_new(NULL, "Argonix", in ? PA_STREAM_RECORD : PA_STREAM_PLAYBACK, from && *from ? from : NULL, in ? "Listening" : "Speaking", &spec, NULL, &a, error);
}

// both microphones, sample by sample, into one
static void one_of(const float *both, float *s)
{
	float left[HOP], right[HOP];

	for (int i = 0; i < STEP; i += HOP) {
		for (int j = 0; j < HOP; j++)
			left[j] = both[(i + j) * 2], right[j] = both[(i + j) * 2 + 1];
		beam_step(left, right, s + i, NULL);
	}
}

static void *hearing(void *unused)
{
	pa_simple *in = NULL;
	float both[STEP * 2], s[STEP];
	char device[256] = "";
	time_t looked = 0;
	int e, failed = 0;

	(void)unused;
	for (;;) {
		bool wake, begin, cancel;
		long from;

		pthread_mutex_lock(&lock);
		while (!want_wake && !want_listen && !mic.listening && !mic.learning) {
			if (in) {
				pa_simple_free(in);
				in = NULL;
			}
			want_cancel = false;
			pthread_cond_wait(&changed, &lock);
		}
		wake = want_wake || mic.learning;
		begin = want_listen;
		from = want_from;
		want_from = -1;
		cancel = want_cancel;
		want_listen = want_cancel = false;
		mic.over_it = want_over && want_wake && aloud;
		pthread_mutex_unlock(&lock);

		if (!in) {
			which(device);
			looked = time(NULL);
			if (!(in = sound(true, RATE, device, &e))) {
				// without a microphone it is tried again now and then, one may be plugged in
				if (begin || !failed++)
					tell("failed The microphone could not be opened: %s.", pa_strerror(e));
				if (begin)
					tell("nothing");
				mic.listening = false;
				sleep(wake ? 10 : 0);
				continue;
			}
			failed = 0;
		}
		if (cancel) {
			mic.listening = false;
			pthread_mutex_lock(&job.lock);
			job.n = 0;
			job.stale = true;
			pthread_mutex_unlock(&job.lock);
		}
		if (pa_simple_read(in, both, sizeof(both), &e) < 0) {
			if (mic.listening)
				tell("nothing");
			mic.listening = false;
			pa_simple_free(in);
			in = NULL;
			sleep(1);
			continue;
		}
		// somebody may have put on a headset
		if (!mic.listening && time(NULL) - looked > 60) {
			char now[256];

			which(now);
			looked = time(NULL);
			if (now[0] && strcmp(now, device)) {
				pa_simple_free(in);
				in = NULL;
			}
		}
		one_of(both, s);
		if (from >= 0 && !mic.listening) {
			tell("wake");
			listen_from(from + SAID - NAMED, from);
		}
		if (begin) {
			if (mic.at == 0)
				mic.at = STEP;
			listen_from(mic.at, 0);
		}
		step(s);
	}
	return NULL;
}

// --- speaking

static const SherpaOnnxOfflineTts *speaker;

static bool open_speaker(void)
{
	SherpaOnnxOfflineTtsConfig c = { 0 };
	char *model = in_models("speak/model.onnx"), *voices = in_models("speak/voices.bin"), *tokens = in_models("speak/tokens.txt");

	if (speaker)
		return true;
	c.model.num_threads = threads();
	c.model.provider = "cpu";
	c.max_num_sentences = 1;
	c.silence_scale = 0.2f;
	if (access(voices, F_OK) != 0) {
		c.model.vits.model = model;
		c.model.vits.tokens = tokens;
		c.model.vits.noise_scale = 0.667f;
		c.model.vits.noise_scale_w = 0.8f;
		c.model.vits.length_scale = 1;
	} else {
		c.model.kitten.model = model;
		c.model.kitten.voices = voices;
		c.model.kitten.tokens = tokens;
		c.model.kitten.length_scale = 1;
	}
	return (speaker = sherpa_CreateOfflineTts(&c)) != NULL;
}

// the sounds of some words from espeak-ng, a program of its own because of its licence, as code points
static int sounds(const char *text, int length, int32_t *into, int room)
{
	extern char **environ;
	char *argv[] = { "espeak-ng", "-q", "--ipa", "-v", "en-us", "--stdin", NULL };
	posix_spawn_file_actions_t f;
	int in[2], out[2], n = 0;
	unsigned char c;
	bool skip = false;
	FILE *back;
	pid_t pid;

	if (pipe2(in, O_CLOEXEC) < 0)
		return 0;
	if (pipe2(out, O_CLOEXEC) < 0) {
		close(in[0]);
		close(in[1]);
		return 0;
	}
	posix_spawn_file_actions_init(&f);
	posix_spawn_file_actions_adddup2(&f, in[0], 0);
	posix_spawn_file_actions_adddup2(&f, out[1], 1);
	if (posix_spawnp(&pid, argv[0], &f, NULL, argv, environ) != 0)
		pid = -1;
	posix_spawn_file_actions_destroy(&f);
	close(in[0]);
	close(out[1]);
	// a clause is shorter than what a pipe holds
	if (pid > 0)
		dprintf(in[1], "%.*s\n", length, text);   // without the line's end it leaves the last letter out
	close(in[1]);
	back = fdopen(out[0], "r");
	while (pid > 0 && back && fread(&c, 1, 1, back) == 1) {
		int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
		int32_t v = more == 3 ? c & 7 : more == 2 ? c & 15 : more == 1 ? c & 31 : c;

		while (more-- > 0 && fread(&c, 1, 1, back) == 1)
			v = v << 6 | (c & 63);
		// (en) marks another language
		if (v == '(' || v == ')')
			skip = v == '(';
		else if (!skip && n < room && !((v == ' ' || v == '\n') && (n == 0 || into[n - 1] == ' ')))
			into[n++] = v == '\n' ? ' ' : v;
	}
	if (back)
		fclose(back);
	if (pid > 0)
		waitpid(pid, NULL, 0);
	while (n > 0 && into[n - 1] == ' ')
		n--;
	return n;
}

#define SOUNDS 16384
#define SENTENCES 256

// clause by clause, espeak-ng leaves the marks between them out, which give speech its melody
static int pronounce(const char *text, int32_t *into, int32_t *lengths)
{
	int n = 0, from = 0, count = 0;

	for (const char *p = text; *p && count < SENTENCES; ) {
		const char *e = p;
		char mark;
		int m;

		while (*e && !(strchr(".,;:!?", *e) && (!e[1] || strchr(" \"')", e[1]))) && e - p < 2000)
			e++;
		mark = *e && strchr(".,;:!?", *e) ? *e : 0;
		if (e > p && SOUNDS - n > 8 && (m = sounds(p, e - p, into + n, SOUNDS - n - 8)) > 0) {
			n += m;
			into[n++] = mark ? mark : *e ? ' ' : '.';
			if (mark && !strchr(".!?", mark))
				into[n++] = ' ';
		}
		if (n > from && (!*e || !e[1] || (mark && strchr(".!?", mark)))) {
			lengths[count++] = n - from;
			from = n;
		}
		p = mark ? e + 1 : e;
		p += strspn(p, " \"')");
		if (!*p && n > from && count < SENTENCES) {
			lengths[count++] = n - from;
			from = n;
		}
	}
	return count;
}

// with the lock held
static void give(const float *samples, int n, bool end)
{
	struct sound *one = malloc(sizeof(*one) + n * sizeof(float));

	one->next = NULL;
	one->n = n;
	one->end = end;
	if (n)
		memcpy(one->samples, samples, n * sizeof(float));
	*newest = one;
	newest = &one->next;
	ahead += n;
	pthread_cond_broadcast(&changed);
}

// with the lock held
static void drop_sounds(void)
{
	for (struct sound *one = made, *next; one; one = next) {
		next = one->next;
		free(one);
	}
	made = NULL;
	newest = &made;
	ahead = 0;
}

static int32_t piece(const float *samples, int32_t n, float progress, void *began)
{
	bool on;

	(void)progress;
	pthread_mutex_lock(&lock);
	// a minute is enough to be ahead
	while (ahead > 60L * rate && hush == *(int *)began)
		pthread_cond_wait(&changed, &lock);
	if ((on = hush == *(int *)began))
		give(samples, n, false);
	pthread_mutex_unlock(&lock);
	return on;
}

static const SherpaOnnxGeneratedAudio *speak(const char *text, int *began)
{
	SherpaOnnxGenerationConfig g = { 0 };

	g.silence_scale = 0.2f;
	pthread_mutex_lock(&lock);
	g.speed = speed;
	g.sid = voice < sherpa_OfflineTtsNumSpeakers(speaker) ? voice : 0;
	pthread_mutex_unlock(&lock);
	static int32_t points[SOUNDS], lengths[SENTENCES];

	if ((g.phoneme_codepoints_num_sentences = pronounce(text, points, lengths)) == 0)
		return NULL;
	g.phoneme_codepoints = points;
	g.phoneme_codepoints_lens = lengths;
	return sherpa_OfflineTtsGenerateWithConfig(speaker, "", &g, began ? piece : NULL, began);
}

static bool hushed(int began)
{
	bool yes;

	pthread_mutex_lock(&lock);
	yes = hush != began;
	pthread_mutex_unlock(&lock);
	return yes;
}

// where the first part of a long sentence ends. It is made by itself so that it is heard early, the rest is made meanwhile
static char *early_end(char *text)
{
	for (char *p = text; *p; p++)
		if (strchr(",;:", *p) && p[1] == ' ' && p - text >= 12 && strlen(p) > 12)
			return p + 1;
	return NULL;
}

// --- guests: voices that are programs of their own, such as one that needs a graphics card. It gets "say TEXT" and "quiet" as lines.
// It gives its rate once it is ready, then for every text pieces of sound, each after the number of its samples, and 0 after the
// last, or -1 when it could not. All numbers are 32 bits, as the computer has them. It stays until its input ends

static struct {
	pid_t pid;
	int in, out, rate;             // no rate before it is ready
	char is[sizeof(guest)];
	time_t failed;
} other = { .in = -1, .out = -1 };

static void other_end(void)
{
	if (other.pid <= 0)
		return;
	close(other.in);
	close(other.out);
	kill(other.pid, SIGTERM);
	for (int i = 0; waitpid(other.pid, NULL, WNOHANG) == 0; i++) {
		if (i == 20)
			kill(other.pid, SIGKILL);
		usleep(50000);
	}
	other.pid = 0;
	other.rate = 0;
	other.is[0] = 0;
}

static bool other_read(void *into, size_t n, int wait)
{
	struct pollfd p = { .fd = other.out, .events = POLLIN };

	for (ssize_t got; n > 0; into = (char *)into + got, n -= got)
		if (poll(&p, 1, wait) <= 0 || (got = read(other.out, into, n)) <= 0)
			return false;
	return true;
}

// starts the program that is wanted, or ends the one that is not any more
static void other_begin(void)
{
	extern char **environ;
	char want[sizeof(guest)], *argv[] = { want, NULL };
	posix_spawn_file_actions_t f;
	int in[2], out[2];

	pthread_mutex_lock(&lock);
	strcpy(want, guest);
	pthread_mutex_unlock(&lock);
	if (!strcmp(want, other.is))
		return;
	other_end();
	if (!want[0] || time(NULL) - other.failed < 60 || pipe2(in, O_CLOEXEC) < 0)
		return;
	if (pipe2(out, O_CLOEXEC) < 0) {
		close(in[0]);
		close(in[1]);
		return;
	}
	posix_spawn_file_actions_init(&f);
	posix_spawn_file_actions_adddup2(&f, in[0], 0);
	posix_spawn_file_actions_adddup2(&f, out[1], 1);
	if (posix_spawn(&other.pid, want, &f, NULL, argv, environ) != 0)
		other.pid = 0;
	posix_spawn_file_actions_destroy(&f);
	close(in[0]);
	close(out[1]);
	other.in = in[1];
	other.out = out[0];
	if (other.pid) {
		strcpy(other.is, want);
	} else {
		close(other.in);
		close(other.out);
		other.failed = time(NULL);
	}
}

static bool other_ready(int wait)
{
	if (other.pid > 0 && !other.rate) {
		struct pollfd p = { .fd = other.out, .events = POLLIN };

		if (poll(&p, 1, wait) > 0 && (!other_read(&other.rate, sizeof(int), 1000) || other.rate < 8000 || other.rate > 48000)) {
			fprintf(stderr, "argonix-voice: %s ended or is no voice\n", other.is);
			other_end();
			other.failed = time(NULL);
		}
	}
	return other.pid > 0 && other.rate;
}

static bool hushed(int began);

// false when nothing of it was heard, its own voice says it then
static bool other_say(const char *text, int *began, void (*to)(const float *, int, void *), void *with)
{
	bool heard = false, told = false;
	int n;

	if (!other_ready(300))
		return false;
	pthread_mutex_lock(&lock);
	rate = other.rate;
	pthread_mutex_unlock(&lock);
	if (dprintf(other.in, "say %s\n", text) < 0)
		n = -2;
	else while (other_read(&n, sizeof(n), 15000) && n > 0) {
		float *s = n <= other.rate * 60 ? malloc(n * sizeof(float)) : NULL;

		if (!s || !other_read(s, n * sizeof(float), 15000)) {
			free(s);
			n = -2;
			break;
		}
		if (began && !told && hushed(*began))
			told = dprintf(other.in, "quiet\n") > 0;
		if (!told)
			to(s, n, with);
		heard = true;
		free(s);
	}
	if (n == 0)
		return true;
	if (n != -1) {
		fprintf(stderr, "argonix-voice: %s does not answer\n", other.is);
		other_end();
		other.failed = time(NULL);
	}
	return heard;
}

static void heard_piece(const float *s, int n, void *began)
{
	piece(s, n, 0, began);
}

static void *speaking(void *unused)
{
	time_t used = 0;

	(void)unused;
	for (;;) {
		const SherpaOnnxGeneratedAudio *a = NULL;
		struct line *l;
		bool soon;
		int began;

		pthread_mutex_lock(&lock);
		while (!lines) {
			struct timespec t;

			if (strcmp(guest, other.is) && time(NULL) - other.failed >= 60) {
				pthread_mutex_unlock(&lock);
				other_begin();
				pthread_mutex_lock(&lock);
				if (lines)
					break;
			}

			if (warm) {
				warm = false;
				used = time(NULL);
				pthread_mutex_unlock(&lock);
				if (!other.pid)
					open_speaker();
				pthread_mutex_lock(&lock);
				continue;
			}
			clock_gettime(CLOCK_REALTIME, &t);
			t.tv_sec += 20;
			if (pthread_cond_timedwait(&changed, &lock, &t) == ETIMEDOUT && speaker && time(NULL) - used > IDLE) {
				sherpa_DestroyOfflineTts(speaker);
				speaker = NULL;
				malloc_trim(0);
			}
		}
		l = lines;
		if (!(lines = l->next))
			last = &lines;
		making = true;
		soon = !made;
		began = hush;
		pthread_mutex_unlock(&lock);
		other_begin();
		if (other_say(l->text, &began, heard_piece, &began))
			;
		else if (!open_speaker())
			tell("failed The voice could not be opened.");
		else {
			pthread_mutex_lock(&lock);
			rate = sherpa_OfflineTtsSampleRate(speaker);
			pthread_mutex_unlock(&lock);
			char *text = l->text, *end = soon ? early_end(text) : NULL;

			if (end) {
				*end = 0;
				if ((a = speak(text, &began)) != NULL)
					sherpa_DestroyOfflineTtsGeneratedAudio(a);
				text = end + 1;
			}
			if (!hushed(began) && (a = speak(text, &began)) != NULL)
				sherpa_DestroyOfflineTtsGeneratedAudio(a);
		}
		free(l);
		used = time(NULL);
		pthread_mutex_lock(&lock);
		making = false;
		if (hush == began)
			give(NULL, 0, true);
		pthread_mutex_unlock(&lock);
	}
	return NULL;
}

// "spoken" comes for every "say" that was heard to its end, and once when it had to be quiet
static void *playing(void *unused)
{
	pa_simple *out = NULL;
	int began = 0, e;

	(void)unused;
	for (;;) {
		struct sound *one;
		bool more;

		pthread_mutex_lock(&lock);
		while (!made && !(out && hush != began))
			pthread_cond_wait(&changed, &lock);
		if (out && hush != began) {
			pthread_mutex_unlock(&lock);
			pa_simple_flush(out, NULL);
			pa_simple_free(out);
			out = NULL;
			aloud = false;
			tell("spoken");
			continue;
		}
		began = hush;
		one = made;
		if (!(made = one->next))
			newest = &made;
		ahead -= one->n;
		more = made || lines || making;
		pthread_cond_broadcast(&changed);
		pthread_mutex_unlock(&lock);
		if (one->n && !out) {
			if ((out = sound(false, rate, NULL, &e))) {
				aloud = true;
				tell("speaking");
			}
			else
				tell("failed No sound: %s.", pa_strerror(e));
		}
		// in short ones, it has to fall silent at once when asked to
		for (int i = 0; out && i < one->n && !hushed(began); i += 1200)
			if (pa_simple_write(out, one->samples + i, (one->n - i < 1200 ? one->n - i : 1200) * sizeof(float), NULL) < 0)
				break;
		if (one->end && !hushed(began)) {
			if (out && !more) {
				pa_simple_drain(out, NULL);
				pa_simple_free(out);
				out = NULL;
				aloud = false;
			}
			tell("spoken");
		}
		free(one);
	}
	return NULL;
}

// --- files instead of a microphone and a loudspeaker, for the tests

struct file {
	float *samples;
	int n;
};

static void into_file(const float *s, int n, void *with)
{
	struct file *f = with;

	f->samples = realloc(f->samples, (f->n + n) * sizeof(float));
	memcpy(f->samples + f->n, s, n * sizeof(float));
	f->n += n;
}

static int say_into(const char *text, const char *path)
{
	double t = now();
	const SherpaOnnxGeneratedAudio *a;

	if (guest[0]) {
		struct file f = { 0 };

		other_begin();
		if (other_ready(60000) && other_say(text, NULL, into_file, &f)) {
			fprintf(stderr, "%.2f s of speech\n", (double)f.n / other.rate);
			return !sherpa_WriteWave(f.samples, f.n, other.rate, path);
		}
		fprintf(stderr, "its own voice says it\n");
	}

	if (!open_speaker())
		return 1;
	fprintf(stderr, "opened in %.2f s, ", now() - t);
	t = now();
	if (!(a = speak(text, NULL)))
		return 1;
	t = now() - t;
	fprintf(stderr, "%.2f s of speech in %.2f s\n", (double)a->n / a->sample_rate, t);
	return !sherpa_WriteWave(a->samples, a->n, a->sample_rate, path);
}

// 16 bits, 16 kHz, one or two microphones
static int hear_from(const char *path, bool at_once, bool over)
{
	FILE *f = fopen(path, "rb");
	unsigned char head[44];
	double t = now();
	float both[STEP * 2], s[STEP];
	long n = 0;
	int ch, got = 1;

	if (!f || fread(head, 44, 1, f) != 1 || memcmp(head, "RIFF", 4) || (ch = head[22]) < 1 || ch > 2 || (head[24] | head[25] << 8) != RATE || head[34] != 16 || !open_recognizer())
		return 1;
	fprintf(stderr, "opened in %.2f s\n", now() - t);
	t = now();
	patient = true;
	mic.over_it = over;
	if (at_once)
		listen_from(0, 0);
	for (int quiet = 0; quiet < RATE * 2; n += STEP) {
		short v[STEP * 2] = { 0 };

		if (got > 0)
			got = fread(v, 2 * ch, STEP, f);
		if (got <= 0)
			quiet += STEP;
		for (int j = 0; j < STEP; j++)
			both[j * 2] = v[j * ch] / 32768.f, both[j * 2 + 1] = v[j * ch + ch - 1] / 32768.f;
		one_of(both, s);
		step(s);
		if (mic.listening)
			// live text would come as fast as the file does
			mic.shown = mic.n;
	}
	fclose(f);
	pthread_mutex_lock(&job.lock);
	while (job.n || job.busy)
		pthread_cond_wait(&job.cond, &job.lock);
	pthread_mutex_unlock(&job.lock);
	fprintf(stderr, "%.1f s of sound in %.2f s\n", (double)n / RATE, now() - t);
	return 0;
}

int main(int argc, char **argv)
{
	char ear_file[4200];
	pthread_t t;
	char *text = NULL;
	size_t size = 0;
	ssize_t n;

	if (argc < 2) {
		fprintf(stderr, "usage: argonix-voice MODELS [say TEXT OUT.wav [VOICE] | hear IN.wav [now | over]]\n");
		return 2;
	}
	models = argv[1];
	signal(SIGPIPE, SIG_IGN);      // a guest may end while it is told something
	if (readlink("/proc/self/exe", beside, sizeof(beside) - 1) > 0)
		*strrchr(beside, '/') = 0;
	snprintf(ear_file, sizeof(ear_file), "%s/argonix-name.bin", beside);
	if (!ear_open(ear_file))
		fprintf(stderr, "argonix-voice: no %s\n", ear_file);
	if (!open_sherpa(models)) {
		printf("failed The voice files are not complete.\n");
		return 1;
	}
	if (argc >= 5 && !strcmp(argv[2], "say")) {
		if (argc > 5 && argv[5][0] == '/')
			snprintf(guest, sizeof(guest), "%s", argv[5]);
		else
			voice = argc > 5 ? atoi(argv[5]) : 0;
		return say_into(argv[3], argv[4]);
	}
	// the desktop comes first
	setpriority(PRIO_PROCESS, 0, 2);
	pthread_create(&t, NULL, decoding, NULL);
	if (argc >= 4 && !strcmp(argv[2], "hear"))
		return hear_from(argv[3], argc > 4 && !strcmp(argv[4], "now"), argc > 4 && !strcmp(argv[4], "over"));
	if (!open_recognizer()) {
		tell("failed The speech model could not be opened.");
		return 1;
	}
	pthread_create(&t, NULL, hearing, NULL);
	pthread_create(&t, NULL, speaking, NULL);
	pthread_create(&t, NULL, playing, NULL);
	tell("ready");
	while ((n = getline(&text, &size, stdin)) > 0) {
		if (text[n - 1] == '\n')
			text[n - 1] = 0;
		pthread_mutex_lock(&lock);
		if (!strcmp(text, "wake on") || !strcmp(text, "wake off"))
			want_wake = text[6] == 'n';
		else if (!strcmp(text, "listen"))
			want_listen = true;
		else if (!strcmp(text, "over on") || !strcmp(text, "over off"))
			want_over = text[6] == 'n';
		else if (!strncmp(text, "take ", 5))
			want_from = atol(text + 5);
		else if (!strcmp(text, "learn on") || !strcmp(text, "learn off"))
			mic.learning = text[7] == 'n';
		else if (!strncmp(text, "known", 5)) {
			char *p = text + 5;

			for (known_n = 0; known_n < PRINT && *p == (known_n ? ',' : ' '); known_n++)
				known[known_n] = strtof(p + 1, &p);
		} else if (!strcmp(text, "guest") || !strncmp(text, "guest /", 7))
			snprintf(guest, sizeof(guest), "%s", text[5] ? text + 6 : "");
		else if (!strcmp(text, "cancel"))
			want_cancel = true;
		else if (!strncmp(text, "say ", 4) && text[4]) {
			struct line *l = malloc(sizeof(*l) + n);

			strcpy(l->text, text + 4);
			l->next = NULL;
			*last = l;
			last = &l->next;
		} else if (!strcmp(text, "quiet")) {
			for (struct line *l = lines, *next; l; l = next)
				next = l->next, free(l);
			lines = NULL;
			last = &lines;
			drop_sounds();
			hush++;
		} else
			sscanf(text, "voice %d %f", &voice, &speed);
		pthread_cond_broadcast(&changed);
		pthread_mutex_unlock(&lock);
	}
	_exit(0);
}
