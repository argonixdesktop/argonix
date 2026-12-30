// filewalk.c - looks for names below a folder, nearest first
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include "filewalk.h"
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

struct folder {
	struct folder *next;
	char path[];
};

static bool ascii(const char *s)
{
	for (; *s; s++)
		if ((unsigned char)*s >= 0x80)
			return false;
	return true;
}

static bool wanted(const filewalk *w, const char *name)
{
	if (!w->ascii || !ascii(name))
		return w->matches(w->data, name);
	for (int i = 0; i < w->word_count; i++)
		if (!strcasestr(name, w->words[i]))
			return false;
	return true;
}

static bool kernels_own(const char *path)
{
	static const char *const own[] = { "/proc", "/sys", "/dev", "/run" };

	for (size_t i = 0; i < sizeof(own) / sizeof(own[0]); i++)
		if (strcmp(path, own[i]) == 0)
			return true;
	return false;
}

static struct folder *folder(const char *parent, const char *name)
{
	size_t p = strlen(parent), n = strlen(name);
	struct folder *f = malloc(sizeof(*f) + p + n + 2);

	if (!f)
		return NULL;
	f->next = NULL;
	memcpy(f->path, parent, p);
	if (n && p && parent[p - 1] != '/')
		f->path[p++] = '/';
	memcpy(f->path + p, name, n + 1);
	return f;
}

void filewalk_run(const filewalk *w, const char *root)
{
	struct folder *first = folder(root, ""), *last = first, *next;
	bool going = true;

	for (; first; free(first), first = next) {
		DIR *dir = going ? opendir(first->path) : NULL;
		struct dirent *e;

		while (dir && going && (e = readdir(dir))) {
			size_t len = strlen(e->d_name);
			bool is_dir = e->d_type == DT_DIR;
			struct stat st;

			if (atomic_load(w->stop)) {
				going = false;
				break;
			}
			if (e->d_name[0] == '.')
				continue;
			// some file systems do not say in the listing
			if (e->d_type == DT_UNKNOWN)
				is_dir = fstatat(dirfd(dir), e->d_name, &st, AT_SYMLINK_NOFOLLOW) == 0 && S_ISDIR(st.st_mode);
			if (wanted(w, e->d_name) && !w->found(w->data, first->path, e->d_name, is_dir))
				going = false;
			if (going && is_dir && !(len > 4 && strcmp(e->d_name + len - 4, ".app") == 0)) {
				struct folder *f = folder(first->path, e->d_name);

				if (f && kernels_own(f->path)) {
					free(f);
				} else if (f) {
					last->next = f;
					last = f;
				}
			}
		}
		if (dir) {
			closedir(dir);
			w->folder_done(w->data);
		}
		next = first->next;
	}
}
