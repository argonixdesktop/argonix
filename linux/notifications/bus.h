// bus.h - org.freedesktop.Notifications, the service every Linux program sends its notifications to
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef ARGON_NOTIFICATION_BUS_H
#define ARGON_NOTIFICATION_BUS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#define AN_MAX_ACTIONS 8
enum { AN_EXPIRED = 1, AN_DISMISSED = 2, AN_CLOSED = 3, AN_UNDEFINED = 4 };

// one Notify call, valid while an_received runs
typedef struct {
	uint32_t replaces;
	const char *app, *icon, *summary, *body, *desktop, *image_path, *sound_file, *sound_name;
	// KDE's extension: an action "inline-reply" is answered with typed text
	const char *reply_hint, *reply_button;
	const char *action_keys[AN_MAX_ACTIONS], *action_titles[AN_MAX_ACTIONS];
	int actions, urgency;
	bool transient, resident, silent;
	int32_t timeout;
	pid_t pid;
	// checked: 8 bits, 3 or 4 channels, and size bytes hold all rows
	int width, height, stride, channels;
	const uint8_t *pixels;
} an_message;

// from the bus, on the main thread. received answers with the notification's id, close with whether there was one
uint32_t an_received(const an_message *message);
bool an_close(uint32_t id);

// takes the name, false when another notification service has it or there is no session bus
bool an_bus_start(void);
void an_emit_closed(uint32_t id, uint32_t reason);
// the session bus' own id, another one after each login
const char *an_bus_id(void);
void an_emit_reply(uint32_t id, const char *text);
void an_emit_action(uint32_t id, const char *key, const char *token);
#endif
