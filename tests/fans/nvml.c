// an NVIDIA library with one card and two fans, which keeps what is set in the folder ARGON_FANS_CARD
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void at(char *p, const char *n, unsigned f) { sprintf(p, "%s/%s%u", getenv("ARGON_FANS_CARD"), n, f); }
static int get(const char *n, unsigned f) { char p[400]; int v = -1; at(p, n, f); FILE *h = fopen(p, "r"); if (h) { if (fscanf(h, "%d", &v) != 1) v = -1; fclose(h); } return v; }
static void put(const char *n, unsigned f, int v) { char p[400]; at(p, n, f); FILE *h = fopen(p, "w"); if (h) { fprintf(h, "%d\n", v); fclose(h); } }
int nvmlInit_v2(void) { return 0; }
int nvmlDeviceGetCount_v2(unsigned *n) { *n = 1; return 0; }
int nvmlDeviceGetHandleByIndex_v2(unsigned i, void **d) { *d = (void *)1; return 0; }
int nvmlDeviceGetName(void *d, char *s, unsigned n) { snprintf(s, n, "NVIDIA GeForce RTX 9999"); return 0; }
int nvmlDeviceGetUUID(void *d, char *s, unsigned n) { snprintf(s, n, "GPU-1234"); return 0; }
int nvmlDeviceGetTemperature(void *d, int w, unsigned *t) { int v = get("heat", 0); *t = v; return v < 0; }
int nvmlDeviceGetNumFans(void *d, unsigned *n) { *n = 2; return 0; }
int nvmlDeviceGetFanSpeed_v2(void *d, unsigned f, unsigned *s) { int v = get("fan", f); *s = v < 0 ? 0 : v; return 0; }
// {version, fan, speed}
int nvmlDeviceGetFanSpeedRPM(void *d, unsigned *i) { int v = get("rpm", i[1]); i[2] = v; return v < 0; }
int nvmlDeviceGetMinMaxFanSpeed(void *d, unsigned *a, unsigned *b) { *a = 30; *b = 100; return 0; }
int nvmlDeviceSetFanSpeed_v2(void *d, unsigned f, unsigned s) { put("fan", f, s); return 0; }
int nvmlDeviceSetDefaultFanSpeed_v2(void *d, unsigned f) { put("fan", f, -1); return 0; }
