// argon_gpu.h - which GPU a program runs on when the computer has two
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef ARGON_GPU_H
#define ARGON_GPU_H

#include <stdbool.h>

#define ARGON_GPU_VARIABLES 4

typedef struct {
	char node[32];   // /dev/dri/renderD128
	char pci[16];    // 0000:00:02.0
	char driver[32]; // i915
	bool main;       // the display hangs on it, the desktop is drawn there
} argon_gpu;

typedef enum { ArgonGPUAutomatic, ArgonGPUSavePower, ArgonGPUFast } argon_gpu_choice;

// the GPUs of the computer, the main one first. Nothing is opened, a sleeping GPU stays asleep
int argon_gpus(argon_gpu *list, int max);
// the second, faster GPU, false when there is only one
bool argon_gpu_second(argon_gpu *gpu);
// the GPU to name to a demanding program, false when it gets there by itself
bool argon_gpu_for_games(argon_gpu *gpu);
// the switch of some laptops for the GPU of the built-in display: 1 the processor's and the other for games, 0 the fast one
// for everything, -1 there is none. argonix-graphics changes it. restart: that counts from the next start
int argon_gpu_switch(bool *restart);
// "active" or "suspended" as the kernel says, "" when it does not
void argon_gpu_power(const argon_gpu *gpu, char *state, int size);
// running from the wall socket, or with no battery at all
bool argon_on_mains(void);
// NAME=VALUE strings that put a program on this GPU, the number of them
int argon_gpu_environment(const argon_gpu *gpu, char out[ARGON_GPU_VARIABLES][64]);
// what the person chose for a program, by its desktop entry's name. Kept in ~/.config/argon/gpu
argon_gpu_choice argon_gpu_chosen(const char *app);
bool argon_gpu_choose(const char *app, argon_gpu_choice choice);
// whether this program goes to the second GPU now. demanding: its desktop entry asks for it, or it is a game
bool argon_gpu_wants_second(const char *app, bool demanding);

#endif
