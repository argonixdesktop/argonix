// ctrl-q.c - loaded into QEMU: Ctrl+Q minimizes the VM's window and gives this computer its keys back
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <SDL2/SDL.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>

int SDL_PollEvent(SDL_Event *event)
{
	static int (*next)(SDL_Event *);
	static int down;

	if (!next && !(next = (int (*)(SDL_Event *))dlsym(RTLD_NEXT, "SDL_PollEvent")))
		abort();
	while (next(event)) {
		// in front it gets every key, the Windows key and Alt+Tab too
		if (event->type == SDL_WINDOWEVENT && event->window.event == SDL_WINDOWEVENT_FOCUS_GAINED) {
			SDL_Window *window = SDL_GetWindowFromID(event->window.windowID);

			SDL_SetWindowKeyboardGrab(window, SDL_TRUE);
		}
		if (event->type == SDL_WINDOWEVENT && getenv("ARGON_VM_TRACE"))
			fprintf(stderr, "window event %d, flags %x\n", event->window.event, SDL_GetWindowFlags(SDL_GetWindowFromID(event->window.windowID)));
		if ((event->type != SDL_KEYDOWN && event->type != SDL_KEYUP) || event->key.keysym.sym != SDLK_q)
			return 1;
		if (event->type == SDL_KEYUP) {
			// the VM never saw it pressed
			if (!down)
				return 1;
			down = 0;
			continue;
		}
		SDL_Keymod held = event->key.keysym.mod & (KMOD_CTRL | KMOD_ALT | KMOD_SHIFT | KMOD_GUI);

		if (!(held & KMOD_CTRL) || held & ~KMOD_CTRL)
			return 1;
		SDL_Window *window = SDL_GetKeyboardFocus();

		if (getenv("ARGON_VM_TRACE"))
			fprintf(stderr, "Ctrl+Q, window %p\n", (void *)window);
		if (!down && window) {
			SDL_SetWindowKeyboardGrab(window, SDL_FALSE);
			SDL_MinimizeWindow(window);
		}
		down = 1;
	}
	return 0;
}
