// Mac device buffer contract: drive the real setup/listener/close paths with Core Audio property notifications,
// including synchronous format notifications from a buffer write and device removal during disposal. No hardware needed.
#include <AudioToolbox/AudioToolbox.h>
#include <assert.h>
#include <pthread.h>
#include <stddef.h>
#include <time.h>

static AudioComponent mock_find(AudioComponent, const AudioComponentDescription *);
static OSStatus mock_new(AudioComponent, AudioComponentInstance *);
static OSStatus mock_get(AudioUnit, AudioUnitPropertyID, AudioUnitScope, AudioUnitElement, void *, UInt32 *);
static OSStatus mock_set(AudioUnit, AudioUnitPropertyID, AudioUnitScope, AudioUnitElement, const void *, UInt32);
static OSStatus mock_add(AudioUnit, AudioUnitPropertyID, AudioUnitPropertyListenerProc, void *);
static OSStatus mock_remove(AudioUnit, AudioUnitPropertyID, AudioUnitPropertyListenerProc, void *);
static OSStatus mock_init(AudioUnit);
static OSStatus mock_start(AudioUnit);
static OSStatus mock_stop(AudioUnit);
static OSStatus mock_uninit(AudioUnit);
static OSStatus mock_dispose(AudioComponentInstance);
#define AudioComponentFindNext mock_find
#define AudioComponentInstanceNew mock_new
#define AudioUnitGetProperty mock_get
#define AudioUnitSetProperty mock_set
#define AudioUnitAddPropertyListener mock_add
#define AudioUnitRemovePropertyListenerWithUserData mock_remove
#define AudioUnitInitialize mock_init
#define AudioOutputUnitStart mock_start
#define AudioOutputUnitStop mock_stop
#define AudioUnitUninitialize mock_uninit
#define AudioComponentInstanceDispose mock_dispose
static OSStatus mock_aogpd(AudioObjectID id, const AudioObjectPropertyAddress *pa, UInt32 q, const void *qd, UInt32 *sz, void *data);
#define AudioObjectGetPropertyData mock_aogpd
static OSStatus mock_aogpds(AudioObjectID, const AudioObjectPropertyAddress *, UInt32, const void *, UInt32 *);
#define AudioObjectGetPropertyDataSize mock_aogpds
static AudioObjectPropertyListenerProc devices_route_listener, system_route_listener, device_route_listener, layout_route_listener;
static OSStatus mock_route_add(AudioObjectID id, const AudioObjectPropertyAddress *pa, AudioObjectPropertyListenerProc cb, void *ctx) {
    assert(!ctx);
    if (id == kAudioObjectSystemObject && pa->mSelector == kAudioHardwarePropertyDevices) devices_route_listener = cb;
    else if (id == kAudioObjectSystemObject) { assert(pa->mSelector == kAudioHardwarePropertyDefaultOutputDevice); system_route_listener = cb; }
    else if (pa->mSelector == kAudioDevicePropertyPreferredChannelLayout) { assert(pa->mScope == kAudioObjectPropertyScopeOutput); layout_route_listener = cb; }
    else { assert(pa->mSelector == kAudioDevicePropertyStreamFormat); device_route_listener = cb; }
    return noErr;
}
static OSStatus mock_route_remove(AudioObjectID id, const AudioObjectPropertyAddress *pa, AudioObjectPropertyListenerProc cb, void *ctx) {
    (void)id; (void)cb; (void)ctx;
    if (pa->mSelector == kAudioDevicePropertyPreferredChannelLayout) layout_route_listener = NULL; else device_route_listener = NULL;
    return noErr;
}
static OSStatus mock_system_set(AudioObjectID id, const AudioObjectPropertyAddress *pa, UInt32 q, const void *qd, UInt32 sz, const void *data);
#define AudioObjectSetPropertyData mock_system_set
#define AudioObjectAddPropertyListener mock_route_add
#define AudioObjectRemovePropertyListener mock_route_remove
static int mock_once(pthread_once_t *, void (*)(void));
#define pthread_once mock_once
// The system can refuse a new thread for a moment. The fixture refuses the next `threads_refused` ones, and keeps the last one joined.
static int threads_refused, joins;
static int mock_create(pthread_t *t, const pthread_attr_t *at, void *(*fn)(void *), void *arg) { return threads_refused > 0 ? threads_refused--, EAGAIN : pthread_create(t, at, fn, arg); }
static int mock_join(pthread_t t, void **r) { joins++; return t ? pthread_join(t, r) : ESRCH; }
#define pthread_create mock_create
#define pthread_join mock_join
#include "../hle.h"
#undef die   // where the app would end itself this test fails, with an exit code instead of a crash
#define die(...) do { fprintf(stderr, "FAIL the app ends itself: " __VA_ARGS__); fputc('\n', stderr); _exit(1); } while (0)
#include "../hle_audio.c"
#undef pthread_create
#undef pthread_join
#undef pthread_once
__thread _Atomic int dm_host_work;   // defined by the graphics host in a full build

// The fixture steps the watchdog itself. Keep the route listener's normal initialization.
static int mock_once(pthread_once_t *once, void (*init)(void)) {
    return init == au_watchdog_start ? 0 : pthread_once(once, init);
}

enum { SYS_OUT = 100 };
static _Atomic AudioDeviceID default_device = SYS_OUT;
static struct {
    AudioDeviceID device;
    Float64 rate;
    AudioValueRange range;
    UInt32 frames;
    AudioUnitPropertyListenerProc device_listener, format_listener;
    unsigned writes, disposals, input_formats;
    OSStatus init_error;
    _Atomic int route_ch;                // the fixture changes the device's channel count while queued route checks may read it
    int format_ch;                       // channels of the unit's input format, as last set
    int fixed;                           // the unit is of the kind that stays on the device it is given
    AudioChannelLayoutTag layout_tag;    // the unit's input channel layout, as last set (0: none)
} unit;
// The Mac's sound devices for test_home; without any (box_n 0) the tests before it see one output, SYS_OUT
typedef struct { AudioDeviceID id; const char *name, *uid; UInt32 kind; int channels, unplugged, refuses; } box_device;
static box_device box[8]; static _Atomic int box_n; static pthread_mutex_t box_mu = PTHREAD_MUTEX_INITIALIZER;
static int box_get(AudioDeviceID id, box_device *d) { int yes = 0; pthread_mutex_lock(&box_mu); for (int i = 0; i < box_n; i++) if (box[i].id == id) { *d = box[i]; yes = 1; } pthread_mutex_unlock(&box_mu); return yes; }
static _Atomic int system_sets;   // whoever sets anything of the Mac's sound
static AudioUnit fake_au(void) { return (AudioUnit)&unit; }
static int check_open_publication;
static void changed(AudioUnitPropertyID id, AudioUnitScope scope, AudioUnitElement el) {
    AudioUnitPropertyListenerProc cb = id == kAudioOutputUnitProperty_CurrentDevice ? unit.device_listener : unit.format_listener;
    if (cb) cb(&unit, fake_au(), id, scope, el);
}
static AudioComponent mock_find(AudioComponent c, const AudioComponentDescription *d) {
    (void)c; assert(d->componentSubType == kAudioUnitSubType_DefaultOutput || (box_n && d->componentSubType == kAudioUnitSubType_HALOutput)); unit.fixed = d->componentSubType == kAudioUnitSubType_HALOutput; return (AudioComponent)&unit;
}
static OSStatus mock_new(AudioComponent c, AudioComponentInstance *au) {
    if (check_open_publication) {
        // Lifecycle/watchdog readers must never find the output while its unit is being constructed.
        aout *pending = (aout *)((char *)au - offsetof(aout, au));
        pthread_mutex_lock(&g_aos_lock);
        for (int i = 0; i < AOMAX; i++) assert(g_aos[i] != pending);
        pthread_mutex_unlock(&g_aos_lock);
    }
    (void)c; assert(!unit.device_listener && !unit.format_listener); *au = fake_au(); if (box_n) unit.device = default_device; return noErr;
}
static OSStatus mock_get(AudioUnit au, AudioUnitPropertyID id, AudioUnitScope scope, AudioUnitElement el, void *data, UInt32 *size) {
    assert(au == fake_au() && el == 0);
    if (id == kAudioOutputUnitProperty_CurrentDevice) {
        assert(scope == kAudioUnitScope_Global && *size == sizeof unit.device); memcpy(data, &unit.device, *size);
    } else if (id == kAudioUnitProperty_StreamFormat) {
        assert(scope == kAudioUnitScope_Output && *size == sizeof(AudioStreamBasicDescription));
        AudioStreamBasicDescription f = {.mSampleRate = unit.rate}; memcpy(data, &f, *size);
    } else if (id == kAudioDevicePropertyBufferFrameSizeRange) {
        assert(scope == kAudioUnitScope_Global && *size == sizeof unit.range); memcpy(data, &unit.range, *size);
    } else {
        assert(id == kAudioDevicePropertyBufferFrameSize && scope == kAudioUnitScope_Global && *size == sizeof unit.frames);
        memcpy(data, &unit.frames, *size);
    }
    return noErr;
}
static OSStatus mock_set(AudioUnit au, AudioUnitPropertyID id, AudioUnitScope scope, AudioUnitElement el, const void *data, UInt32 size) {
    assert(au == fake_au() && el == 0);
    if (id == kAudioOutputUnitProperty_CurrentDevice) {
        assert(box_n && unit.fixed && scope == kAudioUnitScope_Global && size == sizeof unit.device); box_device d; AudioDeviceID to = *(const AudioDeviceID *)data;
        if (!box_get(to, &d) || d.refuses) return kAudioHardwareBadDeviceError;
        unit.device = to;
    } else if (id == kAudioDevicePropertyBufferFrameSize) {
        assert(unit.device && scope == kAudioUnitScope_Global && size == sizeof unit.frames);
        UInt32 frames; memcpy(&frames, data, size);
        assert(frames >= unit.range.mMinimum && frames <= unit.range.mMaximum);
        unit.frames = frames; assert(++unit.writes < 100);
        changed(kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 0); // must not recursively set the same buffer
    } else if (id == kAudioUnitProperty_StreamFormat) {
        const AudioStreamBasicDescription *f = data;
        assert(scope == kAudioUnitScope_Input && size == sizeof *f && f->mSampleRate == RATE && (f->mChannelsPerFrame == 1 || f->mChannelsPerFrame == 2 || f->mChannelsPerFrame == 6));
        assert(f->mBytesPerFrame == 2 * f->mChannelsPerFrame);
        unit.format_ch = (int)f->mChannelsPerFrame;
        unit.input_formats++; changed(id, scope, el); // the 48 kHz guest format is not the hardware rate
    } else if (id == kAudioUnitProperty_AudioChannelLayout) {
        assert(scope == kAudioUnitScope_Input && el == 0 && size == sizeof(AudioChannelLayout));
        unit.layout_tag = ((const AudioChannelLayout *)data)->mChannelLayoutTag;
    } else {
        assert(id == kAudioUnitProperty_SetRenderCallback && scope == kAudioUnitScope_Input && size == sizeof(AURenderCallbackStruct));
    }
    return noErr;
}
static OSStatus mock_add(AudioUnit au, AudioUnitPropertyID id, AudioUnitPropertyListenerProc cb, void *ctx) {
    assert(au == fake_au() && !ctx);
    if (id == kAudioOutputUnitProperty_CurrentDevice) unit.device_listener = cb;
    else { assert(id == kAudioUnitProperty_StreamFormat); unit.format_listener = cb; }
    return noErr;
}
static OSStatus mock_remove(AudioUnit au, AudioUnitPropertyID id, AudioUnitPropertyListenerProc cb, void *ctx) {
    assert(au == fake_au() && !ctx);
    if (id == kAudioOutputUnitProperty_CurrentDevice) { assert(unit.device_listener == cb); unit.device_listener = NULL; }
    else { assert(id == kAudioUnitProperty_StreamFormat && unit.format_listener == cb); unit.format_listener = NULL; }
    return noErr;
}
// The system's default output and its stream format (its output channels): the route the host reads. A system object, unlike the unit's CurrentDevice, which disposal clears
// The device's preferred speaker layout. By default a six-or-more channel route is a labelled 5.1 system, as an HDMI sink reports it; test_route_layouts sets the others
static struct { int custom, error; AudioChannelLayoutTag tag; AudioChannelBitmap bitmap; UInt32 n; AudioChannelLabel labels[22]; } route_layout;
static pthread_mutex_t route_layout_mu = PTHREAD_MUTEX_INITIALIZER;   // a queued route check may read the layout while the fixture changes it
#define SET_LAYOUT(...) do { pthread_mutex_lock(&route_layout_mu); __VA_ARGS__; pthread_mutex_unlock(&route_layout_mu); } while (0)
static UInt32 mock_layout_size(void) {
    UInt32 n = route_layout.custom ? route_layout.n : 6;
    return (UInt32)(offsetof(AudioChannelLayout, mChannelDescriptions) + n * sizeof(AudioChannelDescription));
}
static void mock_layout(AudioChannelLayout *l) {
    static const AudioChannelLabel five_one[6] = {kAudioChannelLabel_Left, kAudioChannelLabel_Right, kAudioChannelLabel_Center, kAudioChannelLabel_LFEScreen, kAudioChannelLabel_LeftSurround, kAudioChannelLabel_RightSurround};
    memset(l, 0, mock_layout_size());
    l->mChannelLayoutTag = route_layout.custom ? route_layout.tag : kAudioChannelLayoutTag_UseChannelDescriptions;
    l->mChannelBitmap = route_layout.custom ? route_layout.bitmap : 0;
    l->mNumberChannelDescriptions = route_layout.custom ? route_layout.n : 6;
    for (UInt32 i = 0; i < l->mNumberChannelDescriptions; i++) l->mChannelDescriptions[i].mChannelLabel = route_layout.custom ? route_layout.labels[i] : five_one[i];
}
static OSStatus mock_aogpd(AudioObjectID id, const AudioObjectPropertyAddress *pa, UInt32 q, const void *qd, UInt32 *sz, void *data) {
    (void)q; (void)qd;
    if (pa->mSelector == kAudioHardwarePropertyDefaultOutputDevice) { assert(id == kAudioObjectSystemObject); *(AudioDeviceID *)data = default_device; return noErr; }
    box_device d;
    if (box_n && pa->mSelector == kAudioHardwarePropertyDevices) {
        pthread_mutex_lock(&box_mu); UInt32 n = 0; for (int i = 0; i < box_n && (n + 1) * sizeof(AudioDeviceID) <= *sz; i++) ((AudioDeviceID *)data)[n++] = box[i].id; pthread_mutex_unlock(&box_mu);
        *sz = n * (UInt32)sizeof(AudioDeviceID); return noErr;
    }
    if (box_n && pa->mSelector != kAudioDevicePropertyPreferredChannelLayout) {
        if (!box_get(id, &d)) return kAudioHardwareBadObjectError;
        switch (pa->mSelector) {
        case kAudioObjectPropertyName: *(CFStringRef *)data = CFStringCreateWithCString(NULL, d.name, kCFStringEncodingUTF8); return noErr;
        case kAudioDevicePropertyDeviceUID: *(CFStringRef *)data = CFStringCreateWithCString(NULL, d.uid, kCFStringEncodingUTF8); return noErr;
        case kAudioDevicePropertyTransportType: *(UInt32 *)data = d.kind; return noErr;
        case kAudioDevicePropertyDeviceIsAlive: *(UInt32 *)data = 1; return noErr;
        case kAudioDevicePropertyJackIsConnected: if (d.kind != kAudioDeviceTransportTypeBuiltIn) return kAudioHardwareUnknownPropertyError; *(UInt32 *)data = !d.unplugged; return noErr;
        case kAudioDevicePropertyStreamFormat: { if (!d.channels) return kAudioHardwareUnknownPropertyError; AudioStreamBasicDescription f = {.mChannelsPerFrame = (UInt32)d.channels}; memcpy(data, &f, sizeof f); return noErr; }
        }
        return kAudioHardwareUnknownPropertyError;
    }
    if (pa->mSelector == kAudioDevicePropertyPreferredChannelLayout) {
        assert(pa->mScope == kAudioObjectPropertyScopeOutput);
        pthread_mutex_lock(&route_layout_mu);
        OSStatus st = route_layout.error ? route_layout.error : *sz < mock_layout_size() ? kAudioHardwareBadPropertySizeError : noErr;
        if (!st) { *sz = mock_layout_size(); mock_layout(data); }
        pthread_mutex_unlock(&route_layout_mu);
        return st;
    }
    if (pa->mSelector == kAudioDevicePropertyStreamFormat) {
        assert((id == SYS_OUT || id == SYS_OUT + 1) && pa->mScope == kAudioObjectPropertyScopeOutput);
        AudioStreamBasicDescription f = {.mChannelsPerFrame = (UInt32)unit.route_ch}; memcpy(data, &f, sizeof f); return noErr;
    }
    return kAudioHardwareUnknownPropertyError;   // no device name (DM_AUDIO_DEVICE is unset in this test)
}
static OSStatus mock_aogpds(AudioObjectID id, const AudioObjectPropertyAddress *pa, UInt32 q, const void *qd, UInt32 *sz) {
    (void)id; (void)q; (void)qd;
    if (box_n && pa->mSelector == kAudioHardwarePropertyDevices) { *sz = (UInt32)(box_n * (int)sizeof(AudioDeviceID)); return noErr; }
    if (pa->mSelector == kAudioDevicePropertyPreferredChannelLayout) {
        pthread_mutex_lock(&route_layout_mu);
        OSStatus st = route_layout.error; if (!st) *sz = mock_layout_size();
        pthread_mutex_unlock(&route_layout_mu);
        return st;
    }
    return kAudioHardwareUnknownPropertyError;   // device lists: none (DM_AUDIO_DEVICE is unset here)
}
static OSStatus mock_system_set(AudioObjectID id, const AudioObjectPropertyAddress *pa, UInt32 q, const void *qd, UInt32 sz, const void *data) { (void)id; (void)pa; (void)q; (void)qd; (void)sz; (void)data; system_sets++; return noErr; }
static OSStatus mock_init(AudioUnit au) { assert(au == fake_au()); return unit.init_error; }
static dispatch_semaphore_t start_entered, start_allowed, stop_entered, stop_allowed, guest_returned, device_stopped, guest_closed, device_disposed;
static OSStatus start_result;
static OSStatus mock_start(AudioUnit au) {
    assert(au == fake_au());
    dispatch_semaphore_signal(start_entered);
    dispatch_semaphore_wait(start_allowed, DISPATCH_TIME_FOREVER);
    return start_result;
}
static OSStatus mock_stop(AudioUnit au) {
    assert(au == fake_au());
    if (stop_entered) dispatch_semaphore_signal(stop_entered);
    if (stop_allowed) dispatch_semaphore_wait(stop_allowed, DISPATCH_TIME_FOREVER);
    dispatch_semaphore_signal(device_stopped);
    return noErr;
}
static OSStatus mock_uninit(AudioUnit au) {
    assert(au == fake_au() && !unit.device_listener && !unit.format_listener); return noErr;
}
static OSStatus mock_dispose(AudioComponentInstance au) {
    assert(au == fake_au() && !unit.device_listener && !unit.format_listener);
    unit.device = kAudioObjectUnknown;
    changed(kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0);
    unit.disposals++; if (device_disposed) dispatch_semaphore_signal(device_disposed); return noErr;
}

uint64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + t.tv_nsec; }
static struct { const void *key; void *value; } object;
void *objmap_get(const void *key) { assert(key == object.key); return object.value; }
void objmap_put(const void *key, void *value) { assert(!object.key); object.key = key; object.value = value; }
void *objmap_del(const void *key) { assert(key == object.key); void *value = object.value; object.key = NULL; object.value = NULL; return value; }
void hle_signal_system_event(void *g) { (void)g; }
int hle_signal_bound_system_event(void *g) { (void)g; return 1; }
void hle_bind_system_event(void *g, int autoclear) { (void)g; (void)autoclear; }
void hle_destroy_system_event(void *g) { (void)g; }
module_t *module_of(const void *p) { (void)p; return NULL; }
int dm_guest_as_contains(uintptr_t a) { (void)a; return 0; }   // hle_svc.c: no guest address space in the unit test, so the big-stack take-overs (Start / Stop / CloseAudioOut, hle_bigstack.c) run on the calling host stack
void dm_host_helper_qos(qos_class_t q) { (void)q; }

static void *guest_start(void *out) {
    assert(h_au_Start(out) == RES_OK);
    dispatch_semaphore_signal(guest_returned);
    return NULL;
}
static void *guest_close(void *out) { h_au_Close(out); dispatch_semaphore_signal(guest_closed); return NULL; }
static int signaled(dispatch_semaphore_t s, int seconds) {
    return dispatch_semaphore_wait(s, dispatch_time(DISPATCH_TIME_NOW, seconds * (int64_t)NSEC_PER_SEC)) == 0;
}
static void wait_for_phase(aout *a, int phase) {
    uint64_t until = now_ns() + 3 * NSEC_PER_SEC;
    for (;;) {
        pthread_mutex_lock(&g_aos_lock);
        int ready = a->start_phase == phase;
        pthread_mutex_unlock(&g_aos_lock);
        if (ready) return;
        assert(now_ns() < until);
        usleep(1000);
    }
}
static void watchdog_retry(aout *a) {
    wait_for_phase(a, AU_IDLE);
    pthread_mutex_lock(&g_aos_lock);
    uint64_t t = now_ns();
    if (t < a->retry_at) t = a->retry_at;
    au_watchdog_output(a, t, WD_TICK_MS * 1000000ull);
    pthread_mutex_unlock(&g_aos_lock);
}
static void blocked_start(void *out) {
    const uint64_t tick = WD_TICK_MS * 1000000ull;
    enum { callback_frames = RATE / 100 };
    start_entered = dispatch_semaphore_create(0);
    start_allowed = dispatch_semaphore_create(0);
    guest_returned = dispatch_semaphore_create(0);
    device_stopped = dispatch_semaphore_create(0);
    guest_closed = dispatch_semaphore_create(0);
    static int16_t pcm[callback_frames * 2];
    aout_buf b = {.ptr = pcm, .cap = sizeof pcm, .size = sizeof pcm};
    assert(h_au_Append(out, &b));
    pthread_t guest;
    assert(!pthread_create(&guest, NULL, guest_start, out));
    assert(signaled(start_entered, 2));
    int returned = signaled(guest_returned, 1);
    uint64_t until = now_ns() + NSEC_PER_SEC;
    aout_buf *released;
    while (!(released = h_au_Released(out)) && now_ns() < until) usleep(1000);
    until = now_ns() + NSEC_PER_SEC;
    int lock_free;
    while (!(lock_free = !pthread_mutex_trylock(&g_aos_lock)) && now_ns() < until) usleep(1000);
    assert(returned && released == &b && lock_free);
    pthread_mutex_unlock(&g_aos_lock);

    // A callback may arrive before Start returns. Only the silent sink may touch the PCM then.
    static int16_t music[RATE * 2];
    for (unsigned i = 0; i < sizeof music / sizeof *music; i++) music[i] = 1234;
    aout_buf next = {.ptr = music, .cap = sizeof music, .size = sizeof music};
    assert(h_au_Append(out, &next));
    int16_t samples[callback_frames * 2] = {-1, -1};
    AudioBufferList bl = {.mNumberBuffers = 1, .mBuffers = {{2, sizeof samples, samples}}};
    aout *a = ao(out);
    au_render(a, NULL, NULL, 0, callback_frames, &bl);
    assert(!samples[0] && !samples[1]);
    dispatch_semaphore_signal(start_allowed);
    pthread_join(guest, NULL);
    wait_for_phase(a, AU_WAIT_CALLBACK);
    au_render(a, NULL, NULL, 0, callback_frames, &bl);
    assert(!samples[0] && !samples[1]);
    pthread_mutex_lock(&g_aos_lock);
    au_watchdog_output(a, a->wd_t + tick, tick);
    pthread_mutex_unlock(&g_aos_lock);
    au_render(a, NULL, NULL, 0, callback_frames, &bl);
    assert(samples[0] == 1234 && samples[1] == 1234);
    for (unsigned frame = callback_frames; frame < RATE; frame += callback_frames)
        au_render(a, NULL, NULL, 0, callback_frames, &bl);
    assert(h_au_Released(out) == &next);

    dm_audio_suspend(1);
    assert(signaled(device_stopped, 1));
    dm_audio_suspend(0);
    assert(signaled(start_entered, 2));
    // A successful start with no callbacks keeps releasing buffers and is retried.
    dispatch_semaphore_signal(start_allowed);
    wait_for_phase(a, AU_WAIT_CALLBACK);
    pthread_mutex_lock(&g_aos_lock);
    uint64_t deadline = a->wd_t + NSEC_PER_SEC;
    au_watchdog_output(a, deadline - 1, tick);
    assert(!signaled(device_stopped, 0));
    au_watchdog_output(a, deadline, 1);
    pthread_mutex_unlock(&g_aos_lock);
    assert(signaled(device_stopped, 1));
    assert(h_au_Append(out, &b));
    until = now_ns() + NSEC_PER_SEC;
    while (!(released = h_au_Released(out)) && now_ns() < until) usleep(1000);
    assert(released == &b);
    watchdog_retry(a);
    assert(signaled(start_entered, 3));
    start_result = kAudioUnitErr_FailedInitialization;
    dispatch_semaphore_signal(start_allowed);
    watchdog_retry(a);
    assert(signaled(start_entered, 4));
    // Reset while the retry blocks. The old unit stays alive until Start and its cancel Stop return, then its replacement starts.
    start_result = noErr;
    dm_audio_reset(); assert(unit.disposals == 0);
    dispatch_semaphore_signal(start_allowed);
    assert(signaled(device_stopped, 1));
    assert(signaled(start_entered, 2));
    assert(unit.disposals == 1);
    // Close returns while the driver still blocks Start: it unregisters the output and leaves the unit to the start's worker,
    // which stops and disposes it when Start returns.
    device_disposed = dispatch_semaphore_create(0);
    assert(!pthread_create(&guest, NULL, guest_close, out));
    assert(signaled(guest_closed, 2));
    pthread_join(guest, NULL);
    pthread_mutex_lock(&g_aos_lock);
    for (int i = 0; i < AOMAX; i++) assert(g_aos[i] != a);
    pthread_mutex_unlock(&g_aos_lock);
    assert(unit.disposals == 1);
    dispatch_semaphore_signal(start_allowed);
    assert(signaled(device_stopped, 1) && signaled(device_disposed, 2) && unit.disposals == 2);
    dispatch_release(device_disposed); device_disposed = NULL;
    dispatch_release(guest_closed);
    dispatch_release(device_stopped);
    dispatch_release(guest_returned);
    dispatch_release(start_allowed);
    dispatch_release(start_entered);
}

// A blocked AudioOutputUnitStop on a stalled device must not hold g_aos_lock or delay the silent sink:
// buffers keep releasing on the silent sink while Stop blocks, late device callbacks stay silenced,
// and Reset / Close hand disposal off to the stop worker.
static void blocked_stop(void) {
    const uint64_t tick = WD_TICK_MS * 1000000ull;
    enum { callback_frames = RATE / 100 };
    uint32_t out[16] = {0}; uint8_t prm[16]; h_au_InitParam(prm);
    unit.device = 1; unit.rate = 48000; unit.range = (AudioValueRange){15, 4096}; unit.frames = 512;
    assert(h_au_OpenDef0(out, prm) == RES_OK);
    aout *a = ao(out);
    start_entered = dispatch_semaphore_create(0);
    start_allowed = dispatch_semaphore_create(0);
    stop_entered = dispatch_semaphore_create(0);
    stop_allowed = dispatch_semaphore_create(0);
    device_stopped = dispatch_semaphore_create(0);
    guest_closed = dispatch_semaphore_create(0);
    device_disposed = dispatch_semaphore_create(0);

    // Bring the output onto BK_AU.
    assert(h_au_Start(out) == RES_OK);
    assert(signaled(start_entered, 2));
    dispatch_semaphore_signal(start_allowed);
    wait_for_phase(a, AU_WAIT_CALLBACK);
    int16_t samples[callback_frames * 2] = {-1, -1};
    AudioBufferList bl = {.mNumberBuffers = 1, .mBuffers = {{2, sizeof samples, samples}}};
    au_render(a, NULL, NULL, 0, callback_frames, &bl);
    pthread_mutex_lock(&g_aos_lock);
    au_watchdog_output(a, a->wd_t + tick, tick);
    assert(a->backend == BK_AU && a->start_phase == AU_IDLE);

    // Stall the device while AudioOutputUnitStop blocks: watchdog returns immediately with null_sink running.
    uint64_t stalled_at = a->wd_t + (WD_STALL_MS + 1) * 1000000ull;
    au_watchdog_output(a, stalled_at, tick);
    assert(a->backend == BK_NULL && a->start_phase == AU_STOPPING && a->stalled && a->retry_at > stalled_at);
    pthread_mutex_unlock(&g_aos_lock);
    assert(signaled(stop_entered, 2));

    // Appended PCM releases promptly on the silent sink even though AudioOutputUnitStop is still blocked.
    static int16_t pcm[callback_frames * 2];
    for (unsigned i = 0; i < sizeof pcm / sizeof *pcm; i++) pcm[i] = 4321;
    aout_buf b = {.ptr = pcm, .cap = sizeof pcm, .size = sizeof pcm};
    assert(h_au_Append(out, &b));
    uint64_t until = now_ns() + NSEC_PER_SEC;
    aout_buf *released;
    while (!(released = h_au_Released(out)) && now_ns() < until) usleep(1000);
    assert(released == &b);

    // A late device callback arriving while Stop is blocked outputs silence and never touches the queue.
    static int16_t pcm2[RATE * 2];
    for (unsigned i = 0; i < sizeof pcm2 / sizeof *pcm2; i++) pcm2[i] = 4321;
    aout_buf b2 = {.ptr = pcm2, .cap = sizeof pcm2, .size = sizeof pcm2};
    assert(h_au_Append(out, &b2));
    samples[0] = samples[1] = -1;
    au_render(a, NULL, NULL, 0, callback_frames, &bl);
    assert(!samples[0] && !samples[1]);

    // Reset while Stop blocks defers unit replacement until Stop finishes, then restarts.
    unsigned disp_before = unit.disposals;
    dm_audio_reset();
    assert(unit.disposals == disp_before);
    dispatch_semaphore_signal(stop_allowed);
    assert(signaled(device_stopped, 2));
    assert(signaled(device_disposed, 2));
    assert(signaled(start_entered, 2));
    assert(unit.disposals == disp_before + 1);

    // Bring it back to BK_AU, stall again, and Close while Stop is blocked: Close returns at once and the stop worker frees.
    dispatch_semaphore_signal(start_allowed);
    wait_for_phase(a, AU_WAIT_CALLBACK);
    au_render(a, NULL, NULL, 0, callback_frames, &bl);
    pthread_mutex_lock(&g_aos_lock);
    au_watchdog_output(a, a->wd_t + tick, tick);
    assert(a->backend == BK_AU);
    au_watchdog_output(a, a->wd_t + (WD_STALL_MS + 1) * 1000000ull, tick);
    pthread_mutex_unlock(&g_aos_lock);
    assert(signaled(stop_entered, 2));

    pthread_t guest;
    assert(!pthread_create(&guest, NULL, guest_close, out));
    assert(signaled(guest_closed, 2));
    pthread_join(guest, NULL);
    assert(!object.key && unit.disposals == disp_before + 1);
    dispatch_semaphore_signal(stop_allowed);
    assert(signaled(device_stopped, 2) && signaled(device_disposed, 2) && unit.disposals == disp_before + 2);

    dispatch_release(device_disposed); device_disposed = NULL;
    dispatch_release(guest_closed);
    dispatch_release(device_stopped);
    dispatch_release(stop_allowed); stop_allowed = NULL;
    dispatch_release(stop_entered); stop_entered = NULL;
    dispatch_release(start_allowed);
    dispatch_release(start_entered);
}

// The route check runs on a queue and replaces the unit under g_aos_lock: read the output's unit count there
static int wait_dev_ch(aout *a, int want) {
    uint64_t until = now_ns() + 2 * NSEC_PER_SEC;
    for (;;) {
        pthread_mutex_lock(&g_aos_lock); int got = a->dev_ch; pthread_mutex_unlock(&g_aos_lock);
        if (got == want) return 1;
        if (now_ns() > until) return 0;
        usleep(1000);
    }
}
static _Atomic int route_notifications;
static void test_route_without_output(void) {
    unit.route_ch = 2;
    assert(dm_audio_route() == 2 && system_route_listener && device_route_listener);
    unit.route_ch = 6;
    AudioObjectPropertyAddress pa = {kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    system_route_listener(kAudioObjectSystemObject, 1, &pa, NULL);
    uint64_t until = now_ns() + NSEC_PER_SEC;
    while ((dm_audio_route() != 6 || !atomic_load(&route_notifications)) && now_ns() < until) usleep(1000);
    assert(dm_audio_route() == 6 && atomic_load(&route_notifications));
    unit.route_ch = 2;
    pa.mSelector = kAudioDevicePropertyStreamFormat; pa.mScope = kAudioObjectPropertyScopeOutput;
    device_route_listener(SYS_OUT, 1, &pa, NULL);
    until = now_ns() + NSEC_PER_SEC;
    while (dm_audio_route() != 2 && now_ns() < until) usleep(1000);
    assert(dm_audio_route() == 2);
}
// The route is 5.1 only when the device's speaker layout says so, whatever its channel count (issue 3263)
static int route_with_labels(int channels, UInt32 n, const AudioChannelLabel *labels) {
    SET_LAYOUT(memset(&route_layout, 0, sizeof route_layout);
               route_layout.custom = 1; route_layout.tag = kAudioChannelLayoutTag_UseChannelDescriptions; route_layout.n = n;
               for (UInt32 i = 0; i < n; i++) route_layout.labels[i] = labels ? labels[i] : kAudioChannelLabel_Unknown);
    unit.route_ch = channels;
    return dm_audio_output_channels();
}
static void test_route_layouts(void) {
    enum { L = kAudioChannelLabel_Left, R = kAudioChannelLabel_Right, C = kAudioChannelLabel_Center, LFE = kAudioChannelLabel_LFEScreen,
           LS = kAudioChannelLabel_LeftSurround, RS = kAudioChannelLabel_RightSurround,
           LSD = kAudioChannelLabel_LeftSurroundDirect, RSD = kAudioChannelLabel_RightSurroundDirect,
           RL = kAudioChannelLabel_RearSurroundLeft, RR = kAudioChannelLabel_RearSurroundRight,
           U = (int)kAudioChannelLabel_Unknown };
    assert(layout_route_listener);
    // An audio interface: discrete outputs, unlabelled or with stereo monitors on the first two
    assert(route_with_labels(22, 22, NULL) == 2);
    AudioChannelLabel monitors[22] = {L, R}; for (int i = 2; i < 22; i++) monitors[i] = (AudioChannelLabel)U;
    assert(route_with_labels(22, 22, monitors) == 2);
    assert(route_with_labels(6, 6, NULL) == 2);
    const AudioChannelLabel no_center[6] = {L, R, U, LFE, LS, RS}, no_back[6] = {L, R, C, LFE, U, U}, one_back[6] = {L, R, C, LFE, LS, U};
    assert(route_with_labels(6, 6, no_center) == 2 && route_with_labels(6, 6, no_back) == 2 && route_with_labels(6, 6, one_back) == 2);
    // Layouts whose surround labels Core Audio's ChannelMap leaves unmapped stay stereo
    const AudioChannelLabel mixed_back[6] = {L, R, C, LFE, LS, RR};
    const AudioChannelLabel unmapped_71[8] = {L, R, C, LFE, LSD, RSD, RL, RR};
    assert(route_with_labels(6, 6, mixed_back) == 2 && route_with_labels(8, 8, unmapped_71) == 2);
    // Surround systems: HDMI's order, rear speakers, 5.0 (five or six channels), and 5.1 on non-front outputs of an interface
    const AudioChannelLabel hdmi[8] = {L, R, LFE, C, LS, RS, RL, RR}, rear[6] = {L, R, C, LFE, RL, RR}, five[5] = {L, R, C, LS, RS};
    assert(route_with_labels(8, 8, hdmi) == 6 && route_with_labels(6, 6, rear) == 6);
    assert(route_with_labels(6, 5, five) == 6 && route_with_labels(5, 5, five) == 6);
    AudioChannelLabel offset_51[22]; for (int i = 0; i < 22; i++) offset_51[i] = (AudioChannelLabel)U;
    offset_51[2] = L; offset_51[3] = R; offset_51[4] = C; offset_51[5] = LFE; offset_51[6] = LS; offset_51[7] = RS;
    assert(route_with_labels(22, 22, offset_51) == 6);
    // Mapped speakers must fall within the stream's output channels
    assert(route_with_labels(2, 8, hdmi) == 2 && route_with_labels(4, 8, hdmi) == 2);
    const AudioChannelLabel past_six[8] = {L, R, C, LFE, U, U, LS, RS};
    assert(route_with_labels(6, 8, past_six) == 2 && route_with_labels(8, 8, past_six) == 6);
    // Standard layouts and bitmaps
    route_with_labels(6, 0, NULL); SET_LAYOUT(route_layout.tag = kAudioChannelLayoutTag_MPEG_5_1_A); assert(dm_audio_output_channels() == 6);
    route_with_labels(5, 0, NULL); SET_LAYOUT(route_layout.tag = kAudioChannelLayoutTag_MPEG_5_0_A); assert(dm_audio_output_channels() == 6);
    route_with_labels(6, 0, NULL); SET_LAYOUT(route_layout.tag = kAudioChannelLayoutTag_Stereo); assert(dm_audio_output_channels() == 2);
    route_with_labels(22, 0, NULL); SET_LAYOUT(route_layout.tag = kAudioChannelLayoutTag_DiscreteInOrder | 22); assert(dm_audio_output_channels() == 2);
    route_with_labels(7, 0, NULL); SET_LAYOUT(route_layout.tag = kAudioChannelLayoutTag_DTS_6_1_B); assert(dm_audio_output_channels() == 2);
    route_with_labels(6, 0, NULL); SET_LAYOUT(route_layout.tag = kAudioChannelLayoutTag_UseChannelBitmap;
               route_layout.bitmap = kAudioChannelBit_Left | kAudioChannelBit_Right | kAudioChannelBit_Center | kAudioChannelBit_LFEScreen | kAudioChannelBit_LeftSurround | kAudioChannelBit_RightSurround);
    assert(dm_audio_output_channels() == 6);
    SET_LAYOUT(route_layout.bitmap = kAudioChannelBit_Left | kAudioChannelBit_Right); assert(dm_audio_output_channels() == 2);
    // A device with no readable layout stays audible as stereo
    route_with_labels(8, 8, hdmi); SET_LAYOUT(route_layout.error = kAudioHardwareUnknownPropertyError);
    assert(dm_audio_output_channels() == 2);
    // A speaker change reaches the route through the layout listener
    route_with_labels(8, 8, hdmi); assert(dm_audio_output_channels() == 6 && dm_audio_route() == 6);
    SET_LAYOUT(route_layout.labels[3] = kAudioChannelLabel_Unknown);
    AudioObjectPropertyAddress pa = {kAudioDevicePropertyPreferredChannelLayout, kAudioObjectPropertyScopeOutput, kAudioObjectPropertyElementMain};
    layout_route_listener(SYS_OUT, 1, &pa, NULL);
    uint64_t until = now_ns() + NSEC_PER_SEC;
    while (dm_audio_route() != 2 && now_ns() < until) usleep(1000);
    assert(dm_audio_route() == 2);
    SET_LAYOUT(memset(&route_layout, 0, sizeof route_layout)); unit.route_ch = 2; dm_audio_route_changed();
}
// Drive the watchdog's time explicitly. The wall-clock limits synchronize with the asynchronous start worker.
static void test_same_channel_route(void) {
    aout a = {.au = fake_au(), .ch = 2, .dev_ch = 2, .state = STATE_STARTED, .backend = BK_AU, .vol = 0x3f800000u};
    int16_t pcm[2] = {1234, 1234};
    aout_buf b = {.ptr = pcm, .size = sizeof pcm};
    a.q[0] = &b;
    atomic_store(&a.q_tail, 1);
    start_entered = dispatch_semaphore_create(0);
    start_allowed = dispatch_semaphore_create(0);
    device_stopped = dispatch_semaphore_create(0);
    pthread_mutex_lock(&g_aos_lock);
    g_aos[0] = &a;
    pthread_mutex_unlock(&g_aos_lock);
    default_device = SYS_OUT + 1;
    assert(dm_audio_output_channels() == 2);   // an open can refresh the cache before the route worker sees the move
    dm_audio_route_changed();
    pthread_mutex_lock(&g_aos_lock);
    uint64_t deadline = a.route_until;
    assert(deadline && !unit.disposals);
    a.wd_t = deadline - WD_ROUTE_SETTLE_MS * 1000000ull;
    au_watchdog_output(&a, deadline - 1, WD_TICK_MS * 1000000ull);
    assert(a.backend == BK_AU && a.start_phase == AU_IDLE && atomic_load(&a.q_head) == 0);
    assert(a.ch == 2 && a.dev_ch == 2);
    int16_t samples[2] = {-1, -1};
    AudioBufferList bl = {.mNumberBuffers = 1, .mBuffers = {{2, sizeof samples, samples}}};
    au_render(&a, NULL, NULL, 0, 1, &bl);
    assert(samples[0] == 1234 && samples[1] == 1234);
    au_watchdog_output(&a, deadline, WD_TICK_MS * 1000000ull);
    assert(a.backend == BK_AU && !a.route_until);
    pthread_mutex_unlock(&g_aos_lock);

    default_device = SYS_OUT;
    dm_audio_route_changed();
    pthread_mutex_lock(&g_aos_lock);
    deadline = a.route_until;
    a.wd_t = deadline - WD_ROUTE_SETTLE_MS * 1000000ull;
    au_watchdog_output(&a, deadline, WD_TICK_MS * 1000000ull);
    assert(a.backend == BK_NULL && (a.start_phase == AU_STOPPING || a.start_phase == AU_STARTING) && !a.route_until && !a.retry_at);
    pthread_mutex_unlock(&g_aos_lock);
    assert(signaled(device_stopped, 3) && signaled(start_entered, 3));

    // A switch during a blocked Start still gets a prompt attempt if the old Start returns without callbacks.
    default_device = SYS_OUT + 1;
    dm_audio_route_changed();
    dispatch_semaphore_signal(start_allowed);
    wait_for_phase(&a, AU_WAIT_CALLBACK);
    pthread_mutex_lock(&g_aos_lock);
    assert(a.route_until);
    uint64_t stalled_at = a.wd_t + (WD_STALL_MS + 1) * 1000000ull;
    au_watchdog_output(&a, stalled_at > a.route_until ? stalled_at : a.route_until, WD_TICK_MS * 1000000ull);
    assert((a.start_phase == AU_STOPPING || a.start_phase == AU_STARTING) && !a.route_until && !a.retry_at);
    pthread_mutex_unlock(&g_aos_lock);
    assert(signaled(device_stopped, 3) && signaled(start_entered, 3));
    start_result = kAudioUnitErr_FailedInitialization;
    dispatch_semaphore_signal(start_allowed);
    wait_for_phase(&a, AU_IDLE);
    pthread_mutex_lock(&g_aos_lock);
    au_watchdog_output(&a, a.retry_at - 1, WD_TICK_MS * 1000000ull);
    assert(a.backend == BK_NULL && a.start_phase == AU_IDLE && a.retry_ms == 1000 && !unit.disposals);
    pthread_mutex_unlock(&g_aos_lock);

    // A route notification received after the silent sink has taken over clears the old backoff.
    default_device = SYS_OUT;
    dm_audio_route_changed();
    pthread_mutex_lock(&g_aos_lock);
    au_watchdog_output(&a, a.retry_at - 1, WD_TICK_MS * 1000000ull);
    assert(a.backend == BK_NULL && a.start_phase == AU_STARTING && !a.retry_at);
    pthread_mutex_unlock(&g_aos_lock);
    assert(signaled(start_entered, 3));
    dispatch_semaphore_signal(start_allowed);
    wait_for_phase(&a, AU_IDLE);
    pthread_mutex_lock(&g_aos_lock);
    null_stop(&a);
    g_aos[0] = NULL;
    pthread_mutex_unlock(&g_aos_lock);
    start_result = noErr;
    dispatch_release(device_stopped);
    dispatch_release(start_allowed);
    dispatch_release(start_entered);
}
// The silent sink's thread could not start. The watchdog starts it at its next check, so the game's buffers keep moving, and nothing joins a thread that never ran.
static void test_sink_thread_refused(void) {
    const uint64_t tick = WD_TICK_MS * 1000000ull;
    aout a = {.au = fake_au(), .ch = 2, .dev_ch = 2, .state = STATE_STARTED, .backend = BK_AU, .vol = 0x3f800000u, .wd_t = now_ns()};
    int16_t pcm[2] = {1, 1};
    aout_buf b = {.ptr = pcm, .size = sizeof pcm};
    a.q[0] = &b;
    atomic_store(&a.q_tail, 1);
    device_stopped = dispatch_semaphore_create(0);
    pthread_mutex_lock(&g_aos_lock);
    g_aos[0] = &a;
    threads_refused = 1;
    uint64_t t = a.wd_t + (WD_STALL_MS + 1) * 1000000ull;
    au_watchdog_output(&a, t, tick);   // the device stalled, and the stand-in's thread is refused
    assert(!threads_refused && a.backend == BK_NONE && a.retry_at > t + tick);
    au_watchdog_output(&a, t + tick, tick);
    assert(a.backend == BK_NULL);
    pthread_mutex_unlock(&g_aos_lock);
    uint64_t until = now_ns() + NSEC_PER_SEC;
    while (!atomic_load(&a.q_head) && now_ns() < until) usleep(1000);
    assert(atomic_load(&a.q_head) == 1);
    assert(signaled(device_stopped, 3));
    wait_for_phase(&a, AU_IDLE);
    pthread_mutex_lock(&g_aos_lock);
    null_stop(&a);

    // A stopped output gets no stand-in.
    atomic_store(&a.state, STATE_STOPPED);
    au_watchdog_output(&a, t + 2 * tick, tick);
    assert(a.backend == BK_NONE);
    // The device calls back after a start whose stand-in never ran: the device takes over, with nothing to join.
    atomic_store(&a.state, STATE_STARTED);
    joins = 0; a.start_phase = AU_WAIT_CALLBACK; a.wd_n = 0; atomic_store(&a.cb_n, 1);
    memset(&a.null_th, 0, sizeof a.null_th);
    au_watchdog_output(&a, t + 3 * tick, tick);
    assert(a.backend == BK_AU && a.start_phase == AU_IDLE && !joins);
    g_aos[0] = NULL;
    pthread_mutex_unlock(&g_aos_lock);
    dispatch_release(device_stopped);
    device_stopped = NULL;
}
static void test_focus_pause(void) {
    setenv("DM_AUDIO", "0", 1);
    uint32_t out[16] = {0}; uint8_t prm[16]; h_au_InitParam(prm);
    assert(h_au_OpenDef0(out, prm) == RES_OK);
    int16_t pcm[240 * 2] = {0};
    aout_buf buffer = {.ptr = pcm, .cap = sizeof pcm, .size = sizeof pcm};
    dm_audio_pause(1);
    assert(h_au_Start(out) == RES_OK && h_au_Append(out, &buffer));
    dm_audio_suspend(1);
    dm_audio_suspend(0);
    assert(ao(out)->backend == BK_NONE && !h_au_Released(out));

    // Flushing while paused returns queued buffers without restarting the silent sink.
    assert(h_au_Flush(out));
    assert(ao(out)->backend == BK_NONE && h_au_Released(out) == &buffer);
    assert(h_au_Append(out, &buffer));
    assert(ao(out)->backend == BK_NONE && !h_au_Released(out));

    dm_audio_pause(0);
    aout_buf *released;
    uint64_t until = now_ns() + NSEC_PER_SEC;
    while (!(released = h_au_Released(out)) && now_ns() < until) usleep(1000);
    assert(released == &buffer);
    dm_audio_pause(1);
    assert(ao(out)->backend == BK_NONE);
    h_au_Close(out);
    dm_audio_pause(0);
}
// macOS has no sound output to give as the game opens its own. Smash ends itself when an open is refused, so the open succeeds: the game's buffers come back in real time without sound,
// a new try is made at once and then 1, 2, 4 and every 8 s later, and the sound is there as soon as one succeeds
static int wait_tries(unsigned from, unsigned n) {
    uint64_t until = now_ns() + 2 * NSEC_PER_SEC;
    for (;;) {
        pthread_mutex_lock(&g_aos_lock); unsigned got = unit.disposals - from; pthread_mutex_unlock(&g_aos_lock);
        if (got >= n) return 1;
        if (now_ns() > until) return 0;
        usleep(1000);
    }
}
static void test_no_output_at_open(void) {
    const uint64_t tick = WD_TICK_MS * 1000000ull;
    uint32_t out[16] = {0}; uint8_t prm[16]; h_au_InitParam(prm);
    unit.device = 1; unit.rate = 48000; unit.range = (AudioValueRange){15, 4096}; unit.frames = 512; unit.init_error = kAudioUnitErr_FailedInitialization;
    start_entered = dispatch_semaphore_create(0); start_allowed = dispatch_semaphore_create(0); device_stopped = dispatch_semaphore_create(0); device_disposed = dispatch_semaphore_create(0);
    unsigned tries = unit.disposals;
    assert(h_au_OpenDef0(out, prm) == RES_OK);
    assert(wait_tries(tries, 2));   // the open's own, and the one right after it
    static int16_t pcm[480 * 2];
    aout_buf b = {.ptr = pcm, .cap = sizeof pcm, .size = sizeof pcm};
    assert(h_au_Start(out) == RES_OK && h_au_Append(out, &b));
    aout_buf *released; uint64_t until = now_ns() + NSEC_PER_SEC;
    while (!(released = h_au_Released(out)) && now_ns() < until) usleep(1000);
    assert(released == &b);
    aout *a = ao(out);
    pthread_mutex_lock(&g_aos_lock);
    static const unsigned wait_s[] = {2, 4, 8, 8};
    uint64_t t = a->retry_at;
    for (int i = 0; i < 4; i++) {
        tries = unit.disposals;
        au_watchdog_output(a, t - 1, tick); assert(unit.disposals == tries);
        au_watchdog_output(a, t, tick); assert(unit.disposals == tries + 1 && a->backend == BK_NULL);
        au_watchdog_output(a, t + wait_s[i] * NSEC_PER_SEC - 1, tick); assert(unit.disposals == tries + 1);
        t += wait_s[i] * NSEC_PER_SEC;
    }
    unit.init_error = 0; unit.device = 1;
    au_watchdog_output(a, t, tick); assert(a->au);
    pthread_mutex_unlock(&g_aos_lock);
    assert(signaled(start_entered, 2));
    dispatch_semaphore_signal(start_allowed);
    wait_for_phase(a, AU_WAIT_CALLBACK);
    int16_t samples[2]; AudioBufferList bl = {.mNumberBuffers = 1, .mBuffers = {{2, sizeof samples, samples}}};
    au_render(a, NULL, NULL, 0, 1, &bl);
    pthread_mutex_lock(&g_aos_lock);
    au_watchdog_output(a, a->wd_t + tick, tick); assert(a->backend == BK_AU);
    pthread_mutex_unlock(&g_aos_lock);
    while (!dispatch_semaphore_wait(device_disposed, DISPATCH_TIME_NOW)) {}
    h_au_Close(out);
    assert(signaled(device_stopped, 2) && signaled(device_disposed, 2) && !object.key);

    // The thread that makes the unit is refused: the same, and the try right after it succeeds
    unit.device = 1; threads_refused = 1;
    assert(h_au_OpenDef0(out, prm) == RES_OK && !threads_refused);
    a = ao(out); until = now_ns() + 2 * NSEC_PER_SEC;
    for (int made = 0; !made;) { pthread_mutex_lock(&g_aos_lock); made = a->au != NULL; pthread_mutex_unlock(&g_aos_lock); assert(made || now_ns() < until); if (!made) usleep(1000); }
    h_au_Close(out);
    assert(signaled(device_disposed, 2) && !object.key);
    dispatch_release(device_disposed); device_disposed = NULL;
    dispatch_release(device_stopped); dispatch_release(start_allowed); dispatch_release(start_entered);
}
// Where the sound of the couch version comes from: made-up devices, the game's own sound opened, and the device its unit is on looked at
#define SPEAKERS {.id = 70, .name = "MacBook Pro Speakers", .uid = "BuiltInSpeakerDevice", .kind = kAudioDeviceTransportTypeBuiltIn, .channels = 2}
#define MICROPHONE {.id = 77, .name = "MacBook Pro Microphone", .uid = "BuiltInMicrophoneDevice", .kind = kAudioDeviceTransportTypeBuiltIn}
#define JACK {.id = 71, .name = "External Headphones", .uid = "BuiltInHeadphoneOutputDevice", .kind = kAudioDeviceTransportTypeBuiltIn, .channels = 2}
#define PODS {.id = 90, .name = "AirPods Pro", .uid = "aa:output", .kind = kAudioDeviceTransportTypeBluetooth, .channels = 2}
#define USB {.id = 91, .name = "Wireless Controller", .uid = "usb", .kind = kAudioDeviceTransportTypeUSB, .channels = 4}
#define TV {.id = 81, .name = "Q70A", .uid = "tv", .kind = kAudioDeviceTransportTypeHDMI, .channels = 2}
#define DELL {.id = 82, .name = "DELL S2725QS", .uid = "dell", .kind = kAudioDeviceTransportTypeDisplayPort, .channels = 2}
static uint32_t home_out[16];
static void home_box(int n, const box_device *d) { pthread_mutex_lock(&box_mu); memset(box, 0, sizeof box); memcpy(box, d, (size_t)n * sizeof *d); box_n = n; pthread_mutex_unlock(&box_mu); }
#define BOX(...) do { const box_device l[] = {__VA_ARGS__}; home_box((int)(sizeof l / sizeof *l), l); } while (0)
static void home_checked(void) { usleep(20000); audio_route_check(0); }   // a queued check first, then one here
static void home_open(AudioDeviceID mac, const char *screen, int only) {   // a fresh start of the app: the front names the screen, then the game opens its sound
    pthread_mutex_lock(&g_route_mu); memset(&g_home, 0, sizeof g_home); g_route_device = 0; g_route_moved = 0; pthread_mutex_unlock(&g_route_mu); atomic_store(&g_pick, 0); devices_route_listener = NULL;
    default_device = mac; if (screen) dm_audio_screen(screen, only);
    home_checked(); uint8_t prm[16]; h_au_InitParam(prm); assert(h_au_OpenDef0(home_out, prm) == RES_OK); home_checked();
}
static void home_close(void) { h_au_Close(home_out); assert(!object.key); }
#define ON(dev, stays) (unit.device == (dev) && unit.fixed == (stays))
static void home_late(void) { pthread_mutex_lock(&g_route_mu); g_home.until = 0; pthread_mutex_unlock(&g_route_mu); }   // the first seconds are over
static void home_notify(int devices) {
    AudioObjectPropertyAddress pa = {devices ? kAudioHardwarePropertyDevices : kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    if (!devices && !unit.fixed) unit.device = default_device;   // such a unit goes along by itself
    (devices ? devices_route_listener : system_route_listener)(kAudioObjectSystemObject, 1, &pa, NULL); home_checked();
}
static void test_home(void) {
    static int bad; device_stopped = dispatch_semaphore_create(0);
    #define HOME(c, msg) do { if (!(c)) { bad++; printf("FAIL: %s (on %u, %s; line %d)\n", msg, unit.device, unit.fixed ? "fixed" : "following", __LINE__); } } while (0)
    unit.rate = 48000; unit.range = (AudioValueRange){15, 4096}; unit.frames = 240; unit.route_ch = 2;
    // The rule at the start
    BOX(SPEAKERS, MICROPHONE, TV); home_open(70, NULL, 0); HOME(ON(70, 0), "without the front's word: the Mac's output, as before"); home_close();
    unsigned made = unit.disposals; home_open(70, "Q70A", 1); HOME(ON(81, 1), "TV, nothing else: from the TV"); HOME(unit.disposals == made, "with the first unit made: nothing is changed over in an ordinary start"); home_close();
    home_open(70, "", 0); HOME(ON(70, 0), "the game on the Mac's own screen: the Mac's speakers"); home_close();
    BOX(SPEAKERS, TV, PODS); home_open(70, "Q70A", 1); HOME(ON(90, 1), "AirPods connected: they win over the TV"); home_close();
    home_open(81, "Q70A", 1); HOME(ON(81, 0), "another output is selected on the Mac: it is followed, whatever is connected"); home_close();
    BOX(SPEAKERS, PODS, JACK, TV); home_open(70, "Q70A", 1); HOME(ON(71, 1), "headphones on the jack win"); home_close();
    BOX(SPEAKERS, {.id = 71, .name = "External Headphones", .uid = "BuiltInHeadphoneOutputDevice", .kind = kAudioDeviceTransportTypeBuiltIn, .channels = 2, .unplugged = 1}, TV); home_open(70, "Q70A", 1); HOME(ON(81, 1), "an empty jack does not"); home_close();
    BOX(SPEAKERS, USB, TV); home_open(70, "Q70A", 1); HOME(ON(81, 1), "a controller on a cable is no speaker"); home_close();
    BOX(SPEAKERS, DELL, TV); home_open(70, "Q70A", 0); HOME(ON(81, 1), "two screens with sound: the one the game is on"); home_close();
    home_open(70, "Studio", 0); HOME(ON(70, 0), "a screen without sound beside others: not from the wrong one"); home_close();
    BOX(SPEAKERS, {.id = 81, .name = "AV Receiver", .uid = "tv", .kind = kAudioDeviceTransportTypeHDMI, .channels = 2}); home_open(70, "Q70A", 1); HOME(ON(81, 1), "one screen and one HDMI sound with another name: that one"); home_close();
    setenv("DM_AUDIO", "0", 1); home_open(70, "Q70A", 1); HOME(!g_home.on, "a silent run asks for nothing"); home_close(); setenv("DM_AUDIO", "1", 1);
    // A TV whose sound is there later than its picture; after the first seconds nothing is taken any more
    BOX(SPEAKERS); home_open(70, "Q70A", 1); HOME(ON(70, 0), "no sound of the TV yet"); BOX(SPEAKERS, TV); home_notify(1); HOME(ON(81, 1), "there it is"); home_close();
    BOX(SPEAKERS); home_open(70, "Q70A", 1); home_late(); BOX(SPEAKERS, TV); home_notify(1); HOME(ON(70, 0), "later it is left alone"); home_close();
    // Later: his own change wins for good
    BOX(SPEAKERS, TV, PODS, DELL); home_open(70, "Q70A", 1); home_late(); default_device = 82; home_notify(0); HOME(ON(82, 0), "he chooses another output: followed");
    default_device = 70; home_notify(0); HOME(ON(70, 0), "also back to the Mac's speakers"); dm_audio_screen("DELL S2725QS", 0); home_checked(); HOME(ON(70, 0), "and for good, on any screen"); home_close();
    // Hotbar sets the Mac's output to the very screen that plays already: not a gap
    BOX(SPEAKERS, DELL); home_open(70, "DELL S2725QS", 1); made = unit.disposals; default_device = 82; home_notify(0); HOME(ON(82, 1) && unit.disposals == made, "the same device becomes the Mac's output: the sound goes on untouched");
    default_device = 70; home_notify(0); HOME(ON(70, 0), "and the next change is followed"); home_close();
    // The chosen device goes: the Mac's output, and nothing else that happens to be connected
    BOX(SPEAKERS, TV, PODS); home_open(70, "Q70A", 1); home_late(); made = unit.disposals; home_notify(1); HOME(ON(90, 1) && unit.disposals == made, "something else comes or goes: untouched");
    BOX(SPEAKERS, TV); home_notify(1); HOME(ON(70, 0), "AirPods gone: the Mac's output"); BOX(SPEAKERS, TV, PODS); home_notify(1); HOME(ON(70, 0), "and it stays with that when they come back");
    // He moves the game to another screen: the sound goes with it
    dm_audio_screen("Q70A", 1); BOX(SPEAKERS, TV); home_checked(); HOME(ON(81, 1), "moved to the TV: from the TV"); dm_audio_screen("", 0); home_checked(); HOME(ON(70, 0), "moved to the Mac: from the Mac"); home_close();
    // A device that refuses
    BOX(SPEAKERS, {.id = 81, .name = "Q70A", .uid = "tv", .kind = kAudioDeviceTransportTypeHDMI, .channels = 2, .refuses = 1}); home_open(70, "Q70A", 1); HOME(ON(70, 0) && ao(home_out)->au && !ao(home_out)->unit_lost, "a TV that refuses: the Mac's output, not silence"); home_close();
    // It refuses while the screen changes its mode, and comes back: from the TV again
    BOX(SPEAKERS, {.id = 81, .name = "Q70A", .uid = "tv", .kind = kAudioDeviceTransportTypeHDMI, .channels = 2, .refuses = 1}); home_open(70, "Q70A", 1); home_notify(1); HOME(ON(70, 0), "still there and refused: not asked again"); BOX(SPEAKERS); home_notify(1); BOX(SPEAKERS, TV); home_notify(1); HOME(ON(81, 1), "gone and back: the TV"); home_close();
    // It is taken, and does not start or never asks for sound
    BOX(SPEAKERS, TV); home_open(70, "Q70A", 1); HOME(ON(81, 1), "(on the TV)"); for (int i = 0; i < 6; i++) { pthread_mutex_lock(&g_aos_lock); if (ON(81, 1)) au_retry(ao(home_out), now_ns()); pthread_mutex_unlock(&g_aos_lock); if (i == 1) { home_checked(); HOME(ON(81, 1), "twice: it is tried again"); } } home_checked();
    HOME(ON(70, 0), "a TV that does not play: the Mac's output, not silence"); home_notify(1); HOME(ON(70, 0), "and it stays there"); home_close();
    BOX(SPEAKERS, TV, PODS); home_open(70, "Q70A", 1); for (int i = 0; i < 3; i++) { pthread_mutex_lock(&g_aos_lock); au_retry(ao(home_out), now_ns()); pthread_mutex_unlock(&g_aos_lock); } home_checked(); HOME(ON(81, 1), "AirPods that do not play, in the first seconds: the TV"); home_close();
    // Two that refuse: the Mac's output, and no unit is made again; one that goes and comes back gets its chance, and the other stays refused
    BOX(SPEAKERS, {.id = 81, .name = "Q70A", .uid = "tv", .kind = kAudioDeviceTransportTypeHDMI, .channels = 2, .refuses = 1}, {.id = 90, .name = "AirPods Pro", .uid = "aa:output", .kind = kAudioDeviceTransportTypeBluetooth, .channels = 2, .refuses = 1}); home_open(70, "Q70A", 1); home_checked(); home_checked(); HOME(ON(70, 0), "AirPods and TV both refuse: the Mac's output"); made = unit.disposals; for (int i = 0; i < 10; i++) home_notify(1);
    HOME(ON(70, 0) && unit.disposals == made, "and it plays on without a gap, however often the devices are looked at"); BOX(SPEAKERS, {.id = 90, .name = "AirPods Pro", .uid = "aa:output", .kind = kAudioDeviceTransportTypeBluetooth, .channels = 2, .refuses = 1}); home_notify(1); BOX(SPEAKERS, TV, {.id = 90, .name = "AirPods Pro", .uid = "aa:output", .kind = kAudioDeviceTransportTypeBluetooth, .channels = 2, .refuses = 1}); home_notify(1); home_checked(); HOME(ON(81, 1), "the TV gone and back: from the TV"); made = unit.disposals; home_notify(1); HOME(ON(81, 1) && unit.disposals == made, "the AirPods are not asked again"); home_close();
    HOME(!system_sets, "nothing of the Mac's own sound is ever set");
    box_n = 0; memset(&g_home, 0, sizeof g_home); atomic_store(&g_pick, 0); default_device = SYS_OUT; dispatch_release(device_stopped); device_stopped = NULL;
    printf("where the sound comes from: %d failed\n", bad); if (bad) exit(1);
}
int main(void) {
    test_focus_pause();
    setenv("DM_AUDIO", "1", 1); unsetenv("DM_DBG_AU_FRAMES");
    test_route_without_output();
    test_same_channel_route();
    test_sink_thread_refused();
    unit.device = 1; unit.rate = 48000; unit.range = (AudioValueRange){15, 4096}; unit.frames = 512;
    uint32_t out[16] = {0}; uint8_t prm[16]; h_au_InitParam(prm);
    check_open_publication = 1;
    assert(h_au_OpenDef0(out, prm) == RES_OK);
    check_open_publication = 0;
    assert(unit.frames == 240 && unit.writes == 1 && unit.input_formats == 1 && unit.device_listener && unit.format_listener);

    unit.device = 2; unit.rate = 44100; unit.frames = 512;
    changed(kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0);
    assert(unit.frames == 221 && unit.writes == 2);
    // A device's rate can change without a CurrentDevice notification.
    unit.rate = 96000; changed(kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 0);
    assert(unit.frames == 480 && unit.writes == 3);
    unit.rate = 48000; changed(kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 0);
    assert(unit.frames == 240 && unit.writes == 4);
    unit.rate = 44100;
    changed(kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0);
    changed(kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 1);
    assert(unit.frames == 240 && unit.writes == 4);
    changed(kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 0);
    assert(unit.frames == 221 && unit.writes == 5);

    // Device limits are part of the HAL contract. Request the nearest supported frame count.
    unit.device = 3; unit.rate = 48000; unit.range.mMinimum = 256;
    changed(kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0);
    assert(unit.frames == 256);
    unit.range = (AudioValueRange){15, 128}; changed(kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 0);
    assert(unit.frames == 128);
    unit.range.mMaximum = 4096;
    setenv("DM_DBG_AU_FRAMES", "1024", 1);
    changed(kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 0); assert(unit.frames == 1024);
    unit.device = 4; unit.rate = 44100; changed(kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0); assert(unit.frames == 1024);
    unsetenv("DM_DBG_AU_FRAMES");
    unsigned before = unit.writes; unit.device = kAudioObjectUnknown;
    changed(kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0); assert(unit.writes == before);
    unit.device = 1;
    blocked_start(out);
    assert(!object.key);

    // Six-channel route: the unit takes six channels with the 5.1 layout, and a six-channel output reaches the device as it is.
    unit.route_ch = 6; unit.device = 5; unit.rate = 48000; unit.frames = 512; unit.format_ch = 0; unit.layout_tag = 0;
    assert(dm_audio_output_channels() == 6);
    assert(dm_audio_route() == 6);   // the game threads' read: the last route a host thread read
    uint32_t out6[16] = {0}; uint8_t prm6[16]; h_au_InitParam(prm6); *(uint16_t *)(prm6 + 4) = 6;
    assert(h_au_OpenDef0(out6, prm6) == RES_OK);
    aout *six = ao(out6);
    assert(six->ch == 6 && six->dev_ch == 6 && unit.format_ch == 6 && unit.layout_tag == kAudioChannelLayoutTag_MPEG_5_1_A);
    static int16_t six_pcm[240 * 6];
    for (int i = 0; i < 240; i++) for (int j = 0; j < 6; j++) six_pcm[6 * i + j] = (int16_t)(1000 * (j + 1) + i);
    aout_buf blk = {.ptr = six_pcm, .cap = sizeof six_pcm, .size = sizeof six_pcm};
    assert(h_au_Append(out6, &blk));
    atomic_store(&six->state, STATE_STARTED);
    int16_t got6[240 * 6];
    AudioBufferList bl6 = {.mNumberBuffers = 1, .mBuffers = {{6, sizeof got6, got6}}};
    au_render(six, NULL, NULL, 0, 240, &bl6);
    assert(memcmp(got6, six_pcm, sizeof got6) == 0);
    assert(h_au_Released(out6) == &blk);
    h_au_Close(out6);
    assert(!object.key && unit.disposals == 3);

    // Six-channel output on a stereo route: the unit takes stereo and the host downmixes (front 1.0, center and back 0.707, LFE 0.251, Q15).
    unit.route_ch = 2; unit.device = 6; unit.format_ch = 0; unit.layout_tag = 0;
    assert(dm_audio_output_channels() == 2);
    uint32_t out2[16] = {0};
    assert(h_au_OpenDef0(out2, prm6) == RES_OK);
    aout *dn = ao(out2);
    assert(dn->ch == 6 && dn->dev_ch == 2 && unit.format_ch == 2 && unit.layout_tag == 0);
    static int16_t fr_pcm[240 * 6];
    for (int i = 0; i < 240; i++) {   // every channel in its own value; the last two frames at full scale either way, to check the clamp
        int16_t f[6] = {1000, 2000, 3000, 4000, 5000, 6000}, hi[6] = {30000, 30000, 30000, 30000, 30000, 30000}, lo[6] = {-30000, -30000, -30000, -30000, -30000, -30000};
        memcpy(fr_pcm + 6 * i, i == 238 ? hi : i == 239 ? lo : f, sizeof f);
    }
    aout_buf fb = {.ptr = fr_pcm, .cap = sizeof fr_pcm, .size = sizeof fr_pcm};
    assert(h_au_Append(out2, &fb));
    atomic_store(&dn->state, STATE_STARTED);
    static int16_t st2[2 * 240];
    AudioBufferList bl2 = {.mNumberBuffers = 1, .mBuffers = {{2, sizeof st2, st2}}};
    au_render(dn, NULL, NULL, 0, 240, &bl2);
    assert(st2[0] == 7659 && st2[1] == 9366);   // L = 1000 + 0.707 × 3000 + 0.251 × 4000 + 0.707 × 5000, R = 2000 + 0.707 × 3000 + 0.251 × 4000 + 0.707 × 6000
    assert(st2[2 * 238] == 32767 && st2[2 * 238 + 1] == 32767 && st2[2 * 239] == -32768 && st2[2 * 239 + 1] == -32768);
    h_au_Close(out2);
    assert(!object.key && unit.disposals == 4);
    unit.route_ch = 2; unit.device = 1;

    // Route change mid-session (HDMI 5.1 to the speakers and back): the unit's own notification leads to a new unit at the route's count, off the notifying thread.
    unit.route_ch = 6; unit.device = 7; unit.format_ch = 0; unit.layout_tag = 0;
    uint32_t outr[16] = {0};
    assert(h_au_OpenDef0(outr, prm6) == RES_OK);
    aout *rt = ao(outr);
    assert(rt->dev_ch == 6 && unit.format_ch == 6 && unit.layout_tag == kAudioChannelLayoutTag_MPEG_5_1_A && unit.disposals == 4);
    // Open queues a route check. Keep each mock route change and its notification together so a pending check
    // cannot replace the unit and remove its listeners between them. The notification queues work, so wait outside the lock.
    pthread_mutex_lock(&g_aos_lock);
    unit.route_ch = 2; unit.layout_tag = 0;
    changed(kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 0);
    pthread_mutex_unlock(&g_aos_lock);
    assert(wait_dev_ch(rt, 2) && unit.format_ch == 2 && unit.layout_tag == 0 && unit.disposals == 5);
    pthread_mutex_lock(&g_aos_lock);
    unit.route_ch = 6; unit.device = 7;   // disposal cleared the unit's device; the new unit is on the default output again
    changed(kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0);
    pthread_mutex_unlock(&g_aos_lock);
    assert(wait_dev_ch(rt, 6) && unit.format_ch == 6 && unit.layout_tag == kAudioChannelLayoutTag_MPEG_5_1_A && unit.disposals == 6);
    // A notification that leaves the route's count alone keeps the unit (the queued check, then the same check run here)
    changed(kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 0);
    usleep(100000); dm_audio_route_changed(); assert(unit.disposals == 6);
    // A new unit that cannot be made leaves the output silent until the next route change, which tries again
    unit.route_ch = 2; unit.init_error = kAudioUnitErr_FailedInitialization;
    dm_audio_route_changed();
    pthread_mutex_lock(&g_aos_lock); int lost = !rt->au && rt->unit_lost; pthread_mutex_unlock(&g_aos_lock);
    assert(lost && unit.disposals == 8);   // the old unit and the failed new one
    unit.init_error = 0; unit.device = 7;
    dm_audio_route_changed();
    assert(wait_dev_ch(rt, 2) && rt->au && !rt->unit_lost && unit.format_ch == 2);
    unit.route_ch = 6; dm_audio_route_changed();
    assert(wait_dev_ch(rt, 6) && unit.disposals == 9);
    h_au_Close(outr);
    assert(!object.key && unit.disposals == 10);
    // A stereo output stays stereo on a six-channel route (the guest writes two channels): a route change leaves its unit alone
    uint32_t outs[16] = {0};
    assert(h_au_OpenDef0(outs, prm) == RES_OK && ao(outs)->dev_ch == 2 && unit.format_ch == 2);
    unit.route_ch = 2; changed(kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 0);
    usleep(100000); dm_audio_route_changed(); unit.route_ch = 6; changed(kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 0);
    usleep(100000); dm_audio_route_changed(); assert(ao(outs)->dev_ch == 2 && unit.disposals == 10);
    h_au_Close(outs);
    assert(!object.key && unit.disposals == 11);
    // A mono output goes to a mono unit as the guest writes it, on either route (it is not downmixed as six channels)
    unit.layout_tag = 0; uint32_t outm[16] = {0}; uint8_t prm1[16]; h_au_InitParam(prm1); *(uint16_t *)(prm1 + 4) = 1;
    assert(h_au_OpenDef0(outm, prm1) == RES_OK && ao(outm)->dev_ch == 1 && unit.format_ch == 1 && unit.layout_tag == 0);
    static int16_t mono_pcm[240];
    for (int i = 0; i < 240; i++) mono_pcm[i] = (int16_t)(100 + i);
    aout_buf mb = {.ptr = mono_pcm, .cap = sizeof mono_pcm, .size = sizeof mono_pcm};
    assert(h_au_Append(outm, &mb));
    atomic_store(&ao(outm)->state, STATE_STARTED);
    int16_t m3[3]; AudioBufferList blm = {.mNumberBuffers = 1, .mBuffers = {{1, sizeof m3, m3}}};
    au_render(ao(outm), NULL, NULL, 0, 3, &blm);
    assert(m3[0] == 100 && m3[1] == 101 && m3[2] == 102);
    unit.route_ch = 2; dm_audio_route_changed(); assert(ao(outm)->dev_ch == 1 && unit.disposals == 11);
    h_au_Close(outm);
    assert(!object.key && unit.disposals == 12);
    unit.route_ch = 2; unit.device = 1;

    // Failure after listener registration follows the same cleanup path as Close.
    unit.device = 1; unit.rate = 48000; unit.init_error = kAudioUnitErr_FailedInitialization;
    aout failed = {.ch = 2};
    assert(au_create(&failed, 2) == kAudioUnitErr_FailedInitialization && !failed.au && unit.disposals == 13);
    unit.init_error = 0;
    blocked_stop();
    test_no_output_at_open();
    test_route_layouts();
    test_home();
    puts("audio device: buffer configuration, blocked start/stop, callback handoff, retry, no output at the start and lifecycle passed");
    return 0;
}

void dm_audio_device_changed(void) { atomic_fetch_add(&route_notifications, 1); }   // renderer notification delivery is checked by t_audren_work
