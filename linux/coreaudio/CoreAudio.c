// CoreAudio.c - the CoreAudio HAL's object properties on Linux, over the PulseAudio protocol PipeWire serves
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// sinks and sources are devices. A copy of the server's list is kept by its change events, so reads never wait on it,
// and a listener hears of a change however it was made. IOProcs are not here: apps on Linux play through the server
#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <pthread.h>
#include <pulse/pulseaudio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_DEVICES 64
#define MAX_LISTENERS 256
// a device's number is its index at the server with its direction above, 1 is the system object
#define OUTPUT_BASE 0x01000000u
#define INPUT_BASE 0x02000000u

typedef struct {
    AudioDeviceID id;
    uint32_t index;
    bool input, running;
    char name[256], title[256];
    pa_cvolume volume;
    int muted;
    uint32_t rate, channels;
} Device;

typedef struct {
    Device devices[MAX_DEVICES];
    int count;
    char output[256], input[256];
} State;

typedef struct {
    AudioObjectID object;
    AudioObjectPropertyAddress address;
    AudioObjectPropertyListenerProc proc;
    void *data;
} Listener;

static pa_threaded_mainloop *loop;
static pa_context *context;
static pthread_once_t once = PTHREAD_ONCE_INIT;
// guarded by lock: current and listeners. gathering belongs to the server's thread
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static State current, gathering;
static Listener listeners[MAX_LISTENERS];
static int listenerCount;
static int pending;
static bool again, settled;
static dispatch_queue_t notifyQueue;

static void connectServer(void);
static void refresh(void);

static void tell(AudioObjectID object, AudioObjectPropertySelector selector, AudioObjectPropertyScope scope)
{
    AudioObjectPropertyAddress address = { selector, scope, kAudioObjectPropertyElementMain };
    Listener found[MAX_LISTENERS];
    int count = 0;

    pthread_mutex_lock(&lock);
    for (int i = 0; i < listenerCount; i++)
        if (listeners[i].object == object &&
            (listeners[i].address.mSelector == selector || listeners[i].address.mSelector == kAudioObjectPropertySelectorWildcard))
            found[count++] = listeners[i];
    pthread_mutex_unlock(&lock);
    for (int i = 0; i < count; i++)
        found[i].proc(object, 1, &address, found[i].data);
}

static const Device *find(const State *s, AudioDeviceID id)
{
    for (int i = 0; i < s->count; i++)
        if (s->devices[i].id == id)
            return &s->devices[i];
    return NULL;
}

// the gathered list becomes the current one, and what differs is told off the server's thread
static void publish(void)
{
    State *old = malloc(sizeof(State)), *new = malloc(sizeof(State));

    if (old == NULL || new == NULL) {
        free(old);
        free(new);
        return;
    }
    pthread_mutex_lock(&lock);
    *old = current;
    current = gathering;
    *new = current;
    pthread_mutex_unlock(&lock);
    dispatch_async(notifyQueue, ^{
        bool list = old->count != new->count;

        for (int i = 0; i < new->count; i++) {
            const Device *d = &new->devices[i], *was = find(old, d->id);
            AudioObjectPropertyScope scope = d->input ? kAudioObjectPropertyScopeInput : kAudioObjectPropertyScopeOutput;

            if (was == NULL) {
                list = true;
                continue;
            }
            if (!pa_cvolume_equal(&was->volume, &d->volume))
                tell(d->id, kAudioDevicePropertyVolumeScalar, scope);
            if (was->muted != d->muted)
                tell(d->id, kAudioDevicePropertyMute, scope);
            if (was->running != d->running)
                tell(d->id, kAudioDevicePropertyDeviceIsRunningSomewhere, kAudioObjectPropertyScopeGlobal);
        }
        if (list)
            tell(kAudioObjectSystemObject, kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal);
        if (strcmp(old->output, new->output) != 0) {
            tell(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal);
            tell(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultSystemOutputDevice, kAudioObjectPropertyScopeGlobal);
        }
        if (strcmp(old->input, new->input) != 0)
            tell(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultInputDevice, kAudioObjectPropertyScopeGlobal);
        free(old);
        free(new);
    });
}

static void settle(void)
{
    settled = true;
    pa_threaded_mainloop_signal(loop, 0);
}

static void finished(void)
{
    if (--pending > 0)
        return;
    publish();
    settle();
    if (again) {
        again = false;
        refresh();
    }
}

static void add(uint32_t index, bool input, const char *name, const char *title, const pa_cvolume *volume, int muted,
                const pa_sample_spec *spec, bool running)
{
    Device *d;

    if (gathering.count == MAX_DEVICES)
        return;
    d = &gathering.devices[gathering.count++];
    memset(d, 0, sizeof(*d));
    d->id = (input ? INPUT_BASE : OUTPUT_BASE) + index;
    d->index = index;
    d->input = input;
    d->running = running;
    snprintf(d->name, sizeof(d->name), "%s", name);
    snprintf(d->title, sizeof(d->title), "%s", title ? title : name);
    d->volume = *volume;
    d->muted = muted;
    d->rate = spec->rate;
    d->channels = spec->channels;
}

static void sinkInfo(pa_context *c, const pa_sink_info *i, int eol, void *data)
{
    if (eol)
        finished();
    else
        add(i->index, false, i->name, i->description, &i->volume, i->mute, &i->sample_spec, i->state == PA_SINK_RUNNING);
}

static void sourceInfo(pa_context *c, const pa_source_info *i, int eol, void *data)
{
    if (eol)
        finished();
    // what a sink plays can be recorded as well, which is not a microphone to offer
    else if (i->monitor_of_sink == PA_INVALID_INDEX)
        add(i->index, true, i->name, i->description, &i->volume, i->mute, &i->sample_spec, i->state == PA_SOURCE_RUNNING);
}

static void serverInfo(pa_context *c, const pa_server_info *i, void *data)
{
    if (i) {
        snprintf(gathering.output, sizeof(gathering.output), "%s", i->default_sink_name ? i->default_sink_name : "");
        snprintf(gathering.input, sizeof(gathering.input), "%s", i->default_source_name ? i->default_source_name : "");
    }
    finished();
}

static void begin(pa_operation *operation)
{
    if (operation)
        pa_operation_unref(operation);
    else
        finished();
}

static void refresh(void)
{
    if (pending > 0) {
        again = true;
        return;
    }
    memset(&gathering, 0, sizeof(gathering));
    pending = 3;
    begin(pa_context_get_server_info(context, serverInfo, NULL));
    begin(pa_context_get_sink_info_list(context, sinkInfo, NULL));
    begin(pa_context_get_source_info_list(context, sourceInfo, NULL));
}

static void subscribed(pa_context *c, pa_subscription_event_type_t type, uint32_t index, void *data)
{
    refresh();
}

static void retry(pa_mainloop_api *api, pa_time_event *event, const struct timeval *when, void *data)
{
    api->time_free(event);
    connectServer();
}

static void stateChanged(pa_context *c, void *data)
{
    pa_operation *o;

    if (c != context)
        return;
    switch (pa_context_get_state(c)) {
    case PA_CONTEXT_READY:
        pa_context_set_subscribe_callback(c, subscribed, NULL);
        if ((o = pa_context_subscribe(c, PA_SUBSCRIPTION_MASK_SINK | PA_SUBSCRIPTION_MASK_SOURCE | PA_SUBSCRIPTION_MASK_SERVER, NULL, NULL)))
            pa_operation_unref(o);
        refresh();
        break;
    case PA_CONTEXT_FAILED:
    case PA_CONTEXT_TERMINATED: {
        // the sound server restarts or starts late, and until then there are no devices
        struct timeval when;

        pending = 0;
        again = false;
        memset(&gathering, 0, sizeof(gathering));
        publish();
        settle();
        pa_gettimeofday(&when);
        pa_timeval_add(&when, 2 * PA_USEC_PER_SEC);
        pa_threaded_mainloop_get_api(loop)->time_new(pa_threaded_mainloop_get_api(loop), &when, retry, NULL);
        break;
    }
    default:
        break;
    }
}

static void connectServer(void)
{
    if (context) {
        pa_context *old = context;

        context = NULL;
        pa_context_unref(old);
    }
    context = pa_context_new(pa_threaded_mainloop_get_api(loop), "Argonix");
    pa_context_set_state_callback(context, stateChanged, NULL);
    // a refusal calls stateChanged as well, which tries again
    pa_context_connect(context, NULL, PA_CONTEXT_NOAUTOSPAWN | PA_CONTEXT_NOFAIL, NULL);
}

static void expired(pa_mainloop_api *api, pa_time_event *event, const struct timeval *when, void *data)
{
    api->time_free(event);
    settle();
}

static void start(void)
{
    struct timeval when;

    notifyQueue = dispatch_queue_create("org.puredarwin.argon.coreaudio", NULL);
    if ((loop = pa_threaded_mainloop_new()) == NULL)
        return;
    pa_threaded_mainloop_lock(loop);
    connectServer();
    pa_threaded_mainloop_start(loop);
    // the first read waits for the first list, but not long: a listener hears of it later
    pa_gettimeofday(&when);
    pa_timeval_add(&when, 500 * PA_USEC_PER_MSEC);
    pa_threaded_mainloop_get_api(loop)->time_new(pa_threaded_mainloop_get_api(loop), &when, expired, NULL);
    while (!settled)
        pa_threaded_mainloop_wait(loop);
    pa_threaded_mainloop_unlock(loop);
}

static bool deviceFor(AudioDeviceID id, Device *out)
{
    const Device *d;

    pthread_mutex_lock(&lock);
    if ((d = find(&current, id)))
        *out = *d;
    pthread_mutex_unlock(&lock);
    return d != NULL;
}

static AudioDeviceID defaultDevice(bool input)
{
    AudioDeviceID id = kAudioObjectUnknown;

    pthread_mutex_lock(&lock);
    for (int i = 0; i < current.count; i++)
        if (current.devices[i].input == input && strcmp(current.devices[i].name, input ? current.input : current.output) == 0)
            id = current.devices[i].id;
    pthread_mutex_unlock(&lock);
    return id;
}

static OSStatus give(UInt32 *size, void *out, const void *value, UInt32 length)
{
    if (out) {
        if (*size < length)
            return kAudioHardwareBadPropertySizeError;
        memcpy(out, value, length);
    }
    *size = length;
    return noErr;
}

static OSStatus giveString(UInt32 *size, void *out, const char *text)
{
    CFStringRef s;

    if (out == NULL)
        return *size = sizeof(s), noErr;
    if (*size < sizeof(s))
        return kAudioHardwareBadPropertySizeError;
    s = CFStringCreateWithCString(NULL, text, kCFStringEncodingUTF8);
    return give(size, out, &s, sizeof(s));
}

// both the size and the value of a property, the value when out is not NULL
static OSStatus get(AudioObjectID object, const AudioObjectPropertyAddress *a, UInt32 *size, void *out)
{
    Device d;

    if (a == NULL || size == NULL)
        return kAudioHardwareIllegalOperationError;
    pthread_once(&once, start);
    if (object == kAudioObjectSystemObject) {
        AudioDeviceID id, ids[MAX_DEVICES];
        UInt32 count = 0;

        switch (a->mSelector) {
        case kAudioHardwarePropertyDevices:
            pthread_mutex_lock(&lock);
            for (int i = 0; i < current.count; i++)
                ids[count++] = current.devices[i].id;
            pthread_mutex_unlock(&lock);
            // a short buffer gets the devices that fit
            if (out && *size < count * sizeof(id))
                count = *size / sizeof(id);
            return give(size, out, ids, count * sizeof(id));
        case kAudioHardwarePropertyDefaultInputDevice:
            id = defaultDevice(true);
            return give(size, out, &id, sizeof(id));
        case kAudioHardwarePropertyDefaultOutputDevice:
        case kAudioHardwarePropertyDefaultSystemOutputDevice:
            id = defaultDevice(false);
            return give(size, out, &id, sizeof(id));
        }
        return kAudioHardwareUnknownPropertyError;
    }
    if (!deviceFor(object, &d))
        return kAudioHardwareBadObjectError;
    switch (a->mSelector) {
    case kAudioObjectPropertyName:
        return giveString(size, out, d.title);
    case kAudioDevicePropertyDeviceUID:
        return giveString(size, out, d.name);
    case kAudioDevicePropertyStreams: {
        bool here = a->mScope == kAudioObjectPropertyScopeGlobal || (a->mScope == kAudioObjectPropertyScopeInput) == d.input;
        // one stream each, which has no properties of its own
        AudioStreamID stream = d.id | 0x10000000u;

        return give(size, out, &stream, here ? sizeof(stream) : 0);
    }
    case kAudioDevicePropertyNominalSampleRate: {
        Float64 rate = d.rate;

        return give(size, out, &rate, sizeof(rate));
    }
    case kAudioDevicePropertyVolumeScalar: {
        // the server's own scale, the one other mixers show
        Float32 v = (Float32)pa_cvolume_max(&d.volume) / PA_VOLUME_NORM;

        v = v > 1 ? 1 : v;
        return give(size, out, &v, sizeof(v));
    }
    case kAudioDevicePropertyMute: {
        UInt32 v = d.muted != 0;

        return give(size, out, &v, sizeof(v));
    }
    case kAudioDevicePropertyDeviceIsAlive: {
        UInt32 v = 1;

        return give(size, out, &v, sizeof(v));
    }
    case kAudioDevicePropertyDeviceIsRunningSomewhere: {
        UInt32 v = d.running;

        return give(size, out, &v, sizeof(v));
    }
    }
    return kAudioHardwareUnknownPropertyError;
}

Boolean AudioObjectHasProperty(AudioObjectID object, const AudioObjectPropertyAddress *address)
{
    UInt32 size = 0;

    return get(object, address, &size, NULL) == noErr;
}

OSStatus AudioObjectIsPropertySettable(AudioObjectID object, const AudioObjectPropertyAddress *address, Boolean *settable)
{
    UInt32 size = 0;
    OSStatus status = get(object, address, &size, NULL);

    if (status == noErr)
        *settable = object == kAudioObjectSystemObject ? address->mSelector != kAudioHardwarePropertyDevices
            : address->mSelector == kAudioDevicePropertyVolumeScalar || address->mSelector == kAudioDevicePropertyMute;
    return status;
}

OSStatus AudioObjectGetPropertyDataSize(AudioObjectID object, const AudioObjectPropertyAddress *address, UInt32 qualifierSize,
                                        const void *qualifier, UInt32 *size)
{
    return get(object, address, size, NULL);
}

OSStatus AudioObjectGetPropertyData(AudioObjectID object, const AudioObjectPropertyAddress *address, UInt32 qualifierSize,
                                    const void *qualifier, UInt32 *size, void *out)
{
    return out ? get(object, address, size, out) : kAudioHardwareIllegalOperationError;
}

// the change comes back as the server's event, which updates the list and tells the listeners
OSStatus AudioObjectSetPropertyData(AudioObjectID object, const AudioObjectPropertyAddress *a, UInt32 qualifierSize,
                                    const void *qualifier, UInt32 size, const void *data)
{
    bool system = object == kAudioObjectSystemObject;
    pa_operation *o = NULL;
    OSStatus status = noErr;
    AudioDeviceID wanted = object;
    Device d;

    if (a == NULL || data == NULL)
        return kAudioHardwareIllegalOperationError;
    if (size != sizeof(UInt32))
        return kAudioHardwareBadPropertySizeError;
    pthread_once(&once, start);
    if (system)
        memcpy(&wanted, data, sizeof(wanted));
    if (!deviceFor(wanted, &d))
        return system ? kAudioHardwareBadDeviceError : kAudioHardwareBadObjectError;
    pa_threaded_mainloop_lock(loop);
    if (context == NULL || pa_context_get_state(context) != PA_CONTEXT_READY) {
        status = kAudioHardwareNotRunningError;
    } else if (system && a->mSelector == kAudioHardwarePropertyDefaultOutputDevice && !d.input) {
        o = pa_context_set_default_sink(context, d.name, NULL, NULL);
    } else if (system && a->mSelector == kAudioHardwarePropertyDefaultInputDevice && d.input) {
        o = pa_context_set_default_source(context, d.name, NULL, NULL);
    } else if (system && a->mSelector == kAudioHardwarePropertyDefaultSystemOutputDevice && !d.input) {
        // alerts have no output of their own here, they follow the default
    } else if (!system && a->mSelector == kAudioDevicePropertyVolumeScalar) {
        Float32 v;

        memcpy(&v, data, sizeof(v));
        v = v < 0 ? 0 : v > 1 ? 1 : v;
        // the balance between the channels stays, unless there is none left to scale
        if (pa_cvolume_max(&d.volume) == PA_VOLUME_MUTED)
            pa_cvolume_set(&d.volume, d.channels, (pa_volume_t)(v * PA_VOLUME_NORM));
        else
            pa_cvolume_scale(&d.volume, (pa_volume_t)(v * PA_VOLUME_NORM));
        o = d.input ? pa_context_set_source_volume_by_index(context, d.index, &d.volume, NULL, NULL)
                    : pa_context_set_sink_volume_by_index(context, d.index, &d.volume, NULL, NULL);
        // reads before the event already see it, so a slider being dragged does not jump back
        pthread_mutex_lock(&lock);
        for (int i = 0; i < current.count; i++)
            if (current.devices[i].id == d.id)
                current.devices[i].volume = d.volume;
        pthread_mutex_unlock(&lock);
    } else if (!system && a->mSelector == kAudioDevicePropertyMute) {
        UInt32 v;

        memcpy(&v, data, sizeof(v));
        o = d.input ? pa_context_set_source_mute_by_index(context, d.index, v != 0, NULL, NULL)
                    : pa_context_set_sink_mute_by_index(context, d.index, v != 0, NULL, NULL);
    } else {
        status = kAudioHardwareUnknownPropertyError;
    }
    if (o)
        pa_operation_unref(o);
    pa_threaded_mainloop_unlock(loop);
    return status;
}

OSStatus AudioObjectAddPropertyListener(AudioObjectID object, const AudioObjectPropertyAddress *address,
                                        AudioObjectPropertyListenerProc proc, void *data)
{
    OSStatus status = noErr;

    if (address == NULL || proc == NULL)
        return kAudioHardwareIllegalOperationError;
    pthread_once(&once, start);
    pthread_mutex_lock(&lock);
    if (listenerCount == MAX_LISTENERS)
        status = kAudioHardwareUnspecifiedError;
    else
        listeners[listenerCount++] = (Listener){ object, *address, proc, data };
    pthread_mutex_unlock(&lock);
    return status;
}

OSStatus AudioObjectRemovePropertyListener(AudioObjectID object, const AudioObjectPropertyAddress *address,
                                           AudioObjectPropertyListenerProc proc, void *data)
{
    pthread_mutex_lock(&lock);
    for (int i = 0; i < listenerCount; i++)
        if (listeners[i].object == object && listeners[i].proc == proc && listeners[i].data == data &&
            address && listeners[i].address.mSelector == address->mSelector && listeners[i].address.mScope == address->mScope) {
            listeners[i] = listeners[--listenerCount];
            break;
        }
    pthread_mutex_unlock(&lock);
    return noErr;
}
