// system.c - what the lock screen needs from Linux: the password check, logind and the idle time
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include "system.h"
#include "ext-idle-notify-v1-client-protocol.h"
#include <dirent.h>
#include <dispatch/dispatch.h>
#include <notify.h>
#include <pwd.h>
#include <security/pam_appl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <systemd/sd-bus.h>
#include <systemd/sd-login.h>
#include <unistd.h>
#include <wayland-client.h>

#define LOGIN1 "org.freedesktop.login1"
#define MANAGER "/org/freedesktop/login1", "org.freedesktop.login1.Manager"

static sd_bus *bus;
static char *session;
static int inhibitor = -1;
static int power_signal(sd_bus_message *m, void *data, sd_bus_error *error);
static void (*asked)(int what);

static void serve(void)
{
	int r;

	while ((r = sd_bus_process(bus, NULL)) > 0)
		;
	if (r < 0) {
		// it would sleep unlocked from here on, the session starts it again
		fprintf(stderr, "LockScreen: lost the system bus: %s\n", strerror(-r));
		exit(1);
	}
	sd_bus_flush(bus);
}

// makes logind wait for the lock before the computer sleeps
static void hold_sleep(void)
{
	sd_bus_error error = SD_BUS_ERROR_NULL;
	sd_bus_message *reply = NULL;
	int fd = -1, r;

	if (inhibitor >= 0)
		return;
	r = sd_bus_call_method(bus, LOGIN1, MANAGER, "Inhibit", &error, &reply, "ssss", "sleep", "Argonix", "The screen is locked first", "delay");
	if (r >= 0 && (r = sd_bus_message_read(reply, "h", &fd)) >= 0)
		inhibitor = dup(fd);
	if (inhibitor < 0)
		fprintf(stderr, "LockScreen: the computer will not wait for the lock before sleep: %s\n", error.message ? error.message : strerror(-r));
	sd_bus_message_unref(reply);
	sd_bus_error_free(&error);
}

static int session_signal(sd_bus_message *m, void *data, sd_bus_error *error)
{
	(void)data; (void)error;
	asked(sd_bus_message_is_signal(m, NULL, "Lock") ? LS_LOCK : LS_UNLOCK);
	return 0;
}

static int sleep_signal(sd_bus_message *m, void *data, sd_bus_error *error)
{
	int starting;

	(void)data; (void)error;
	if (sd_bus_message_read(m, "b", &starting) < 0)
		return 0;
	if (starting)
		asked(LS_SLEEP);
	else
		hold_sleep();
	return 0;
}

static bool find_session(void)
{
	const char *id = getenv("XDG_SESSION_ID"), *path;
	sd_bus_message *reply = NULL;
	char *found = NULL;

	if (sd_pid_get_session(0, &found) >= 0 || (!id && sd_uid_get_display(getuid(), &found) >= 0))
		id = found;
	if (id && sd_bus_call_method(bus, LOGIN1, MANAGER, "GetSession", NULL, &reply, "s", id) >= 0 && sd_bus_message_read(reply, "o", &path) >= 0)
		session = strdup(path);
	sd_bus_message_unref(reply);
	free(found);
	return session != NULL;
}

void ls_watch_logind(void (*handler)(int what))
{
	dispatch_source_t source;
	int r;

	asked = handler;
	if ((r = sd_bus_open_system(&bus)) < 0) {
		fprintf(stderr, "LockScreen: no system bus, sleep does not lock: %s\n", strerror(-r));
		bus = NULL;
		return;
	}
	if (find_session()) {
		sd_bus_match_signal(bus, NULL, LOGIN1, session, "org.freedesktop.login1.Session", "Lock", session_signal, NULL);
		sd_bus_match_signal(bus, NULL, LOGIN1, session, "org.freedesktop.login1.Session", "Unlock", session_signal, NULL);
	} else {
		fprintf(stderr, "LockScreen: logind has no session for this desktop\n");
	}
	sd_bus_match_signal(bus, NULL, LOGIN1, MANAGER, "PrepareForSleep", sleep_signal, NULL);
	sd_bus_match_signal(bus, NULL, "org.freedesktop.UPower", "/org/freedesktop/UPower", "org.freedesktop.DBus.Properties", "PropertiesChanged", power_signal, NULL);
	hold_sleep();
	source = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, (uintptr_t)sd_bus_get_fd(bus), 0, dispatch_get_main_queue());
	dispatch_source_set_event_handler(source, ^{ serve(); });
	dispatch_resume(source);
	serve();
}

void ls_sleep_ready(void)
{
	if (inhibitor >= 0)
		close(inhibitor);
	inhibitor = -1;
}

void ls_tell_locked(bool locked)
{
	static int token = -1;

	// the assistant neither hears nor does anything meanwhile
	if (token >= 0 || notify_register_check("org.argonix.locked", &token) == NOTIFY_STATUS_OK) {
		notify_set_state(token, locked);
		notify_post("org.argonix.locked");
	}
	if (bus && session)
		sd_bus_call_method_async(bus, NULL, LOGIN1, session, "org.freedesktop.login1.Session", "SetLockedHint", NULL, NULL, "b", (int)locked);
	// only sent: this runs inside serve() when logind asked, which cannot be entered twice
	if (bus)
		sd_bus_flush(bus);
}

// ---- idle

static struct wl_display *display;
static struct wl_seat *seat;
static struct ext_idle_notifier_v1 *notifier;
static void (*idle_handler)(void), (*back_handler)(void);

// the lock, and sleep on battery and on mains
enum { IDLE_LOCK, IDLE_BATTERY, IDLE_MAINS, IDLE_KINDS };
static struct idle {
	struct ext_idle_notification_v1 *notification;
	bool reached;
} idles[IDLE_KINDS];

// a charger can be of the USB kind too. A computer without either has no battery to spare
static bool on_mains(void)
{
	bool mains = false, battery = false;
	struct dirent *entry;
	DIR *dir = opendir("/sys/class/power_supply");

	while (dir && (entry = readdir(dir))) {
		char path[300], kind[16] = "", value[16] = "";
		FILE *f;

		if (entry->d_name[0] == '.')
			continue;
		snprintf(path, sizeof(path), "/sys/class/power_supply/%s/type", entry->d_name);
		if ((f = fopen(path, "r"))) {
			if (fscanf(f, "%15s", kind) != 1)
				kind[0] = '\0';
			fclose(f);
		}
		snprintf(path, sizeof(path), "/sys/class/power_supply/%s/scope", entry->d_name);
		if ((f = fopen(path, "r"))) {
			if (fscanf(f, "%15s", value) != 1)
				value[0] = '\0';
			fclose(f);
		}
		// a mouse's or a pen's own battery
		if (strcmp(value, "Device") == 0)
			continue;
		if (strcmp(kind, "Battery") == 0) {
			battery = true;
			continue;
		}
		snprintf(path, sizeof(path), "/sys/class/power_supply/%s/online", entry->d_name);
		value[0] = '\0';
		if ((f = fopen(path, "r"))) {
			if (fscanf(f, "%15s", value) == 1 && value[0] != '0')
				mains = true;
			fclose(f);
		}
	}
	if (dir)
		closedir(dir);
	return mains || !battery;
}

static int suspend_answer(sd_bus_message *m, void *data, sd_bus_error *error)
{
	(void)data; (void)error;
	if (sd_bus_message_is_method_error(m, NULL))
		fprintf(stderr, "LockScreen: no sleep now: %s\n", sd_bus_message_get_error(m)->message);
	return 0;
}

// also asked when the charger is pulled while nobody is there
static void sleep_if_due(void)
{
	if (!bus || !idles[on_mains() ? IDLE_MAINS : IDLE_BATTERY].reached)
		return;
	sd_bus_call_method_async(bus, NULL, LOGIN1, MANAGER, "Suspend", suspend_answer, NULL, "b", 0);
	sd_bus_flush(bus);
}

static int power_signal(sd_bus_message *m, void *data, sd_bus_error *error)
{
	(void)m; (void)data; (void)error;
	sleep_if_due();
	return 0;
}

static void idled(void *data, struct ext_idle_notification_v1 *n)
{
	struct idle *idle = data;

	(void)n;
	idle->reached = true;
	if (idle == &idles[IDLE_LOCK])
		idle_handler();
	else
		sleep_if_due();
}

static void resumed(void *data, struct ext_idle_notification_v1 *n)
{
	(void)n;
	((struct idle *)data)->reached = false;
	if (data == &idles[IDLE_LOCK])
		back_handler();
}

static const struct ext_idle_notification_v1_listener notification_listener = { .idled = idled, .resumed = resumed };

static void global(void *data, struct wl_registry *registry, uint32_t name, const char *interface, uint32_t version)
{
	(void)data; (void)version;
	if (strcmp(interface, wl_seat_interface.name) == 0 && !seat)
		seat = wl_registry_bind(registry, name, &wl_seat_interface, 1);
	else if (strcmp(interface, ext_idle_notifier_v1_interface.name) == 0)
		notifier = wl_registry_bind(registry, name, &ext_idle_notifier_v1_interface, 1);
}

static void global_gone(void *data, struct wl_registry *registry, uint32_t name)
{
	(void)data; (void)registry; (void)name;
}

static const struct wl_registry_listener registry_listener = { .global = global, .global_remove = global_gone };

bool ls_watch_idle(void (*idle)(void), void (*back)(void))
{
	dispatch_source_t source;

	idle_handler = idle;
	back_handler = back;
	if (!(display = wl_display_connect(NULL)))
		return false;
	wl_registry_add_listener(wl_display_get_registry(display), &registry_listener, NULL);
	if (wl_display_roundtrip(display) < 0 || !seat || !notifier) {
		fprintf(stderr, "LockScreen: the compositor does not tell when nobody is there\n");
		return false;
	}
	source = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, (uintptr_t)wl_display_get_fd(display), 0, dispatch_get_main_queue());
	dispatch_source_set_event_handler(source, ^{
		// the compositor is gone, and with it the session
		if (wl_display_dispatch(display) < 0)
			exit(1);
	});
	dispatch_resume(source);
	return true;
}

static void set_idle(int kind, unsigned seconds)
{
	struct idle *idle = &idles[kind];

	if (!notifier)
		return;
	if (idle->notification)
		ext_idle_notification_v1_destroy(idle->notification);
	idle->notification = NULL;
	idle->reached = false;
	if (seconds) {
		idle->notification = ext_idle_notifier_v1_get_idle_notification(notifier, seconds * 1000, seat);
		ext_idle_notification_v1_add_listener(idle->notification, &notification_listener, idle);
	}
	wl_display_flush(display);
}

void ls_set_idle(unsigned seconds) { set_idle(IDLE_LOCK, seconds); }

void ls_set_sleep(unsigned battery, unsigned mains)
{
	set_idle(IDLE_BATTERY, battery);
	set_idle(IDLE_MAINS, mains);
}

// ---- password

struct conversation {
	const char *password;
	char *message;
	size_t size;
};

static int converse(int count, const struct pam_message **messages, struct pam_response **out, void *data)
{
	struct conversation *c = data;
	struct pam_response *answers;

	if (count < 1 || count > PAM_MAX_NUM_MSG || !(answers = calloc((size_t)count, sizeof(*answers))))
		return PAM_CONV_ERR;
	for (int i = 0; i < count; i++) {
		size_t used = strlen(c->message);

		switch (messages[i]->msg_style) {
		case PAM_PROMPT_ECHO_OFF:
			if (!(answers[i].resp = strdup(c->password)))
				goto failed;
			break;
		case PAM_ERROR_MSG:
		case PAM_TEXT_INFO:
			if (messages[i]->msg && used + 1 < c->size)
				snprintf(c->message + used, c->size - used, "%s%s", used ? " " : "", messages[i]->msg);
			break;
		default:
			// a question about something else has no answer here
			goto failed;
		}
	}
	*out = answers;
	return PAM_SUCCESS;
failed:
	for (int i = 0; i < count; i++) {
		if (answers[i].resp)
			explicit_bzero(answers[i].resp, strlen(answers[i].resp));
		free(answers[i].resp);
	}
	free(answers);
	return PAM_CONV_ERR;
}

// Argon's own where its package installed one, else what the system checks every password with
static const char *service(void)
{
	static const char *const names[] = { "argon", "system-auth", "common-auth", "login" };
	static const char *const places[] = { "/etc/pam.d", "/usr/lib/pam.d" };
	char path[64];

	for (size_t i = 0; i < sizeof(names) / sizeof(*names); i++)
		for (size_t j = 0; j < 2; j++) {
			snprintf(path, sizeof(path), "%s/%s", places[j], names[i]);
			if (access(path, R_OK) == 0)
				return names[i];
		}
	return "login";
}

bool ls_check_password(const char *password, char *message, size_t size)
{
	struct conversation c = { password, message, size };
	struct pam_conv conv = { converse, &c };
	struct passwd *pw = getpwuid(getuid());
	pam_handle_t *pam = NULL;
	int r;

	message[0] = '\0';
	if (!pw || (r = pam_start(service(), pw->pw_name, &conv, &pam)) != PAM_SUCCESS) {
		snprintf(message, size, "The password cannot be checked.");
		return false;
	}
	r = pam_authenticate(pam, 0);
	if (r == PAM_SUCCESS)
		pam_setcred(pam, PAM_REFRESH_CRED);
	else
		fprintf(stderr, "LockScreen: %s\n", pam_strerror(pam, r));
	pam_end(pam, r);
	return r == PAM_SUCCESS;
}
