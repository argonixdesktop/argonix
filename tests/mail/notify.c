// A notification server for notify.py: prints what it is asked to show, and sends the signals it reads: NAME ID TEXT
// Copyright (c) 2026 The Argonix contributors, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <systemd/sd-bus.h>
#define N "org.freedesktop.Notifications"
#define P "/org/freedesktop/Notifications"
static uint32_t last = 40;
static int notify(sd_bus_message *m, void *d, sd_bus_error *e)
{
	const char *app, *icon, *title, *body, *s, *k; uint32_t old; int wait; (void)d; (void)e;
	sd_bus_message_read(m, "susss", &app, &old, &icon, &title, &body); printf("%s\t%u\t%s\t%s\t%s\t", app, old, icon, title, body);
	sd_bus_message_enter_container(m, 'a', "s"); while (sd_bus_message_read(m, "s", &s) > 0) printf("%s,", s); sd_bus_message_exit_container(m); printf("\t");
	sd_bus_message_enter_container(m, 'a', "{sv}"); while (sd_bus_message_read(m, "{sv}", &k, "s", &s) > 0) printf("%s=%s,", k, s); sd_bus_message_exit_container(m);
	sd_bus_message_read(m, "i", &wait); printf("\t%d\n", wait); fflush(stdout); return sd_bus_reply_method_return(m, "u", ++last);
}
static const sd_bus_vtable table[] = { SD_BUS_VTABLE_START(0), SD_BUS_METHOD("Notify", "susssasa{sv}i", "u", notify, SD_BUS_VTABLE_UNPRIVILEGED), SD_BUS_VTABLE_END };
int main(void)
{
	sd_bus *b; char line[4096], name[64], text[4000]; unsigned id;
	if (sd_bus_open_user(&b) < 0 || sd_bus_add_object_vtable(b, NULL, P, N, table, NULL) < 0 || sd_bus_request_name(b, N, 0) < 0) return 1;
	puts("ready"); fflush(stdout);
	for (;;) {
		struct pollfd p[2] = { { 0, POLLIN, 0 }, { sd_bus_get_fd(b), POLLIN, 0 } };
		while (sd_bus_process(b, NULL) > 0);
		poll(p, 2, -1);
		if (p[0].revents) { ssize_t n = read(0, line, sizeof(line) - 1); if (n <= 0) return 0; line[n] = 0; if (sscanf(line, "%63s %u %3999[^\t]", name, &id, text) == 3) { char *t = strchr(text, '|'); if (t) *t = '\n'; sd_bus_emit_signal(b, P, N, name, "us", id, text); sd_bus_flush(b); } }
	}
}
