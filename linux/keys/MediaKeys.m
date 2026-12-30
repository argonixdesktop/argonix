// MediaKeys.m - does what the volume and brightness keys say, Control Center shows the slider for a moment
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/AppKit.h>
#import "SoundPane.h"
#import "ControlCenter.h"
#include "mediakeys.h"
#include <dirent.h>
#include <dispatch/dispatch.h>
#include <math.h>
#include <notify.h>
#include <stdio.h>
#include <string.h>
#include <systemd/sd-bus.h>

#define STEPS 16

// as Control Center counts its sliders
enum { LEVEL_DISPLAY, LEVEL_KEYBOARD, LEVEL_SOUND, LEVEL_MICROPHONE };

// ---- lights: read from /sys, set through logind, which lets the person at the computer do it

struct light {
    char subsystem[16], name[64];
    int max;
};

static int readNumber(const char *subsystem, const char *name, const char *what)
{
    char path[256];
    int value = -1;
    FILE *f;

    snprintf(path, sizeof(path), "/sys/class/%s/%s/%s", subsystem, name, what);
    if ((f = fopen(path, "r")) != NULL) {
        if (fscanf(f, "%d", &value) != 1)
            value = -1;
        fclose(f);
    }
    return value;
}

static int rank(const char *subsystem, const char *name)
{
    char path[256], word[32] = "";
    FILE *f;
    int r = 0;

    if (strcmp(subsystem, "leds") == 0)
        return strstr(name, "kbd_backlight") != NULL ? 1 : -1;
    snprintf(path, sizeof(path), "/sys/class/backlight/%s/type", name);
    if ((f = fopen(path, "r")) != NULL) {
        if (fscanf(f, "%31s", word) == 1)
            r = strcmp(word, "firmware") == 0 ? 3 : strcmp(word, "platform") == 0 ? 2 : 1;
        fclose(f);
    }
    // of two graphics cards the one with the panel
    snprintf(path, sizeof(path), "/sys/class/backlight/%s/device/enabled", name);
    if ((f = fopen(path, "r")) != NULL) {
        if (fscanf(f, "%31s", word) == 1)
            r += strcmp(word, "enabled") == 0 ? 10 : -1;
        fclose(f);
    }
    return r;
}

static BOOL findLight(const char *subsystem, struct light *light)
{
    char path[64];
    struct dirent *entry;
    int best = -1;
    DIR *dir;

    snprintf(path, sizeof(path), "/sys/class/%s", subsystem);
    dir = opendir(path);
    while (dir != NULL && (entry = readdir(dir)) != NULL) {
        int r, max;

        if (entry->d_name[0] == '.' || strlen(entry->d_name) >= sizeof(light->name) || (r = rank(subsystem, entry->d_name)) <= best)
            continue;
        if ((max = readNumber(subsystem, entry->d_name, "max_brightness")) <= 0)
            continue;
        best = r;
        snprintf(light->subsystem, sizeof(light->subsystem), "%s", subsystem);
        snprintf(light->name, sizeof(light->name), "%s", entry->d_name);
        light->max = max;
    }
    if (dir != NULL)
        closedir(dir);
    return best >= 0;
}

static BOOL setLight(const struct light *light, int value)
{
    static sd_bus *bus;
    sd_bus_error error = SD_BUS_ERROR_NULL;
    int r = 0;

    if (bus == NULL && (r = sd_bus_open_system(&bus)) < 0) {
        fprintf(stderr, "MediaKeys: no system bus: %s\n", strerror(-r));
        return NO;
    }
    r = sd_bus_call_method(bus, "org.freedesktop.login1", "/org/freedesktop/login1/session/auto", "org.freedesktop.login1.Session",
                           "SetBrightness", &error, NULL, "ssu", light->subsystem, light->name, (uint32_t)value);
    if (r < 0) {
        fprintf(stderr, "MediaKeys: %s not set: %s\n", light->name, error.message ? error.message : strerror(-r));
        // a connection logind or the bus closed
        if (!sd_bus_error_is_set(&error)) {
            sd_bus_unref(bus);
            bus = NULL;
        }
    }
    sd_bus_error_free(&error);
    return r >= 0;
}

// the eye sees the lower part finer: equal steps look equal on a square curve. A panel is never set to dark
static CGFloat stepPanel(const struct light *light, int direction)
{
    int now = readNumber(light->subsystem, light->name, "brightness"), new;
    CGFloat level = sqrt((CGFloat)MAX(now, 0) / light->max);

    level = MIN(1, MAX(1.0 / STEPS, (round(level * STEPS) + direction) / STEPS));
    new = MAX(1, (int)lround(level * level * light->max));
    if (new == now && direction != 0)
        new = MIN(light->max, MAX(1, now + direction));
    return setLight(light, new) ? level : -1;
}

static CGFloat stepKeyboard(const struct light *light, int direction)
{
    int now = MAX(0, readNumber(light->subsystem, light->name, "brightness"));
    int step = MAX(1, light->max / 8), new = direction == 0 ? (now > 0 ? 0 : light->max) : MIN(light->max, MAX(0, now + direction * step));

    return setLight(light, new) ? (CGFloat)new / light->max : -1;
}

// ---- keys

static void volume(int direction)
{
    AudioDeviceID device = PDSoundDefault(NO);
    Float32 level;

    if (device == kAudioObjectUnknown)
        return;
    level = PDSoundVolume(device);
    if (direction == 0) {
        PDSoundSetMuted(device, !PDSoundMuted(device));
    } else {
        level = MIN(1, MAX(0, (roundf(level * STEPS) + direction) / STEPS));
        if (direction > 0 && PDSoundMuted(device))
            PDSoundSetMuted(device, NO);
        PDSoundSetVolume(device, level);
    }
    [[ControlCenter shared] showLevel:LEVEL_SOUND];
    // a held key ticks along instead of a hundred players at once
    static NSTimeInterval last;
    NSTimeInterval now = [NSDate timeIntervalSinceReferenceDate];
    if (!PDSoundMuted(device) && fabs(now - last) > .09 && [NSSound argonChoice:ArgonVolumeFeedbackKey]) {
        last = now;
        [NSSound argonPlayEffect:@"Volume"];
    }
}

static void pressed(const char *key)
{
    struct light light;
    CGFloat level;
    int direction = strstr(key, "-up") ? 1 : strstr(key, "-down") ? -1 : 0;

    if (strncmp(key, "volume", 6) == 0 || strcmp(key, "mute") == 0) {
        volume(direction);
    } else if (strcmp(key, "mic-mute") == 0) {
        AudioDeviceID device = PDSoundDefault(YES);

        if (device == kAudioObjectUnknown)
            return;
        PDSoundSetMuted(device, !PDSoundMuted(device));
        [[ControlCenter shared] showLevel:LEVEL_MICROPHONE];
    } else if (strncmp(key, "brightness", 10) == 0) {
        if (findLight("backlight", &light) && (level = stepPanel(&light, direction)) >= 0)
            [[ControlCenter shared] showLevel:LEVEL_DISPLAY];
    } else if (findLight("leds", &light) && (level = stepKeyboard(&light, direction)) >= 0) {
        [[ControlCenter shared] showLevel:LEVEL_KEYBOARD];
    }
}

void MKStart(void)
{
    static const char *const keys[] = MKKeys;

    for (size_t i = 0; i < sizeof(keys) / sizeof(*keys); i++) {
        const char *key = keys[i];
        char name[96];
        int token;

        snprintf(name, sizeof(name), MKPrefix "%s", key);
        notify_register_dispatch(name, &token, dispatch_get_main_queue(), ^(int t) {
            NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];

            pressed(key);
            [pool release];
        });
    }
}

// Control Center uses the same perceptual scale and minimum as the keys.
double MKLightLevel(int keyboard)
{
    struct light light;
    if (!findLight(keyboard ? "leds" : "backlight", &light))
        return -1;
    double level = (double)readNumber(light.subsystem, light.name, "brightness") / light.max;
    return level < 0 ? -1 : keyboard ? level : sqrt(level);
}

void MKSetLightLevel(int keyboard, double level)
{
    struct light light;
    if (findLight(keyboard ? "leds" : "backlight", &light)) {
        int value = lround((keyboard ? level : level * level) * light.max);
        setLight(&light, MIN(light.max, MAX(keyboard ? 0 : 1, value)));
    }
}
