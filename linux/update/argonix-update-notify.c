// argonix-update-notify - one message, and whether it was clicked
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// usage: argonix-update-notify ICON TITLE TEXT [BUTTON]
// With a button the message stays until somebody answers it. This stays as long as the message does, a day at most, and takes it
// away when it is ended itself. Exit status 11: BUTTON, 10: clicked, 0: gone, 1: could not be shown
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <systemd/sd-bus.h>
#include <unistd.h>

#define NAME "org.freedesktop.Notifications"
#define PATH "/org/freedesktop/Notifications"

static uint32_t id;
static int end = -1;
static volatile sig_atomic_t enough;

static void stop(int s) { (void)s; enough = 1; }

static int acted(sd_bus_message *m, void *data, sd_bus_error *error)
{
	uint32_t which;
	const char *action;

	(void)data; (void)error;
	if (sd_bus_message_read(m, "us", &which, &action) >= 0 && id && which == id)
		end = strcmp(action, "go") == 0 ? 11 : 10;
	return 0;
}

static int closed(sd_bus_message *m, void *data, sd_bus_error *error)
{
	uint32_t which, why;

	(void)data; (void)error;
	// a click closes it too, and says so first
	if (sd_bus_message_read(m, "uu", &which, &why) >= 0 && id && which == id && end < 0)
		end = 0;
	return 0;
}

int main(int argc, char **argv)
{
	sd_bus *bus = NULL;
	sd_bus_message *r = NULL;

	if (argc != 4 && argc != 5)
		return 2;
	// without SA_RESTART: they end the waiting below
	struct sigaction sa = { .sa_handler = stop };
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGALRM, &sa, NULL);
	prctl(PR_SET_PDEATHSIG, SIGTERM);
	alarm(86400);
	if (sd_bus_open_user(&bus) < 0 ||
	    sd_bus_match_signal(bus, NULL, NAME, PATH, NAME, "ActionInvoked", acted, NULL) < 0 ||
	    sd_bus_match_signal(bus, NULL, NAME, PATH, NAME, "NotificationClosed", closed, NULL) < 0 ||
	    (argc == 5 ? sd_bus_call_method(bus, NAME, PATH, NAME, "Notify", NULL, &r, "susssasa{sv}i", "Software Update", 0u, argv[1],
	                                    argv[2], argv[3], 4, "default", "Open", "go", argv[4], 1, "desktop-entry", "s", "argonix-update", 0)
	               : sd_bus_call_method(bus, NAME, PATH, NAME, "Notify", NULL, &r, "susssasa{sv}i", "Software Update", 0u, argv[1],
	                                    argv[2], argv[3], 2, "default", "Open", 1, "desktop-entry", "s", "argonix-update", -1)) < 0 ||
	    sd_bus_message_read(r, "u", &id) < 0) {
		fprintf(stderr, "argonix-update-notify: the message could not be shown\n");
		return 1;
	}
	while (end < 0 && !enough) {
		int n = sd_bus_process(bus, NULL);

		// a signal between the two lines is seen a minute later
		if (n < 0 || (n == 0 && sd_bus_wait(bus, 60000000) < 0 && !enough))
			return 1;
	}
	if (end < 0) {
		sd_bus_call_method(bus, NAME, PATH, NAME, "CloseNotification", NULL, NULL, "u", id);
		end = 0;
	}
	return end;
}
