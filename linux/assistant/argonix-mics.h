// argonix-mics.h - what argonix-voice makes of its microphones: less of the computer's own fans, and an ear for one name
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// Two microphones hear the fans differently and the person in front the same. So for every pitch both are weighed such that the
// person stays as they are and as much noise as possible goes away. The name is found by a small network that was trained on
// nothing else, with many voices in the noise of fans (tests/name says how).
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef FFT                       // at 16 kHz. argonix-mic has more
#define FFT 512
#define HOP 128
#define VOICE_LOW 8                // the bins that tell whether somebody speaks, 250 to 4000 Hz
#define VOICE_HIGH 128
#endif
#define BINS (FFT / 2 + 1)

static struct { float re, im; } turn[FFT / 2];
static float bow[FFT];

static void fft(float *re, float *im)
{
	if (turn[0].re == 0)
		for (int i = 0; i < FFT / 2; i++) {
			turn[i].re = cosf(2 * (float)M_PI * i / FFT);
			turn[i].im = -sinf(2 * (float)M_PI * i / FFT);
		}
	for (int i = 1, j = 0; i < FFT; i++) {
		int bit = FFT >> 1;

		for (; j & bit; bit >>= 1)
			j ^= bit;
		j ^= bit;
		if (i < j) {
			float t = re[i];

			re[i] = re[j], re[j] = t;
			t = im[i], im[i] = im[j], im[j] = t;
		}
	}
	for (int n = 2; n <= FFT; n <<= 1)
		for (int i = 0; i < FFT; i += n)
			for (int k = 0; k < n / 2; k++) {
				int a = i + k, b = a + n / 2, w = k * (FFT / n);
				float x = re[b] * turn[w].re - im[b] * turn[w].im, y = re[b] * turn[w].im + im[b] * turn[w].re;

				re[b] = re[a] - x, im[b] = im[a] - y;
				re[a] += x, im[a] += y;
			}
}

// --- both microphones into one

static struct {
	float in[2][FFT], out[2][FFT];
	float a[BINS], b[BINS], cr[BINS], ci[BINS];    // the noise: how loud in each, and what they have in common
	float usual;                                   // how loud a moment without a voice is
	long frames;
	float gain[BINS], voice[BINS];
} beam;

#define QUIET 0.06f                // so much of the noise stays, none at all sounds broken

static void beam_back(const float *yr, const float *yi, float *sum, float *out)
{
	float re[FFT], im[FFT];

	for (int k = 0; k < BINS; k++) {
		re[k] = yr[k], im[k] = k == 0 || k == FFT / 2 ? 0 : -yi[k];
		if (k && k < FFT / 2)
			re[FFT - k] = yr[k], im[FFT - k] = yi[k];
	}
	fft(re, im);   // of the conjugate, that is the way back
	for (int i = 0; i < FFT; i++)
		sum[i] += re[i] / FFT * bow[i] / 1.5f;
	memcpy(out, sum, HOP * sizeof(float));
	memmove(sum, sum + HOP, (FFT - HOP) * sizeof(float));
	memset(sum + FFT - HOP, 0, HOP * sizeof(float));
}

// HOP samples of both in, HOP of one out, a FFT later
// quiet, when it is asked for, is the same with the noise that is left turned down
static void beam_step(const float *left, const float *right, float *out, float *quiet)
{
	float re[FFT], im[FFT], yr[FFT], yi[FFT], pa[BINS], pb[BINS], left_over[BINS], loud = 0;

	if (bow[1] == 0)
		for (int i = 0; i < FFT; i++)
			bow[i] = 0.5f - 0.5f * cosf(2 * (float)M_PI * i / FFT);
	for (int c = 0; c < 2; c++) {
		memmove(beam.in[c], beam.in[c] + HOP, (FFT - HOP) * sizeof(float));
		memcpy(beam.in[c] + FFT - HOP, c ? right : left, HOP * sizeof(float));
	}
	// two real sounds in one go
	for (int i = 0; i < FFT; i++)
		re[i] = beam.in[0][i] * bow[i], im[i] = beam.in[1][i] * bow[i];
	fft(re, im);
	for (int k = 0; k < BINS; k++) {
		int m = (FFT - k) % FFT;
		float lr = (re[k] + re[m]) / 2, li = (im[k] - im[m]) / 2, rr = (im[k] + im[m]) / 2, ri = (re[m] - re[k]) / 2;

		yr[k] = lr, yi[k] = li;
		pa[k] = rr, pb[k] = ri;
		if (k > VOICE_LOW && k < VOICE_HIGH)
			loud += (lr * lr + li * li) / (beam.a[k] + 1e-9f) + (rr * rr + ri * ri) / (beam.b[k] + 1e-9f);
	}
	loud /= 2 * (VOICE_HIGH - VOICE_LOW - 1);
	// a voice is not learned as noise, but what stays for long is
	float pace = beam.frames < 330 ? 1.f / (beam.frames + 1) : loud < 1.6f ? 0.003f : 0.00015f;

	beam.frames++;
	for (int k = 0; k < BINS; k++) {
		float lr = yr[k], li = yi[k], rr = pa[k], ri = pb[k];

		beam.a[k] += pace * (lr * lr + li * li - beam.a[k]);
		beam.b[k] += pace * (rr * rr + ri * ri - beam.b[k]);
		beam.cr[k] += pace * (lr * rr + li * ri - beam.cr[k]);
		beam.ci[k] += pace * (li * rr - lr * ri - beam.ci[k]);
		// the inverse of [a c; c* b] on (1, 1), a little of each kept so that nothing is weighed absurdly
		float load = 0.004f * (beam.a[k] + beam.b[k]) + 1e-12f, a = beam.a[k] + load, b = beam.b[k] + load, cr = beam.cr[k], ci = beam.ci[k];
		float w1r = b - cr, w1i = -ci, w2r = a - cr, w2i = ci, sum = w1r + w2r;

		if (sum < 1e-12f)
			w1r = w2r = 0.5f, w1i = w2i = 0, sum = 1;
		left_over[k] = (a * b - cr * cr - ci * ci) / (a + b - 2 * cr + 1e-12f);
		// the weights are used conjugated
		yr[k] = (w1r * lr + w1i * li + w2r * rr + w2i * ri) / sum;
		yi[k] = (w1r * li - w1i * lr + w2r * ri - w2i * rr) / sum;
	}
	beam_back(yr, yi, beam.out[0], out);
	if (quiet) {
		float even[BINS];

		for (int k = 0; k < BINS; k++) {
			float now = (yr[k] * yr[k] + yi[k] * yi[k]) / (left_over[k] * 1.5f + 1e-12f), was, share;

			// how much of it was voice a moment ago says more than this moment alone, so that it does not tinkle
			was = 0.97f * beam.voice[k] + 0.03f * (now > 1 ? now - 1 : 0);
			share = was / (1 + was);
			beam.voice[k] = share * share * now;
			beam.gain[k] = share < QUIET ? QUIET : share;
		}
		for (int k = 0; k < BINS; k++)
			even[k] = k && k < BINS - 1 ? (beam.gain[k - 1] + 2 * beam.gain[k] + beam.gain[k + 1]) / 4 : beam.gain[k];
		for (int k = 0; k < BINS; k++)
			yr[k] *= even[k], yi[k] *= even[k];
		beam_back(yr, yi, beam.out[1], quiet);
	}
}

// --- the name

#define MELS 40
#define WIDE 64
#define LAYERS 9
static const int reach[LAYERS] = { 1, 2, 4, 8, 1, 2, 4, 8, 12 };
static struct {
	bool there;
	float first[WIDE][MELS][5], first_b[WIDE];
	struct { float deep[WIDE][5], deep_b[WIDE], flat[WIDE][WIDE], flat_b[WIDE]; } l[LAYERS];
	float last[WIDE], last_b;
} net;
static struct {
	float in[400], mel[BINS][2], floor[MELS], begin[40][MELS];
	unsigned char band[BINS];
	int n;
	long frames;
	float first[5][MELS], deep[LAYERS][64][WIDE];
} ear;

static bool ear_open(const char *path)
{
	FILE *f = fopen(path, "rb");
	float *into = &net.first[0][0][0], scale;
	size_t n = 0, want = (sizeof(net) - offsetof(__typeof__(net), first)) / sizeof(float);
	int count;

	// runs of numbers in 16 bits, each run with its scale
	while (f && fread(&count, 4, 1, f) == 1 && fread(&scale, 4, 1, f) == 1 && count > 0 && n + count <= want)
		for (short v; count > 0 && fread(&v, 2, 1, f) == 1; count--)
			into[n++] = v * scale;
	if (f)
		fclose(f);
	return net.there = n == want;
}


// 160 samples in, how much what was just said was the name out: above 2.5 the name, somebody who talks without end gets there once in two hours
static float ear_step(const float *s)
{
	static float edge[MELS + 2], hann[400];
	static unsigned hiss = 1;
	float re[FFT] = { 0 }, im[FFT] = { 0 }, m[MELS] = { 0 }, x[WIDE], y[WIDE], out;
	long t;

	if (edge[1] == 0) {
		float low = 2595 * log10f(1 + 120 / 700.f), high = 2595 * log10f(1 + 7000 / 700.f);

		for (int i = 0; i < MELS + 2; i++)
			edge[i] = 700 * (powf(10, (low + (high - low) * i / (MELS + 1)) / 2595) - 1);
		for (int i = 0; i < 400; i++)
			hann[i] = 0.5f - 0.5f * cosf(2 * (float)M_PI * i / 400);
	}
	memmove(ear.in, ear.in + 160, 240 * sizeof(float));
	// some microphones give nothing at all between words, it knows rooms only
	for (int i = 0; i < 160; i++) {
		hiss = hiss * 1664525 + 1013904223;
		ear.in[240 + i] = s[i] + (int)hiss / 2147483648.f * 3e-4f;
	}
	if ((ear.n += 160) < 400)
		return -9;
	for (int i = 0; i < 400; i++)
		re[i] = ear.in[i] * hann[i];
	fft(re, im);
	for (int k = 0; k < BINS; k++) {
		float hz = k * 16000.f / FFT, p = re[k] * re[k] + im[k] * im[k];

		for (int i = 0; i < MELS; i++) {
			float up = (hz - edge[i]) / (edge[i + 1] - edge[i]), down = (edge[i + 2] - hz) / (edge[i + 2] - edge[i + 1]), w = up < down ? up : down;

			if (w > 0)
				m[i] += w * p;
		}
	}
	t = ear.frames++;
	for (int i = 0; i < MELS; i++) {
		float l = logf(m[i] + 1e-7f), v;

		// how loud each pitch usually is, begun with the first moments
		if (t < 40)
			ear.floor[i] += (l - ear.floor[i]) / (t + 1);
		v = (l - ear.floor[i]) / 2;
		ear.first[t % 5][i] = v < -2 ? -2 : v > 4 ? 4 : v;
		if (t >= 40)
			ear.floor[i] += (l - ear.floor[i]) / 150;
	}
	for (int c = 0; c < WIDE; c++) {
		float v = net.first_b[c];

		for (int k = 0; k < 5; k++) {
			const float *row = ear.first[(t + 1 + k) % 5];

			for (int i = 0; i < MELS; i++)
				v += net.first[c][i][k] * row[i];
		}
		x[c] = v > 0 ? v : 0;
	}
	for (int l = 0; l < LAYERS; l++) {
		memcpy(ear.deep[l][t % 64], x, sizeof(x));
		for (int c = 0; c < WIDE; c++) {
			float v = net.l[l].deep_b[c];

			for (int k = 0; k < 5; k++) {
				long at = t - (4 - k) * reach[l];

				v += at >= 0 ? net.l[l].deep[c][k] * ear.deep[l][at % 64][c] : 0;
			}
			y[c] = v > 0 ? v : 0;
		}
		for (int c = 0; c < WIDE; c++) {
			float v = net.l[l].flat_b[c];

			for (int k = 0; k < WIDE; k++)
				v += net.l[l].flat[c][k] * y[k];
			x[c] += v;
		}
	}
	out = net.last_b;
	for (int c = 0; c < WIDE; c++)
		out += net.last[c] * (x[c] > 0 ? x[c] : 0);
	return t < 40 ? -9 : out;
}
