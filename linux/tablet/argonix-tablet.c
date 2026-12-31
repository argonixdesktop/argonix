// argonix-tablet - the on-screen keyboard, and the display that turns with the computer, for tablets without their keyboard.
// The compositor says when that is (pd-tablet-v1). On other computers it runs once the keyboard was turned on in Settings, Accessibility
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <cairo.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <linux/input-event-codes.h>
#include <math.h>
#include <poll.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

#include "pd-tablet-v1-client-protocol.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

#define UNITS 15.0
#define ROWS 5
#define GAP 6.0
#define BUTTON 64
#define FINGERS 10
#define KEYS 80

enum { HIDE = 1000 };
enum look { NOTHING, OPENER, KEYBOARD };

struct key {
    int code;
    double units;
    const char *label;
    // laid out: which row, and the place from 0 to UNITS
    int row;
    double at;
    int fingers;
};

struct output {
    struct wl_output *proxy;
    uint32_t name;
    bool built_in, main;
    int scale;
    struct output *next;
};

struct picture {
    struct wl_buffer *buffer;
    void *data;
    size_t size;
    bool busy;
};

static struct wl_display *display;
static struct wl_compositor *compositor;
static struct wl_shm *shm;
static struct wl_seat *seat;
static struct wl_keyboard *keyboard;
static struct wl_pointer *pointer;
static struct wl_touch *touch;
static struct zwlr_layer_shell_v1 *shell;
static struct pd_tablet_v1 *tablet;
static struct output *outputs;

static struct wl_surface *surface;
static struct zwlr_layer_surface_v1 *layer;
static struct output *shown_on;
static struct picture pictures[2];
static enum look look;
static int width, height, scale = 1;
static bool configured, dirty;

static struct xkb_context *xkb;
static struct xkb_keymap *keymap;
static struct xkb_state *xkb_state;

static bool wanted_now, in_tablet, can_turn, locked, open_wanted, always_open;
static struct key keys[KEYS];
static int key_count;
// shift, control and so on: a tap is for the next key, a second one keeps it down, a third lets go
static struct { int code; enum { UP, ONCE, KEPT } state; } mods[] = {
    { KEY_LEFTSHIFT, UP }, { KEY_LEFTCTRL, UP }, { KEY_LEFTMETA, UP }, { KEY_LEFTALT, UP }, { KEY_RIGHTALT, UP },
};
#define MODS (int)(sizeof(mods) / sizeof(mods[0]))
static struct { bool down; int32_t id; struct key *key; } fingers[FINGERS + 1];
static double pointer_x, pointer_y;

// ---- typing

static void send(int code, bool down) {
    pd_tablet_v1_key(tablet, (uint32_t)code, down);
    if (xkb_state)
        xkb_state_update_key(xkb_state, (xkb_keycode_t)code + 8, down ? XKB_KEY_DOWN : XKB_KEY_UP);
}

static int mod_of(int code) {
    if (code == KEY_RIGHTSHIFT)
        code = KEY_LEFTSHIFT;
    for (int i = 0; i < MODS; i++)
        if (mods[i].code == code)
            return i;
    return -1;
}

static void press(struct key *key) {
    int mod = mod_of(key->code);

    dirty = true;
    if (key->fingers++ > 0 || key->code == HIDE)
        return;
    if (mod < 0) {
        send(key->code, true);
        return;
    }
    mods[mod].state = (mods[mod].state + 1) % 3;
    if (mods[mod].state != KEPT)
        send(mods[mod].code, mods[mod].state == ONCE);
}

static void let_go(struct key *key, bool meant) {
    dirty = true;
    if (key->fingers == 0 || --key->fingers > 0)
        return;
    if (key->code == HIDE) {
        if (meant)
            open_wanted = false;
        return;
    }
    if (mod_of(key->code) >= 0)
        return;
    send(key->code, false);
    for (int i = 0; i < MODS; i++) {
        if (mods[i].state == ONCE) {
            mods[i].state = UP;
            send(mods[i].code, false);
        }
    }
}

static void let_all_go(void) {
    for (int i = 0; i <= FINGERS; i++)
        fingers[i].down = false, fingers[i].key = NULL;
    for (int i = 0; i < key_count; i++) {
        if (keys[i].fingers > 0 && keys[i].code != HIDE && mod_of(keys[i].code) < 0)
            send(keys[i].code, false);
        keys[i].fingers = 0;
    }
    for (int i = 0; i < MODS; i++) {
        if (mods[i].state != UP)
            send(mods[i].code, false);
        mods[i].state = UP;
    }
}

// ---- the keys

static void add(int *row, double *at, int code, double units, const char *label) {
    if (key_count < KEYS)
        keys[key_count++] = (struct key){ .code = code, .units = units, .label = label, .row = *row, .at = *at };
    *at += units;
    if (*at > UNITS - 0.01)
        *at = 0, (*row)++;
}

static void add_run(int *row, double *at, int first, int last) {
    for (int code = first; code <= last; code++)
        add(row, at, code, 1, NULL);
}

static void lay_out(void) {
    xkb_keysym_t extra = keymap && xkb_state ? xkb_state_key_get_one_sym(xkb_state, KEY_102ND + 8) : XKB_KEY_NoSymbol;
    // European keyboards have a key more next to Shift. Others have < there too, which they also have on the comma
    bool wide = extra != XKB_KEY_NoSymbol && xkb_state_key_get_one_sym(xkb_state, KEY_Z + 8) != XKB_KEY_z;
    int row = 0;
    double at = 0;

    key_count = 0;
    add(&row, &at, KEY_ESC, 1, "esc");
    add(&row, &at, KEY_GRAVE, 1, NULL);
    add_run(&row, &at, KEY_1, KEY_EQUAL);
    add(&row, &at, KEY_BACKSPACE, 1, "⌫");
    add(&row, &at, KEY_TAB, 1.5, "tab");
    add_run(&row, &at, KEY_Q, KEY_RIGHTBRACE);
    add(&row, &at, KEY_BACKSLASH, 1.5, NULL);
    add(&row, &at, KEY_CAPSLOCK, 1.75, "caps");
    add_run(&row, &at, KEY_A, KEY_APOSTROPHE);
    add(&row, &at, KEY_ENTER, 2.25, "return");
    add(&row, &at, KEY_LEFTSHIFT, wide ? 1.25 : 2.25, "shift");
    if (wide)
        add(&row, &at, KEY_102ND, 1, NULL);
    add_run(&row, &at, KEY_Z, KEY_SLASH);
    add(&row, &at, KEY_RIGHTSHIFT, 2.75, "shift");
    add(&row, &at, KEY_LEFTCTRL, 1.25, "ctrl");
    add(&row, &at, KEY_LEFTMETA, 1.25, "super");
    add(&row, &at, KEY_LEFTALT, 1.25, "alt");
    add(&row, &at, KEY_SPACE, 5, "");
    add(&row, &at, KEY_RIGHTALT, 1.25, "alt gr");
    add(&row, &at, KEY_LEFT, 1, "←");
    add(&row, &at, KEY_DOWN, 1, "↓");
    add(&row, &at, KEY_UP, 1, "↑");
    add(&row, &at, KEY_RIGHT, 1, "→");
    add(&row, &at, HIDE, 1, NULL);
}

static void place(const struct key *key, double *x, double *y, double *w, double *h) {
    double unit = (width - GAP) / UNITS, line = (height - GAP) / ROWS;

    *x = GAP / 2 + key->at * unit + GAP / 2;
    *y = GAP / 2 + key->row * line + GAP / 2;
    *w = key->units * unit - GAP;
    *h = line - GAP;
}

static struct key *key_at(double x, double y) {
    // the gaps belong to the keys next to them
    double unit = (width - GAP) / UNITS, line = (height - GAP) / ROWS, at = (x - GAP / 2) / unit;
    int row = (int)((y - GAP / 2) / line);

    at = at < 0 ? 0 : at > UNITS - 0.01 ? UNITS - 0.01 : at;
    row = row < 0 ? 0 : row >= ROWS ? ROWS - 1 : row;
    for (int i = 0; i < key_count; i++)
        if (keys[i].row == row && at >= keys[i].at && at < keys[i].at + keys[i].units)
            return &keys[i];
    return NULL;
}

// ---- drawing

static void rounded(cairo_t *c, double x, double y, double w, double h, double r) {
    cairo_new_sub_path(c);
    cairo_arc(c, x + w - r, y + r, r, -M_PI / 2, 0);
    cairo_arc(c, x + w - r, y + h - r, r, 0, M_PI / 2);
    cairo_arc(c, x + r, y + h - r, r, M_PI / 2, M_PI);
    cairo_arc(c, x + r, y + r, r, M_PI, 3 * M_PI / 2);
    cairo_close_path(c);
}

// a small keyboard, with an arrow below it when it is for putting the keyboard away
static void symbol(cairo_t *c, double x, double y, double size, bool away) {
    double w = size, h = size * 0.62;

    y -= away ? size * 0.12 : 0;
    cairo_set_line_width(c, size * 0.06);
    rounded(c, x - w / 2, y - h / 2, w, h, size * 0.1);
    cairo_stroke(c);
    for (int row = 0; row < 2; row++)
        for (int i = 0; i < 5; i++)
            cairo_rectangle(c, x - w * 0.36 + i * w * 0.16, y - h * 0.28 + row * h * 0.24, w * 0.08, w * 0.08);
    cairo_rectangle(c, x - w * 0.2, y + h * 0.2, w * 0.4, w * 0.08);
    cairo_fill(c);
    if (away) {
        cairo_move_to(c, x - size * 0.14, y + h / 2 + size * 0.14);
        cairo_line_to(c, x, y + h / 2 + size * 0.26);
        cairo_line_to(c, x + size * 0.14, y + h / 2 + size * 0.14);
        cairo_stroke(c);
    }
}

static void centered(cairo_t *c, const char *text, double x, double y, double size, double room) {
    cairo_text_extents_t t;

    cairo_set_font_size(c, size);
    cairo_text_extents(c, text, &t);
    if (t.width > room && t.width > 0) {
        cairo_set_font_size(c, size * room / t.width);
        cairo_text_extents(c, text, &t);
    }
    cairo_font_extents_t f;
    cairo_font_extents(c, &f);
    cairo_move_to(c, x - t.width / 2 - t.x_bearing, y + (f.ascent - f.descent) / 2);
    cairo_show_text(c, text);
}

static const char *dead(xkb_keysym_t sym) {
    switch (sym) {
    case XKB_KEY_dead_grave: return "`";
    case XKB_KEY_dead_acute: return "´";
    case XKB_KEY_dead_circumflex: return "^";
    case XKB_KEY_dead_tilde: return "~";
    case XKB_KEY_dead_diaeresis: return "¨";
    case XKB_KEY_dead_cedilla: return "¸";
    case XKB_KEY_dead_caron: return "ˇ";
    case XKB_KEY_dead_abovering: return "°";
    default: return "";
    }
}

static void label_of(const struct key *key, char *text, size_t size) {
    xkb_keysym_t sym;

    text[0] = 0;
    if (key->label) {
        snprintf(text, size, "%s", key->label);
        return;
    }
    if (!xkb_state)
        return;
    sym = xkb_state_key_get_one_sym(xkb_state, (xkb_keycode_t)key->code + 8);
    uint32_t point = xkb_keysym_to_utf32(sym);
    if (point > 32 && point != 127)
        xkb_keysym_to_utf8(sym, text, size);
    else
        snprintf(text, size, "%s", dead(sym));
}

static void draw_keyboard(cairo_t *c) {
    cairo_set_source_rgb(c, 0.11, 0.115, 0.13);
    cairo_paint(c);
    cairo_select_font_face(c, "Inter", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    for (int i = 0; i < key_count; i++) {
        const struct key *key = &keys[i];
        int mod = mod_of(key->code);
        bool caps = key->code == KEY_CAPSLOCK && xkb_state && xkb_state_mod_name_is_active(xkb_state, XKB_MOD_NAME_CAPS, XKB_STATE_MODS_LOCKED) > 0;
        bool lit = caps || (mod >= 0 && mods[mod].state != UP);
        double x, y, w, h, grey = key->label && key->code != KEY_SPACE ? 0.19 : key->code == HIDE ? 0.19 : 0.28;
        char text[32];

        place(key, &x, &y, &w, &h);
        rounded(c, x, y, w, h, 8);
        if (key->fingers > 0)
            cairo_set_source_rgb(c, 0.45, 0.46, 0.5);
        else if (lit)
            cairo_set_source_rgb(c, 0.04, 0.45, 0.95);
        else
            cairo_set_source_rgb(c, grey, grey + 0.005, grey + 0.025);
        cairo_fill(c);
        cairo_set_source_rgb(c, 0.96, 0.96, 0.97);
        if (key->code == HIDE) {
            symbol(c, x + w / 2, y + h / 2, fmin(w, h) * 0.5, true);
            continue;
        }
        label_of(key, text, sizeof(text));
        centered(c, text, x + w / 2, y + h / 2, key->label && strlen(key->label) > 3 ? h * 0.24 : key->label ? h * 0.28 : h * 0.36, w - 8);
        // held for more than one key
        if (mod >= 0 && mods[mod].state == KEPT) {
            rounded(c, x + w / 2 - 10, y + h - 9, 20, 3, 1.5);
            cairo_fill(c);
        }
    }
}

static void draw_opener(cairo_t *c) {
    cairo_set_operator(c, CAIRO_OPERATOR_CLEAR);
    cairo_paint(c);
    cairo_set_operator(c, CAIRO_OPERATOR_OVER);
    cairo_arc(c, BUTTON / 2.0, BUTTON / 2.0, BUTTON / 2.0 - 2, 0, 2 * M_PI);
    cairo_set_source_rgba(c, 0.11, 0.115, 0.13, 0.88);
    cairo_fill_preserve(c);
    cairo_set_source_rgba(c, 1, 1, 1, 0.25);
    cairo_set_line_width(c, 1);
    cairo_stroke(c);
    cairo_set_source_rgb(c, 0.96, 0.96, 0.97);
    symbol(c, BUTTON / 2.0, BUTTON / 2.0, BUTTON * 0.46, false);
}

static void released(void *data, struct wl_buffer *buffer) {
    (void)buffer;
    ((struct picture *)data)->busy = false;
}
static const struct wl_buffer_listener buffer_listener = { released };

static void forget(struct picture *p) {
    if (p->buffer)
        wl_buffer_destroy(p->buffer);
    if (p->data)
        munmap(p->data, p->size);
    memset(p, 0, sizeof(*p));
}

static void draw(void) {
    int w = width * scale, h = height * scale, stride = w * 4;
    struct picture *p = !pictures[0].busy ? &pictures[0] : !pictures[1].busy ? &pictures[1] : NULL;

    // both on their way: it is drawn when one is back
    if (!p || !configured || w <= 0 || h <= 0)
        return;
    if (!p->buffer) {
        int fd = memfd_create("argonix-tablet", MFD_CLOEXEC);

        p->size = (size_t)stride * (size_t)h;
        if (fd < 0 || ftruncate(fd, (off_t)p->size) != 0 ||
            (p->data = mmap(NULL, p->size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0)) == MAP_FAILED) {
            perror("argonix-tablet: memory for the picture");
            exit(1);
        }
        struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, (int32_t)p->size);
        p->buffer = wl_shm_pool_create_buffer(pool, 0, w, h, stride, WL_SHM_FORMAT_ARGB8888);
        wl_buffer_add_listener(p->buffer, &buffer_listener, p);
        wl_shm_pool_destroy(pool);
        close(fd);
    }
    cairo_surface_t *s = cairo_image_surface_create_for_data(p->data, CAIRO_FORMAT_ARGB32, w, h, stride);
    cairo_t *c = cairo_create(s);
    cairo_scale(c, scale, scale);
    look == KEYBOARD ? draw_keyboard(c) : draw_opener(c);
    cairo_destroy(c);
    cairo_surface_destroy(s);
    wl_surface_set_buffer_scale(surface, scale);
    wl_surface_attach(surface, p->buffer, 0, 0);
    wl_surface_damage_buffer(surface, 0, 0, w, h);
    wl_surface_commit(surface);
    p->busy = true;
    dirty = false;
}

// ---- the surface: nothing, the round button, or the keyboard

static void take_away(void) {
    let_all_go();
    if (layer)
        zwlr_layer_surface_v1_destroy(layer);
    if (surface)
        wl_surface_destroy(surface);
    for (int i = 0; i < 2; i++)
        forget(&pictures[i]);
    layer = NULL, surface = NULL, configured = false, look = NOTHING, shown_on = NULL;
    width = height = 0;
}

static void size_for(uint32_t w, uint32_t h) {
    if ((int)w == width && (int)h == height && configured)
        return;
    let_all_go();
    for (int i = 0; i < 2; i++)
        forget(&pictures[i]);
    width = (int)w, height = (int)h;
}

static int wanted_height;

static void configure(void *data, struct zwlr_layer_surface_v1 *l, uint32_t serial, uint32_t w, uint32_t h) {
    (void)data;
    zwlr_layer_surface_v1_ack_configure(l, serial);
    size_for(w, h);
    configured = true;
    dirty = true;
}

static void closed(void *data, struct zwlr_layer_surface_v1 *l) {
    (void)data, (void)l;
    take_away();
}
static const struct zwlr_layer_surface_v1_listener layer_listener = { configure, closed };

static struct output *best_output(void) {
    for (struct output *o = outputs; o; o = o->next)
        if (o->built_in)
            return o;
    // where the menu bar is
    for (struct output *o = outputs; o; o = o->next)
        if (o->main)
            return o;
    return outputs;
}

static void show(enum look wanted) {
    struct output *output = best_output();

    if (wanted == look && (wanted == NOTHING || output == shown_on))
        return;
    take_away();
    if (wanted == NOTHING || !output)
        return;
    look = wanted, shown_on = output, scale = output->scale;
    surface = wl_compositor_create_surface(compositor);
    layer = zwlr_layer_shell_v1_get_layer_surface(shell, surface, output->proxy, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "argonix-keyboard");
    zwlr_layer_surface_v1_add_listener(layer, &layer_listener, NULL);
    if (wanted == KEYBOARD) {
        lay_out();
        zwlr_layer_surface_v1_set_anchor(layer, ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
        zwlr_layer_surface_v1_set_size(layer, 0, (uint32_t)wanted_height);
        // windows make room for it
        zwlr_layer_surface_v1_set_exclusive_zone(layer, wanted_height);
    } else {
        zwlr_layer_surface_v1_set_anchor(layer, ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
        zwlr_layer_surface_v1_set_size(layer, BUTTON, BUTTON);
        zwlr_layer_surface_v1_set_margin(layer, 0, 16, 16, 0);
    }
    zwlr_layer_surface_v1_set_keyboard_interactivity(layer, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
    wl_surface_commit(surface);
}

static void update(void) {
    if (!wanted_now)
        show(NOTHING);
    else
        show(open_wanted ? KEYBOARD : OPENER);
}

// ---- fingers and the mouse

static void down(int slot, int32_t id, double x, double y) {
    if (slot < 0 || fingers[slot].down)
        return;
    fingers[slot].down = true, fingers[slot].id = id;
    fingers[slot].key = look == KEYBOARD ? key_at(x, y) : NULL;
    if (fingers[slot].key)
        press(fingers[slot].key);
}

static void up(int slot, bool meant) {
    if (slot < 0 || !fingers[slot].down)
        return;
    fingers[slot].down = false;
    if (fingers[slot].key)
        let_go(fingers[slot].key, meant);
    else if (look == OPENER && meant)
        open_wanted = true;
    fingers[slot].key = NULL;
}

static int slot_of(int32_t id, bool new) {
    for (int i = 0; i < FINGERS; i++)
        if (new ? !fingers[i].down : fingers[i].down && fingers[i].id == id)
            return i;
    return -1;
}

static void touch_down(void *d, struct wl_touch *t, uint32_t serial, uint32_t time, struct wl_surface *s, int32_t id, wl_fixed_t x, wl_fixed_t y) {
    (void)d, (void)t, (void)serial, (void)time;
    if (s && s == surface)
        down(slot_of(id, true), id, wl_fixed_to_double(x), wl_fixed_to_double(y));
}
static void touch_up(void *d, struct wl_touch *t, uint32_t serial, uint32_t time, int32_t id) {
    (void)d, (void)t, (void)serial, (void)time;
    up(slot_of(id, false), true);
}
static void touch_motion(void *d, struct wl_touch *t, uint32_t time, int32_t id, wl_fixed_t x, wl_fixed_t y) {
    (void)d, (void)t, (void)time, (void)id, (void)x, (void)y;
}
static void touch_frame(void *d, struct wl_touch *t) { (void)d, (void)t; }
static void touch_cancel(void *d, struct wl_touch *t) {
    (void)d, (void)t;
    for (int i = 0; i < FINGERS; i++)
        up(i, false);
}
static void touch_shape(void *d, struct wl_touch *t, int32_t id, wl_fixed_t a, wl_fixed_t b) { (void)d, (void)t, (void)id, (void)a, (void)b; }
static void touch_orientation(void *d, struct wl_touch *t, int32_t id, wl_fixed_t a) { (void)d, (void)t, (void)id, (void)a; }
static const struct wl_touch_listener touch_listener = { touch_down, touch_up, touch_motion, touch_frame, touch_cancel, touch_shape, touch_orientation };

static void p_enter(void *d, struct wl_pointer *p, uint32_t serial, struct wl_surface *s, wl_fixed_t x, wl_fixed_t y) {
    (void)d, (void)p, (void)serial, (void)s;
    pointer_x = wl_fixed_to_double(x), pointer_y = wl_fixed_to_double(y);
}
static void p_leave(void *d, struct wl_pointer *p, uint32_t serial, struct wl_surface *s) {
    (void)d, (void)p, (void)serial, (void)s;
    up(FINGERS, false);
}
static void p_motion(void *d, struct wl_pointer *p, uint32_t time, wl_fixed_t x, wl_fixed_t y) {
    (void)d, (void)p, (void)time;
    pointer_x = wl_fixed_to_double(x), pointer_y = wl_fixed_to_double(y);
}
static void p_button(void *d, struct wl_pointer *p, uint32_t serial, uint32_t time, uint32_t button, uint32_t state) {
    (void)d, (void)p, (void)serial, (void)time;
    if (button != BTN_LEFT)
        return;
    state ? down(FINGERS, 0, pointer_x, pointer_y) : up(FINGERS, true);
}
static void p_axis(void *d, struct wl_pointer *p, uint32_t time, uint32_t axis, wl_fixed_t v) { (void)d, (void)p, (void)time, (void)axis, (void)v; }
static void p_frame(void *d, struct wl_pointer *p) { (void)d, (void)p; }
static void p_source(void *d, struct wl_pointer *p, uint32_t s) { (void)d, (void)p, (void)s; }
static void p_stop(void *d, struct wl_pointer *p, uint32_t t, uint32_t a) { (void)d, (void)p, (void)t, (void)a; }
static void p_discrete(void *d, struct wl_pointer *p, uint32_t a, int32_t v) { (void)d, (void)p, (void)a, (void)v; }
static const struct wl_pointer_listener pointer_listener = {
    .enter = p_enter, .leave = p_leave, .motion = p_motion, .button = p_button, .axis = p_axis, .frame = p_frame,
    .axis_source = p_source, .axis_stop = p_stop, .axis_discrete = p_discrete,
};

// ---- the layout, which is the one the person chose for real keyboards

static void k_map(void *d, struct wl_keyboard *k, uint32_t format, int32_t fd, uint32_t size) {
    char *text = MAP_FAILED;

    (void)d, (void)k;
    if (format == WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1)
        text = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (text == MAP_FAILED)
        return;
    struct xkb_keymap *map = xkb_keymap_new_from_buffer(xkb, text, strnlen(text, size), XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
    munmap(text, size);
    if (!map)
        return;
    let_all_go();
    xkb_state_unref(xkb_state);
    xkb_keymap_unref(keymap);
    keymap = map;
    xkb_state = xkb_state_new(map);
    lay_out();
    dirty = true;
}
static void k_enter(void *d, struct wl_keyboard *k, uint32_t s, struct wl_surface *f, struct wl_array *a) { (void)d, (void)k, (void)s, (void)f, (void)a; }
static void k_leave(void *d, struct wl_keyboard *k, uint32_t s, struct wl_surface *f) { (void)d, (void)k, (void)s, (void)f; }
static void k_key(void *d, struct wl_keyboard *k, uint32_t s, uint32_t t, uint32_t c, uint32_t v) { (void)d, (void)k, (void)s, (void)t, (void)c, (void)v; }
static void k_mods(void *d, struct wl_keyboard *k, uint32_t s, uint32_t a, uint32_t b, uint32_t c, uint32_t g) { (void)d, (void)k, (void)s, (void)a, (void)b, (void)c, (void)g; }
static void k_repeat(void *d, struct wl_keyboard *k, int32_t r, int32_t w) { (void)d, (void)k, (void)r, (void)w; }
static const struct wl_keyboard_listener keyboard_listener = { k_map, k_enter, k_leave, k_key, k_mods, k_repeat };

static void s_capabilities(void *d, struct wl_seat *s, uint32_t c) {
    (void)d;
    if (c & WL_SEAT_CAPABILITY_KEYBOARD && !keyboard)
        wl_keyboard_add_listener(keyboard = wl_seat_get_keyboard(s), &keyboard_listener, NULL);
    if (c & WL_SEAT_CAPABILITY_POINTER && !pointer)
        wl_pointer_add_listener(pointer = wl_seat_get_pointer(s), &pointer_listener, NULL);
    if (c & WL_SEAT_CAPABILITY_TOUCH && !touch)
        wl_touch_add_listener(touch = wl_seat_get_touch(s), &touch_listener, NULL);
}
static void s_name(void *d, struct wl_seat *s, const char *n) { (void)d, (void)s, (void)n; }
static const struct wl_seat_listener seat_listener = { s_capabilities, s_name };

// ---- displays and the rest

static void o_geometry(void *d, struct wl_output *o, int32_t x, int32_t y, int32_t w, int32_t h, int32_t sub, const char *make, const char *model, int32_t t) {
    (void)o, (void)w, (void)h, (void)sub, (void)make, (void)model, (void)t;
    ((struct output *)d)->main = x == 0 && y == 0;
}
static void o_mode(void *d, struct wl_output *o, uint32_t f, int32_t w, int32_t h, int32_t r) { (void)d, (void)o, (void)f, (void)w, (void)h, (void)r; }
static void o_scale(void *d, struct wl_output *o, int32_t s) { (void)o; ((struct output *)d)->scale = s; }
static void o_name(void *d, struct wl_output *o, const char *name) {
    (void)o;
    ((struct output *)d)->built_in = strncmp(name, "eDP", 3) == 0 || strncmp(name, "LVDS", 4) == 0 || strncmp(name, "DSI", 3) == 0;
}
static void o_description(void *d, struct wl_output *o, const char *t) { (void)d, (void)o, (void)t; }
static void o_done(void *d, struct wl_output *o) {
    (void)o;
    if (d != shown_on || scale == shown_on->scale)
        return;
    scale = shown_on->scale;
    for (int i = 0; i < 2; i++)
        forget(&pictures[i]);
    dirty = true;
}
static const struct wl_output_listener output_listener = { o_geometry, o_mode, o_done, o_scale, o_name, o_description };

static void t_state(void *d, struct pd_tablet_v1 *t, uint32_t on, uint32_t without, uint32_t lock) {
    bool unlocked = locked && !lock;

    (void)d, (void)t;
    // the password needs it at once, on the desktop it waits for its button
    if (always_open || (lock && !locked) || (lock && on && !wanted_now))
        open_wanted = true;
    else if (unlocked || !on)
        open_wanted = false;
    wanted_now = on, in_tablet = without, locked = lock;
}
static const struct pd_tablet_v1_listener tablet_listener = { t_state };

static void added(void *data, struct wl_registry *r, uint32_t name, const char *interface, uint32_t version) {
    (void)data;
#define IS(i) (strcmp(interface, i##_interface.name) == 0)
#define UP_TO(v) (version < (v) ? version : (v))
    if (IS(wl_compositor))
        compositor = wl_registry_bind(r, name, &wl_compositor_interface, UP_TO(4));
    else if (IS(wl_shm))
        shm = wl_registry_bind(r, name, &wl_shm_interface, 1);
    else if (IS(zwlr_layer_shell_v1))
        shell = wl_registry_bind(r, name, &zwlr_layer_shell_v1_interface, UP_TO(4));
    else if (IS(pd_tablet_v1))
        pd_tablet_v1_add_listener(tablet = wl_registry_bind(r, name, &pd_tablet_v1_interface, 1), &tablet_listener, NULL);
    else if (IS(wl_seat) && !seat)
        wl_seat_add_listener(seat = wl_registry_bind(r, name, &wl_seat_interface, UP_TO(5)), &seat_listener, NULL);
    else if (IS(wl_output)) {
        struct output *o = calloc(1, sizeof(*o)), **end = &outputs;

        if (!o)
            exit(1);
        o->name = name, o->scale = 1;
        o->proxy = wl_registry_bind(r, name, &wl_output_interface, UP_TO(4));
        while (*end)
            end = &(*end)->next;
        *end = o;
        wl_output_add_listener(o->proxy, &output_listener, o);
    }
}
static void removed(void *data, struct wl_registry *r, uint32_t name) {
    (void)data, (void)r;
    for (struct output **o = &outputs; *o; o = &(*o)->next) {
        struct output *gone = *o;

        if (gone->name != name)
            continue;
        if (gone == shown_on)
            take_away();
        *o = gone->next;
        wl_output_destroy(gone->proxy);
        free(gone);
        return;
    }
}
static const struct wl_registry_listener registry_listener = { added, removed };

// ---- which way up. argonix-motion has the kernel hand on what the sensor says by itself, here it is only listened to. Asking it
// can take seconds for an answer while the computer lies still, and the keyboard has to go on

// how long a new way has to last, turning it over passes others
#define STEADY_MS 400

static struct {
    char folder[256];
    int fd, from[3], bits[3], shift[3], storage[3], record, length;
    bool big;
    double scale, matrix[9];
    // the way it is held, one that may become it and since when, and what the compositor was told
    int now, candidate, told;
    int64_t since, retry;
} sensor = { .fd = -1, .matrix = { 1, 0, 0, 0, 1, 0, 0, 0, 1 } };

static int64_t now_ms(void) {
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static bool read_line(const char *path, char *text, size_t size) {
    FILE *f = fopen(path, "re");
    bool ok = f && fgets(text, (int)size, f);

    if (f)
        fclose(f);
    return ok;
}

static bool sensor_file(const char *name, char *text, size_t size) {
    char path[320];

    snprintf(path, sizeof(path), "%s/%s", sensor.folder, name);
    return read_line(path, text, size);
}

static void matrix_from(const char *text) {
    double m[9];

    if (sscanf(text, "%lf, %lf, %lf; %lf, %lf, %lf; %lf, %lf, %lf", &m[0], &m[1], &m[2], &m[3], &m[4], &m[5], &m[6], &m[7], &m[8]) == 9)
        memcpy(sensor.matrix, m, sizeof(m));
}

static int sensor_number(const char *name) {
    char text[64];

    return sensor_file(name, text, sizeof(text)) ? atoi(text) : -1;
}

// where x, y and z are in what the kernel hands on
static bool sensor_layout(void) {
    int at = 0, largest = 1;

    for (int index = 0; index < 32; index++) {
        static const char *const names[] = { "in_accel_x", "in_accel_y", "in_accel_z" };

        for (int i = 0; i < 3; i++) {
            char name[64], text[64], order, sign;
            int bits, storage, shift = 0, bytes;

            snprintf(name, sizeof(name), "scan_elements/%s_index", names[i]);
            if (sensor_number(name) != index)
                continue;
            snprintf(name, sizeof(name), "scan_elements/%s_en", names[i]);
            if (sensor_number(name) != 1)
                return false;
            snprintf(name, sizeof(name), "scan_elements/%s_type", names[i]);
            if (!sensor_file(name, text, sizeof(text)) || sscanf(text, "%ce:%c%d/%d>>%d", &order, &sign, &bits, &storage, &shift) < 4 ||
                (storage != 16 && storage != 32) || bits < 2 || bits > storage || shift < 0 || shift >= storage)
                return false;
            bytes = storage / 8;
            at = (at + bytes - 1) / bytes * bytes;
            sensor.from[i] = at, sensor.bits[i] = bits, sensor.shift[i] = shift, sensor.storage[i] = bytes, sensor.big = order == 'b';
            at += bytes;
            if (bytes > largest)
                largest = bytes;
        }
    }
    sensor.record = (at + largest - 1) / largest * largest;
    return at > 0;
}

static bool find_sensor(void) {
    const char *test = getenv("ARGONIX_TABLET_SENSOR");
    char text[512], path[320];
    unsigned major, minor;
    glob_t found;

    sensor.folder[0] = 0;
    if (test)
        snprintf(sensor.folder, sizeof(sensor.folder), "%s", test);
    else if (glob("/sys/bus/iio/devices/iio:device*/scan_elements/in_accel_x_en", 0, NULL, &found) == 0) {
        for (size_t i = 0; i < found.gl_pathc && !sensor.folder[0]; i++) {
            snprintf(sensor.folder, sizeof(sensor.folder), "%.*s", (int)(strstr(found.gl_pathv[i], "/scan_elements") - found.gl_pathv[i]), found.gl_pathv[i]);
            // some have a second one in the keyboard
            if ((sensor_file("label", text, sizeof(text)) && strstr(text, "base")) || (sensor_file("location", text, sizeof(text)) && strstr(text, "base")))
                sensor.folder[0] = 0;
        }
        globfree(&found);
    }
    if (!sensor.folder[0] || sensor_number("buffer/enable") != 1 || !sensor_layout() || !sensor_file("in_accel_scale", text, sizeof(text)) ||
        (sensor.scale = atof(text)) <= 0)
        return false;
    sensor.length = sensor_number("buffer/length");
    // how it is built in: from the kernel, or from systemd's list of computers
    if (sensor_file("in_accel_mount_matrix", text, sizeof(text)) || sensor_file("in_mount_matrix", text, sizeof(text)) || sensor_file("mount_matrix", text, sizeof(text)))
        matrix_from(text);
    if (sensor_file("dev", text, sizeof(text)) && sscanf(text, "%u:%u", &major, &minor) == 2) {
        snprintf(path, sizeof(path), "/run/udev/data/c%u:%u", major, minor);
        FILE *f = fopen(path, "re");
        while (f && fgets(text, sizeof(text), f))
            if (strncmp(text, "E:ACCEL_MOUNT_MATRIX=", 21) == 0)
                matrix_from(text + 21);
        if (f)
            fclose(f);
    }
    if (test)
        snprintf(path, sizeof(path), "%s/dev-node", sensor.folder);
    else
        snprintf(path, sizeof(path), "/dev/%s", strrchr(sensor.folder, '/') + 1);
    sensor.fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    return sensor.fd >= 0;
}

static void held(const uint8_t *record) {
    double raw[3], g[3];
    int way;

    for (int i = 0; i < 3; i++) {
        uint32_t v = 0;

        for (int b = 0; b < sensor.storage[i]; b++)
            v |= (uint32_t)record[sensor.from[i] + b] << 8 * (sensor.big ? sensor.storage[i] - 1 - b : b);
        v = v >> sensor.shift[i] << (32 - sensor.bits[i]);
        raw[i] = ((int32_t)v >> (32 - sensor.bits[i])) * sensor.scale / 9.80665;
    }
    for (int i = 0; i < 3; i++)
        g[i] = sensor.matrix[3 * i] * raw[0] + sensor.matrix[3 * i + 1] * raw[1] + sensor.matrix[3 * i + 2] * raw[2];
    double all = sqrt(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]), ax = fabs(g[0]), ay = fabs(g[1]);
    // one that is shaken says too much. Flat on the table no way is up, and between two ways it stays as it is
    if (all < 0.8 || all > 1.25 || hypot(ax, ay) < 0.5 || (ax < 1.6 * ay && ay < 1.6 * ax))
        return;
    way = ay > ax ? (g[1] < 0 ? 0 : 2) : g[0] > 0 ? 1 : 3;
    if (way != sensor.candidate)
        sensor.candidate = way, sensor.since = now_ms();
}

static void read_sensor(bool first) {
    static uint8_t data[8192];
    size_t size = sizeof(data) / (size_t)sensor.record * (size_t)sensor.record;
    int records = 0;
    ssize_t n;

    // a few at a time, the keys come first
    for (int i = 0; i < 8 && (n = read(sensor.fd, data, size)) > 0; i++) {
        records += (int)(n / sensor.record);
        // nothing newer fitted in when it was full, what it says is from long ago
        if (n >= sensor.record && !(first && records >= sensor.length))
            held(data + (n / sensor.record - 1) * sensor.record);
        if ((size_t)n < size)
            return;
    }
    if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) {
        // it can go away with a sleep and come back as another
        close(sensor.fd);
        sensor.fd = -1, sensor.retry = now_ms() + 5000;
    }
}

// what there is to do for it now, and in how many ms again. -1: when it says something
static int turn_with_sensor(void) {
    static bool said;
    int64_t now = now_ms();

    if (!can_turn)
        return -1;
    if (sensor.fd < 0 && now >= sensor.retry) {
        if (find_sensor()) {
            said = false;
            read_sensor(true);
        } else {
            // the login screen may still have it, or it is not set up yet
            if (!said && sensor.folder[0])
                fprintf(stderr, "argonix-tablet: the motion sensor is not there yet: %s\n", sensor_number("buffer/enable") == 1 ? strerror(errno) : "not set up");
            said = true;
            sensor.retry = now + (getenv("ARGONIX_TABLET_SENSOR") ? 500 : sensor.folder[0] ? 3000 : 60000);
        }
    }
    if (sensor.candidate != sensor.now && now - sensor.since >= STEADY_MS)
        sensor.now = sensor.candidate;
    if (!in_tablet)
        // the compositor has it upright by itself
        sensor.told = 0;
    else if (sensor.told != sensor.now) {
        sensor.told = sensor.now;
        pd_tablet_v1_turn(tablet, (uint32_t)sensor.now);
    }
    if (sensor.candidate != sensor.now)
        return (int)(sensor.since + STEADY_MS - now) + 1;
    return sensor.fd >= 0 ? -1 : sensor.retry > now ? (int)(sensor.retry - now) + 1 : 1;
}

static bool is_tablet(void) {
    const char *said = getenv("ARGONIX_CHASSIS");
    char text[32] = "";
    int type;

    type = said ? atoi(said) : read_line("/sys/class/dmi/id/chassis_type", text, sizeof(text)) ? atoi(text) : 0;
    return type == 30 || type == 31 || type == 32;
}

// one for each compositor: the session may have started it, and Settings starts it too
static bool only_one(void) {
    const char *folder = getenv("XDG_RUNTIME_DIR"), *name = getenv("WAYLAND_DISPLAY");
    char path[320];
    int fd;

    if (!folder)
        return true;
    snprintf(path, sizeof(path), "%s/argonix-tablet-%s.lock", folder, name && !strchr(name, '/') ? name : "wayland");
    fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    return fd < 0 || flock(fd, LOCK_EX | LOCK_NB) == 0 || errno != EWOULDBLOCK;
}

int main(void) {
    struct pollfd fds[2];

    if (!only_one())
        return 0;
    can_turn = is_tablet();

    xkb = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (!xkb || !(display = wl_display_connect(NULL))) {
        fprintf(stderr, "argonix-tablet: no Wayland display\n");
        return 1;
    }
    // the login screen has nothing else to type into
    always_open = getenv("ARGONIX_TABLET_LOGIN") != NULL;
    wanted_height = 420;
    wl_registry_add_listener(wl_display_get_registry(display), &registry_listener, NULL);
    if (wl_display_roundtrip(display) < 0 || !tablet || !compositor || !shm || !shell || !seat) {
        fprintf(stderr, "argonix-tablet: this compositor does not have what it takes\n");
        return 1;
    }
    wl_display_roundtrip(display);
    for (;;) {
        int wait = turn_with_sensor();

        update();
        if (dirty && layer)
            draw();
        while (wl_display_prepare_read(display) != 0)
            wl_display_dispatch_pending(display);
        wl_display_flush(display);
        fds[0] = (struct pollfd){ .fd = wl_display_get_fd(display), .events = POLLIN };
        fds[1] = (struct pollfd){ .fd = sensor.fd, .events = POLLIN };
        if (poll(fds, 2, wait) > 0 && fds[0].revents)
            wl_display_read_events(display);
        else
            wl_display_cancel_read(display);
        if (sensor.fd >= 0 && fds[1].revents)
            read_sensor(false);
        if (wl_display_dispatch_pending(display) < 0 || wl_display_get_error(display)) {
            fprintf(stderr, "argonix-tablet: the compositor is gone: %s\n", strerror(errno));
            return 1;
        }
    }
}
