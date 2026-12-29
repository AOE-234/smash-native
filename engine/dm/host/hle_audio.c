// nn::audio AudioOut: the game (FMOD nx output layer) appends PCM buffers block by block; once played the system puts them back on the "released" queue and signals the event.
// Host: real audio output = CoreAudio AudioUnit (Mac DefaultOutput / iOS RemoteIO); silent sink = consumes buffers in real time (no sound, pacing matches the real device).
//       iOS defaults to real audio output (the product must have sound), tests that want silence set DM_AUDIO=0 explicitly; Mac defaults to the silent sink (replay / gate checks are silent), DM_AUDIO=1 for real audio output.
// The contents of AudioOut / AudioOutParameter are read and written only through the interfaces below; the host defines its own internal layout and only writes the front part of the structs (AudioOut: the SDK's own fields, au_info). AudioOutBuffer is the exception: it is the SDK's own struct (aout_buf, hle.h), filled and read by the SDK's own descriptor functions
#include "hle.h"
#include <AudioToolbox/AudioToolbox.h>
#include <TargetConditionals.h>
#include <dispatch/dispatch.h>
#include <sched.h>
#include <stdatomic.h>
#include <unistd.h>
#if TARGET_OS_IPHONE
int dm_ios_output_channels(void);   // front_ios.m: the audio session's output channel count
#endif

enum { FMT_PCM16 = 2, STATE_STARTED = 0, STATE_STOPPED = 1, RATE = 48000, STAGED_FRAMES = RATE / 100 };
enum { BK_NONE, BK_AU, BK_NULL };   // what is consuming an output's queue right now (aout.backend)
enum { AU_IDLE, AU_STARTING, AU_CANCELED, AU_WAIT_CALLBACK, AU_STOPPING };
enum { AU_GUEST_AUDIO_OUT, AU_OUTPUT_STREAM };
static _Atomic uint32_t g_pick, g_route_now;   // Mac, home_device: the chosen device (0: none) and the one that plays, as of the last route check

#define QMAX 64
#define RELMAX QMAX                    // Released max = number of in-flight buffers (the game must take a buffer back before it can append again), same limit as pending
typedef struct { uint64_t calls, count, qsum, underruns, zero_bytes; uint32_t fmin, fmax; } audio_stats;
typedef struct {
    pthread_mutex_t m;
    void *event;                       // Guest SystemEvent: signaled whenever a buffer is released
    int ch;                            // channels the guest writes (the AudioOut's channel count)
    int rate;                          // sample rate in Hz (48000 for AudioOut; OutputStream also accepts other standard rates)
    int allow_early_release;           // Guest AudioOut can reuse a descriptor as soon as its PCM is copied
    int dev_ch;                        // channels the AudioUnit takes; six-channel outputs follow the route, other outputs keep their count
    _Atomic int state;
    _Atomic uint32_t vol;              // SetAudioOutVolume gain as float bits (1.0 at open), applied to the samples as they are pulled
    aout_buf *q[QMAX]; _Atomic uint32_t q_head, q_tail;       // Pending: written by the game side, read by the output side
    _Atomic uint32_t q_played;         // Playback head; trails q_head by one while a guest block's tail is staged
    _Atomic uint64_t played_bytes;     // PCM handed to the active consumer since open
    aout_buf *rel[RELMAX]; _Atomic uint32_t rel_head, rel_tail; // Released: written by the output side, read by the game side; q_head == rel_tail once release publication completes
    uint64_t pos;                      // Bytes already played of the current block
    uint8_t staged[STAGED_FRAMES * sizeof(int16_t) * 8]; // Up to 10 ms of PCM for at most eight channels
    size_t staged_pos, staged_size;    // Owned by the active consumer, like pos
    AudioUnit au;
    int start_phase, reset_pending;         // a reset during start/stop replaces the unit after the HAL call returns
    uint32_t pin;                           // Mac: the device its unit is fixed on (home_device), 0: the unit follows the Mac's output by itself
    int unit_lost;                          // its unit could not be made (at the open, after a media services reset or a route change): the next route change tries again, and the watchdog at retry_at
    int closed;                             // Close returned while a start or stop was in flight: that worker frees the output
    _Atomic int hold_device;               // callbacks output silence while the silent sink owns the queue or the unit is stopping
    _Atomic int device_pulling;            // 1 while au_render is inside pull_device; pairs with hold_device so handoff to null_sink never waits on AudioOutputUnitStop
    int backend;                       // BK_*: the running consumer. Start, Stop and the background suspend change it only under g_aos_lock and act on it rather than re-deriving it from state and g_suspended
    pthread_t null_th; _Atomic int null_run;
    dispatch_semaphore_t notify_sem;
    pthread_t notify_th; _Atomic int notify_run, notify_pending, notify_armed;
    int id;                            // open sequence number (#N in the log; tells simultaneous outputs apart, e.g. Engage's Wwise and Unity's built-in FMOD)
    int nlog;                          // Start / Stop / Close lines logged so far (at most 32 per output)
    _Atomic uint64_t under_n, under_b; // underruns: times the pending queue was empty when the callback needed data / zero-filled bytes
    uint64_t st_calls, st_count, st_qsum, st_u0, st_ub0; uint32_t st_fmin, st_fmax;   // callback-owned accumulators
    audio_stats st_report; _Atomic int st_pending; // one snapshot, consumed by the watchdog or Close under g_aos_lock
    FILE *dump; int dump_tried;           // DM_AUDIO_DUMP: this output's own file (audio_dump), opened at its first accepted block
    _Atomic uint64_t cb_n;             // device callbacks of this output (the watchdog's evidence that the device still plays it)
    uint64_t wd_n, wd_t;               // watchdog: callback count last seen and when it last moved (under g_aos_lock)
    uint64_t route_until;              // allow the device switch to settle before intervening (under g_aos_lock)
    int stalled, retry_ms; uint64_t retry_at;   // the device stopped calling back (or would not start): the silent sink stands in and the watchdog retries the AudioUnit at retry_at, backing off
} aout;

// Registry of open outputs: suspended / resumed all at once by the front-end lifecycle (going to background).
// g_aos_lock also serializes every backend change (Start / Stop / suspend / resume). Start used to mark the output started and pick its backend outside it: a suspend in between
// started a silent sink, then Start started a second one over the same single-consumer queues (or the AudioUnit beside it); a Stop racing a suspend joined a sink that never existed
#define AOMAX 16
static aout *g_aos[AOMAX];
static pthread_mutex_t g_aos_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_suspended;
static int g_paused;   // No device or silent sink may consume queued PCM.
// Process-wide mute (DM_AUDIO_MUTE; live toggle via dm_audio_mute_set): -1 reads DM_AUDIO_MUTE lazily on first use
// so callers that set the environment inside main (iOS launcher, unit tests) are seen, while au_render reads it lock-free.
static _Atomic int g_muted = -1;
static int audio_mute_init(void) {
    const char *e = getenv("DM_AUDIO_MUTE");
    int v = e && atoi(e) != 0;
    int exp = -1;
    if (atomic_compare_exchange_strong_explicit(&g_muted, &exp, v, memory_order_acq_rel, memory_order_acquire))
        return v;
    return exp;
}
int dm_audio_muted(void) {
    int v = atomic_load_explicit(&g_muted, memory_order_acquire);
    return v < 0 ? audio_mute_init() : v;
}
void dm_audio_mute_set(int on) {
    int want = on ? 1 : 0;
    int prev = atomic_exchange_explicit(&g_muted, want, memory_order_acq_rel);
    if (prev >= 0 ? prev != want : want) LOG("audio: %s", want ? "muted" : "unmuted");
}
static aout *ao(const void *g) { aout *a = objmap_get(g); if (!a) die("AudioOut %p was not created by the host", g); return a; }
// the call site as "module+offset"; "host" when the host itself calls (in-process audio renderer)
static const char *site(void *lr, char *buf, size_t n) {
    module_t *m = lr ? module_of(lr) : NULL;
    if (m) snprintf(buf, n, "%s+%#llx", m->name, (unsigned long long)((uint8_t *)lr - m->base)); else snprintf(buf, n, "host");
    return buf;
}
// Start / Stop / Close: at most 32 lines per output; middleware calls them only at init, suspend and resume, more means it keeps toggling
static void au_note(aout *a, const char *what, void *lr) {
    char b[64];
    if (a->nlog < 32) { a->nlog++; LOG("audio #%d %s (call site %s)%s", a->id, what, site(lr, b, sizeof b), a->nlog == 32 ? "; not logged from here on" : ""); }
}

static void notify_release(aout *a) {
    atomic_store_explicit(&a->notify_pending, 1, memory_order_release);
    if (atomic_exchange_explicit(&a->notify_armed, 1, memory_order_acq_rel) == 0)
        dispatch_semaphore_signal(a->notify_sem);
}

void dm_host_helper_qos(qos_class_t q);   // hle_thread.c: under DM_QOS_MAP a helper thread sets its own class instead of inheriting its creator's
static void *event_notify(void *p) {
    aout *a = p;
    // The guest audio thread cannot refill until we signal. A new pthread can start at default QoS
    // even with an interactive creator. Request the refill thread's class independently of DM_QOS_MAP.
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    for (;;) {
        dispatch_semaphore_wait(a->notify_sem, DISPATCH_TIME_FOREVER);
        if (atomic_exchange_explicit(&a->notify_pending, 0, memory_order_acq_rel) && a->event)
            hle_signal_system_event(a->event);
        // Acquire a producer that saw the old armed=1, so the pending recheck
        // cannot miss its release. Otherwise the producer or our re-arm posts.
        // A release-only store permits pending=1/armed=0 with both sides asleep.
        atomic_exchange_explicit(&a->notify_armed, 0, memory_order_acq_rel);
        if (!atomic_load_explicit(&a->notify_run, memory_order_acquire)) break;
        if (atomic_load_explicit(&a->notify_pending, memory_order_acquire) &&
            atomic_exchange_explicit(&a->notify_armed, 1, memory_order_acq_rel) == 0)
            dispatch_semaphore_signal(a->notify_sem);
    }
    return NULL;
}

// Copy PCM to the active consumer and return buffers once the host no longer needs their memory.
static void pull_pcm(aout *a, uint8_t *dst, uint64_t n, int stage_tail) {
    int released = 0;
    uint64_t requested = n;
    int16_t *s16 = (int16_t *)dst; uint64_t ns = n / 2;
    uint32_t qh = atomic_load_explicit(&a->q_head, memory_order_relaxed);
    if (a->staged_pos < a->staged_size && atomic_load_explicit(&a->state, memory_order_acquire) == STATE_STARTED) {
        size_t ready = a->staged_size - a->staged_pos;
        size_t used = n < ready ? (size_t)n : ready;
        memcpy(dst, a->staged + a->staged_pos, used);
        a->staged_pos += used;
        dst += used; n -= used;
        if (a->staged_pos == a->staged_size)
            atomic_store_explicit(&a->q_played, qh, memory_order_release);
    }
    while (n) {
        uint32_t qt = atomic_load_explicit(&a->q_tail, memory_order_acquire);
        if (qh == qt || atomic_load_explicit(&a->state, memory_order_acquire) != STATE_STARTED) {
            if (qh == qt && atomic_load_explicit(&a->state, memory_order_acquire) == STATE_STARTED) { atomic_fetch_add(&a->under_n, 1); atomic_fetch_add(&a->under_b, n); }
            memset(dst, 0, n); break; }
        aout_buf *b = a->q[qh & (QMAX - 1)];
        uint8_t *bdata = (uint8_t *)b->ptr;
        uint64_t k = b->size - a->pos; if (k > n) k = n;
        memcpy(dst, bdata + a->pos, k);
        dst += k; n -= k; a->pos += k;
        uint64_t tail = b->size - a->pos;
        // Large requests can leave part of a block queued. Copy that tail before returning the guest buffer
        // so its producer has until the next callback to refill it, even when it only submits two blocks.
        if (!n && stage_tail && tail && tail <= sizeof a->staged &&
            tail <= STAGED_FRAMES * sizeof(int16_t) * (unsigned)a->ch) {
            memcpy(a->staged, bdata + a->pos, (size_t)tail);
            a->staged_pos = 0; a->staged_size = (size_t)tail;
            a->pos = b->size;
        }
        if (a->pos >= b->size) {
            uint32_t rw = atomic_load_explicit(&a->rel_tail, memory_order_relaxed);
            uint32_t rr = atomic_load_explicit(&a->rel_head, memory_order_acquire);
            if (rw - rr == RELMAX) die("AudioOut released queue overflow");
            a->rel[rw & (RELMAX - 1)] = b;
            qh++;
            atomic_store_explicit(&a->q_head, qh, memory_order_release);
            if (a->staged_pos == a->staged_size)
                atomic_store_explicit(&a->q_played, qh, memory_order_release);
            atomic_store_explicit(&a->rel_tail, rw + 1, memory_order_release);
            a->pos = 0; released = 1;
        }
    }
    if (requested != n)
        atomic_fetch_add_explicit(&a->played_bytes, requested - n, memory_order_relaxed);
    uint32_t vb = atomic_load_explicit(&a->vol, memory_order_relaxed);
    if (vb != 0x3f800000u) {   // the output's volume (SetAudioOutVolume), as the audout session applies it to the PCM16 it plays; saturating
        float v; memcpy(&v, &vb, 4);
        for (uint64_t i = 0; i < ns; i++) { float x = s16[i] * v; s16[i] = (int16_t)(x > 32767.f ? 32767.f : x < -32768.f ? -32768.f : x); }
    }
    if (released && a->event) notify_release(a);   // the notify thread only signals the guest's event: outputs without one (games that poll) need no wake-up
}

static void pull(aout *a, uint8_t *dst, uint64_t n) { pull_pcm(a, dst, n, 0); }

// The unit's channel count for this output and route. A six-channel output (front-left front-right center LFE back-left back-right) goes as six
// when the route offers six (dm_audio_output_channels: a Mac device with a surround speaker layout, or the iOS session on such a route), otherwise as stereo, downmixed in pull_device.
// Every other output goes as the guest writes it
static int unit_channels(const aout *a, int route) { return a->ch == 6 ? route : a->ch; }
// A six-channel output on a stereo unit is downmixed with the audio renderer's default Q15 coefficients: Core Audio's own 6 → 2 mapping keeps only
// the front pair, so the center and the back channels would be silent. The queue takes the guest channels in blocks through a stack buffer (no allocation in the real-time callback)
static void pull_device(aout *a, uint8_t *dst, uint64_t bytes) {
    // Even a nominal 5 ms device callback can leave a short tail of a guest block.
    // Copy it before returning the descriptor so the producer can refill during the next callback.
    if (a->ch != 6 || a->dev_ch == 6) {
        pull_pcm(a, dst, bytes, a->allow_early_release);
        return;
    }
    enum { BLOCK = 128, CF = 32768, CC = 23167, CL = 8224, CB = 23167 };
    int16_t scratch[BLOCK * 6], *out = (int16_t *)dst;
    uint64_t frames = bytes / (2 * sizeof *out);
    while (frames) {
        uint64_t n = frames < BLOCK ? frames : BLOCK;
        pull_pcm(a, (uint8_t *)scratch, n * 6 * sizeof *scratch, a->allow_early_release && n == frames);
        for (uint64_t i = 0; i < n; i++) {
            const int16_t *p = scratch + 6 * i;
            int64_t c = (int64_t)p[2] * CC + (int64_t)p[3] * CL;
            int64_t l = ((int64_t)p[0] * CF + c + (int64_t)p[4] * CB) >> 15;
            int64_t r = ((int64_t)p[1] * CF + c + (int64_t)p[5] * CB) >> 15;
            *out++ = (int16_t)(l > 32767 ? 32767 : l < -32768 ? -32768 : l);
            *out++ = (int16_t)(r > 32767 ? 32767 : r < -32768 ? -32768 : r);
        }
        frames -= n;
    }
}

static _Atomic uint64_t g_render_calls;   // Cumulative sound card callbacks (lifecycle verification: must keep growing after resume)
uint64_t dm_audio_render_calls(void) { return atomic_load_explicit(&g_render_calls, memory_order_relaxed); }
static unsigned queued_pcm_blocks(const aout *a) {
    // The consumer acquired a tail at least this far before publishing the playback head.
    uint32_t played = atomic_load_explicit(&a->q_played, memory_order_acquire);
    return atomic_load_explicit(&a->q_tail, memory_order_acquire) - played;
}
static OSStatus au_render(void *ctx, AudioUnitRenderActionFlags *f, const AudioTimeStamp *ts, UInt32 bus, UInt32 frames, AudioBufferList *bl) {
    (void)f; (void)ts; (void)bus; (void)frames;
    aout *a = ctx;
    atomic_fetch_add_explicit(&g_render_calls, 1, memory_order_relaxed); atomic_fetch_add_explicit(&a->cb_n, 1, memory_order_relaxed);
    {
        // At each 2000-callback checkpoint publish a snapshot for the watchdog: LOG takes a stdio lock and must never run here or in the release-event notifier.
        // A busy logger leaves its mailbox full; keep accumulating then, rather than waiting, overwriting its snapshot or losing counts.
        uint32_t qd = queued_pcm_blocks(a);
        if (!a->st_calls || frames < a->st_fmin) a->st_fmin = frames; if (frames > a->st_fmax) a->st_fmax = frames; a->st_qsum += qd;
        a->st_count++;
        if (++a->st_calls % 2000 == 0 && !atomic_load_explicit(&a->st_pending, memory_order_acquire)) {
            uint64_t un = atomic_load(&a->under_n), ubb = atomic_load(&a->under_b);
            a->st_report = (audio_stats){a->st_calls, a->st_count, a->st_qsum, un - a->st_u0, ubb - a->st_ub0, a->st_fmin, a->st_fmax};
            atomic_store_explicit(&a->st_pending, 1, memory_order_release);
            a->st_fmin = ~0u; a->st_fmax = 0; a->st_qsum = a->st_count = 0; a->st_u0 = un; a->st_ub0 = ubb;
        } }
    // Dekker handoff with au_quiesce_device: mark pulling before reading hold_device so a stall handoff
    // to null_sink cannot race an in-flight pull_device, without blocking this real-time callback.
    atomic_store_explicit(&a->device_pulling, 1, memory_order_seq_cst);
    if (atomic_load_explicit(&a->hold_device, memory_order_seq_cst)) {
        atomic_store_explicit(&a->device_pulling, 0, memory_order_release);
        memset(bl->mBuffers[0].mData, 0, bl->mBuffers[0].mDataByteSize);
    } else {
        pull_device(a, bl->mBuffers[0].mData, bl->mBuffers[0].mDataByteSize);
        atomic_store_explicit(&a->device_pulling, 0, memory_order_release);
        if (atomic_load_explicit(&g_muted, memory_order_relaxed) > 0) memset(bl->mBuffers[0].mData, 0, bl->mBuffers[0].mDataByteSize);
    }
    return noErr;
}
// A route check off the calling thread (dm_audio_route_changed): once for a burst of requests, since the flag is cleared before the check reads the route
static void audio_route_check(int from_front);
static _Atomic int g_route_queued;
static void route_check(void *unused) { (void)unused; atomic_store(&g_route_queued, 0); audio_route_check(0); }
static void route_queue(void) { if (!atomic_exchange(&g_route_queued, 1)) dispatch_async_f(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), NULL, route_check); }
#if !TARGET_OS_IPHONE
// Mac DefaultOutput's default 512 device frames can exceed the PCM a game has queued, producing zero-filled gaps.
// Request about 5 ms of device frames, as front_ios.m asks of the iOS audio session; reapply on device or output-rate changes within the supported range.
// DM_DBG_AU_FRAMES=N asks N frames instead (1024 = the iOS default, which reproduces the crackling)
static void au_buffer(AudioUnit au, const char *why) {
    AudioDeviceID device = kAudioObjectUnknown; UInt32 sz = sizeof device;
    if (AudioUnitGetProperty(au, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &device, &sz) || device == kAudioObjectUnknown) return;
    AudioStreamBasicDescription df; sz = sizeof df;
    OSStatus st = AudioUnitGetProperty(au, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 0, &df, &sz);
    if (st || !(df.mSampleRate > 0)) { LOG("[RED] audio device buffer: cannot read the output sample rate (status %d)", (int)st); return; }
    const char *e = getenv("DM_DBG_AU_FRAMES");
    UInt32 fr = e ? (UInt32)atoi(e) : (UInt32)(df.mSampleRate / 200 + 0.5);
    AudioValueRange range; sz = sizeof range;
    if (!e && !AudioUnitGetProperty(au, kAudioDevicePropertyBufferFrameSizeRange, kAudioUnitScope_Global, 0, &range, &sz)) {
        if (fr < range.mMinimum) fr = (UInt32)range.mMinimum;
        if (fr > range.mMaximum) fr = (UInt32)range.mMaximum;
    }
    // Changing the buffer can itself notify the stream-format listener. Do not write an unchanged value again.
    UInt32 actual = 0; sz = sizeof actual;
    st = AudioUnitGetProperty(au, kAudioDevicePropertyBufferFrameSize, kAudioUnitScope_Global, 0, &actual, &sz);
    if (st || actual != fr) st = AudioUnitSetProperty(au, kAudioDevicePropertyBufferFrameSize, kAudioUnitScope_Global, 0, &fr, sizeof fr);
    if (!st) { sz = sizeof actual; st = AudioUnitGetProperty(au, kAudioDevicePropertyBufferFrameSize, kAudioUnitScope_Global, 0, &actual, &sz); }
    LOG("%saudio device buffer: %u frames at %.0f Hz%s (requested %u, status %d)", st ? "[RED] " : "", actual, df.mSampleRate, why ? why : "", fr, (int)st);
}
static void au_device_changed(void *ctx, AudioUnit au, AudioUnitPropertyID id, AudioUnitScope scope, AudioUnitElement el) {
    (void)ctx;
    if (el == 0 && ((id == kAudioOutputUnitProperty_CurrentDevice && scope == kAudioUnitScope_Global) ||
                   (id == kAudioUnitProperty_StreamFormat && scope == kAudioUnitScope_Output))) {
        au_buffer(au, ", after output changed");
        // The route may now take another channel count (the default output moved between HDMI and the speakers, or the device's format changed in Audio MIDI Setup).
        // The check replaces units, which must not happen inside a unit's own notification: it runs on a queue, once for a burst of notifications
        route_queue();
    }
}
#endif
static void au_dispose(AudioUnit au) {
#if !TARGET_OS_IPHONE
    // Disposal clears CurrentDevice and notifies listeners. Remove them before the unit tears down its device.
    AudioUnitRemovePropertyListenerWithUserData(au, kAudioOutputUnitProperty_CurrentDevice, au_device_changed, NULL);
    AudioUnitRemovePropertyListenerWithUserData(au, kAudioUnitProperty_StreamFormat, au_device_changed, NULL);
#endif
    AudioUnitUninitialize(au); AudioComponentInstanceDispose(au);
}
#if !TARGET_OS_IPHONE
// The Mac's output device. DM_AUDIO_DEVICE=<part of a device name> plays on that device instead of the system default output (a virtual device such as BlackHole 16ch
// for tests); the unit then stays on it. Returns kAudioObjectUnknown when the variable is unset or matches nothing (the default output stands)
static AudioDeviceID env_out_device(void) {
    const char *want = getenv("DM_AUDIO_DEVICE");
    if (!want || !*want) return kAudioObjectUnknown;
    AudioObjectPropertyAddress pa = {kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    UInt32 sz = 0; AudioDeviceID found = kAudioObjectUnknown;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &pa, 0, NULL, &sz) || !sz) return kAudioObjectUnknown;
    AudioDeviceID *ids = malloc(sz);
    if (!ids || AudioObjectGetPropertyData(kAudioObjectSystemObject, &pa, 0, NULL, &sz, ids)) { free(ids); return kAudioObjectUnknown; }
    for (UInt32 i = 0; i < sz / sizeof *ids && found == kAudioObjectUnknown; i++) {
        AudioObjectPropertyAddress na = {kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
        CFStringRef name = NULL; UInt32 nsz = sizeof(CFStringRef); char buf[256] = {0};
        if (!AudioObjectGetPropertyData(ids[i], &na, 0, NULL, &nsz, &name) && name) {
            if (CFStringGetCString(name, buf, sizeof buf, kCFStringEncodingUTF8) && strstr(buf, want)) found = ids[i];
            CFRelease(name);
        }
    }
    free(ids);
    static _Atomic int told;   // once: the route is read at every open, route check and resume
    if (found == kAudioObjectUnknown && !atomic_exchange(&told, 1)) LOG("[RED] audio: DM_AUDIO_DEVICE=\"%s\" names no output device: the default output plays", want);
    return found;
}
// Where the sound of a game that starts in full screen comes from (dm_audio_screen). While the Mac is on its own speakers: headphones on the jack, else a Bluetooth device, else the external screen the
// game is on. For this program only: the Mac's own output is never set. Any later change of the Mac's output ends it for good; when the chosen device goes, the Mac's output plays until the window comes
// to another screen. In the first seconds after a start or a move it looks again at each change, as a screen's sound can be there later than its picture
enum { HOME_LOOK_S = 20 };
static int device_out_channels(AudioDeviceID d, char *name, size_t namesz);
static void route_listen_devices(void);
static struct { int on, over, only; char screen[256]; uint64_t until; AudioDeviceID was, pick, refused[8]; } g_home;   // under g_route_mu; refused: each that was chosen and did not play, until it is gone (0: free); was: the Mac's output at the first look
static uint32_t device_u32(AudioDeviceID d, AudioObjectPropertySelector what, AudioObjectPropertyScope scope, uint32_t unknown) {
    AudioObjectPropertyAddress pa = {what, scope, kAudioObjectPropertyElementMain}; UInt32 v = 0, sz = sizeof v;
    return AudioObjectGetPropertyData(d, &pa, 0, NULL, &sz, &v) ? unknown : v;
}
static int device_is_speakers(AudioDeviceID d) {   // the Mac's own
    AudioObjectPropertyAddress pa = {kAudioDevicePropertyDeviceUID, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain}; CFStringRef u = NULL; UInt32 sz = sizeof(CFStringRef);
    if (AudioObjectGetPropertyData(d, &pa, 0, NULL, &sz, &u) || !u) return 0;
    int yes = CFEqual(u, CFSTR("BuiltInSpeakerDevice")); CFRelease(u); return yes;
}
static AudioDeviceID home_choose(AudioDeviceID speakers, AudioDeviceID still, int *there, int looks) {   // there: whether `still` is connected; looks: a choice is made
    enum { NONE, SCREEN, SCREEN_BY_NAME, BLUETOOTH, JACK }; static const char *const say[] = {"", "the screen", "the screen", "Bluetooth", "headphones on the jack"};
    AudioObjectPropertyAddress pa = {kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    UInt32 sz = 0; AudioDeviceID *ids = NULL, best = 0; int rank = NONE, digital = 0; unsigned still_no = 0; *there = 0;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &pa, 0, NULL, &sz) || !sz || !(ids = malloc(sz)) || AudioObjectGetPropertyData(kAudioObjectSystemObject, &pa, 0, NULL, &sz, ids)) { free(ids); return 0; }
    for (UInt32 i = 0; i < sz / sizeof *ids; i++) {
        char name[256]; AudioDeviceID d = ids[i];
        if (d == speakers || !device_u32(d, kAudioDevicePropertyDeviceIsAlive, kAudioObjectPropertyScopeGlobal, 0) || !device_out_channels(d, name, sizeof name)) continue;
        if (d == still) *there = 1;
        int no = 0; for (int k = 0; k < 8; k++) if (g_home.refused[k] == d) { no = 1; still_no |= 1u << k; }
        int r = NONE;
        switch (device_u32(d, kAudioDevicePropertyTransportType, kAudioObjectPropertyScopeGlobal, 0)) {
        case kAudioDeviceTransportTypeBuiltIn: r = device_u32(d, kAudioDevicePropertyJackIsConnected, kAudioObjectPropertyScopeOutput, 1) ? JACK : NONE; break;
        case kAudioDeviceTransportTypeBluetooth: case kAudioDeviceTransportTypeBluetoothLE: r = BLUETOOTH; break;
        case kAudioDeviceTransportTypeHDMI: case kAudioDeviceTransportTypeDisplayPort: digital++; if (g_home.screen[0]) r = !strcmp(name, g_home.screen) ? SCREEN_BY_NAME : g_home.only ? SCREEN : NONE; break;
        }
        if (r > rank && !no) { rank = r; best = d; }
    }
    free(ids); for (int k = 0; k < 8; k++) if (!(still_no >> k & 1)) g_home.refused[k] = 0;   // gone: when it comes back it gets another chance
    if (rank == SCREEN && digital > 1) best = 0;   // which of them is the screen's nobody can tell
    if (looks && best && best != still) LOG("audio: the Mac is on its own speakers: this game plays on %s", say[rank]);
    return best;
}
static AudioDeviceID home_device(AudioDeviceID d) {   // d: the Mac's output. Under g_route_mu
    if (!g_home.on || g_home.over || d == kAudioObjectUnknown) return d;
    if (!g_home.was) { g_home.was = d; route_listen_devices(); }
    if (d != g_home.was || !device_is_speakers(d)) {
        if (d != g_home.was) { g_home.over = 1; LOG("audio: the Mac's output was changed: this game follows it"); }
        g_home.pick = 0; return d;
    }
    int looks = now_ns() < g_home.until, there; if (!looks && !g_home.pick) return d;
    AudioDeviceID was = g_home.pick, best = home_choose(d, was, &there, looks);
    g_home.pick = looks ? best : there ? was : 0;
    if (was && !g_home.pick) LOG("audio: the device is gone: this game follows the Mac's output");
    return g_home.pick ? g_home.pick : d;
}
static AudioDeviceID out_device(void) {
    AudioDeviceID d = env_out_device();
    if (d != kAudioObjectUnknown) return d;
    AudioObjectPropertyAddress pa = {kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    UInt32 sz = sizeof d; d = kAudioObjectUnknown;
    AudioObjectGetPropertyData(kAudioObjectSystemObject, &pa, 0, NULL, &sz, &d);
    return home_device(d);
}
// The device's output channels as its current stream format has them (HDMI: what the chosen format of the output's Audio MIDI Setup says), 0 when unknown
static int device_out_channels(AudioDeviceID d, char *name, size_t namesz) {
    if (name) name[0] = 0;
    if (d == kAudioObjectUnknown) return 0;
    AudioObjectPropertyAddress na = {kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    CFStringRef cn = NULL; UInt32 nsz = sizeof(CFStringRef);
    if (name && !AudioObjectGetPropertyData(d, &na, 0, NULL, &nsz, &cn) && cn) { CFStringGetCString(cn, name, namesz, kCFStringEncodingUTF8); CFRelease(cn); }
    AudioObjectPropertyAddress pa = {kAudioDevicePropertyStreamFormat, kAudioObjectPropertyScopeOutput, kAudioObjectPropertyElementMain};
    AudioStreamBasicDescription f; UInt32 sz = sizeof f;
    if (AudioObjectGetPropertyData(d, &pa, 0, NULL, &sz, &f)) return 0;
    return (int)f.mChannelsPerFrame;
}
// Whether Core Audio maps 5.1's front pair, center and surround pair (MPEG_5_1_A: L R C LFE Ls Rs; LFE optional so 5.0 stays surround)
// onto the device's first `channels` outputs via its preferred speaker layout (Audio MIDI Setup, Configure Speakers; HDMI: the sink's).
// A channel count alone is not surround: an audio interface's many outputs are discrete, usually with stereo monitors on the first two,
// and asking Core Audio's own ChannelMap covers descriptions, standard tags and bitmaps while agreeing with the AudioUnit's real routing.
static int device_has_surround(AudioDeviceID d, int channels) {
    if (d == kAudioObjectUnknown || channels < 5) return 0;
    AudioObjectPropertyAddress pa = {kAudioDevicePropertyPreferredChannelLayout, kAudioObjectPropertyScopeOutput, kAudioObjectPropertyElementMain};
    const UInt32 head = (UInt32)offsetof(AudioChannelLayout, mChannelDescriptions);
    UInt32 sz = 0;
    if (AudioObjectGetPropertyDataSize(d, &pa, 0, NULL, &sz) || sz < head) return 0;
    AudioChannelLayout *l = malloc(sz);
    if (!l) return 0;
    int surround = 0;
    if (!AudioObjectGetPropertyData(d, &pa, 0, NULL, &sz, l) && sz >= head &&
        (l->mChannelLayoutTag != kAudioChannelLayoutTag_UseChannelDescriptions ||
         l->mNumberChannelDescriptions <= (sz - head) / sizeof(AudioChannelDescription))) {
        AudioChannelLayout in = {.mChannelLayoutTag = kAudioChannelLayoutTag_MPEG_5_1_A};
        const AudioChannelLayout *pair[2] = {&in, l};
        UInt32 msz = 0;
        if (!AudioFormatGetPropertyInfo(kAudioFormatProperty_ChannelMap, sizeof pair, pair, &msz) && msz >= sizeof(SInt32)) {
            SInt32 *map = malloc(msz);
            if (map && !AudioFormatGetProperty(kAudioFormatProperty_ChannelMap, sizeof pair, pair, &msz, map)) {
                UInt32 count = msz / (UInt32)sizeof *map;
                if (count > (UInt32)channels) count = (UInt32)channels;
                unsigned routed = 0;
                for (UInt32 i = 0; i < count; i++)
                    if (map[i] >= 0 && map[i] < 6) routed |= 1u << (unsigned)map[i];
                // MPEG_5_1_A channels: 0=L 1=R 2=C 3=LFE 4=Ls 5=Rs; LFE (bit 3) is optional for 5.0
                surround = (routed & 0x37u) == 0x37u;
            }
            free(map);
        }
    }
    free(l);
    return surround;
}
#endif
// The route cache is updated by opens, resume and device listeners, including when no AudioUnit is open.
// HLE entries already run on the host stack; a separate thread just to read Core Audio is unnecessary.
static _Atomic int g_route;
static pthread_mutex_t g_route_mu = PTHREAD_MUTEX_INITIALIZER;
static void route_notify(void *unused) { (void)unused; dm_audio_device_changed(); }
#if !TARGET_OS_IPHONE
static AudioDeviceID g_route_device;
static int g_route_moved;   // kept until the route check, even if an open refreshed the cache first
static OSStatus route_device_changed(AudioObjectID id, UInt32 n, const AudioObjectPropertyAddress *pa, void *ctx) {
    (void)id; (void)n; (void)pa; (void)ctx; route_queue(); return noErr;
}
static void route_listen(void) {
    AudioObjectPropertyAddress pa = {kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    OSStatus st = AudioObjectAddPropertyListener(kAudioObjectSystemObject, &pa, route_device_changed, NULL);
    if (st) LOG("[RED] audio: cannot listen for the default output device (status %d)", (int)st);
}
static void route_listen_devices(void) {   // devices that come and go (home_device)
    AudioObjectPropertyAddress pa = {kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    OSStatus st = AudioObjectAddPropertyListener(kAudioObjectSystemObject, &pa, route_device_changed, NULL);
    if (st) LOG("[RED] audio: cannot listen for sound devices that come and go (status %d)", (int)st);
}
static int real_audio(void);
void dm_audio_screen(const char *name, int only) {   // off the main thread: the look at the devices, and a new unit if another device plays now
    if (!real_audio()) return;
    pthread_mutex_lock(&g_route_mu);
    g_home.on = 1; g_home.only = only; g_home.until = now_ns() + HOME_LOOK_S * 1000000000ull; snprintf(g_home.screen, sizeof g_home.screen, "%s", name ? name : "");
    pthread_mutex_unlock(&g_route_mu);
    route_queue();
}
#endif
static int audio_output_channels(int *moved) {
    pthread_mutex_lock(&g_route_mu);
    int device_changed = 0;
#if TARGET_OS_IPHONE
    int ch = dm_ios_output_channels() >= 6 ? 6 : 2;
    (void)moved;   // the front end reports changed outputs through dm_audio_route_changed
#else
    static pthread_once_t listener = PTHREAD_ONCE_INIT; pthread_once(&listener, route_listen);
    AudioDeviceID device = out_device(); atomic_store(&g_pick, g_home.pick); atomic_store(&g_route_now, device);
    if (device != g_route_device) {
        static const AudioObjectPropertySelector watched[] = {kAudioDevicePropertyStreamFormat, kAudioDevicePropertyPreferredChannelLayout};
        for (size_t i = 0; i < sizeof watched / sizeof *watched; i++) {
            AudioObjectPropertyAddress pa = {watched[i], kAudioObjectPropertyScopeOutput, kAudioObjectPropertyElementMain};
            if (g_route_device) AudioObjectRemovePropertyListener(g_route_device, &pa, route_device_changed, NULL);
            if (device) {
                OSStatus st = AudioObjectAddPropertyListener(device, &pa, route_device_changed, NULL);
                if (st && !(i && st == kAudioHardwareUnknownPropertyError))
                    LOG("[RED] audio: cannot listen for output %s (status %d)", i ? "speaker layout" : "channels", (int)st);
            }
        }
        device_changed = g_route_device != 0; g_route_device = device;
        if (device_changed) g_route_moved = 1;
    }
    char name[256]; int n = device_out_channels(device, name, sizeof name);
    int ch = device_has_surround(device, n) ? 6 : 2;
    if (moved) { *moved = g_route_moved; g_route_moved = 0; }
#endif
    int old = atomic_exchange(&g_route, ch);
#if !TARGET_OS_IPHONE
    if (ch != old || device_changed) LOG("audio output route: \"%s\" has %d channels, the host plays %s", name, n, ch == 6 ? "six (5.1)" : n >= 5 ? "stereo (no 5.1 speaker layout: Audio MIDI Setup, Configure Speakers)" : "stereo");
#endif
    // Signaling a kernel event takes the guest scheduler lock. Do it off the AudioUnit/registry locks,
    // after the cache is published, so a woken game reads the new count without a lock-order cycle.
    if (old && (old != ch || device_changed)) dispatch_async_f(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), NULL, route_notify);
    pthread_mutex_unlock(&g_route_mu);
    return ch;
}
int dm_audio_output_channels(void) { return audio_output_channels(NULL); }
int dm_audio_route(void) {
    int r = atomic_load(&g_route);
    return r ? r : dm_audio_output_channels();
}
// The six channels in the order the guest writes them (front-left front-right center LFE back-left back-right), which is the Core Audio layout MPEG_5_1_A
static OSStatus au_set_layout6(AudioUnit au) {
    AudioChannelLayout l = {.mChannelLayoutTag = kAudioChannelLayoutTag_MPEG_5_1_A};
    return AudioUnitSetProperty(au, kAudioUnitProperty_AudioChannelLayout, kAudioUnitScope_Input, 0, &l, sizeof l);
}
static OSStatus au_create_on(aout *a, int route, uint32_t pin) {   // pin: the device to stay on; 0: the Mac's output, which the unit follows
    AudioComponentDescription d = {.componentType = kAudioUnitType_Output,
#if TARGET_OS_IPHONE
                                   .componentSubType = kAudioUnitSubType_RemoteIO,
#else
                                   .componentSubType = pin ? kAudioUnitSubType_HALOutput : kAudioUnitSubType_DefaultOutput,
#endif
                                   .componentManufacturer = kAudioUnitManufacturer_Apple};
    AudioComponent c = AudioComponentFindNext(NULL, &d);
    a->au = NULL; if (!c || AudioComponentInstanceNew(c, &a->au)) { a->au = NULL; return -1; }
    a->dev_ch = unit_channels(a, route); a->pin = pin;
    unsigned ch = (unsigned)a->dev_ch;
    AudioStreamBasicDescription f = {.mSampleRate = a->rate ? a->rate : RATE, .mFormatID = kAudioFormatLinearPCM,
                                     .mFormatFlags = kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked,
                                     .mBytesPerPacket = 2u * ch, .mFramesPerPacket = 1, .mBytesPerFrame = 2u * ch,
                                     .mChannelsPerFrame = ch, .mBitsPerChannel = 16};
    AURenderCallbackStruct cb = {au_render, a};
#if !TARGET_OS_IPHONE
    AudioDeviceID pinned = pin;
    if (pin && AudioUnitSetProperty(a->au, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &pinned, sizeof pinned)) { AudioComponentInstanceDispose(a->au); a->au = NULL; return -1; }
    pinned = env_out_device();
    if (pinned != kAudioObjectUnknown) {
        OSStatus st = AudioUnitSetProperty(a->au, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &pinned, sizeof pinned);
        if (st) LOG("[RED] audio: cannot use the DM_AUDIO_DEVICE output (status %d): the default output plays", (int)st);
    }
    const AudioUnitPropertyID props[] = {kAudioOutputUnitProperty_CurrentDevice, kAudioUnitProperty_StreamFormat};
    for (unsigned i = 0; i < sizeof props / sizeof *props; i++) {
        OSStatus st = AudioUnitAddPropertyListener(a->au, props[i], au_device_changed, NULL);
        if (st) LOG("[RED] audio: cannot listen for output property %u (status %d)", (unsigned)props[i], (int)st);
    }
    au_buffer(a->au, NULL);
#endif
    OSStatus st = AudioUnitSetProperty(a->au, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &f, sizeof f);
    if (!st && ch == 6) {
        OSStatus ls = au_set_layout6(a->au);   // the unit maps the six onto the device's own speaker layout; a failure leaves its default mapping
        if (ls) LOG("audio #%d: no 5.1 channel layout on the AudioUnit (status %d): its default mapping stands", a->id, (int)ls);
    }
    if (!st) st = AudioUnitSetProperty(a->au, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &cb, sizeof cb);
    if (!st) st = AudioUnitInitialize(a->au);
    if (st) { au_dispose(a->au); a->au = NULL; }
    return st;
}
static void home_refused(uint32_t pin) {   // the chosen device is there and does not play: another one, or the Mac's output
#if !TARGET_OS_IPHONE
    pthread_mutex_lock(&g_route_mu); const int mine = pin && g_home.pick == pin; int k = 0; while (k < 8 && g_home.refused[k] && g_home.refused[k] != pin) k++;
    if (pin && k == 8) g_home.until = 0; else if (pin) g_home.refused[k] = pin;   // (more than that: no more looking)
    if (mine) { g_home.pick = 0; atomic_store(&g_pick, 0); } pthread_mutex_unlock(&g_route_mu);
    if (mine) { LOG("[RED] audio: the chosen device does not play: this game leaves it"); route_queue(); }
#endif
}
static OSStatus au_create(aout *a, int route) {   // route: dm_audio_output_channels, read by the caller
    uint32_t pin = atomic_load(&g_pick); OSStatus st = au_create_on(a, route, pin);
#if !TARGET_OS_IPHONE
    if (st && pin && !(st = au_create_on(a, route, 0))) home_refused(pin);   // the chosen device refuses, the Mac's output does not
#endif
    return st;
}
// OpenAudioOut runs on the game's thread, and creating the AudioUnit takes about 24 KB of stack (measured on the Mac: component lookup, instance, Initialize), more than some game threads have
// left (Super Mario 3D World's save thread has 8 KB in all; Pokémon: Let's Go overflowed here at startup, PR #36). So it runs on a host thread, once per AudioOut (it predates the big-stack entry, which Start / Stop / Close use)
static void *au_create_th(void *a) { return (void *)(intptr_t)au_create(a, dm_audio_output_channels()); }
// Without a unit (no output device, the Mac's sound service restarting) the open succeeds all the same: Smash ends itself when it is refused (main+0x373f1fc). The silent sink stands in until a new try succeeds
static void au_retry(aout *a, uint64_t now);
static void au_open(aout *a) {
    pthread_t t; void *r = NULL;
    int st = pthread_create(&t, NULL, au_create_th, a);
    if (!st) st = dm_host_thread_join(t, &r);
    if (!st) st = (int)(intptr_t)r;
    if (!st) return;
    LOG("[RED] audio #%d: no AudioUnit at the open (status %d): the silent sink stands in, retrying", a->id, st);
    a->unit_lost = 1; au_retry(a, now_ns());
}
// Silent sink: consumes in real time at a->rate every 5 ms. When more than 100 ms behind (iOS suspended the whole process in the background, SIGSTOP on the Mac), restart the count from now and do not make up the missed time --
// making it up would pull hundreds of times in one go (seconds' worth), releasing all of the game's buffers and logging hundreds of underruns; a suspended console does not play that stretch either
static void *null_sink(void *p) {
    aout *a = p; uint8_t scratch[RATE / 200 * 2 * 8]; dm_host_helper_qos(QOS_CLASS_USER_INTERACTIVE);   // paces the game's audio in real time
    uint64_t t = now_ns(), tick = 0, consumed = 0;
    while (atomic_load_explicit(&a->null_run, memory_order_acquire)) {
        t += 5000000; uint64_t now = now_ns();
        if (t > now) usleep((useconds_t)((t - now) / 1000)); else if (now - t > 100000000) t = now;
        tick++;
        uint64_t target = tick * (uint64_t)(a->rate ? a->rate : RATE) / 200;
        uint64_t frames = target - consumed; consumed = target;
        pull(a, scratch, frames * 2 * (uint64_t)a->ch);
    }
    return NULL;
}
// Backend changes; callers hold g_aos_lock. pull() takes no lock, so joining a sink under it cannot deadlock.
// Stop the device callback from touching the PCM queue without waiting on Core Audio's AudioOutputUnitStop.
static void au_quiesce_device(aout *a) {
    atomic_store_explicit(&a->hold_device, 1, memory_order_seq_cst);
    while (atomic_load_explicit(&a->device_pulling, memory_order_seq_cst)) sched_yield();
}
static void au_request_stop(aout *a);
static void null_start(aout *a) {
    au_quiesce_device(a); atomic_store_explicit(&a->null_run, 1, memory_order_release); int e = pthread_create(&a->null_th, NULL, null_sink, a);
    if (!e) { a->backend = BK_NULL; return; }
    atomic_store_explicit(&a->null_run, 0, memory_order_release); LOG("[RED] audio #%d: no thread for the silent output (error %d); tried again at the next check", a->id, e);   // still BK_NONE: nothing to join, and the watchdog starts it again
}
static void null_stop(aout *a) { atomic_store_explicit(&a->null_run, 0, memory_order_release); pthread_join(a->null_th, NULL); a->backend = BK_NONE; }
static void au_halt(aout *a) {
    if (a->start_phase == AU_STARTING) a->start_phase = AU_CANCELED;
    if (a->backend == BK_AU || a->start_phase == AU_WAIT_CALLBACK) {
        au_quiesce_device(a);
        if (a->backend == BK_AU) a->backend = BK_NONE;
        au_request_stop(a);
    }
    a->stalled = 0; a->retry_ms = 0; a->retry_at = 0; a->route_until = 0;
}
static int real_audio(void) { const char *e = getenv("DM_AUDIO"); return e ? atoi(e) != 0 : TARGET_OS_IPHONE; }
static void au_retry(aout *a, uint64_t now) {
    a->stalled = 1;
    a->retry_ms = a->retry_ms ? (a->retry_ms < 8000 ? a->retry_ms * 2 : 8000) : 1000;
    a->retry_at = now + (uint64_t)a->retry_ms * 1000000;
    if (a->retry_ms == 4000) home_refused(a->pin);   // the third time in a row
}
static void au_replace(aout *a, int route) {
    au_dispose(a->au);
    OSStatus st = au_create(a, route);
    if (st) LOG("[RED] audio #%d: no AudioUnit after the media services reset or the route change (status %d): the silent sink stands in, retrying", a->id, (int)st);
    a->unit_lost = st != 0;
    a->reset_pending = 0;
}
static void aout_free(aout *a) {
    if (a->au) au_dispose(a->au);
    if (a->notify_sem) dispatch_release(a->notify_sem);
    if (a->dump) fclose(a->dump);
    pthread_mutex_destroy(&a->m); free(a);
}
static void au_request_start(aout *a);
// A HAL stop can block for seconds just like start (issue #1030): when an AudioUnit stalls, calling
// AudioOutputUnitStop under g_aos_lock before null_start froze audren's render thread for seconds and
// tripped Nintendo aal's 61-frame audio watchdog (Nintendo Switch Sports: permanent mute + RemoveEffect deadlock).
// Quiesce the callback and start the silent sink immediately, then stop the unit on a GCD worker.
static void au_stop_device(void *p) {
    aout *a = p;
    AudioOutputUnitStop(a->au);
    pthread_mutex_lock(&g_aos_lock);
    if (a->closed) {   // unregistered by Close, which no other path reaches: free outside the lock
        pthread_mutex_unlock(&g_aos_lock);
        aout_free(a);
        return;
    }
    a->start_phase = AU_IDLE;
    if (a->reset_pending) au_replace(a, dm_audio_output_channels());
    if (a->backend == BK_NULL && !a->retry_at && !a->route_until) au_request_start(a);
    pthread_mutex_unlock(&g_aos_lock);
}
static void au_request_stop(aout *a) {
    if (!a->au || a->start_phase == AU_STOPPING) return;
    a->start_phase = AU_STOPPING;
    dispatch_async_f(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), a, au_stop_device);
}
// A HAL start can block for seconds. Each output keeps consuming on the silent sink while its
// own start is in flight. Stop/suspend cancel it without waiting; Close leaves the unit and the output to this worker.
static void au_start_device(void *p) {
    aout *a = p;
    OSStatus st = AudioOutputUnitStart(a->au);
    pthread_mutex_lock(&g_aos_lock);
    if (a->closed) {   // unregistered by Close, which no other path reaches: stop and free outside the lock
        pthread_mutex_unlock(&g_aos_lock);
        if (!st) AudioOutputUnitStop(a->au);
        aout_free(a);
        return;
    }
    if (a->start_phase == AU_CANCELED) {
        if (!st) {
            a->start_phase = AU_STOPPING;
            pthread_mutex_unlock(&g_aos_lock);
            au_stop_device(a);
            return;
        }
        a->start_phase = AU_IDLE;
        if (a->reset_pending) au_replace(a, dm_audio_output_channels());
        if (a->backend == BK_NULL && !a->retry_at && !a->route_until) au_request_start(a);
    } else if (st) {
        if (!a->stalled) LOG("[RED] audio #%d: the AudioUnit did not start (status %d): the silent sink stands in, retrying", a->id, (int)st);
        a->start_phase = AU_IDLE; au_retry(a, now_ns());
    } else {
        a->wd_n = atomic_load_explicit(&a->cb_n, memory_order_relaxed);
        a->start_phase = AU_WAIT_CALLBACK; a->wd_t = now_ns();
    }
    pthread_mutex_unlock(&g_aos_lock);
}
static void au_request_start(aout *a) {
    if (!a->au || g_suspended || g_paused || a->start_phase != AU_IDLE) return;
    a->start_phase = AU_STARTING;
    dispatch_async_f(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), a, au_start_device);
}
// Watchdog (real output only): an AudioUnit that is started while the app is in focus must keep calling back. iOS stops calling back without telling the AudioUnit when another audio session takes over
// (Siri, an alarm, a call) or the media services reset; the output's buffers were then never released, and a game whose audio thread waits for them (Wwise's poll-only output, FMOD) stayed silent for good.
// After 200 ms without a callback the silent sink takes over (the game's audio keeps its real-time pace) and the AudioUnit is retried after 1, 2, 4, 8 s. A late wake-up of the watchdog itself (the whole process was stopped) only restarts the count.
// The time is read under g_aos_lock: the startup helper stamps wd_t under it too, and a watchdog time read before the lock was older than the stamp of an AudioUnit the return from the background had just
// started (DRAGON QUEST VII Reimagined on an iPhone: "has not called back for 18446744073662 ms", a restart of a running AudioUnit)
enum { WD_TICK_MS = 50, WD_STALL_MS = 200, WD_ROUTE_SETTLE_MS = 250, WD_ROUTE_MAX_MS = 500 };
// Core Audio may pause callbacks while moving a running unit. Keep the PCM queued while it does.
// If the new route stays silent, try once promptly, then fall back to the usual retry schedule.
static int au_route_stalled(const aout *a, uint64_t t) {
    uint64_t idle = t - a->wd_t;
    return a->route_until && idle > WD_STALL_MS * 1000000ull &&
           (t >= a->route_until || idle >= WD_ROUTE_MAX_MS * 1000000ull);
}
static void au_route_recover(aout *a) {
    LOG("audio #%d: restarting the AudioUnit for the new output route", a->id);
    au_halt(a);
    if (a->backend == BK_NONE) null_start(a);
    au_request_start(a);
}
static void au_remake(aout *a, int route, const char *why);
typedef struct { audio_stats stats; int id, ch, rate; } audio_report;
// Both consumers hold g_aos_lock. A local copy owns every log argument, so a slow log cannot hold up registry changes or retain a closed output.
static int stats_take(aout *a, audio_report *r) {
    if (!atomic_load_explicit(&a->st_pending, memory_order_acquire)) return 0;
    *r = (audio_report){a->st_report, a->id, a->ch, a->rate ? a->rate : RATE};
    atomic_store_explicit(&a->st_pending, 0, memory_order_release);
    return 1;
}
static void stats_log(const audio_report *r) {
    const audio_stats *s = &r->stats;
    LOG("audio #%d device callbacks %llu: %u–%u frames each, %.1f blocks queued on average at callback; in these %llu, %llu underruns, %.1f ms zero-padded", r->id,
        (unsigned long long)s->calls, s->fmin, s->fmax, (double)s->qsum / s->count, (unsigned long long)s->count,
        (unsigned long long)s->underruns, s->zero_bytes / (2.0 * r->ch) / (r->rate / 1000.0));
}
static void stats_drain(void) {
    audio_report reports[AOMAX]; int n = 0;
    pthread_mutex_lock(&g_aos_lock);
    for (int i = 0; i < AOMAX; i++) if (g_aos[i] && stats_take(g_aos[i], &reports[n])) n++;
    pthread_mutex_unlock(&g_aos_lock);
    for (int i = 0; i < n; i++) stats_log(&reports[i]);
}
// One output's watchdog tick, with the registry locked.
static void au_watchdog_output(aout *a, uint64_t t, uint64_t gap) {
    if (g_paused || (!a->au && !a->unit_lost)) return;
    if (!a->au && !g_suspended && !a->reset_pending && t >= a->retry_at) {
        au_remake(a, dm_audio_output_channels(), "a new try");
        if (!a->au) au_retry(a, t);
    }
    uint64_t n = atomic_load_explicit(&a->cb_n, memory_order_relaxed);
    if (a->start_phase == AU_WAIT_CALLBACK) {
        if (n != a->wd_n) {
            if (a->backend == BK_NULL) null_stop(a);   // BK_NONE: its thread never started
            atomic_store_explicit(&a->hold_device, 0, memory_order_release);
            if (a->stalled) LOG("audio #%d: AudioUnit restarted", a->id);
            a->backend = BK_AU; a->start_phase = AU_IDLE; a->stalled = a->retry_ms = 0;
            a->wd_n = n; a->wd_t = t;
        } else if (gap > 4ull * WD_TICK_MS * 1000000) a->wd_t = t;
        else if (au_route_stalled(a, t)) au_route_recover(a);
        else if (t - a->wd_t >= 1000000000ull) {
            if (!a->stalled) LOG("[RED] audio #%d: no device callback after start; continuing on the silent sink", a->id);
            au_retry(a, t); au_request_stop(a);
        }
        return;
    }
    if (a->backend == BK_NULL) {
        if (a->route_until && a->start_phase == AU_IDLE) au_route_recover(a);
        else if (t >= a->retry_at) au_request_start(a);
        return;
    }
    if (a->backend == BK_NONE && atomic_load(&a->state) == STATE_STARTED) null_start(a);   // its thread was refused before (null_start)
    if (a->backend != BK_AU) return;
    if (gap > 4ull * WD_TICK_MS * 1000000 || n != a->wd_n) {
        if (a->route_until && t >= a->route_until && n != a->wd_n) a->route_until = 0;
        a->wd_n = n; a->wd_t = t;
    } else if (a->route_until) {
        if (au_route_stalled(a, t)) au_route_recover(a);
    } else if (t - a->wd_t > WD_STALL_MS * 1000000ull) {
        LOG("[RED] audio #%d: the device has not called back for %.0f ms while playing: the silent sink stands in, retrying the AudioUnit", a->id, (t - a->wd_t) / 1e6);
        a->backend = BK_NONE; null_start(a);
        au_retry(a, t);
        au_request_stop(a);
    }
}
static void *au_watchdog(void *p) {
    (void)p; uint64_t last = now_ns();
    for (;;) {
        usleep(WD_TICK_MS * 1000);
        pthread_mutex_lock(&g_aos_lock);
        uint64_t t = now_ns(), gap = t - last; last = t;
        for (int i = 0; i < AOMAX; i++) {
            aout *a = g_aos[i]; if (!a) continue;
            au_watchdog_output(a, t, gap);
        }
        pthread_mutex_unlock(&g_aos_lock);
        stats_drain();
    }
    return NULL;
}
static void au_watchdog_start(void) { pthread_t t; if (!pthread_create(&t, NULL, au_watchdog, NULL)) pthread_detach(t); }

// AudioOutParameter = { int32 sampleRate; uint16 channelCount; uint16 _r; ... }, 0 = system default (48 kHz / 2 channels)
HLE_FORCE("_ZN2nn5audio27InitializeAudioOutParameterEPNS0_17AudioOutParameterE", "audio output parameter defaults", void, h_au_InitParam, uint8_t *p) { memset(p, 0, 8); }
// AudioOutInfo = { char name[256] }
HLE_FORCE("_ZN2nn5audio13ListAudioOutsEPNS0_12AudioOutInfoEi", "audio output device list; 1 on the host", int, h_au_List, char *info, int n) {
    if (n < 1) return 0;
    memset(info, 0, 256); strcpy(info, "DeviceOut"); return 1;
}
// The front of the guest AudioOut as the SDK's OpenAudioOut fills it from the service's answer: sample rate, channel count, sample format, state (+0 / +4 / +8 / +0xc, the same in SDK 8, 12, 18 and 20;
// leave GetAudioOutSampleRate / ChannelCount / SampleFormat to the SDK, single loads even before OpenAudioOut finishes and the host has an output to look up).
// CloseAudioOut sets the state to stopped and leaves the rest. Code outside the SDK reads these fields too:
// middleware that checks the first word before it stops and closes its output skipped the close while the host left it zero, freed the PCM buffers and the host's consumer read freed memory (Luigi's Mansion 3, PR #109)
static void au_info(void *g, int ch, int state) { uint32_t *f = g; f[0] = RATE; f[1] = (uint32_t)ch; f[2] = FMT_PCM16; f[3] = (uint32_t)state; }
static void route_sync(int route, int moved);
// Standard PCM sample rates supported by SDK 21's OutputStream (auddmg:u) and Core Audio's output AudioUnit (which resamples on its input bus).
// Bink video playback in The Elder Scrolls IV: Oblivion Remastered opens 32 kHz OutputStreams.
static int os_rate_ok(int rate) {
    switch (rate) {
        case 8000: case 11025: case 12000: case 16000: case 22050: case 24000: case 32000: case 44100: case 48000: return 1;
        default: return 0;
    }
}
static Result au_open_at(void *g, void *ev, const char *name, const uint8_t *param, void *lr, int source) {
    static _Atomic int nopen;
    int ch = *(const uint16_t *)(param + 4); int rate = *(const int32_t *)param;
    if (!ch) ch = 2;
    if (source == AU_OUTPUT_STREAM) {
        if (rate && !os_rate_ok(rate)) {
            char sb[64]; LOG("[RED] OutputStream sample rate %d: not supported (call site %s)", rate, site(lr, sb, sizeof sb));
            return RES_FAIL;
        }
    } else if (rate && rate != RATE) {   // audout takes 0 (the default) or 48000 and refuses any other rate with ResultInvalidSampleRate, module 153 description 3
        char sb[64]; LOG("[RED] AudioOut sample rate %d: audout takes 48 kHz only, the open fails with 0x699 (call site %s)", rate, site(lr, sb, sizeof sb));
        return 0x699u;
    }
    aout *a = calloc(1, sizeof *a);
    if (!a) return RES_FAIL;
    (void)dm_audio_muted();   // latch DM_AUDIO_MUTE off the real-time callback thread before starting any AudioUnit
    pthread_mutex_init(&a->m, NULL); a->event = ev; a->ch = ch; a->rate = rate ? rate : RATE; a->dev_ch = ch;
    a->allow_early_release = source == AU_GUEST_AUDIO_OUT;
    atomic_init(&a->state, STATE_STOPPED); atomic_init(&a->vol, 0x3f800000u);
    atomic_init(&a->q_head, 0); atomic_init(&a->q_tail, 0); atomic_init(&a->q_played, 0);
    atomic_init(&a->played_bytes, 0);
    atomic_init(&a->rel_head, 0); atomic_init(&a->rel_tail, 0);
    atomic_init(&a->null_run, 0); atomic_init(&a->notify_run, 0);
    atomic_init(&a->notify_pending, 0); atomic_init(&a->notify_armed, 0);
    atomic_init(&a->st_pending, 0);
    if (ev) {
        a->notify_sem = dispatch_semaphore_create(0);
        if (!a->notify_sem) {
            pthread_mutex_destroy(&a->m); free(a);
            return RES_FAIL;
        }
        atomic_store_explicit(&a->notify_run, 1, memory_order_relaxed);
        if (pthread_create(&a->notify_th, NULL, event_notify, a)) {
            dispatch_release(a->notify_sem);
            pthread_mutex_destroy(&a->m); free(a);
            return RES_FAIL;
        }
        hle_bind_system_event(ev, 1);   // Buffer release event: bind a kernel event on the guest thread (auto-clear), afterwards signaled by the audio thread
    }
    a->id = atomic_fetch_add(&nopen, 1);
    char sb[64], rb[24] = ""; int use_au = real_audio();
    if (a->rate != RATE) snprintf(rb, sizeof rb, " %d Hz", a->rate);
    LOG("audio #%d OpenAudioOut %s%s channels %d %s%s (call site %s)", a->id, name ? name : "(default)", rb, ch, use_au ? "real output" : "silent sink", ev ? "" : ", no release event (the game polls)", site(lr, sb, sizeof sb));
    // The helper finishes (and is joined) before lifecycle/watchdog readers can find this output.
    // Keep construction outside g_aos_lock: joining the helper can yield the guest core.
    if (use_au) au_open(a);
    objmap_put(g, a);
    pthread_mutex_lock(&g_aos_lock);
    int slot = -1; for (int i = 0; i < AOMAX; i++) if (!g_aos[i]) { slot = i; break; }
    if (slot < 0) die("more than %d AudioOuts open at once", AOMAX);
    g_aos[slot] = a;
    if (a->au || a->unit_lost) route_queue();   // a route change while the unit was made found no output to replace (queued: making a unit takes more stack than a game thread may have)
    pthread_mutex_unlock(&g_aos_lock);
    if (use_au) { static pthread_once_t wd = PTHREAD_ONCE_INIT; pthread_once(&wd, au_watchdog_start); }
    au_info(g, ch, STATE_STOPPED);
    return RES_OK;
}
HLE_FORCE("_ZN2nn5audio12OpenAudioOutEPNS0_8AudioOutEPNS_2os11SystemEventEPKcRKNS0_17AudioOutParameterE", "connect to the audout service; host AudioUnit / silent sink",
          Result, h_au_Open, void *g, void *ev, const char *name, const uint8_t *param) { return au_open_at(g, ev, name, param, dm_bigstack_caller(__builtin_return_address(0)), AU_GUEST_AUDIO_OUT); }
// The two default-device overloads (Engage, SDK 12): as OpenAudioOut with the default device name; the overload without an event binds no release event (the game polls GetReleasedAudioOutBuffer)
// SDK 22 dropped the release event from the parameter-carrying overload (Well Dweller calls this one; unbound it reached the SDK's audout session, which fails with 0xe15 and the game aborts)
HLE_FORCE("_ZN2nn5audio12OpenAudioOutEPNS0_8AudioOutEPKcRKNS0_17AudioOutParameterE", "connect to the audout service, no release event (SDK 22 overload)",
          Result, h_au_Open4, void *g, const char *name, const uint8_t *param) { return au_open_at(g, NULL, name, param, dm_bigstack_caller(__builtin_return_address(0)), AU_GUEST_AUDIO_OUT); }
HLE_FORCE("_ZN2nn5audio19OpenDefaultAudioOutEPNS0_8AudioOutEPNS_2os11SystemEventERKNS0_17AudioOutParameterE", "connect to the audout service (default device); same as OpenAudioOut",
          Result, h_au_OpenDef, void *g, void *ev, const uint8_t *param) { return au_open_at(g, ev, NULL, param, dm_bigstack_caller(__builtin_return_address(0)), AU_GUEST_AUDIO_OUT); }
HLE_FORCE("_ZN2nn5audio19OpenDefaultAudioOutEPNS0_8AudioOutERKNS0_17AudioOutParameterE", "connect to the audout service (default device, no event); same as OpenAudioOut",
          Result, h_au_OpenDef0, void *g, const uint8_t *param) { return au_open_at(g, NULL, NULL, param, dm_bigstack_caller(__builtin_return_address(0)), AU_GUEST_AUDIO_OUT); }
static Result au_start_at(void *g, void *lr) {
    aout *a = ao(g);
    pthread_mutex_lock(&g_aos_lock);
    int was = atomic_exchange_explicit(&a->state, STATE_STARTED, memory_order_acq_rel);
    au_note(a, was == STATE_STARTED ? "Start (already playing)"
            : g_paused ? "Start (paused: playback waits for resume)"
            : g_suspended ? "Start (app in the background: the silent sink takes over for now)" : "Start", lr);
    if (was != STATE_STARTED && !g_paused) {
        null_start(a); au_request_start(a);
    }
    pthread_mutex_unlock(&g_aos_lock);
    return RES_OK;
}
// Start, Stop and Close run on the game's thread and call into Core Audio, which needs far more stack than a game thread may have left; they run on the big host stack (hle_bigstack.c).
// The first AudioOutputUnitStart of the process sets up the Core Audio session (HALC_ProxyIOContext::StartIOProc -> +[AVAudioSession sharedInstance], which connects to the session service over XPC).
// On the guest stack that ran off the stack's bottom with SIGBUS, sp in the guest stack block, in a frame that varies between runs (CFString formatting under NSXPCInterface, the Swift runtime's type
// demangler under CAReporter); Arcade Archives RAINBOW ISLANDS 1.0.2, SDK 19.3.11, M1, macOS 27.2, PR #721. Stop (AudioOutputUnitStop) and Close (disposing the AudioUnit) talk to the same service.
// AudioOutputUnitStart itself now runs on a host worker (au_start_device, issue #1030).
// dm_bigstack_caller gives the game's call site back for the log line
HLE_FORCE("_ZN2nn5audio13StartAudioOutEPNS0_8AudioOutE", "start playback", Result, h_au_Start, void *g) { return au_start_at(g, dm_bigstack_caller(__builtin_return_address(0))); }
// After the backend stops, return even its partly played buffer. FMOD can wait for these releases before joining its output thread (Pokemon Brilliant Diamond 1.0.0, PR #190).
// The stopped backend excludes the consumer; m excludes append/reclaim. For Stop, buffers appended while already stopped belong to the next Start.
static bool au_release_pending(aout *a) {
    pthread_mutex_lock(&a->m);
    uint32_t qh = atomic_load_explicit(&a->q_head, memory_order_relaxed), qt = atomic_load_explicit(&a->q_tail, memory_order_acquire);
    uint32_t rr = atomic_load_explicit(&a->rel_head, memory_order_acquire), rw = atomic_load_explicit(&a->rel_tail, memory_order_relaxed);
    bool released = qh != qt;
    bool flushed = released || a->staged_pos != a->staged_size;
    while (qh != qt) {
        if (rw - rr >= RELMAX) die("AudioOut released queue overflow while stopping");
        a->rel[rw++ & (RELMAX - 1)] = a->q[qh++ & (QMAX - 1)];
    }
    atomic_store_explicit(&a->q_head, qh, memory_order_release); a->pos = 0;
    a->staged_pos = a->staged_size = 0;
    atomic_store_explicit(&a->q_played, qh, memory_order_release);
    atomic_store_explicit(&a->rel_tail, rw, memory_order_release);
    pthread_mutex_unlock(&a->m);
    if (released && a->event) notify_release(a);
    return flushed;
}
static void au_stop_at(void *g, void *lr) {   // lr NULL: the stop inside Close, not logged separately
    aout *a = ao(g);
    pthread_mutex_lock(&g_aos_lock);
    int was = atomic_exchange_explicit(&a->state, STATE_STOPPED, memory_order_acq_rel);
    if (lr) au_note(a, was == STATE_STARTED ? "Stop" : "Stop (already stopped)", lr);
    au_halt(a);
    if (a->backend == BK_NULL) null_stop(a);
    if (was == STATE_STARTED) au_release_pending(a);
    pthread_mutex_unlock(&g_aos_lock);
}
HLE_FORCE("_ZN2nn5audio12StopAudioOutEPNS0_8AudioOutE", "stop playback", void, h_au_Stop, void *g) { au_stop_at(g, dm_bigstack_caller(__builtin_return_address(0))); }
// audout flushes a started output. Quiesce its consumer before returning descriptors and dropping staged PCM, then resume with the same guest playback state.
HLE_FORCE("_ZN2nn5audio20FlushAudioOutBuffersEPNS0_8AudioOutE", "flush queued audio while playing", bool, h_au_Flush, void *g) {
    aout *a = ao(g);
    pthread_mutex_lock(&g_aos_lock);
    bool flushed = false;
    if (atomic_load_explicit(&a->state, memory_order_acquire) == STATE_STARTED && queued_pcm_blocks(a)) {
        au_halt(a);
        if (a->backend == BK_NULL) null_stop(a);
        flushed = au_release_pending(a);
        if (!g_paused) {
            null_start(a);
            au_request_start(a);
        }
    }
    pthread_mutex_unlock(&g_aos_lock);
    return flushed;
}
static void au_close(void *g, void *lr) {
    au_note(ao(g), "Close", lr);
    au_stop_at(g, NULL);
    aout *a = objmap_del(g);
    if (a->notify_sem) {
        atomic_store_explicit(&a->notify_run, 0, memory_order_release);
        dispatch_semaphore_signal(a->notify_sem);
        pthread_join(a->notify_th, NULL);
    }
    if (a->dump) { fclose(a->dump); a->dump = NULL; }
    audio_report report;
    pthread_mutex_lock(&g_aos_lock);
    for (int i = 0; i < AOMAX; i++) if (g_aos[i] == a) g_aos[i] = NULL;
    int have_report = stats_take(a, &report), ch = a->ch;
    // A start or stop the driver still holds keeps using the unit. Waiting for it here held the game's thread as long as the driver blocked: hand the output to that worker instead
    int in_flight = a->start_phase == AU_CANCELED || a->start_phase == AU_STOPPING;
    a->closed = in_flight; a->reset_pending = 0;
    pthread_mutex_unlock(&g_aos_lock);
    if (have_report) stats_log(&report);
    if (!in_flight) aout_free(a);
    au_info(g, ch, STATE_STOPPED);
}
HLE_FORCE("_ZN2nn5audio13CloseAudioOutEPNS0_8AudioOutE", "close the audio output", void, h_au_Close, void *g) { au_close(g, dm_bigstack_caller(__builtin_return_address(0))); }
HLE_FORCE("_ZN2nn5audio16GetAudioOutStateEPKNS0_8AudioOutE", "playback state", int, h_au_State, const void *g) { return atomic_load_explicit(&ao(g)->state, memory_order_acquire); }
// Pokémon Legends: Z-A (SDK 19): Wwise's sink wakeup thread (main+0x30faae8) asks after every release event and marks the sink starved at 0; the SDK's own version read the audout session the host never made
HLE_FORCE("_ZN2nn5audio22GetAudioOutBufferCountEPKNS0_8AudioOutE", "buffers appended and not yet played to the end (the one playing included)", unsigned, h_au_BufCount, const void *g) {
    return queued_pcm_blocks(ao(g));
}
// The SDK looks up a service session that does not exist for host-owned outputs. Use the host
// consumer's count, shared by CoreAudio and the silent sink, including staged PCM only as it plays.
HLE_FORCE("_ZN2nn5audio28GetAudioOutPlayedSampleCountEPKNS0_8AudioOutE", "played PCM sample frames", uint64_t, h_au_Played, const void *g) {
    aout *a = ao(g);
    return atomic_load_explicit(&a->played_bytes, memory_order_relaxed) / (sizeof(int16_t) * a->ch);
}
HLE_FORCE("_ZN2nn5audio15GetAudioOutNameEPKNS0_8AudioOutE", "device name; the host has only the default device", const char *, h_au_Name, const void *g) { (void)g; return "DeviceOut"; }
// STEINS;GATE RE:BOOT (SDK 20) sets its movie sound's output volume right after opening it; the SDK's versions call the audout session the host never made (a null read at sdk+0x1f2314)
HLE_FORCE("_ZN2nn5audio17SetAudioOutVolumeEPNS0_8AudioOutEf", "output volume; a gain on the samples the host plays", void, h_au_SetVol, void *g, float v) {
    if (!(v >= 0.f)) v = 0.f; uint32_t b; memcpy(&b, &v, 4); atomic_store_explicit(&ao(g)->vol, b, memory_order_relaxed);
}
HLE_FORCE("_ZN2nn5audio17GetAudioOutVolumeEPKNS0_8AudioOutE", "output volume", float, h_au_GetVol, const void *g) {
    uint32_t b = atomic_load_explicit(&ao(g)->vol, memory_order_relaxed); float v; memcpy(&v, &b, 4); return v;
}

// The buffer descriptor functions (both SetAudioOutBufferInfo overloads, GetAudioOutBufferDataPointer / BufferSize / DataSize) only fill and read the game's own struct and run in
// the sdk, as AudioIn's do: aout_buf (hle.h) is that struct, so the host reads what they wrote. Until 2026-11 the host took three of them over to keep a private layout, and the ones
// it left (GetAudioOutBufferBufferSize, the overload without a buffer size) read it wrong (docs/reference/audio.md)
// Diagnostic switch DM_AUDIO_DUMP=<file>: every PCM block an output accepts is written out (16-bit, 48 kHz), each output to its own
// file: <file> for output #0, <file>.<N> for output #N. Used to judge "did a given sound play or not": cross-correlate the original game's audio against it (this is how the tier-one drop
// sound was verified). One file for every output interleaved them: Divinity: Original Sin 2's Wwise mix (#0, 6 channels, 1024-frame blocks) took in the audio renderer's near-silent
// stereo 240-frame blocks (#1), which read as 6 channels came out as 240-480 zero frames after each block and a third more time than was played. A block the full queue refuses is not written. Runs on the appending thread under a->m,
// before q_tail publishes the block. When unset, two cached flag checks per block.
static void audio_dump(aout *a, const aout_buf *b) {
    if (!a->dump_tried) {
        a->dump_tried = 1; const char *e = getenv("DM_AUDIO_DUMP"); char p[1024];
        if (e && *e) {
            int n = a->id ? snprintf(p, sizeof p, "%s.%d", e, a->id) : snprintf(p, sizeof p, "%s", e);
            if (n < 0 || (size_t)n >= sizeof p) LOG("[RED] DM_AUDIO_DUMP path too long for audio #%d", a->id);
            else if (!(a->dump = fopen(p, "wb"))) LOG("[RED] DM_AUDIO_DUMP cannot open %s", p);
            else LOG("audio #%d DM_AUDIO_DUMP: its blocks (%d channels, 16-bit, %d Hz) go to %s", a->id, a->ch, a->rate ? a->rate : RATE, p);
        }
    }
    if (!a->dump || !b || !b->ptr || !b->size) return;
    fwrite((uint8_t *)b->ptr, 1, (size_t)b->size, a->dump);
}
HLE_FORCE("_ZN2nn5audio20AppendAudioOutBufferEPNS0_8AudioOutEPNS0_14AudioOutBufferE", "append a buffer to play", unsigned, h_au_Append, void *g, aout_buf *b) {
    aout *a = ao(g);
    pthread_mutex_lock(&a->m);
    uint32_t qt = atomic_load_explicit(&a->q_tail, memory_order_relaxed);
    uint32_t rr = atomic_load_explicit(&a->rel_head, memory_order_acquire);
    int ok = qt - rr < QMAX;
    if (ok) { audio_dump(a, b); a->q[qt & (QMAX - 1)] = b; atomic_store_explicit(&a->q_tail, qt + 1, memory_order_release); }
    pthread_mutex_unlock(&a->m);
    return ok;      // bool: false when QMAX descriptors are already in flight (pending + unreleased)
}
// The SDK queries its audout session. For a host output the append ring still holds every
// descriptor until the game reclaims it, including released descriptors awaiting that call.
HLE_FORCE("_ZN2nn5audio22ContainsAudioOutBufferEPKNS0_8AudioOutEPKNS0_14AudioOutBufferE", "whether the output still owns this descriptor", bool, h_au_Contains, const void *g, const aout_buf *b) {
    aout *a = ao(g);
    pthread_mutex_lock(&a->m);
    uint32_t i = atomic_load_explicit(&a->rel_head, memory_order_relaxed);
    uint32_t end = atomic_load_explicit(&a->q_tail, memory_order_relaxed);
    while (i != end && a->q[i & (QMAX - 1)] != b) i++;
    pthread_mutex_unlock(&a->m);
    return i != end;
}
static aout_buf *au_pop_released(aout *a, int *more) {
    aout_buf *b = NULL;
    int rem = 0;
    pthread_mutex_lock(&a->m);
    uint32_t rr = atomic_load_explicit(&a->rel_head, memory_order_relaxed);
    uint32_t rw = atomic_load_explicit(&a->rel_tail, memory_order_acquire);
    if (rr != rw) {
        b = a->rel[rr & (RELMAX - 1)];
        atomic_store_explicit(&a->rel_head, rr + 1, memory_order_release);
        rem = (rr + 1) != rw;
    }
    pthread_mutex_unlock(&a->m);
    if (more) *more = rem;
    return b;
}
HLE_FORCE("_ZN2nn5audio25GetReleasedAudioOutBufferEPNS0_8AudioOutE", "get a played buffer; NULL if none", aout_buf *, h_au_Released, void *g) {
    aout *a = ao(g);
    int more = 0;
    aout_buf *b = au_pop_released(a, &more);
    // Re-signal synchronously when released buffers remain so auto-clear loops reclaiming one buffer per WaitSystemEvent
    // (e.g. UE4 Switch AudioOut) recover after a stall, and immediate TryWaitSystemEvent sees the signal before return.
    if (more && a->event) hle_signal_bound_system_event(a->event);
    return b;
}

// ---------- SDK 21's OutputStream (Xenoblade Chronicles 2's Switch 2 Edition, SDK 21.4.4) ----------
// nn::audio::OpenOutputStream on a virtual output device (GetDefaultVirtualOutputDevice) takes a StreamFormat {sample format, channels, sample rate} and a capacity in frames; the game
// writes one period at a time with WriteOutputStream once GetOutputStreamFreeFrameCount covers it, and its audio thread waits on the stream's event with a short timeout between writes
// (main+0xad0860, main+0xad14c0, main+0xad15c0). Its frames are 32-bit float, interleaved (L, R, L, R), though main+0xad1684 zeroes an unfilled tail as if each channel had its own run of a
// period: read as planar, every 10 ms block's first half played as left and its second half as right, each at half speed, so all sound came out an octave low with a jump at each block.
// Host: each write becomes one 16-bit interleaved block on an AudioOut of the stream's own (the AudioOut machinery above: real output or silent sink, its release event the stream's),
// so the free count is the capacity less the frames still queued and the event fires as blocks play. States as the game reads them: 0 not open, 1 open (stopped), 2 started
// (main+0xad1310: a started stream is stopped, then purged and closed). Without these the SDK connected to auddmg:u itself and aborted with 0xa99 (sdk+0x221520)
enum { OS_NONE = 0, OS_STOPPED = 1, OS_STARTED = 2, OS_FLOAT = 5, OS_PCM16 = 2 };
typedef struct { int32_t format, channels, rate; } os_format;   // nn::audio::StreamFormat, 12 bytes
typedef struct { uint8_t key[64]; pthread_mutex_t m; os_format fmt; int cap, queued, nblk, state; } ostream;   // key: the AudioOut's object (au_info writes its first 16 bytes)
typedef struct { aout_buf b; int frames; int16_t pcm[]; } oblock;
static ostream *os_of(const void *g) { ostream *o = objmap_get(g); if (!o) die("OutputStream %p was not opened by the host", g); return o; }
static void os_reclaim(ostream *o) {   // under o->m: the blocks the output played
    aout *a = ao(o->key);
    aout_buf *b; while ((b = au_pop_released(a, NULL))) { oblock *k = (oblock *)b; o->queued -= k->frames; o->nblk--; free(k); }
}
enum { VDEV_NAME = 0x100 };   // nn::audio::AudioDeviceName
static const char VDEV_OUT[] = "AudioVirtualOutput";   // the host's one virtual output device, a name of the host's
HLE_FORCE("_ZN2nn5audio29GetDefaultVirtualOutputDeviceEPNS0_15AudioDeviceNameE", "connect to auddmg:u; the host has one output: its name", void, h_os_DefaultDev, char *name) {
    memset(name, 0, VDEV_NAME); strlcpy(name, VDEV_OUT, VDEV_NAME);
}
HLE_FORCE("_ZN2nn5audio24ListVirtualOutputDevicesEPNS0_15AudioDeviceNameEi", "enumerate the host's virtual output device", int, h_os_List, char *names, int n) {
    if (!names || n <= 0) return 0;
    h_os_DefaultDev(names);
    for (int i = 1; i < n && i < 8; i++) names[i * VDEV_NAME] = '\0';
    return 1;
}
HLE_FORCE("_ZN2nn5audio42IsVirtualOutputDeviceStreamFormatSupportedERKNS0_15AudioDeviceNameERKNS0_12StreamFormatE",
          "query the formats of the host's virtual output device", Result, h_os_FmtSupported, const char *name, const int32_t *fmt) {
    if (!name || !fmt || strncmp(name, VDEV_OUT, VDEV_NAME)) return RES_FAIL;
    int f = fmt[0], ch = fmt[1], rate = fmt[2];
    return (f == OS_FLOAT || f == OS_PCM16) && (ch == 1 || ch == 2 || ch == 6) && os_rate_ok(rate) ? RES_OK : RES_FAIL;
}
// nn::audio::VirtualDeviceProperties, 0x110 bytes, as audio::detail::GetVirtualOutputDeviceProperties fills it from the device manager's 0x228-byte profile (Nintendo Switch Sports
// Resort's sdk+0x224cd4; the input and injection twins at sdk+0x1f6314 and sdk+0x1f4db4 do the same): the name asked about, the profile's +0x218 at +0x100 and its +0x108 at +0x108.
// The profile's +0x218 is the shortest stream as a duration in ns: OutputStreamImpl::Open refuses a capacity under ceil(it x rate / 1e9) frames with 0x899 (sdk+0x225a94..0x225ad0,
// InputStreamImpl::Open the same at sdk+0x1f6928). Nothing in the sdk reads the +0x108 word; its meaning is open, 0 here. Both of the game's callers (main+0x5eda90, main+0x7a0414)
// and Donkey Kong Bananza's (main+0x57cadc, main+0x187cee4) only test the Result before opening a stream. Unhooked, the SDK connected to auddmg:u and aborted with 0xa99 (sdk+0x224d1c)
#define OS_MIN_NS 10000000LL   // the host's AudioOut takes any block size and os_open sets no minimum: one 10 ms period, what Xenoblade Chronicles 2 and Star Fox write per block
typedef struct { char name[VDEV_NAME]; int64_t min_ns; uint32_t word_108, pad; } vdev_props;
HLE_FORCE("_ZN2nn5audio32GetVirtualOutputDevicePropertiesEPNS0_23VirtualDevicePropertiesERKNS0_15AudioDeviceNameE", "connect to auddmg:u; the host's one output device",
          Result, h_os_Props, vdev_props *p, const char *name) {
    if (strncmp(name, VDEV_OUT, VDEV_NAME)) { LOG("[RED] virtual output device %.64s: the host has only %s, no properties", name, VDEV_OUT); return RES_FAIL; }
    memset(p, 0, sizeof *p); memcpy(p->name, name, sizeof p->name);
    p->min_ns = OS_MIN_NS;
    return RES_OK;
}
static Result os_open(void *g, void *ev, const int32_t *fmt, int frames, void *lr) {
    int f = fmt[0], ch = fmt[1], rate = fmt[2];
    int rate_eff = rate ? rate : RATE;
    if (f != OS_FLOAT && f != OS_PCM16) { LOG("[RED] OutputStream sample format %d: not supported, the open fails", f); return RES_FAIL; }
    if (!os_rate_ok(rate_eff)) { LOG("[RED] OutputStream sample rate %d: not supported, the open fails", rate); return RES_FAIL; }
    if (ch <= 0 || frames <= 0) return RES_FAIL;
    ostream *o = calloc(1, sizeof *o); if (!o) die("OutputStream calloc");
    pthread_mutex_init(&o->m, NULL); o->fmt = (os_format){f, ch, rate_eff}; o->cap = frames; o->state = OS_STOPPED;
    uint8_t param[8] = {0}; *(int32_t *)param = rate_eff; *(uint16_t *)(param + 4) = (uint16_t)ch;
    Result r = au_open_at(o->key, ev, "OutputStream", param, lr, AU_OUTPUT_STREAM);
    if (r) { pthread_mutex_destroy(&o->m); free(o); return r; }
    objmap_put(g, o);
    return RES_OK;
}
HLE_FORCE("_ZN2nn5audio21GetOutputStreamFormatEPKNS0_16OutputStreamTypeE", "format reference of the open output stream", const os_format *, h_os_Format, const void *g) {
    return &os_of(g)->fmt;
}
HLE_FORCE("_ZN2nn5audio16OpenOutputStreamEPNS0_16OutputStreamTypeEPNS_2os11SystemEventEPvmRKNS0_15AudioDeviceNameERKNS0_12StreamFormatEiiNS_4util10BitFlagSetILi32ENS0_16OutputStreamFlagEEE",
          "connect to auddmg:u; an AudioOut of the host's", Result, h_os_Open, void *g, void *ev, void *buf, size_t size, const char *dev, const int32_t *fmt, int frames, int threshold, uint32_t flags) {
    (void)buf; (void)size; (void)dev; (void)threshold; (void)flags;
    return os_open(g, ev, fmt, frames, dm_bigstack_caller(__builtin_return_address(0)));
}
// The overload without flags (Nintendo Switch Sports Resort, main+0x5edb34): the SDK's (sdk+0x224740) is the one above with no flags (sdk+0x225d10)
HLE_FORCE("_ZN2nn5audio16OpenOutputStreamEPNS0_16OutputStreamTypeEPNS_2os11SystemEventEPvmRKNS0_15AudioDeviceNameERKNS0_12StreamFormatEii",
          "connect to auddmg:u (no flags); an AudioOut of the host's", Result, h_os_OpenNoFlags, void *g, void *ev, void *buf, size_t size, const char *dev, const int32_t *fmt, int frames, int threshold) {
    (void)buf; (void)size; (void)dev; (void)threshold;
    return os_open(g, ev, fmt, frames, dm_bigstack_caller(__builtin_return_address(0)));
}
HLE_FORCE("_ZN2nn5audio16OpenOutputStreamEPNS0_16OutputStreamTypeEPvmRKNS0_15AudioDeviceNameERKNS0_12StreamFormatEiNS_4util10BitFlagSetILi32ENS0_16OutputStreamFlagEEE",
          "connect to auddmg:u (no event: the game polls); an AudioOut of the host's", Result, h_os_OpenNoEv, void *g, void *buf, size_t size, const char *dev, const int32_t *fmt, int frames, uint32_t flags) {
    (void)buf; (void)size; (void)dev; (void)flags;
    return os_open(g, NULL, fmt, frames, dm_bigstack_caller(__builtin_return_address(0)));
}
HLE_FORCE("_ZN2nn5audio16OpenOutputStreamEPNS0_16OutputStreamTypeEPvmRKNS0_15AudioDeviceNameERKNS0_12StreamFormatEi",
          "open a polling output stream without flags", Result, h_os_OpenPoll, void *g, void *buf, size_t size, const char *dev, const int32_t *fmt, int frames) {
    (void)buf; (void)size; (void)dev;
    return os_open(g, NULL, fmt, frames, dm_bigstack_caller(__builtin_return_address(0)));
}
// A started stream with free room fires its event immediately rather than waiting for a played block to release
// (eFootball Kick-Off! starts three empty 6-channel streams and waits on their events before its first write).
static void os_signal_if_room(ostream *o) {
    aout *a = ao(o->key);
    if (!a->event) return;
    pthread_mutex_lock(&o->m);
    os_reclaim(o);
    int room = o->nblk < QMAX - 1 && o->queued < o->cap;
    pthread_mutex_unlock(&o->m);
    if (room) hle_signal_bound_system_event(a->event);
}
static Result os_start_one(void *g, void *lr) {
    ostream *o = os_of(g);
    int was = o->state;
    o->state = OS_STARTED;
    Result r = au_start_at(o->key, lr);
    if (!r && was != OS_STARTED) os_signal_if_room(o);
    return r;
}
HLE_FORCE("_ZN2nn5audio17StartOutputStreamEPNS0_16OutputStreamTypeE", "start the stream's output", Result, h_os_Start, void *g) {
    return os_start_one(g, dm_bigstack_caller(__builtin_return_address(0)));
}
// Star Fox (Wwise 2024.1, main+0xbce9294) starts its main and passthrough streams together
HLE_FORCE("_ZN2nn5audio18StartOutputStreamsEPKPNS0_16OutputStreamTypeEi", "start several streams' outputs", Result, h_os_StartN, void *const *gs, int n) {
    void *lr = dm_bigstack_caller(__builtin_return_address(0));
    for (int i = 0; i < n; i++) {
        Result r = os_start_one(gs[i], lr);
        if (r) return r;
    }
    return RES_OK;
}
HLE_FORCE("_ZN2nn5audio16StopOutputStreamEPNS0_16OutputStreamTypeE", "stop the stream's output", void, h_os_Stop, void *g) {
    ostream *o = os_of(g); au_stop_at(o->key, dm_bigstack_caller(__builtin_return_address(0))); o->state = OS_STOPPED;
}
HLE_FORCE("_ZN2nn5audio17PurgeOutputStreamEPNS0_16OutputStreamTypeE", "drop the frames not yet played", void, h_os_Purge, void *g) {
    ostream *o = os_of(g);
    pthread_mutex_lock(&o->m); os_reclaim(o); pthread_mutex_unlock(&o->m);   // the released queue holds every block from here on, room for the pending ones too
    pthread_mutex_lock(&g_aos_lock); au_release_pending(ao(o->key)); pthread_mutex_unlock(&g_aos_lock);
    pthread_mutex_lock(&o->m); os_reclaim(o); pthread_mutex_unlock(&o->m);
}
HLE_FORCE("_ZN2nn5audio17CloseOutputStreamEPNS0_16OutputStreamTypeE", "close the stream's output", void, h_os_Close, void *g) {
    ostream *o = objmap_get(g); if (!o) return;
    au_stop_at(o->key, NULL);   // every block the output still held comes back as released
    pthread_mutex_lock(&o->m); os_reclaim(o); pthread_mutex_unlock(&o->m);
    au_close(o->key, dm_bigstack_caller(__builtin_return_address(0)));
    objmap_del(g); pthread_mutex_destroy(&o->m); free(o);
}
HLE_FORCE("_ZN2nn5audio20GetOutputStreamStateEPKNS0_16OutputStreamTypeE", "stream state: 0 not open, 1 stopped, 2 started", int, h_os_State, const void *g) {
    ostream *o = objmap_get(g); return o ? o->state : OS_NONE;
}
HLE_FORCE("_ZN2nn5audio29GetOutputStreamFreeFrameCountEPKNS0_16OutputStreamTypeE", "frames the stream can take: the capacity less the frames queued", int, h_os_Free, const void *g) {
    ostream *o = os_of(g);
    pthread_mutex_lock(&o->m); os_reclaim(o);
    int n = o->nblk >= QMAX - 1 ? 0 : o->cap - o->queued;
    pthread_mutex_unlock(&o->m);
    return n < 0 ? 0 : n;
}
HLE_FORCE("_ZN2nn5audio17WriteOutputStreamEPNS0_16OutputStreamTypeEPKvi", "frames to play: one 16-bit interleaved block on the stream's AudioOut", int, h_os_Write, void *g, const void *data, int frames) {
    ostream *o = os_of(g);
    if (frames <= 0 || !data) return 0;
    pthread_mutex_lock(&o->m); os_reclaim(o);
    if (o->nblk >= QMAX - 1 || frames > o->cap - o->queued) { pthread_mutex_unlock(&o->m); return 0; }   // the game writes only what the free count allows (main+0xad14f0)
    size_t n = (size_t)frames * o->fmt.channels;
    oblock *k = malloc(sizeof *k + n * 2); if (!k) die("OutputStream block malloc");
    if (o->fmt.format == OS_FLOAT) {
        const float *in = data;
        for (size_t i = 0; i < n; i++) {
            float v = in[i] * 32767.0f;
            k->pcm[i] = (int16_t)(v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : v);
        }
    } else memcpy(k->pcm, data, n * 2);
    k->b.ptr = k->pcm; k->b.cap = k->b.size = n * 2; k->frames = frames;
    if (!h_au_Append(o->key, &k->b)) { pthread_mutex_unlock(&o->m); free(k); return 0; }
    o->queued += frames; o->nblk++;
    pthread_mutex_unlock(&o->m);
    return frames;
}
HLE_FORCE("_ZN2nn5audio19SetOutputStreamGainEPNS0_16OutputStreamTypeEfNS_8TimeSpanE", "stream gain: the AudioOut's volume (no fade)", void, h_os_Gain, void *g, float gain, int64_t fade) {
    (void)fade; h_au_SetVol(os_of(g)->key, gain);
}
HLE_FORCE("_ZN2nn5audio31GetOutputStreamFilledFrameCountEPKNS0_16OutputStreamTypeE", "frames written and not yet played", int, h_os_Filled, const void *g) {
    ostream *o = os_of(g);
    pthread_mutex_lock(&o->m); os_reclaim(o); int n = o->queued; pthread_mutex_unlock(&o->m);
    return n;
}
// The statistics, returned by value through x8, 24 bytes: Star Fox keeps them at sp with its stack canary right behind them at sp+0x18 (main+0xbce9b90), so a larger result ends in
// __stack_chk_fail on its audio thread. The game reads only +0x10 and treats a count above 0 as a glitch (Star Fox main+0xbce9ba0): the host reports none
typedef struct { int64_t a, b, c; } os_stats;
HLE_FORCE("_ZN2nn5audio25GetOutputStreamStatisticsEPNS0_16OutputStreamTypeEb", "stream statistics: none kept", os_stats, h_os_Stats, void *g, bool reset) {
    (void)g; (void)reset; os_stats s = {0}; return s;
}
// Front-end lifecycle / audio session interruption: suspend real audio output, with the silent sink taking over real-time consumption meanwhile (pacing unbroken); switch back to the AudioUnit on resume.
// The front end calls with 1 on going to background / interruption began, and with 0 on returning to foreground / interruption ended (shouldResume).
void dm_audio_suspend(int on) {
    pthread_mutex_lock(&g_aos_lock);
    if (g_suspended != on) {
        g_suspended = on;
        if (!on) route_sync(dm_audio_output_channels(), 0);   // the route may have changed while suspended; first, so the outputs restart at the route's count (a replaced unit is started there; the loop below then finds it starting)
        for (int i = 0; i < AOMAX; i++) {
            aout *a = g_aos[i];
            if (!a || !a->au || g_paused) continue;
            // While suspended the silent sink consumes in real time instead: otherwise buffers are no longer released, the FMOD output thread waits forever and the game's audio pacing stalls (same for an incoming call interruption)
            if (on) {
                au_halt(a);
                if (a->backend == BK_NONE && atomic_load(&a->state) == STATE_STARTED) null_start(a);
            } else if (a->backend == BK_NULL) au_request_start(a);
        }
        LOG("audio %s", on ? "suspended (background / interruption)" : "resumed (foreground / interruption ended)");
    }
    pthread_mutex_unlock(&g_aos_lock);
}
// Preserve the playback state and queues while stopping both Core Audio and the silent sink.
// A HAL stop already in flight will restart the device after unpausing once the silent sink is running again.
void dm_audio_pause(int on) {
    pthread_mutex_lock(&g_aos_lock);
    if (g_paused != on) {
        g_paused = on;
        if (!on) route_sync(dm_audio_output_channels(), 0);
        for (int i = 0; i < AOMAX; i++) {
            aout *a = g_aos[i];
            if (!a) continue;
            if (on) {
                if (atomic_load(&a->state) == STATE_STARTED) {
                    au_halt(a);
                    if (a->backend == BK_NULL) null_stop(a);
                }
            } else if (atomic_load(&a->state) == STATE_STARTED) {
                if (a->backend == BK_NONE) null_start(a);
                if (a->backend == BK_NULL) au_request_start(a);
            }
        }
    }
    pthread_mutex_unlock(&g_aos_lock);
}
// A new unit for the output, under g_aos_lock: the silent sink plays in the meantime and the new unit starts if the output was playing. A start the driver still holds keeps
// the old unit until it returns (au_start_device replaces it then). The callback reads dev_ch, which au_create sets only once the old unit is stopped and disposed
static void au_reopen(aout *a, int route) {
    au_halt(a);
    if (!g_paused && a->backend == BK_NONE && atomic_load(&a->state) == STATE_STARTED) null_start(a);
    if (a->start_phase == AU_CANCELED || a->start_phase == AU_STOPPING) a->reset_pending = 1;
    else { au_replace(a, route); if (a->backend == BK_NULL) au_request_start(a); }
}
// An output whose new unit could not be made (unit_lost): try again, and start it if it plays on the silent sink. Under g_aos_lock
static void au_remake(aout *a, int route, const char *why) {
    if (au_create(a, route)) return;
    a->unit_lost = 0;
    LOG("audio #%d: the output has an AudioUnit again after %s (%d channels)", a->id, why, a->dev_ch);
    if (a->backend == BK_NULL) au_request_start(a);
}
// The media services were reset (iOS): every AudioUnit is invalid. Create each output's unit again and restart the ones that were playing; the front end has set the audio session up again first
void dm_audio_reset(void) {
    pthread_mutex_lock(&g_aos_lock);
    int route = dm_audio_output_channels();
    for (int i = 0; i < AOMAX; i++) {
        aout *a = g_aos[i];
        if (a && a->au) au_reopen(a, route);
        else if (a && a->unit_lost && !a->reset_pending) au_remake(a, route, "the media services reset");
    }
    LOG("audio outputs set up again after the media services reset");
    pthread_mutex_unlock(&g_aos_lock);
}
// Route change: a six-channel output whose unit takes a different count from what the route takes now gets a new unit at that count. Without this a unit keeps the count of the route
// it was opened on: moved from HDMI 5.1 to the speakers or headphones, Core Audio's own 6 → 2 mapping keeps only the front pair (the center and the back channels go silent);
// moved the other way, the host's stereo downmix plays on the front pair of the 5.1 system. An output whose new unit could not be made gets another try. Under g_aos_lock, with
// the route read under it too, so of two checks the later read is the one applied; not while suspended (iOS may refuse a unit in the background or during an interruption, and
// the resume syncs instead). Outputs the guest opened with another count keep it: a game that wants six on the new route reopens its output after
// GetActiveAudioDeviceChannelCountForOutput says so
static void route_sync(int route, int moved) {
    if (g_suspended || g_paused) return;
    uint64_t settle_until = moved ? now_ns() + WD_ROUTE_SETTLE_MS * 1000000ull : 0;
    for (int i = 0; i < AOMAX; i++) {
        aout *a = g_aos[i]; if (!a || a->reset_pending) continue;
        if (!a->au) { if (a->unit_lost) au_remake(a, route, "the route change"); continue; }
        int want = unit_channels(a, route); uint32_t pick = atomic_load(&g_pick);
        if (a->pin ? a->pin != atomic_load(&g_route_now) : pick != 0) {   // (a unit fixed on the device that is the Mac's output by now stays: no gap)
            LOG("audio #%d: the AudioUnit is replaced: it %s", a->id, pick ? "plays on the chosen device now" : "follows the Mac's output again");
            au_reopen(a, route); continue;
        }
        if (want == a->dev_ch) {
            if (moved && atomic_load(&a->state) == STATE_STARTED) a->route_until = settle_until;
            continue;
        }
        LOG("audio #%d: the output route takes %d channels now: the AudioUnit is replaced (%d → %d channels%s)", a->id, route, a->dev_ch, want, want == 2 && a->ch == 6 ? ", stereo fold by the host" : "");
        au_reopen(a, route);
    }
}
static void audio_route_check(int from_front) {
    pthread_mutex_lock(&g_aos_lock);
    int moved = from_front;
    int route = audio_output_channels(&moved);   // read the route and consume a move together
    route_sync(route, moved);
    pthread_mutex_unlock(&g_aos_lock);
}
void dm_audio_route_changed(void) { audio_route_check(1); }
