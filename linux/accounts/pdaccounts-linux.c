// pdaccounts-linux.c - the account requests of Settings, answered by Linux
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// The same calls as pdaccounts_client.c, which asks PureDarwin's pdaccountsd. Here AccountsService changes the accounts
// and polkit decides who may: it asks for an administrator's password itself, so none passes through Settings. Changing
// one's own password goes through passwd(1), where PAM checks the old one.
#include "pdaccounts_client.h"
#include <crypt.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <poll.h>
#include <pthread.h>
#include <pty.h>
#include <pwd.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <systemd/sd-bus.h>
#include <systemd/sd-login.h>
#include <time.h>
#include <unistd.h>

#define ACCOUNTS "org.freedesktop.Accounts"
#define ACCOUNTS_PATH "/org/freedesktop/Accounts"
#define USER_INTERFACE "org.freedesktop.Accounts.User"
#define ADMINISTRATION "org.freedesktop.accounts.user-administration"
#define POLKIT "org.freedesktop.PolicyKit1"
#define POLKIT_PATH "/org/freedesktop/PolicyKit1/Authority"
#define AUTHORITY "org.freedesktop.PolicyKit1.Authority"
// a person types a password meanwhile
#define PATIENCE (5 * 60 * 1000000ull)
#define MIN_PASSWORD 4

// one connection for the changes: polkit remembers for a few minutes that this one was allowed
static sd_bus *changes;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

static const char *value(const pdac_item *items, int count, const char *key, size_t *len)
{
	for (int i = 0; i < count; i++)
		if (strcmp(items[i].key, key) == 0) {
			if (len)
				*len = items[i].len ? items[i].len : strlen(items[i].value);
			return items[i].value;
		}
	return NULL;
}

void pdac_free(pdac_message *m)
{
	for (int i = 0; i < m->count; i++) {
		free(m->keys[i]);
		free(m->values[i]);
	}
	m->count = 0;
}

static void add(pdac_message *m, const char *key, char *text)
{
	if (!text || m->count == PDAC_MAX_ITEMS) {
		free(text);
		return;
	}
	m->keys[m->count] = strdup(key);
	m->values[m->count] = text;
	m->lens[m->count++] = strlen(text);
}

static unsigned long login_defs(const char *key, unsigned long fallback)
{
	FILE *f = fopen("/etc/login.defs", "re");
	char line[256], name[64];
	unsigned long v, found = fallback;

	while (f && fgets(line, sizeof(line), f))
		if (sscanf(line, " %63s %lu", name, &v) == 2 && strcmp(name, key) == 0)
			found = v;
	if (f)
		fclose(f);
	return found;
}

static bool person(const struct passwd *p)
{
	static unsigned long low, high;

	if (!high) {
		low = login_defs("UID_MIN", 1000);
		high = login_defs("UID_MAX", 60000);
	}
	// systemd-homed gives its people numbers of their own
	return ((p->pw_uid >= low && p->pw_uid <= high) || (p->pw_uid >= 60001 && p->pw_uid <= 60513)) &&
	       !strstr(p->pw_shell, "nologin") && !strstr(p->pw_shell, "/false");
}

static bool in_group(const char *user, gid_t primary, const char *group)
{
	struct group *g = getgrnam(group);

	if (!g)
		return false;
	if (g->gr_gid == primary)
		return true;
	for (char **m = g->gr_mem; *m; m++)
		if (strcmp(*m, user) == 0)
			return true;
	return false;
}

static char *user_path(sd_bus *bus, const char *name, sd_bus_error *error)
{
	sd_bus_message *reply = NULL;
	const char *path;
	char *copy = NULL;

	if (sd_bus_call_method(bus, ACCOUNTS, ACCOUNTS_PATH, ACCOUNTS, "FindUserByName", error, &reply, "s", name) >= 0 &&
	    sd_bus_message_read(reply, "o", &path) > 0)
		copy = strdup(path);
	sd_bus_message_unref(reply);
	return copy;
}

static char *text_property(sd_bus *bus, const char *path, const char *name)
{
	char *out = NULL;

	return path && sd_bus_get_property_string(bus, ACCOUNTS, path, USER_INTERFACE, name, NULL, &out) >= 0 ? out : NULL;
}

static bool administrator(sd_bus *bus, const char *path, const struct passwd *p)
{
	int32_t type;

	if (bus && path && sd_bus_get_property_trivial(bus, ACCOUNTS, path, USER_INTERFACE, "AccountType", NULL, 'i', &type) >= 0)
		return type == 1;
	return in_group(p->pw_name, p->pw_gid, "wheel") || in_group(p->pw_name, p->pw_gid, "sudo");
}

// everyone with an account, not only those AccountsService saw log in. Its own connection: a change may be waiting for
// a password on the other
static void list(pdac_message *reply)
{
	sd_bus *bus = NULL;
	struct passwd *p;

	if (sd_bus_open_system(&bus) < 0)
		bus = NULL;
	setpwent();
	while ((p = getpwent()) != NULL) {
		char *path, *real, *picture, *line = NULL;

		if (!person(p))
			continue;
		path = bus ? user_path(bus, p->pw_name, NULL) : NULL;
		real = text_property(bus, path, "RealName");
		picture = text_property(bus, path, "IconFile");
		if (!real || !*real) {
			free(real);
			// the first part of the comment field
			real = strndup(p->pw_gecos, strcspn(p->pw_gecos, ","));
		}
		if (picture && access(picture, R_OK) != 0)
			picture[0] = '\0';
		if (asprintf(&line, "%s%c%u%c%s%c%s%c%d", p->pw_name, PDAC_FIELD_SEP, (unsigned)p->pw_uid, PDAC_FIELD_SEP,
		             real && *real ? real : p->pw_name, PDAC_FIELD_SEP, picture ? picture : "", PDAC_FIELD_SEP, administrator(bus, path, p)) < 0)
			line = NULL;
		add(reply, "user", line);
		free(path);
		free(real);
		free(picture);
	}
	endpwent();
	sd_bus_flush_close_unref(bus);
}

int pdac_request(const pdac_item *items, int count, pdac_message *reply)
{
	const char *op = value(items, count, "op", NULL);

	memset(reply, 0, sizeof(*reply));
	if (!op || strcmp(op, "list") != 0)
		return -1;
	add(reply, "status", strdup("ok"));
	list(reply);
	return 0;
}

static int say(char *message, size_t len, const char *text)
{
	snprintf(message, len, "%s", text);
	return -1;
}

static int bus_error(char *message, size_t len, const sd_bus_error *error, const char *otherwise)
{
	if (error->name && (strstr(error->name, "PermissionDenied") || strstr(error->name, "NotAuthorized") || strstr(error->name, "AccessDenied") ||
	                    strstr(error->name, "InteractiveAuthorizationRequired")))
		return say(message, len, "An administrator did not allow this.");
	if (error->name && strstr(error->name, "ServiceUnknown"))
		return say(message, len, "The accounts service (AccountsService) is not installed or does not run.");
	fprintf(stderr, "accounts: %s: %s\n", error->name ? error->name : "error", error->message ? error->message : "");
	return say(message, len, error->name && strstr(error->name, "UserExists") ? "That account name is already taken." : otherwise);
}

// a method that may ask for an administrator's password
static int change(const char *path, const char *interface, const char *method, sd_bus_error *error, sd_bus_message **reply, const char *types, ...)
{
	sd_bus_message *m = NULL;
	va_list ap;
	int r = sd_bus_message_new_method_call(changes, &m, ACCOUNTS, path, interface, method);

	if (r >= 0)
		r = sd_bus_message_set_allow_interactive_authorization(m, 1);
	va_start(ap, types);
	if (r >= 0)
		r = sd_bus_message_appendv(m, types, ap);
	va_end(ap);
	if (r >= 0)
		r = sd_bus_call(changes, m, PATIENCE, error, reply);
	sd_bus_message_unref(m);
	return r;
}

// polkit's own question, for this connection
static int unlock_changes(char *message, size_t len)
{
	sd_bus_error error = SD_BUS_ERROR_NULL;
	sd_bus_message *m = NULL, *reply = NULL;
	const char *me = NULL;
	int allowed = 0, challenge = 0, r;

	r = sd_bus_get_unique_name(changes, &me);
	if (r >= 0)
		r = sd_bus_message_new_method_call(changes, &m, POLKIT, POLKIT_PATH, AUTHORITY, "CheckAuthorization");
	if (r >= 0)
		r = sd_bus_message_append(m, "(sa{sv})sa{ss}us", "system-bus-name", 1, "name", "s", me, ADMINISTRATION, 0, 1u, "");
	if (r >= 0)
		r = sd_bus_call(changes, m, PATIENCE, &error, &reply);
	if (r >= 0)
		r = sd_bus_message_enter_container(reply, 'r', "bba{ss}");
	if (r >= 0)
		r = sd_bus_message_read(reply, "bb", &allowed, &challenge);
	sd_bus_message_unref(m);
	sd_bus_message_unref(reply);
	if (r < 0)
		r = bus_error(message, len, &error, "The authorization service (polkit) does not answer.");
	else if (allowed)
		r = 0;
	else
		r = say(message, len, challenge ? "Nothing here can ask for an administrator's password." : "An administrator did not allow this.");
	sd_bus_error_free(&error);
	return r;
}

// ends what unlock_changes was given, before it runs out by itself
static void lock_changes(void)
{
	sd_bus_message *reply = NULL;
	char *session = NULL, *ids[32];
	const char *id, *action;
	int n = 0;

	if ((getenv("XDG_SESSION_ID") ? !(session = strdup(getenv("XDG_SESSION_ID"))) : sd_pid_get_session(0, &session) < 0))
		return;
	if (sd_bus_call_method(changes, POLKIT, POLKIT_PATH, AUTHORITY, "EnumerateTemporaryAuthorizations", NULL, &reply, "(sa{sv})",
	                       "unix-session", 1, "session-id", "s", session) >= 0 &&
	    sd_bus_message_enter_container(reply, 'a', "(ss(sa{sv})tt)") > 0) {
		while (n < 32 && sd_bus_message_enter_container(reply, 'r', "ss(sa{sv})tt") > 0) {
			if (sd_bus_message_read(reply, "ss", &id, &action) > 0 && strcmp(action, ADMINISTRATION) == 0)
				ids[n++] = strdup(id);
			sd_bus_message_skip(reply, "(sa{sv})tt");
			sd_bus_message_exit_container(reply);
		}
	}
	sd_bus_message_unref(reply);
	while (n-- > 0) {
		sd_bus_call_method(changes, POLKIT, POLKIT_PATH, AUTHORITY, "RevokeTemporaryAuthorizationById", NULL, NULL, "s", ids[n]);
		free(ids[n]);
	}
	free(session);
}

static bool valid_name(const char *name)
{
	size_t n = strlen(name);

	// what useradd takes: it refuses capitals and a digit in front
	return n > 0 && n <= 32 && (name[0] == '_' || (name[0] >= 'a' && name[0] <= 'z')) &&
	       strspn(name, "abcdefghijklmnopqrstuvwxyz0123456789._-") == n;
}

static int set_password(const char *path, const char *password, sd_bus_error *error)
{
	struct crypt_data *data = calloc(1, sizeof(*data));
	// yescrypt, as passwd on this system, with a salt from the kernel
	char *salt = crypt_gensalt_ra("$y$", 0, NULL, 0), *hash = data && salt ? crypt_r(password, salt, data) : NULL;
	int r = hash && hash[0] != '*' ? change(path, USER_INTERFACE, "SetPassword", error, NULL, "ss", hash, "") : -EINVAL;

	if (data)
		explicit_bzero(data, sizeof(*data));
	free(data);
	free(salt);
	return r;
}

// passwd in a terminal of its own, fed the old password and the new one twice
static int own_password(const char *old, const char *new, char *message, size_t len)
{
	const char *answers[] = { old, new, new };
	char said[4096] = "";
	size_t used = 0, seen = 0;
	int terminal, status = -1, asked = 0;
	time_t end = time(NULL) + 60;
	pid_t pid = forkpty(&terminal, NULL, NULL, NULL);

	if (pid < 0)
		return say(message, len, "The password could not be saved.");
	if (pid == 0) {
		setenv("LC_ALL", "C", 1);
		execl("/usr/bin/passwd", "passwd", (char *)NULL);
		_exit(127);
	}
	fcntl(terminal, F_SETFD, FD_CLOEXEC);
	for (;;) {
		struct pollfd p = { terminal, POLLIN, 0 };
		ssize_t n;

		if (time(NULL) > end) {
			kill(pid, SIGKILL);
			break;
		}
		if (poll(&p, 1, 500) <= 0)
			continue;
		n = read(terminal, said + used, sizeof(said) - 1 - used);
		if (n <= 0)
			break;
		used += (size_t)n;
		said[used] = '\0';
		// a prompt ends its text with ": " and no new line
		if (used - seen > 2 && strcmp(said + used - 2, ": ") == 0 && strcasestr(said + seen, "password")) {
			seen = used;
			// asked for more than three: the new one was refused and passwd starts over
			if (asked == 3) {
				kill(pid, SIGKILL);
				break;
			}
			// readable input is thrown away while the terminal changes its mode for the answer
			usleep(50000);
			dprintf(terminal, "%s\n", answers[asked++]);
		}
		if (used == sizeof(said) - 1)
			used = seen = 0;
	}
	while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
		;
	close(terminal);
	if (WIFEXITED(status) && WEXITSTATUS(status) == 0)
		return 0;
	if (asked < 2)
		return say(message, len, "The old password is incorrect.");
	// pwquality and pam_unix say why
	char *why = strstr(said, "BAD PASSWORD: ");
	if (!why && !(why = strcasestr(said, "you must")) && !(why = strcasestr(said, "password is too")))
		return say(message, len, "The password could not be saved.");
	if (strncmp(why, "BAD", 3) == 0)
		why += 14;
	why[strcspn(why, "\r\n")] = '\0';
	return say(message, len, why);
}

// AccountsService takes a file it can read. It copies it at once
static int set_picture(const char *path, const char *data, size_t size, char *message, size_t len)
{
	sd_bus_error error = SD_BUS_ERROR_NULL;
	const char *dir = getenv("XDG_RUNTIME_DIR");
	char file[256];
	int fd, r;

	snprintf(file, sizeof(file), "%s/argon-picture-XXXXXX", dir ? dir : "/tmp");
	if ((fd = mkostemp(file, O_CLOEXEC)) < 0)
		return say(message, len, "The picture could not be saved.");
	fchmod(fd, 0644);
	r = write(fd, data, size) == (ssize_t)size ? 0 : -EIO;
	close(fd);
	if (r == 0)
		r = change(path, USER_INTERFACE, "SetIconFile", &error, NULL, "s", file);
	unlink(file);
	if (r < 0)
		r = bus_error(message, len, &error, "The picture could not be saved.");
	else
		r = 0;
	sd_bus_error_free(&error);
	return r;
}

static bool another_administrator(const char *besides)
{
	struct passwd *p;
	bool found = false;

	setpwent();
	while (!found && (p = getpwent()) != NULL)
		if (person(p) && strcmp(p->pw_name, besides) != 0) {
			char *path = user_path(changes, p->pw_name, NULL);

			found = administrator(changes, path, p);
			free(path);
		}
	endpwent();
	return found;
}

static int perform(const pdac_item *items, int count, char *message, size_t len)
{
	const char *op = value(items, count, "op", NULL), *user = value(items, count, "user", NULL);
	const char *password = value(items, count, strcmp(op, "add") == 0 ? "password" : "new", NULL), *data;
	sd_bus_error error = SD_BUS_ERROR_NULL;
	struct passwd *p, found;
	char names[1024], *path = NULL;
	size_t size;
	int r = -1;

	if (strcmp(op, "check") == 0)
		return unlock_changes(message, len);
	if (strcmp(op, "lock") == 0) {
		lock_changes();
		return 0;
	}
	if (!user)
		return say(message, len, "The request is missing a value.");

	if (strcmp(op, "add") == 0) {
		const char *real = value(items, count, "realname", NULL), *admin = value(items, count, "admin", NULL), *made;
		sd_bus_message *reply = NULL;

		if (!valid_name(user))
			return say(message, len, "An account name starts with a small letter and uses small letters, digits, '.', '_' and '-' only.");
		if (!password || strlen(password) < MIN_PASSWORD)
			return say(message, len, "The password is too short.");
		if (real && strpbrk(real, ":\n"))
			return say(message, len, "A full name cannot hold ':' or line breaks.");
		if (getpwnam(user))
			return say(message, len, "That account name is already taken.");
		r = change(ACCOUNTS_PATH, ACCOUNTS, "CreateUser", &error, &reply, "ssi", user, real ? real : user, admin && strcmp(admin, "1") == 0);
		if (r < 0) {
			r = bus_error(message, len, &error, "The account could not be created.");
		} else {
			r = sd_bus_message_read(reply, "o", &made);
			if (r > 0)
				r = set_password(made, password, &error);
			if (r < 0) {
				// an account nobody can log in to is no use
				r = bus_error(message, len, &error, "The account could not be created.");
				if ((p = getpwnam(user)) != NULL)
					change(ACCOUNTS_PATH, ACCOUNTS, "DeleteUser", NULL, NULL, "xb", (int64_t)p->pw_uid, 1);
			} else {
				r = 0;
			}
		}
		sd_bus_message_unref(reply);
		sd_bus_error_free(&error);
		return r;
	}

	if (getpwnam_r(user, &found, names, sizeof(names), &p) != 0 || !p)
		return say(message, len, "There is no such user.");
	if (strcmp(op, "passwd") == 0) {
		const char *old = value(items, count, "old", NULL);

		if (!password || strlen(password) < MIN_PASSWORD)
			return say(message, len, "The new password is too short.");
		if (strpbrk(password, "\r\n"))
			return say(message, len, "The password could not be saved.");
		if (old && p->pw_uid == getuid())
			return strpbrk(old, "\r\n") ? say(message, len, "The old password is incorrect.") : own_password(old, password, message, len);
	}
	if (!(path = user_path(changes, user, &error))) {
		r = bus_error(message, len, &error, "There is no such user.");
	} else if (strcmp(op, "passwd") == 0) {
		r = set_password(path, password, &error) < 0 ? bus_error(message, len, &error, "The password could not be saved.") : 0;
	} else if (strcmp(op, "delete") == 0) {
		const char *home = value(items, count, "removehome", NULL);

		if (p->pw_uid == getuid())
			r = say(message, len, "You can't delete the account you are logged in with.");
		else if (administrator(changes, path, p) && !another_administrator(user))
			r = say(message, len, "The last administrator can't be deleted.");
		else if (change(ACCOUNTS_PATH, ACCOUNTS, "DeleteUser", &error, NULL, "xb", (int64_t)p->pw_uid, home && strcmp(home, "1") == 0) < 0)
			r = bus_error(message, len, &error, "The account could not be deleted.");
		else
			r = 0;
	} else if (strcmp(op, "admin") == 0) {
		const char *on = value(items, count, "on", NULL);
		int32_t type = on && strcmp(on, "1") == 0;

		if (!type && !another_administrator(user))
			r = say(message, len, "At least one administrator has to stay.");
		else
			r = change(path, USER_INTERFACE, "SetAccountType", &error, NULL, "i", type) < 0
			        ? bus_error(message, len, &error, "The admin group could not be changed.") : 0;
	} else if (strcmp(op, "picture") == 0 && (data = value(items, count, "data", &size)) != NULL) {
		r = set_picture(path, data, size, message, len);
	} else {
		r = say(message, len, "The account service doesn't know that operation.");
	}
	free(path);
	sd_bus_error_free(&error);
	return r;
}

int pdac_call(const pdac_item *items, int count, char *message, size_t len)
{
	int r;

	if (!value(items, count, "op", NULL))
		return say(message, len, "The request names no operation.");
	pthread_mutex_lock(&lock);
	// a connection the bus closed meanwhile is opened again
	if (changes && sd_bus_is_open(changes) <= 0) {
		sd_bus_close_unref(changes);
		changes = NULL;
	}
	if (!changes && (r = sd_bus_open_system(&changes)) < 0) {
		changes = NULL;
		r = say(message, len, "The system bus can't be reached.");
	} else {
		r = perform(items, count, message, len);
	}
	pthread_mutex_unlock(&lock);
	return r;
}
