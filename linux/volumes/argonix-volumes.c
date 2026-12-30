// argonix-volumes - mounts the computer's other drives, and USB drives and memory cards as they are plugged in
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// UDisks does the mounting, below /run/media/NAME and without the rights to run set-user-id programs or use device
// files. A drive that was ejected stays so until it is plugged in again. What comes while the screen is locked waits
// for the unlock. Exit status 2: UDisks or the login session is missing, trying again would not help.
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <systemd/sd-bus.h>
#include <systemd/sd-login.h>
#include <unistd.h>

#define UDISKS "org.freedesktop.UDisks2"
#define BLOCK UDISKS ".Block"
#define FILESYSTEM UDISKS ".Filesystem"
#define OBJECTS "org.freedesktop.DBus.ObjectManager"
#define LOGIN1 "org.freedesktop.login1"

static sd_bus *bus;
static char *session;
static char *waiting[64], *seen[256];
static size_t count, seen_count;

static void add(const char *path)
{
	size_t i;

	for (i = 0; i < seen_count && strcmp(seen[i], path) != 0; i++)
		;
	if (i == seen_count && seen_count < sizeof(seen) / sizeof(*seen) && (seen[seen_count] = strdup(path)))
		seen_count++;
	for (i = 0; i < count; i++)
		if (strcmp(waiting[i], path) == 0)
			return;
	if (count < sizeof(waiting) / sizeof(*waiting) && (waiting[count] = strdup(path)))
		count++;
}

// reads one a{sa{sv}}, the interfaces of an object, and tells whether a file system is among them
static int has_filesystem(sd_bus_message *m, bool *found)
{
	const char *name;
	int r;

	*found = false;
	if ((r = sd_bus_message_enter_container(m, 'a', "{sa{sv}}")) < 0)
		return r;
	while ((r = sd_bus_message_enter_container(m, 'e', "sa{sv}")) > 0) {
		if ((r = sd_bus_message_read(m, "s", &name)) < 0)
			return r;
		if (strcmp(name, FILESYSTEM) == 0)
			*found = true;
		if ((r = sd_bus_message_skip(m, "a{sv}")) < 0 || (r = sd_bus_message_exit_container(m)) < 0)
			return r;
	}
	return r < 0 ? r : sd_bus_message_exit_container(m);
}

static int appeared(sd_bus_message *m, void *data, sd_bus_error *error)
{
	const char *path;
	bool found;

	(void)data; (void)error;
	if (sd_bus_message_read(m, "o", &path) >= 0 && has_filesystem(m, &found) >= 0 && found)
		add(path);
	return 0;
}

// only wakes the loop, which asks for the state itself
static int session_changed(sd_bus_message *m, void *data, sd_bus_error *error)
{
	(void)m; (void)data; (void)error;
	return 0;
}

static int add_present(void)
{
	sd_bus_error error = SD_BUS_ERROR_NULL;
	sd_bus_message *reply = NULL;
	const char *path;
	bool found;
	int r = sd_bus_call_method(bus, UDISKS, "/org/freedesktop/UDisks2", OBJECTS, "GetManagedObjects", &error, &reply, NULL);

	if (r < 0)
		fprintf(stderr, "argonix-volumes: UDisks does not answer: %s\n", error.message ? error.message : strerror(-r));
	else if ((r = sd_bus_message_enter_container(reply, 'a', "{oa{sa{sv}}}")) >= 0)
		while ((r = sd_bus_message_enter_container(reply, 'e', "oa{sa{sv}}")) > 0) {
			if ((r = sd_bus_message_read(reply, "o", &path)) < 0 || (r = has_filesystem(reply, &found)) < 0)
				break;
			if (found)
				add(path);
			if ((r = sd_bus_message_exit_container(reply)) < 0)
				break;
		}
	sd_bus_message_unref(reply);
	sd_bus_error_free(&error);
	return r;
}

static bool is(const char *path, const char *property, bool otherwise)
{
	int value;

	return sd_bus_get_property_trivial(bus, UDISKS, path, BLOCK, property, NULL, 'b', &value) < 0 ? otherwise : value != 0;
}

static bool mounted(const char *path)
{
	sd_bus_message *reply = NULL;
	bool some = true;

	if (sd_bus_get_property(bus, UDISKS, path, FILESYSTEM, "MountPoints", NULL, &reply, "aay") >= 0 && sd_bus_message_enter_container(reply, 'a', "ay") >= 0)
		some = sd_bus_message_at_end(reply, 0) == 0;
	sd_bus_message_unref(reply);
	return some;
}

static char *text(const char *path, const char *property)
{
	char *value = NULL;

	return sd_bus_get_property_string(bus, UDISKS, path, BLOCK, property, NULL, &value) < 0 ? NULL : value;
}

// btrfs can span several drives and is mounted through one of them: the others are not volumes of their own
static bool part_of_mounted(const char *path)
{
	char *type = text(path, "IdType"), *id = text(path, "IdUUID");
	bool found = false;

	if (type && id && *id && strcmp(type, "btrfs") == 0)
		for (size_t i = 0; i < seen_count && !found; i++) {
			char *other = strcmp(seen[i], path) ? text(seen[i], "IdUUID") : NULL;

			found = other && strcmp(other, id) == 0 && mounted(seen[i]);
			free(other);
		}
	free(type);
	free(id);
	return found;
}

// drives with a place in /etc/fstab are mounted by the system, or left alone on purpose
static bool configured(const char *path)
{
	sd_bus_message *reply = NULL;
	bool some = false;

	if (sd_bus_get_property(bus, UDISKS, path, BLOCK, "Configuration", NULL, &reply, "a(sa{sv})") >= 0 && sd_bus_message_enter_container(reply, 'a', "(sa{sv})") >= 0)
		some = sd_bus_message_at_end(reply, 0) == 0;
	sd_bus_message_unref(reply);
	return some;
}

static int mount_with(const char *path, const char *options, sd_bus_error *error)
{
	sd_bus_message *reply = NULL;
	const char *where;
	int r = options ? sd_bus_call_method(bus, UDISKS, path, FILESYSTEM, "Mount", error, &reply, "a{sv}", 2, "auth.no_user_interaction", "b", 1, "options", "s", options)
		: sd_bus_call_method(bus, UDISKS, path, FILESYSTEM, "Mount", error, &reply, "a{sv}", 1, "auth.no_user_interaction", "b", 1);

	if (r >= 0 && sd_bus_message_read(reply, "s", &where) >= 0)
		printf("mounted %s%s\n", where, options ? " to read only" : "");
	sd_bus_message_unref(reply);
	return r;
}

static void mount_volume(const char *path)
{
	sd_bus_error error = SD_BUS_ERROR_NULL;
	char *type;
	int r;

	// HintIgnore is set for the helper partitions of firmware, Windows and Ventoy
	if (is(path, "HintIgnore", true) || mounted(path) || configured(path) || part_of_mounted(path))
		return;
	r = mount_with(path, NULL, &error);
	// Windows that only sleeps, as after its fast shutdown, still owns its drive: that can be read, not written
	if (r < 0 && (type = text(path, "IdType"))) {
		if (strcmp(type, "ntfs") == 0) {
			sd_bus_error_free(&error);
			r = mount_with(path, "ro", &error);
		}
		free(type);
	}
	if (r < 0)
		fprintf(stderr, "argonix-volumes: %s was not mounted: %s\n", strrchr(path, '/') + 1, error.message ? error.message : strerror(-r));
	fflush(stdout);
	sd_bus_error_free(&error);
}

static bool find_session(void)
{
	const char *path;
	sd_bus_message *reply = NULL;
	char *id = NULL;

	if ((sd_pid_get_session(0, &id) >= 0 || sd_uid_get_display(getuid(), &id) >= 0)
	    && sd_bus_call_method(bus, LOGIN1, "/org/freedesktop/login1", LOGIN1 ".Manager", "GetSession", NULL, &reply, "s", id) >= 0
	    && sd_bus_message_read(reply, "o", &path) >= 0)
		session = strdup(path);
	sd_bus_message_unref(reply);
	free(id);
	return session != NULL;
}

static bool locked(void)
{
	int value;

	return sd_bus_get_property_trivial(bus, LOGIN1, session, LOGIN1 ".Session", "LockedHint", NULL, 'b', &value) < 0 || value;
}

int main(void)
{
	int r;

	if ((r = sd_bus_open_system(&bus)) < 0) {
		fprintf(stderr, "argonix-volumes: no system bus: %s\n", strerror(-r));
		return 2;
	}
	if (!find_session()) {
		fprintf(stderr, "argonix-volumes: logind has no session for this desktop\n");
		return 2;
	}
	// listens first, so that nothing falls between the list and the signals
	if ((r = sd_bus_match_signal(bus, NULL, UDISKS, NULL, OBJECTS, "InterfacesAdded", appeared, NULL)) < 0
	    || (r = sd_bus_match_signal(bus, NULL, LOGIN1, session, "org.freedesktop.DBus.Properties", "PropertiesChanged", session_changed, NULL)) < 0) {
		fprintf(stderr, "argonix-volumes: cannot listen: %s\n", strerror(-r));
		return 1;
	}
	if (add_present() < 0)
		return 2;
	for (;;) {
		while ((r = sd_bus_process(bus, NULL)) > 0)
			;
		if (r < 0)
			break;
		if (count > 0 && !locked()) {
			char *path = waiting[0];

			memmove(waiting, waiting + 1, --count * sizeof(*waiting));
			mount_volume(path);
			free(path);
			// the calls may have taken in signals, those come first
			continue;
		}
		if ((r = sd_bus_wait(bus, UINT64_MAX)) < 0 && r != -EINTR)
			break;
	}
	fprintf(stderr, "argonix-volumes: lost the system bus: %s\n", strerror(-r));
	return 1;
}
