// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <stdio.h>
int sysctlbyname(const char *, void *, unsigned long *, void *, unsigned long);
int main(void) { char a[256] = "", b[256] = "none"; unsigned long n = 256; sysctlbyname("hw.model", a, &n, 0, 0); n = 256; sysctlbyname("hw.argon.board", b, &n, 0, 0); printf("model: %s | motherboard: %s\n", a, b); }
