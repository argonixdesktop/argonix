// bus.c - org.freedesktop.Notifications 1.3 on the session bus, served from the main queue
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include "bus.h"
#include <dispatch/dispatch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <systemd/sd-bus.h>

#define NAME "org.freedesktop.Notifications"
#define PATH "/org/freedesktop/Notifications"

static sd_bus *bus;

static void serve(void)
{
	int r;

	while ((r = sd_bus_process(bus, NULL)) > 0)
		;
	if (r < 0) {
		// without its bus the service is of no use, the session starts it again
		fprintf(stderr, "NotificationCenter: lost the session bus: %s\n", strerror(-r));
		exit(1);
	}
	sd_bus_flush(bus);
}

static int capabilities(sd_bus_message *m, void *data, sd_bus_error *error)
{
	(void)data; (void)error;
	return sd_bus_reply_method_return(m, "as", 7, "actions", "body", "body-markup", "icon-static", "inline-reply", "persistence", "sound");
}

static int information(sd_bus_message *m, void *data, sd_bus_error *error)
{
	(void)data; (void)error;
	return sd_bus_reply_method_return(m, "ssss", "Argonix", "PureDarwin", "1.0", "1.3");
}

static int read_image(sd_bus_message *m, an_message *out)
{
	int width, height, stride, alpha, bits, channels, r;
	const void *pixels;
	size_t size;

	if ((r = sd_bus_message_enter_container(m, 'v', "(iiibiiay)")) < 0 || (r = sd_bus_message_enter_container(m, 'r', "iiibiiay")) < 0 ||
	    (r = sd_bus_message_read(m, "iiibii", &width, &height, &stride, &alpha, &bits, &channels)) < 0 ||
	    (r = sd_bus_message_read_array(m, 'y', &pixels, &size)) < 0 || (r = sd_bus_message_exit_container(m)) < 0 ||
	    (r = sd_bus_message_exit_container(m)) < 0)
		return r;
	if (width < 1 || height < 1 || width > 4096 || height > 4096 || bits != 8 || channels != (alpha ? 4 : 3) || stride < width * channels ||
	    size < (size_t)stride * (size_t)(height - 1) + (size_t)(width * channels))
		return 0;
	out->width = width;
	out->height = height;
	out->stride = stride;
	out->channels = channels;
	out->pixels = pixels;
	return 0;
}

static int read_hints(sd_bus_message *m, an_message *out)
{
	const struct { const char *name; const char **to; } texts[] = {
		{ "desktop-entry", &out->desktop }, { "image-path", &out->image_path }, { "image_path", &out->image_path },
		{ "sound-file", &out->sound_file }, { "sound-name", &out->sound_name },
		{ "x-kde-reply-placeholder-text", &out->reply_hint }, { "x-kde-reply-submit-button-text", &out->reply_button },
	};
	const struct { const char *name; bool *to; } flags[] = {
		{ "transient", &out->transient }, { "resident", &out->resident }, { "suppress-sound", &out->silent },
	};
	const char *key, *type;
	int r;

	if ((r = sd_bus_message_enter_container(m, 'a', "{sv}")) < 0)
		return r;
	while ((r = sd_bus_message_enter_container(m, 'e', "sv")) > 0) {
		bool known = false;

		if ((r = sd_bus_message_read(m, "s", &key)) < 0 || (r = sd_bus_message_peek_type(m, NULL, &type)) < 0)
			return r;
		// a hint of another type than the specification's is passed over, like one it does not know
		for (size_t i = 0; i < sizeof(texts) / sizeof(*texts) && !known; i++)
			if (strcmp(key, texts[i].name) == 0 && strcmp(type, "s") == 0) {
				known = true;
				r = sd_bus_message_read(m, "v", "s", texts[i].to);
			}
		for (size_t i = 0; i < sizeof(flags) / sizeof(*flags) && !known; i++)
			if (strcmp(key, flags[i].name) == 0 && strcmp(type, "b") == 0) {
				int on;

				known = true;
				if ((r = sd_bus_message_read(m, "v", "b", &on)) >= 0)
					*flags[i].to = on;
			}
		if (!known && strcmp(key, "urgency") == 0 && strcmp(type, "y") == 0) {
			uint8_t urgency;

			known = true;
			if ((r = sd_bus_message_read(m, "v", "y", &urgency)) >= 0)
				out->urgency = urgency > 2 ? 2 : urgency;
		}
		if (!known && strcmp(type, "(iiibiiay)") == 0 &&
		    (strcmp(key, "image-data") == 0 || (!out->pixels && (strcmp(key, "image_data") == 0 || strcmp(key, "icon_data") == 0)))) {
			known = true;
			r = read_image(m, out);
		}
		if (!known)
			r = sd_bus_message_skip(m, "v");
		if (r < 0 || (r = sd_bus_message_exit_container(m)) < 0)
			return r;
	}
	return r < 0 ? r : sd_bus_message_exit_container(m);
}

static int notify(sd_bus_message *m, void *data, sd_bus_error *error)
{
	an_message out = { .urgency = 1 };
	sd_bus_creds *creds = NULL;
	const char *key, *title;
	int r;

	(void)data; (void)error;
	if ((r = sd_bus_message_read(m, "susss", &out.app, &out.replaces, &out.icon, &out.summary, &out.body)) < 0 ||
	    (r = sd_bus_message_enter_container(m, 'a', "s")) < 0)
		return r;
	while ((r = sd_bus_message_read(m, "s", &key)) > 0) {
		// an odd one out has no title and is no action
		if ((r = sd_bus_message_read(m, "s", &title)) <= 0)
			break;
		if (out.actions < AN_MAX_ACTIONS) {
			out.action_keys[out.actions] = key;
			out.action_titles[out.actions++] = title;
		}
	}
	if (r < 0 || (r = sd_bus_message_exit_container(m)) < 0 || (r = read_hints(m, &out)) < 0 || (r = sd_bus_message_read(m, "i", &out.timeout)) < 0)
		return r;
	if (sd_bus_query_sender_creds(m, SD_BUS_CREDS_PID, &creds) >= 0)
		sd_bus_creds_get_pid(creds, &out.pid);
	sd_bus_creds_unref(creds);
	return sd_bus_reply_method_return(m, "u", an_received(&out));
}

static int close_notification(sd_bus_message *m, void *data, sd_bus_error *error)
{
	uint32_t id;
	int r = sd_bus_message_read(m, "u", &id);

	(void)data; (void)error;
	if (r < 0)
		return r;
	// one that is gone already is no error to the programs that ask, whatever the specification says of it
	if (an_close(id))
		an_emit_closed(id, AN_CLOSED);
	return sd_bus_reply_method_return(m, "");
}

static const sd_bus_vtable table[] = {
	SD_BUS_VTABLE_START(0),
	SD_BUS_METHOD("GetCapabilities", "", "as", capabilities, SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_METHOD("GetServerInformation", "", "ssss", information, SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_METHOD("Notify", "susssasa{sv}i", "u", notify, SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_METHOD("CloseNotification", "u", "", close_notification, SD_BUS_VTABLE_UNPRIVILEGED),
	SD_BUS_SIGNAL("NotificationClosed", "uu", 0),
	SD_BUS_SIGNAL("ActionInvoked", "us", 0),
	SD_BUS_SIGNAL("ActivationToken", "us", 0),
	SD_BUS_SIGNAL("NotificationReplied", "us", 0),
	SD_BUS_VTABLE_END
};

bool an_bus_start(void)
{
	dispatch_source_t source;
	int r;

	if ((r = sd_bus_open_user(&bus)) < 0 || (r = sd_bus_add_object_vtable(bus, NULL, PATH, NAME, table, NULL)) < 0 ||
	    (r = sd_bus_request_name(bus, NAME, 0)) < 0) {
		fprintf(stderr, "NotificationCenter: %s\n", r == -EEXIST ? "another program shows the notifications" : strerror(-r));
		return false;
	}
	source = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, (uintptr_t)sd_bus_get_fd(bus), 0, dispatch_get_main_queue());
	dispatch_source_set_event_handler(source, ^{ serve(); });
	dispatch_resume(source);
	// what came in with the answers above woke no source
	dispatch_async(dispatch_get_main_queue(), ^{ serve(); });
	return true;
}

void an_emit_closed(uint32_t id, uint32_t reason)
{
	sd_bus_emit_signal(bus, PATH, NAME, "NotificationClosed", "uu", id, reason);
	sd_bus_flush(bus);
}

const char *an_bus_id(void)
{
	static char text[SD_ID128_STRING_MAX];
	sd_id128_t id;

	if (!text[0] && bus && sd_bus_get_bus_id(bus, &id) >= 0)
		sd_id128_to_string(id, text);
	return text;
}

void an_emit_reply(uint32_t id, const char *text)
{
	sd_bus_emit_signal(bus, PATH, NAME, "NotificationReplied", "us", id, text);
	sd_bus_flush(bus);
}

void an_emit_action(uint32_t id, const char *key, const char *token)
{
	if (token && *token)
		sd_bus_emit_signal(bus, PATH, NAME, "ActivationToken", "us", id, token);
	sd_bus_emit_signal(bus, PATH, NAME, "ActionInvoked", "us", id, key);
	sd_bus_flush(bus);
}
