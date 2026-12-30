// filewalk.h - looks for names below a folder, nearest first
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef FILEWALK_H
#define FILEWALK_H
#include <stdatomic.h>
#include <stdbool.h>

// a name that is not plain ASCII is compared by the caller, who knows about accents and capitals of all languages
typedef struct filewalk {
	const char *const *words; // all have to be in the name
	int word_count;
	bool ascii; // whether the words are plain ASCII
	atomic_bool *stop;
	bool (*matches)(void *data, const char *name);
	// false ends the walk. dir: a folder that is not a link
	bool (*found)(void *data, const char *folder, const char *name, bool dir);
	// a folder is through, whether or not something was found in it
	void (*folder_done)(void *data);
	void *data;
} filewalk;

// hidden items, the insides of .app bundles and the kernel's own folders are left out, links are not followed
void filewalk_run(const filewalk *walk, const char *root);
#endif
