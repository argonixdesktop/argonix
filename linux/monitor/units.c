// units.c - systemd's services, of the computer and of the person
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "units.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <systemd/sd-bus.h>

#define NAME "org.freedesktop.systemd1"
#define PATH "/org/freedesktop/systemd1"
#define MANAGER "org.freedesktop.systemd1.Manager"
// time to type a password
#define PATIENCE (5 * 60 * 1000000ull)

static int by_name(const void *a, const void *b)
{
    return strcmp(((const struct unit *)a)->name, ((const struct unit *)b)->name);
}

static bool is_service(const char *name)
{
    size_t n = strlen(name);

    return n > 8 && strcmp(name + n - 8, ".service") == 0;
}

static struct unit *more(struct unit **list, int *count, int *room)
{
    if (*count == *room) {
        *room = *room * 2 + 128;
        *list = realloc(*list, *room * sizeof(**list));
    }
    memset(&(*list)[*count], 0, sizeof(**list));
    return &(*list)[(*count)++];
}

int units_list(bool own, struct unit **out, int *count)
{
    sd_bus *bus = NULL;
    sd_bus_message *reply = NULL;
    struct unit *list = NULL, *u;
    const char *name, *about, *load, *active, *sub, *state;
    int n = 0, loaded, room = 0, r;

    *out = NULL;
    *count = 0;
    if ((r = own ? sd_bus_open_user(&bus) : sd_bus_open_system(&bus)) < 0)
        return r;
    if ((r = sd_bus_call_method(bus, NAME, PATH, MANAGER, "ListUnits", NULL, &reply, NULL)) < 0 ||
        (r = sd_bus_message_enter_container(reply, 'a', "(ssssssouso)")) < 0)
        goto end;
    while ((r = sd_bus_message_read(reply, "(ssssssouso)", &name, &about, &load, &active, &sub, NULL, NULL, NULL, NULL, NULL)) > 0) {
        // one that others only name and nobody installed is no service
        if (!is_service(name) || strcmp(load, "not-found") == 0)
            continue;
        u = more(&list, &n, &room);
        snprintf(u->name, sizeof(u->name), "%s", name);
        snprintf(u->about, sizeof(u->about), "%s", about);
        snprintf(u->active, sizeof(u->active), "%s", active);
        snprintf(u->sub, sizeof(u->sub), "%s", sub);
    }
    if (r < 0)
        goto end;
    reply = sd_bus_message_unref(reply);
    if (n > 0)
        qsort(list, n, sizeof(*list), by_name);
    loaded = n;
    if ((r = sd_bus_call_method(bus, NAME, PATH, MANAGER, "ListUnitFiles", NULL, &reply, NULL)) < 0 ||
        (r = sd_bus_message_enter_container(reply, 'a', "(ss)")) < 0)
        goto end;
    while ((r = sd_bus_message_read(reply, "(ss)", &name, &state)) > 0) {
        struct unit key;

        name = strrchr(name, '/') != NULL ? strrchr(name, '/') + 1 : name;
        // a template is started with something after its @ only, an alias is another service's second name
        if (!is_service(name) || strstr(name, "@.") != NULL || strcmp(state, "alias") == 0)
            continue;
        snprintf(key.name, sizeof(key.name), "%s", name);
        u = loaded > 0 ? bsearch(&key, list, loaded, sizeof(*list), by_name) : NULL;
        if (u == NULL) {
            u = more(&list, &n, &room);
            snprintf(u->name, sizeof(u->name), "%s", name);
            snprintf(u->active, sizeof(u->active), "inactive");
            snprintf(u->sub, sizeof(u->sub), "dead");
        }
        snprintf(u->file, sizeof(u->file), "%s", state);
    }
    if (n > 0)
        qsort(list, n, sizeof(*list), by_name);
end:
    sd_bus_message_unref(reply);
    sd_bus_flush_close_unref(bus);
    if (r < 0) {
        free(list);
        return r;
    }
    *out = list;
    *count = n;
    return 0;
}

int units_detail(bool own, const char *name, struct unit_detail *out)
{
    sd_bus *bus = NULL;
    sd_bus_message *reply = NULL;
    const char *path;
    char *file = NULL;
    uint32_t pid = 0;
    int r;

    memset(out, 0, sizeof(*out));
    if ((r = own ? sd_bus_open_user(&bus) : sd_bus_open_system(&bus)) < 0)
        return r;
    // LoadUnit answers for one that is not running too
    if ((r = sd_bus_call_method(bus, NAME, PATH, MANAGER, "LoadUnit", NULL, &reply, "s", name)) >= 0 && (r = sd_bus_message_read(reply, "o", &path)) >= 0) {
        sd_bus_get_property_trivial(bus, NAME, path, NAME ".Service", "MainPID", NULL, 'u', &pid);
        sd_bus_get_property_trivial(bus, NAME, path, NAME ".Service", "MemoryCurrent", NULL, 't', &out->memory);
        sd_bus_get_property_trivial(bus, NAME, path, NAME ".Unit", "ActiveEnterTimestamp", NULL, 't', &out->since);
        if (sd_bus_get_property_string(bus, NAME, path, NAME ".Unit", "FragmentPath", NULL, &file) >= 0)
            snprintf(out->path, sizeof(out->path), "%s", file);
        free(file);
        out->pid = pid;
        // all ones: it is not counted
        if (out->memory == UINT64_MAX)
            out->memory = 0;
    }
    sd_bus_message_unref(reply);
    sd_bus_flush_close_unref(bus);
    return r < 0 ? r : 0;
}

int units_do(bool own, const char *what, const char *name, char *why, size_t size)
{
    sd_bus *bus = NULL;
    sd_bus_message *call = NULL;
    sd_bus_error error = SD_BUS_ERROR_NULL;
    int r;

    why[0] = 0;
    if ((r = own ? sd_bus_open_user(&bus) : sd_bus_open_system(&bus)) < 0)
        goto end;
    if ((r = sd_bus_message_new_method_call(bus, &call, NAME, PATH, MANAGER, what)) < 0 ||
        (r = sd_bus_message_set_allow_interactive_authorization(call, true)) < 0)
        goto end;
    if (strcmp(what, "EnableUnitFiles") == 0)
        r = sd_bus_message_append(call, "asbb", 1, name, false, false);
    else if (strcmp(what, "DisableUnitFiles") == 0)
        r = sd_bus_message_append(call, "asb", 1, name, false);
    else
        r = sd_bus_message_append(call, "ss", name, "replace");
    if (r < 0 || (r = sd_bus_call(bus, call, PATIENCE, &error, NULL)) < 0)
        goto end;
    // what was enabled counts from the next time systemd reads its files, this makes it now
    if (strstr(what, "UnitFiles") != NULL) {
        sd_bus_message *again = NULL;

        if (sd_bus_message_new_method_call(bus, &again, NAME, PATH, MANAGER, "Reload") >= 0 &&
            sd_bus_message_set_allow_interactive_authorization(again, true) >= 0)
            r = sd_bus_call(bus, again, PATIENCE, &error, NULL);
        sd_bus_message_unref(again);
    }
end:
    if (r < 0)
        snprintf(why, size, "%s", error.message != NULL ? error.message : strerror(-r));
    sd_bus_error_free(&error);
    sd_bus_message_unref(call);
    sd_bus_flush_close_unref(bus);
    return r < 0 ? r : 0;
}
