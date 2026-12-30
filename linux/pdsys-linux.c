// pdsys-linux.c - Settings' system-wide changes on Linux, each through the service that owns it and its polkit rules
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// PureDarwin's pdsys.c asks its own root helper. Here the time zone goes to timedated, whose polkit action brings up the
// session's password dialog. Argon's own preferences belong to the user, so they are never asked for this way
#include "pdsys.h"
#include <errno.h>
#include <spawn.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

int
pdsys_set(const char *file, const char *key, const char *value)
{
	char *argv[] = { "timedatectl", "set-timezone", "--", (char *)value, NULL };
	int status, err;
	pid_t pid;

	if (strcmp(file, "/etc/localtime") != 0 || strcmp(key, "TZ") != 0)
		return EPERM;
	if ((err = posix_spawnp(&pid, argv[0], NULL, NULL, argv, environ)) != 0)
		return err;
	while (waitpid(pid, &status, 0) < 0)
		if (errno != EINTR)
			return errno;
	return WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : EAUTH;
}

int
pdsys_set_as(const char *file, const char *key, const char *value, const char *user, const char *password)
{
	(void)file, (void)key, (void)value, (void)user, (void)password;
	return ENOTSUP;
}
