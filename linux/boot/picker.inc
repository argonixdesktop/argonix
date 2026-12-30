// picker.inc - Argonix's startup picker for Limine: the disks to start from as a row of large icons, chosen with the keys, a
// mouse or a finger. Part of common/menu.c, whose text menu stays for when this one cannot be drawn, and behind the key T
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// limine.conf: picker: PATH of startup.bin turns it on. picker_hidden: yes shows only the logo until a key is pressed
// or the timeout ends. An entry's icon: NAME picks its icon, its comment: is shown while it is chosen
// A folder with below: yes has no icon of its own, it is the list that the down arrow opens under the entry before it

#include <flanterm_backends/fb.h>
#include <lib/fb.h>
#include <fs/file.h>

struct pk_part { char name[16]; uint32_t kind, a, b, at, size; };
struct pk_glyph { int16_t x, y; uint16_t w, h, advance, pad; uint32_t at; };
struct pk_font { const struct pk_glyph *glyphs; const uint8_t *pool; int ascent, height; };
struct pk_image { const uint32_t *px; int w, h; };
struct pk_rect { int x, y, w, h; };

#define PK_ITEMS 64
#define PK_POINTERS 8

static const uint8_t *pk_data;
static uint32_t pk_size;
static uint32_t *pk_canvas, *pk_backdrop;
static int pk_w, pk_h, pk_rotation;
static struct fb_info *pk_fbs;
static size_t pk_fb_count;
static struct pk_font pk_small, pk_bold;
static struct pk_image pk_logo;
// each icon once in the size it is shown
static struct { const char *name; struct pk_image im; } pk_icons[16];
static size_t pk_icon_count;

static const struct pk_part *pk_find(const char *name, uint32_t kind) {
    const struct pk_part *p = (const void *)(pk_data + 16);
    uint32_t n = *(const uint32_t *)(pk_data + 8);

    if (n > 256 || 16 + n * sizeof(*p) > pk_size)
        return NULL;
    for (uint32_t i = 0; i < n; i++)
        if (p[i].kind == kind && strncmp(p[i].name, name, 16) == 0 && p[i].at <= pk_size && p[i].size <= pk_size - p[i].at)
            return &p[i];
    return NULL;
}

static bool pk_font_open(char style, const int *sizes, int want, struct pk_font *out) {
    char name[4] = { style, 0, 0, 0 };
    int best = sizes[0];

    for (int i = 0; i < 7; i++)
        if (sizes[i] <= want)
            best = sizes[i];
    name[1] = '0' + best / 10;
    name[2] = '0' + best % 10;
    const struct pk_part *p = pk_find(name, 1);
    if (p == NULL || p->size < 224 * sizeof(struct pk_glyph))
        return false;
    out->glyphs = (const void *)(pk_data + p->at);
    out->pool = pk_data + p->at + 224 * sizeof(struct pk_glyph);
    out->ascent = p->a;
    out->height = p->b;
    return true;
}

// another size, each dot the mean of those it covers
static struct pk_image pk_scaled(const struct pk_part *p, int w, int h) {
    const uint32_t *src = (const void *)(pk_data + p->at);
    int sw = p->a, sh = p->b;
    uint32_t *to = ext_mem_alloc_counted((uint64_t)w * h, 4);

    for (int y = 0; y < h; y++) {
        int y0 = y * sh / h, y1 = (y + 1) * sh / h;
        if (y1 <= y0) y1 = y0 + 1;
        for (int x = 0; x < w; x++) {
            int x0 = x * sw / w, x1 = (x + 1) * sw / w;
            uint32_t a = 0, r = 0, g = 0, b = 0, n = 0;
            if (x1 <= x0) x1 = x0 + 1;
            for (int j = y0; j < y1; j++)
                for (int i = x0; i < x1; i++, n++) {
                    uint32_t c = src[j * sw + i], ca = c >> 24;
                    a += ca;
                    r += (c >> 16 & 255) * ca;
                    g += (c >> 8 & 255) * ca;
                    b += (c & 255) * ca;
                }
            to[y * w + x] = a == 0 ? 0 : (a / n) << 24 | (r / a) << 16 | (g / a) << 8 | b / a;
        }
    }
    return (struct pk_image){ to, w, h };
}

// a small soft picture over the whole screen, between its dots
static void pk_stretch(const struct pk_part *p) {
    const uint32_t *src = (const void *)(pk_data + p->at);
    int sw = p->a, sh = p->b;

    for (int y = 0; y < pk_h; y++) {
        int fy = (int64_t)y * (sh - 1) * 256 / pk_h, iy = fy >> 8;
        fy &= 255;
        for (int x = 0; x < pk_w; x++) {
            int fx = (int64_t)x * (sw - 1) * 256 / pk_w, ix = fx >> 8;
            const uint32_t *s = src + iy * sw + ix;
            uint32_t c = 0;
            fx &= 255;
            for (int k = 0; k < 24; k += 8) {
                int top = (s[0] >> k & 255) * (256 - fx) + (s[1] >> k & 255) * fx;
                int low = (s[sw] >> k & 255) * (256 - fx) + (s[sw + 1] >> k & 255) * fx;
                // a little noise against bands
                int v = top * (256 - fy) + low * fy + (((x * 7 + y * 13) ^ (x * y)) & 7) * 8192;
                c |= (uint32_t)(v >> 16 > 255 ? 255 : v >> 16) << k;
            }
            pk_backdrop[y * pk_w + x] = c;
        }
    }
}

static inline void pk_dot(int x, int y, uint32_t colour, uint32_t a) {
    if (x < 0 || y < 0 || x >= pk_w || y >= pk_h || a == 0)
        return;
    uint32_t *d = &pk_canvas[y * pk_w + x], b = *d;
    uint32_t rb = ((colour & 0xff00ff) * a + (b & 0xff00ff) * (255 - a) + 0x800080) >> 8 & 0xff00ff;
    uint32_t g = ((colour & 0xff00) * a + (b & 0xff00) * (255 - a) + 0x8000) >> 8 & 0xff00;
    *d = rb | g;
}

static void pk_draw(const struct pk_image *im, int x, int y, uint32_t alpha) {
    for (int j = 0; j < im->h; j++)
        for (int i = 0; i < im->w; i++) {
            uint32_t c = im->px[j * im->w + i];
            pk_dot(x + i, y + j, c, (c >> 24) * alpha / 255);
        }
}

static uint32_t pk_root(uint32_t v) {
    uint32_t r = 0;
    for (uint32_t bit = 1u << 15; bit; bit >>= 1)
        if ((r | bit) * (r | bit) <= v)
            r |= bit;
    return r;
}

// with a soft edge. A radius of half its height makes a disc or a pill
static void pk_round(struct pk_rect r, int radius, uint32_t colour, uint32_t alpha) {
    for (int j = 0; j < r.h; j++)
        for (int i = 0; i < r.w; i++) {
            int dx = i < radius ? radius - i : i >= r.w - radius ? i - (r.w - radius) + 1 : 0;
            int dy = j < radius ? radius - j : j >= r.h - radius ? j - (r.h - radius) + 1 : 0;
            uint32_t a = alpha;
            if (dx && dy) {
                int d = pk_root((dx * 2 - 1) * (dx * 2 - 1) * 64 + (dy * 2 - 1) * (dy * 2 - 1) * 64), edge = radius * 16 + 8 - d;
                a = edge <= 0 ? 0 : edge >= 16 ? alpha : alpha * edge / 16;
            }
            pk_dot(r.x + i, r.y + j, colour, a);
        }
}

// the next letter of UTF-8 as Latin-1, what has no letter there as a question mark
static int pk_letter(const char **s) {
    const uint8_t *p = (const uint8_t *)*s;
    int c = *p++;

    if (c >= 0xc2 && c <= 0xc3 && (*p & 0xc0) == 0x80) {
        c = (c & 3) << 6 | (*p++ & 63);
    } else if (c >= 0x80) {
        while ((*p & 0xc0) == 0x80)
            p++;
        c = '?';
    }
    *s = (const char *)p;
    return c < 32 ? ' ' : c;
}

static int pk_width(const struct pk_font *f, const char *s) {
    int w = 0;
    while (*s)
        w += f->glyphs[pk_letter(&s) - 32].advance;
    return (w + 15) / 16;
}

static void pk_text(const struct pk_font *f, const char *s, int x, int y, uint32_t colour, uint32_t alpha) {
    int pen = x * 16;

    y += f->ascent;
    while (*s) {
        const struct pk_glyph *g = &f->glyphs[pk_letter(&s) - 32];
        const uint8_t *bits = f->pool + g->at;
        for (int j = 0; j < g->h; j++)
            for (int i = 0; i < g->w; i++)
                pk_dot((pen + 8) / 16 + g->x + i, y + g->y + j, colour, bits[j * g->w + i] * alpha / 255);
        pen += g->advance;
    }
}

// centred, on as many lines as lines says when it is wide, with dots when that is not enough either
static void pk_lines(const struct pk_font *f, const char *s, int mid, int y, int width, int lines, uint32_t colour, uint32_t alpha) {
    for (int line = 0; line < lines && *s; line++) {
        char part[128];
        size_t n = strlen(s), space = 0, fit = 0;

        if (n > sizeof(part) - 4)
            n = sizeof(part) - 4;
        for (size_t i = 1; i <= n; i++) {
            if ((s[i] & 0xc0) == 0x80)
                continue;
            memcpy(part, s, i);
            part[i] = 0;
            if (pk_width(f, part) > width)
                break;
            fit = i;
            if (s[i] == ' ' || s[i] == 0)
                space = i;
        }
        if (fit < n && line + 1 < lines && space > 0)
            fit = space;
        memcpy(part, s, fit);
        part[fit] = 0;
        s += fit;
        if (*s && line + 1 == lines) {
            if (fit > 2)
                strcpy(part + fit - 2, "...");
        }
        while (*s == ' ')
            s++;
        pk_text(f, part, mid - pk_width(f, part) / 2, y, colour, alpha);
        y += f->height;
    }
}

// onto the screens, turned as the panel is mounted. light 0 to 256 brings it up from black
static void pk_show(int light) {
    for (size_t n = 0; n < pk_fb_count; n++) {
        struct fb_info *fb = &pk_fbs[n];
        int fw = fb->framebuffer_width, fh = fb->framebuffer_height, rotation = gterm_get_rotation(NULL, fb);
        bool side = rotation == FLANTERM_FB_ROTATE_90 || rotation == FLANTERM_FB_ROTATE_270;

        if (fb->framebuffer_bpp != 32 || fb->framebuffer_addr == 0 || (side ? fh : fw) != pk_w || (side ? fw : fh) != pk_h)
            continue;
        bool plain = fb->red_mask_shift == 16 && fb->green_mask_shift == 8 && fb->blue_mask_shift == 0;
        for (int y = 0; y < fh; y++) {
            uint32_t *to = (uint32_t *)(uintptr_t)(fb->framebuffer_addr + (uint64_t)y * fb->framebuffer_pitch);
            for (int x = 0; x < fw; x++) {
                uint32_t c = rotation == FLANTERM_FB_ROTATE_90 ? pk_canvas[(fw - 1 - x) * pk_w + y]
                           : rotation == FLANTERM_FB_ROTATE_180 ? pk_canvas[(fh - 1 - y) * pk_w + fw - 1 - x]
                           : rotation == FLANTERM_FB_ROTATE_270 ? pk_canvas[x * pk_w + fh - 1 - y] : pk_canvas[y * pk_w + x];
                if (light < 256)
                    c = ((c & 0xff00ff) * light >> 8 & 0xff00ff) | ((c & 0xff00) * light >> 8 & 0xff00);
                if (!plain)
                    c = (c >> 16 & 255) << fb->red_mask_shift | (c >> 8 & 255) << fb->green_mask_shift | (c & 255) << fb->blue_mask_shift;
                to[x] = c;
            }
            fb_flush((void *)to, (size_t)fw * 4);
        }
    }
}

// where Argonix's startup picture has its logo, so that one becomes the other
static void pk_label(const struct pk_font *f, const char *s, int mid, int y, int width, uint32_t colour, uint32_t alpha) {
    pk_lines(f, s, mid, y, width, 2, colour, alpha);
}

// one line that begins at x
static void pk_line(const struct pk_font *f, const char *s, int x, int y, int width, uint32_t colour, uint32_t alpha) {
    int w = pk_width(f, s);
    pk_lines(f, s, x + (w < width ? w : width) / 2, y, width, 1, colour, alpha);
}

static void pk_draw_logo(void) {
    memset(pk_canvas, 0, (size_t)pk_w * pk_h * 4);
    pk_draw(&pk_logo, (pk_w - pk_logo.w) / 2, pk_h * 45 / 100 - pk_logo.h / 2, 255);
}

static bool pk_open(void) {
    char *path = config_get_value(NULL, 0, "PICKER");
    struct file_handle *f;
    static const int small[7] = { 11, 13, 15, 17, 20, 23, 27 }, bold[7] = { 12, 14, 17, 19, 22, 26, 30 };

    if (path == NULL || secure_boot_active || serial || !fb_flush_reliable())
        return false;
    if (pk_data == NULL) {
        if ((f = uri_open_optional(path, MEMMAP_BOOTLOADER_RECLAIMABLE, false)) == NULL)
            return false;
        uint8_t *d = f->size > 16 && f->size < 64 << 20 ? ext_mem_alloc(f->size) : NULL;
        if (d != NULL) {
            fread(f, d, 0, f->size);
            pk_size = f->size;
        }
        fclose(f);
        if (d == NULL || memcmp(d, "ARGPICK1", 8) != 0)
            return false;
        pk_data = d;
    }
    const struct pk_part *logo = pk_find("logo", 2), *back = pk_find("backdrop", 2);
    if (logo == NULL || back == NULL)
        return false;
    fb_init(&pk_fbs, &pk_fb_count, 0, 0, 32, false, true, true);
    pk_w = 0;
    for (size_t i = 0; i < pk_fb_count && pk_w == 0; i++) {
        struct fb_info *fb = &pk_fbs[i];
        if (fb->framebuffer_bpp != 32 || fb->framebuffer_addr == 0)
            continue;
        pk_rotation = gterm_get_rotation(NULL, fb);
        bool side = pk_rotation == FLANTERM_FB_ROTATE_90 || pk_rotation == FLANTERM_FB_ROTATE_270;
        pk_w = side ? fb->framebuffer_height : fb->framebuffer_width;
        pk_h = side ? fb->framebuffer_width : fb->framebuffer_height;
    }
    if (pk_w < 640 || pk_h < 400)
        return false;
    int lines = pk_h < pk_w ? pk_h : pk_w;
    if (!pk_font_open('M', small, lines * 18 / 1080, &pk_small) || !pk_font_open('S', bold, lines * 22 / 1080, &pk_bold))
        return false;
    pk_canvas = ext_mem_alloc_counted((uint64_t)pk_w * pk_h, 4);
    pk_backdrop = ext_mem_alloc_counted((uint64_t)pk_w * pk_h, 4);
    int side = pk_h * 13 / 100;
    pk_logo = pk_scaled(logo, side * (int)logo->a / (int)logo->b, side);
    return true;
}

static const struct pk_image *pk_icon(const char *name, int side) {
    const struct pk_part *p = pk_find(name, 2);

    if (p == NULL && (p = pk_find("disk", 2)) == NULL)
        return NULL;
    for (size_t i = 0; i < pk_icon_count; i++)
        if (pk_icons[i].name == p->name && pk_icons[i].im.w == side)
            return &pk_icons[i].im;
    if (pk_icon_count == 16)
        return &pk_icons[0].im;
    pk_icons[pk_icon_count].name = p->name;
    pk_icons[pk_icon_count].im = pk_scaled(p, side, side);
    return &pk_icons[pk_icon_count++].im;
}

// keys and pointers, without waiting

static struct efi_simple_text_input_ex_protocol *pk_keys;
static struct efi_simple_pointer_protocol *pk_mice[PK_POINTERS];
static struct efi_absolute_pointer_protocol *pk_fingers[PK_POINTERS];
static size_t pk_mouse_count, pk_finger_count;

static size_t pk_locate(struct efi_guid *guid, void **out) {
    efi_handle *handles = NULL;
    size_t count = 0, n = 0;

    if (gST->console_in_handle != NULL && gBS->handle_protocol(gST->console_in_handle, guid, &out[0]) == EFI_SUCCESS)
        return 1;
    if (gBS->locate_handle_buffer(EFI_BY_PROTOCOL, guid, NULL, &count, &handles) != EFI_SUCCESS)
        return 0;
    for (size_t i = 0; i < count && n < PK_POINTERS; i++)
        if (gBS->handle_protocol(handles[i], guid, &out[n]) == EFI_SUCCESS)
            n++;
    gBS->free_pool(handles);
    return n;
}

static void pk_input_open(void) {
    struct efi_guid keys = EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL_GUID, mouse = EFI_SIMPLE_POINTER_PROTOCOL_GUID, finger = EFI_ABSOLUTE_POINTER_PROTOCOL_GUID;
    efi_key_toggle_state exposed = EFI_TOGGLE_STATE_VALID | EFI_KEY_STATE_EXPOSED;

    if (gBS->handle_protocol(gST->console_in_handle, &keys, (void **)&pk_keys) != EFI_SUCCESS)
        pk_keys = NULL;
    // so that holding Alt alone counts, as Option does on a Mac
    if (pk_keys != NULL)
        pk_keys->set_state(pk_keys, &exposed);
    pk_mouse_count = pk_locate(&mouse, (void **)pk_mice);
    pk_finger_count = pk_locate(&finger, (void **)pk_fingers);
}

static void pk_input_close(void) {
    efi_key_toggle_state usual = EFI_TOGGLE_STATE_VALID;
    if (pk_keys != NULL)
        pk_keys->set_state(pk_keys, &usual);
}

// 0 for none, GETCHAR_ and ASCII as getchar() has them, 1 for Alt by itself
static int pk_key(void) {
    struct efi_key_data kd = { 0 };

    if (pk_keys != NULL ? pk_keys->read_key_stroke_ex(pk_keys, &kd) != EFI_SUCCESS : gST->con_in->read_key_stroke(gST->con_in, &kd.key) != EFI_SUCCESS)
        return 0;
    if (kd.key.scan_code == 0 && kd.key.unicode_char == 0)
        return (kd.key_state.key_shift_state & EFI_SHIFT_STATE_VALID) && (kd.key_state.key_shift_state & (EFI_LEFT_ALT_PRESSED | EFI_RIGHT_ALT_PRESSED)) ? 1 : 0;
    switch (kd.key.scan_code) {
        case EFI_SCAN_LEFT: return GETCHAR_CURSOR_LEFT;
        case EFI_SCAN_UP: return GETCHAR_CURSOR_UP;
        case EFI_SCAN_RIGHT: return GETCHAR_CURSOR_RIGHT;
        case EFI_SCAN_DOWN: return GETCHAR_CURSOR_DOWN;
        case EFI_SCAN_HOME: return GETCHAR_HOME;
        case EFI_SCAN_END: return GETCHAR_END;
        case EFI_SCAN_ESC: return GETCHAR_ESCAPE;
    }
    if (kd.key.unicode_char == '\r')
        return '\n';
    return kd.key.unicode_char > 1 && kd.key.unicode_char < 127 ? kd.key.unicode_char : GETCHAR_F10;
}

static int pk_x, pk_y;
static bool pk_pointer_seen, pk_down;

// true for a press that just began
static bool pk_pointer(bool *moved) {
    bool down = pk_down, before = pk_down;

    *moved = false;
    for (size_t i = 0; i < pk_mouse_count; i++) {
        struct efi_simple_pointer_state s;
        if (pk_mice[i]->get_state(pk_mice[i], &s) != EFI_SUCCESS)
            continue;
        int64_t rx = pk_mice[i]->mode->resolution_x ? pk_mice[i]->mode->resolution_x : 4, ry = pk_mice[i]->mode->resolution_y ? pk_mice[i]->mode->resolution_y : 4;
        // about 12 dots a millimetre on a screen of 1080 lines
        int dx = s.relative_movement_x * (int64_t)pk_h / (rx * 90), dy = s.relative_movement_y * (int64_t)pk_h / (ry * 90);
        pk_x += dx;
        pk_y += dy;
        if (dx || dy)
            *moved = true;
        down = s.left_button != 0;
    }
    for (size_t i = 0; i < pk_finger_count; i++) {
        struct efi_absolute_pointer_state s;
        struct efi_absolute_pointer_mode *m = pk_fingers[i]->mode;
        if (pk_fingers[i]->get_state(pk_fingers[i], &s) != EFI_SUCCESS || m->absolute_max_x <= m->absolute_min_x || m->absolute_max_y <= m->absolute_min_y)
            continue;
        int x = (int64_t)(s.current_x - m->absolute_min_x) * pk_w / (int64_t)(m->absolute_max_x - m->absolute_min_x);
        int y = (int64_t)(s.current_y - m->absolute_min_y) * pk_h / (int64_t)(m->absolute_max_y - m->absolute_min_y);
        if (x != pk_x || y != pk_y)
            *moved = true;
        pk_x = x;
        pk_y = y;
        down = (s.active_buttons & 1) != 0;
    }
    pk_x = pk_x < 0 ? 0 : pk_x >= pk_w ? pk_w - 1 : pk_x;
    pk_y = pk_y < 0 ? 0 : pk_y >= pk_h ? pk_h - 1 : pk_y;
    if (*moved)
        pk_pointer_seen = true;
    pk_down = down;
    return down && !before;
}

static void pk_draw_pointer(void) {
    int size = pk_h / 54;
    // an arrow: its outline first, then a smaller one in it
    for (int pass = 0; pass < 2; pass++)
        for (int j = 0; j < size; j++)
            for (int i = 0; i <= j * 7 / 10; i++) {
                bool in = i > 0 && i < j * 7 / 10 - 1 && j < size - 1 - i / 3;
                if (j > size * 7 / 10 && i > j * 7 / 10 - (j - size * 7 / 10) * 2)
                    continue;
                if (pass == 0 || in)
                    pk_dot(pk_x + i, pk_y + j, pass == 0 ? 0xffffff : 0x000000, 255);
            }
}

// a V around x, y, its arms so long. way: 1 points down, -1 up
static void pk_chevron(int x, int y, int arm, int way) {
    for (int k = 0; k <= arm; k++)
        for (int t = 0; t <= arm / 3; t++) {
            pk_dot(x - k, y + way * (arm / 2 - k) + t, 0xffffff, 230);
            if (k)
                pk_dot(x + k, y + way * (arm / 2 - k) + t, 0xffffff, 230);
        }
}

static bool pk_in(struct pk_rect r) { return pk_x >= r.x && pk_y >= r.y && pk_x < r.x + r.w && pk_y < r.y + r.h; }

static const char *pk_value(struct menu_entry *e, const char *key) {
    char *v = e->body != NULL ? config_get_value(e->body, 0, key) : NULL;
    return v != NULL ? v : "";
}

static bool pk_is_below(struct menu_entry *e) { return e->sub != NULL && strcmp(pk_value(e, "BELOW"), "yes") == 0; }

static size_t pk_list(struct menu_entry *first, struct menu_entry **items) {
    size_t n = 0;
    for (struct menu_entry *e = first; e != NULL && n < PK_ITEMS; e = e->next)
        if (!should_skip_entry(e) && !pk_is_below(e))
            items[n++] = e;
    return n;
}

// The entry to start, or NULL for the text menu. *drawn tells whether there was a picker at all
static struct menu_entry *picker(struct menu_entry *chosen, uint64_t timeout_ms, bool wait, bool *drawn) {
    struct menu_entry *items[PK_ITEMS], *folder = NULL;
    struct menu_entry *under[PK_ITEMS];
    size_t count, at = 0, listed = SIZE_MAX, under_count = 0;
    // the line chosen in the list under an entry, -1 while it is closed, and the first line shown
    int line_at = -1, line_top = 0;
    char *s = config_get_value(NULL, 0, "PICKER_HIDDEN");
    bool hidden = s != NULL && strcmp(s, "yes") == 0 && !wait, moved;

    *drawn = pk_open();
    if (!*drawn)
        return NULL;
    pk_input_open();
    pk_x = pk_w / 2;
    pk_y = pk_h * 3 / 4;
    uint64_t end = rdtsc_usec() + timeout_ms * 1000;

    if (hidden) {
        pk_draw_logo();
        pk_show(256);
        for (;;) {
            bool pressed = pk_pointer(&moved);
            int key = pk_key();
            // Enter starts it at once
            if (key == '\n' || rdtsc_usec() >= end) {
                pk_input_close();
                return chosen;
            }
            if (key != 0 || pressed)
                break;
            stall(4000);
        }
        wait = true;
    }
    if (chosen != NULL && chosen->parent != NULL)
        folder = pk_is_below(chosen->parent) ? chosen->parent->parent : chosen->parent;
    pk_stretch(pk_find("backdrop", 2));

    int unit = pk_h < pk_w ? pk_h : pk_w, icon = unit * 13 / 100, cell = icon * 3 / 2, dirty = 1, light = 0, shown = 0, left = -1;
    bool fits = false;
    struct pk_rect cells[PK_ITEMS], lines[PK_ITEMS] = { 0 }, hint = { 0 }, go = { 0 }, foot[3] = { 0 };
    static const char *const words[3] = { "Shut Down", "Restart", "Firmware Settings" };
    bool firmware = reboot_to_fw_ui_supported();

open_folder:
    count = pk_list(folder != NULL ? folder->sub : menu_tree, items);
    if (count == 0 && folder != NULL) {
        folder = folder->parent;
        goto open_folder;
    }
    if (count == 0)
        return NULL;
    at = 0;
    for (size_t i = 0; i < count; i++)
        if (items[i] == chosen)
            at = i;
    fits = (int)count * cell <= pk_w - cell;
    shown = fits ? 0 : (int)at * cell;
    dirty = 1;
    listed = SIZE_MAX;

    for (;;) {
        // another entry, another list
        if (listed != at) {
            struct menu_entry *next = items[at]->next;
            listed = at;
            under_count = next != NULL && pk_is_below(next) ? pk_list(next->sub, under) : 0;
            line_at = -1;
            line_top = 0;
        }
        int seconds = wait ? 0 : (int)((end - rdtsc_usec()) / 1000000) + 1;
        int target = fits ? 0 : (int)at * cell;

        if (!wait && rdtsc_usec() >= end)
            goto start;
        if (seconds != left) {
            left = seconds;
            dirty = 1;
        }
        // a long row glides under the middle
        if (shown != target) {
            int step = (target - shown) / 4;
            shown += step ? step : target - shown;
            dirty = 1;
        }
        if (light < 256) {
            light = light + 32 > 256 ? 256 : light + 32;
            dirty = 1;
        }
        if (dirty) {
            int mid = pk_h * 42 / 100, x0 = fits ? (pk_w - (int)count * cell) / 2 : (pk_w - cell) / 2 - shown;

            memcpy(pk_canvas, pk_backdrop, (size_t)pk_w * pk_h * 4);
            for (size_t i = 0; i < count; i++) {
                struct pk_rect c = { x0 + (int)i * cell, mid - icon * 2 / 3, cell, icon * 4 / 3 + pk_small.height * 2 };
                const char *name = pk_value(items[i], "ICON");
                char kept[32];

                cells[i] = c;
                if (c.x + c.w < 0 || c.x > pk_w)
                    continue;
                strncpy(kept, *name ? name : "disk", sizeof(kept) - 1);
                kept[sizeof(kept) - 1] = 0;
                const struct pk_image *im = pk_icon(kept, icon);
                if (i == at)
                    pk_round((struct pk_rect){ c.x + (cell - icon * 5 / 4) / 2, mid - icon * 5 / 8, icon * 5 / 4, icon * 5 / 4 }, icon / 7, 0xffffff, 44);
                if (im != NULL)
                    pk_draw(im, c.x + (cell - icon) / 2, mid - icon / 2, i == at ? 255 : 215);
                pk_label(&pk_small, items[i]->name, c.x + cell / 2, mid + icon * 5 / 8 + pk_small.height * 2 / 3, cell * 15 / 16, 0xffffff, i == at ? 255 : 190);
            }
            // the button that starts what is chosen, under it
            int d = icon * 2 / 5, x = cells[at].x + (cell - d) / 2, y = mid + icon * 5 / 8 + pk_small.height * 4;
            hint = (struct pk_rect){ 0 };
            memset(lines, 0, sizeof(lines));
            if (line_at >= 0) {
                int h = pk_small.height, pad = h * 3 / 4, between = h / 2, high = pad * 2 + pk_bold.height + between + h, wide = icon * 9 / 2, top = mid + icon * 5 / 8 + h * 5 / 2;
                int room = (pk_h - h * 7 - top) / high, left = cells[at].x + cell / 2 - wide / 2;

                room = room < 1 ? 1 : room > (int)under_count ? (int)under_count : room;
                left = left < h ? h : left + wide > pk_w - h ? pk_w - h - wide : left;
                line_top = line_at < line_top ? line_at : line_at >= line_top + room ? line_at - room + 1 : line_top;
                pk_round((struct pk_rect){ left, top, wide, room * high + h }, h, 0x000000, 90);
                for (int i = line_top; i < line_top + room; i++) {
                    struct pk_rect r = { left + h / 2, top + h / 2 + (i - line_top) * high, wide - h, high - h / 4 };
                    const char *why = pk_value(under[i], "COMMENT");
                    int most = r.w - h * 3;

                    lines[i] = r;
                    if (i == line_at)
                        pk_round(r, h * 2 / 3, 0xffffff, 56);
                    pk_line(&pk_bold, under[i]->name, r.x + h, r.y + pad, most, 0xffffff, i == line_at ? 255 : 215);
                    pk_line(&pk_small, why, r.x + h, r.y + pad + pk_bold.height + between, most, 0xffffff, 170);
                }
                // there is more above or below
                if (line_top > 0)
                    pk_chevron(left + wide - h * 3 / 2, top + h, h / 3, -1);
                if (line_top + room < (int)under_count)
                    pk_chevron(left + wide - h * 3 / 2, top + room * high, h / 3, 1);
                go = (struct pk_rect){ 0 };
                goto below_done;
            }
            if (under_count > 0) {
                const char *words = "Earlier states";
                int h = pk_small.height, w = pk_width(&pk_small, words) + h * 3;
                hint = (struct pk_rect){ cells[at].x + (cell - w) / 2, y + d + h * 5 / 2, w, h * 2 };
                pk_round(hint, h, 0xffffff, pk_pointer_seen && pk_in(hint) ? 64 : 30);
                pk_text(&pk_small, words, hint.x + h * 3 / 4, hint.y + h / 2, 0xffffff, 220);
                pk_chevron(hint.x + w - h * 5 / 4, hint.y + h, h / 4, 1);
            }
            go = (struct pk_rect){ x, y, d, d };
            pk_round(go, d / 2, 0xffffff, pk_pointer_seen && pk_in(go) ? 255 : 225);
            for (int k = 0; k < d / 4; k++)
                for (int t = 0; t < d / 11 + 1; t++) {
                    pk_dot(x + d * 11 / 16 - k, y + d / 2 - k + t - d / 22, 0x1c1c1e, 255);
                    pk_dot(x + d * 11 / 16 - k, y + d / 2 + k + t - d / 22, 0x1c1c1e, 255);
                    pk_dot(x + d * 11 / 16 - k * 2, y + d / 2 + t - d / 22, 0x1c1c1e, 255);
                    pk_dot(x + d * 11 / 16 - k * 2 - 1, y + d / 2 + t - d / 22, 0x1c1c1e, 255);
                }
            const char *comment = pk_value(items[at], "COMMENT");
            char line[160] = "";
            if (!wait) {
                strcpy(line, "Starts by itself in ");
                char *p = append_uint_dec(line + strlen(line), left);
                strcpy(p, left == 1 ? " second" : " seconds");
            } else if (*comment) {
                strncpy(line, comment, sizeof(line) - 1);
            }
            pk_label(&pk_small, line, pk_w / 2, y + d + pk_small.height, pk_w * 2 / 3, 0xffffff, 170);
        below_done:
            if (folder != NULL)
                pk_label(&pk_bold, folder->name, pk_w / 2, mid - icon * 5 / 4, pk_w / 2, 0xffffff, 255);
            // what a computer can do besides starting
            int wide = 0, gap = pk_small.height * 2, n = firmware ? 3 : 2;
            for (int i = 0; i < n; i++)
                wide += pk_width(&pk_small, words[i]) + gap * 2;
            x = (pk_w - wide - gap * (n - 1) / 2) / 2;
            for (int i = 0; i < n; i++) {
                foot[i] = (struct pk_rect){ x, pk_h - pk_small.height * 5, pk_width(&pk_small, words[i]) + gap * 2, pk_small.height * 2 };
                pk_round(foot[i], pk_small.height, 0xffffff, pk_pointer_seen && pk_in(foot[i]) ? 64 : 30);
                pk_text(&pk_small, words[i], x + gap, foot[i].y + pk_small.height / 2, 0xffffff, 220);
                x += foot[i].w + gap / 2;
            }
            if (pk_pointer_seen)
                pk_draw_pointer();
            pk_show(light);
            dirty = 0;
        }

        bool pressed = pk_pointer(&moved);
        int key = pk_key();
        if (moved)
            dirty = 1;
        if ((moved || pressed || (key != 0 && key != '\n')) && !wait) {
            wait = true;
            dirty = 1;
        }
        if (pressed) {
            for (int i = 0; i < 3; i++)
                if (foot[i].w && pk_in(foot[i])) {
                    pk_input_close();
                    if (i == 2)
                        reboot_to_fw_ui();
                    gRT->reset_system(i == 0 ? EFI_RESET_SHUTDOWN : EFI_RESET_COLD, EFI_SUCCESS, 0, NULL);
                }
            if (pk_in(go))
                goto start;
            if (pk_in(hint))
                goto down;
            bool on_line = false;
            for (int i = 0; line_at >= 0 && i < (int)under_count; i++)
                if (pk_in(lines[i])) {
                    if (i == line_at)
                        goto start;
                    line_at = i;
                    dirty = 1;
                    on_line = true;
                    break;
                }
            if (on_line)
                continue;
            for (size_t i = 0; i < count; i++)
                if (pk_in(cells[i])) {
                    // the first press chooses, one on what is chosen starts it
                    if (i == at && line_at < 0)
                        goto start;
                    line_at = -1;
                    at = i;
                    dirty = 1;
                    break;
                }
        }
        switch (key) {
            case GETCHAR_CURSOR_LEFT: at = at == 0 ? count - 1 : at - 1; dirty = 1; break;
            case GETCHAR_CURSOR_RIGHT: case '\t': at = at + 1 == count ? 0 : at + 1; dirty = 1; break;
            case GETCHAR_CURSOR_DOWN:
            down:
                if (line_at + 1 < (int)under_count)
                    line_at++;
                wait = true;
                dirty = 1;
                break;
            case GETCHAR_CURSOR_UP:
                if (line_at >= 0)
                    line_at--;
                dirty = 1;
                break;
            case GETCHAR_HOME: at = 0; dirty = 1; break;
            case GETCHAR_END: at = count - 1; dirty = 1; break;
            case GETCHAR_ESCAPE: case '\b':
                if (line_at >= 0) {
                    line_at = -1;
                    dirty = 1;
                } else if (folder != NULL) {
                    chosen = folder;
                    folder = folder->parent;
                    goto open_folder;
                }
                break;
            case 't': case 'T':
                pk_input_close();
                return NULL;
            case '\n': case ' ':
            start:
                chosen = line_at >= 0 ? under[line_at] : items[at];
                if (chosen->sub != NULL) {
                    folder = chosen;
                    wait = true;
                    goto open_folder;
                }
                pk_input_close();
                // the logo takes over from here, the text of the start stays out of it
                if (strcmp(pk_value(chosen, "PROTOCOL"), "linux") == 0)
                    pk_draw_logo();
                else
                    memset(pk_canvas, 0, (size_t)pk_w * pk_h * 4);
                pk_show(256);
                return chosen;
        }
        stall(4000);
    }
}
