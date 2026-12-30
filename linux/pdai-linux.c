// pdai-linux.c - Finder's changes to /Applications on Linux
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// /Applications is part of the installed package there, which the package manager owns: a bundle copied into it or
// removed behind its back would be undone or break the next update, so the change is refused rather than forced
#include "pdai.h"
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int
pdai_needs_helper(const char *dir)
{
	char real[PATH_MAX], apps[PATH_MAX];

	return realpath(dir, real) && realpath(PDAI_ROOT, apps) && strcmp(real, apps) == 0 && access(real, W_OK) != 0;
}

void
pdai_temp_path(const char *dest, char *out, size_t len)
{
	snprintf(out, len, "%s", dest);
}

int pdai_open(pdai_session **session) { *session = NULL; return EPERM; }
int pdai_copy(pdai_session *session, const char *src, const char *dest) { (void)session, (void)src, (void)dest; return EPERM; }
int pdai_remove(pdai_session *session, const char *path) { (void)session, (void)path; return EPERM; }
void pdai_close(pdai_session *session) { (void)session; }
