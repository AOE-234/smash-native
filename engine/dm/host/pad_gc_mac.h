// Mac: the controllers macOS reads itself (GameController: Xbox, PlayStation, Switch Pro and most others), read away from the main thread. front_mac.m includes this and has the players, prompts and lights.
//
// Why: the main thread draws the menus and prompts, starts the haptics and talks to AppKit. While it was busy a controller's reports waited for it, and GameController, which kept only the newest one,
// dropped the ones between: a stick's way across the character select jumped, and a tap that began and ended meanwhile was lost. Here every report is kept in order (inputStateQueueDepth) and handed to the
// game at once on a queue of its own (dm.pad, user-interactive). A macOS or a controller without that interface is read on the main thread as before (d->in nil), through the same code.
//
// What is whose:
//  - the queue (dm.pad): takes the reports, makes the Switch's buttons and sticks of them, and gives them to the game (gcpad_publish) while the gate is open and the pad has a player.
//  - the main thread: which pads there are, whose player each is, whether the game gets input at all (gcpad_gate), and everything a press means besides the game (gcpad_report: joining, Home, the
//    prompts, rumble, the pointer). It hears of the buttons through a mailbox; a tap that came and went before it looked is still in there.
// The guard: a report is given to the game only under g_gcpad_lock, only while the gate is open, and only if nothing has changed since the queue last looked at the pad as it is (d->seen against d->gen). Closing the
// gate, taking the player away and removing the pad all count d->gen up under the same lock, before the main thread lets the buttons go. So no report that was on its way can press a button again
// afterwards. When the gate opens again what still waits from before is thrown away and the pad is read as it is now.
// DM_GC_QUEUE=0 reads them on the main thread, for comparison.
#pragma once
#import <Foundation/Foundation.h>
#import <GameController/GameController.h>
#include <math.h>
#include <os/lock.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include "dm_input.h"
#include "haptics_apple.h"
#include "latency.h"
#include "pad_apple.h"
#include "stick_deadzone.h"

#define GCPAD_HOME (1ull << 60)   // the Home button, beside the pad's DM_BTN_* (the same bit as front_mac.m's PAD_LAST_HOME)
#define GCPAD_DEPTH 20            // reports kept while the queue is busy: Apple's number for missing none
enum { GCPAD_MOVED = 1, GCPAD_EVENT = 2 };   // gcpad_report: a stick has just been pushed out of its rest; macOS's profile of the pad delivers input
@interface GcPad : NSObject {
@public
    GCController *c; GCControllerLiveInput *in;   // in: nil when it is read on the main thread
    int labelled, pro;                      // its face buttons go by their labels; a Switch Pro Controller: the main thread hears of its every report (dm_pro_sticks)
    // under g_gcpad_lock
    int player; _Atomic uint32_t gen;       // 0-based, -1 none; gen is also looked at without the lock, to stop early
    int over; int32_t over_st[4];           // sticks that come from its HID reports instead (bit 0 left, bit 1 right), while GameController says 0 for them
    // whoever reads it: the queue, or the main thread without one
    uint32_t seen; uint64_t raw, told; int32_t st[4]; int out, event;
    // to the main thread
    _Atomic uint64_t now, pressed; _Atomic int what, posted, nz;   // nz: GameController's sticks that are not 0
    // the main thread's own
    uint64_t view; int gone;                // view: the buttons as the prompts see them
}
@end
@implementation GcPad
@end
static NSMutableArray<GcPad *> *g_gcpads;   // main thread
static os_unfair_lock g_gcpad_lock = OS_UNFAIR_LOCK_INIT;
static int g_gcpad_open;                    // under the lock: the game gets the controllers' input
static dispatch_queue_t g_gcpad_queue;
// front_mac.m's side
static void gcpad_publish(const void *who, int player, uint64_t raw, const int32_t st[4]);   // to the game (who: the GCController); on the pad's thread (its joining press: the main one), under the lock: no waiting and nothing of AppKit's in it
static void gcpad_report(GcPad *d, uint64_t state, int what);               // main thread: the pad's buttons (and GCPAD_HOME) as they are now, or as they were for a moment

static GcPad *gcpad_of(GCController *c) { for (GcPad *d in g_gcpads) if (d->c == c) return d; return nil; }

// ---- To the main thread ----
static void gcpad_main(GcPad *d) {
    atomic_store(&d->posted, 0);
    if (d->gone) return;
    const int what = atomic_exchange(&d->what, 0); const uint64_t tapped = atomic_exchange(&d->pressed, 0), now = atomic_load(&d->now);
    if (tapped & ~now) { d->view = now | tapped; gcpad_report(d, d->view, what); if (d->gone) return; }   // down and up again since the last look
    d->view = now; gcpad_report(d, now, what);
}
// What is in the mailboxes, before somebody goes by the buttons. A press is in there before the game has it (gcpad_take), and is looked for by itself, not by posted, which comes last: so whoever reads the
// game's side first and calls this then has heard of every press in what was read (front_mac.m ui_turn)
static void gcpad_flush(void) { for (GcPad *d in [g_gcpads copy]) if (atomic_load(&d->posted) || atomic_load(&d->pressed) || atomic_load(&d->now) != d->view) gcpad_main(d); }

// ---- Reading: on the queue, or on the main thread for a pad without one ----
static void gcpad_give(GcPad *d, int *player) {   // the pad's state as last read, to the game. player: who got it, -1 nobody
    int32_t st[4]; memcpy(st, d->st, sizeof st); const int nz = atomic_load_explicit(&d->nz, memory_order_relaxed);
    os_unfair_lock_lock(&g_gcpad_lock);
    *player = g_gcpad_open && d->seen == atomic_load_explicit(&d->gen, memory_order_relaxed) ? d->player : -1;
    for (int s = 0; s < 2; s++) if (d->over >> s & ~(nz >> s) & 1) { st[2 * s] = d->over_st[2 * s]; st[2 * s + 1] = d->over_st[2 * s + 1]; }
    if (*player >= 0) gcpad_publish((__bridge const void *)d->c, *player, d->raw & ~GCPAD_HOME, st);
    os_unfair_lock_unlock(&g_gcpad_lock);
}
// One state of the pad. again: read as it is, not a report that has just come
static void gcpad_take(GcPad *d, uint64_t raw, const float axes[4], int again) {
    const uint64_t fresh = raw & ~d->raw; d->raw = raw;
    stick_deadzone_stick_f(axes[0], axes[1], stick_deadzone_for(0, STICK_DEADZONE_GC_DEFAULT), &d->st[0], &d->st[1]);
    stick_deadzone_stick_f(axes[2], axes[3], stick_deadzone_for(1, STICK_DEADZONE_GC_DEFAULT), &d->st[2], &d->st[3]);
    atomic_store(&d->nz, (axes[0] != 0.f || axes[1] != 0.f ? 1 : 0) | (axes[2] != 0.f || axes[3] != 0.f ? 2 : 0));
    const int32_t rest = DM_STICK_MAX * 15 / 100; const int out = abs(d->st[0]) > rest || abs(d->st[1]) > rest || abs(d->st[2]) > rest || abs(d->st[3]) > rest;
    int what = out && !d->out ? GCPAD_MOVED : 0; d->out = out;
    if (!again && !d->event) { d->event = 1; what |= GCPAD_EVENT; }
    atomic_store(&d->now, raw); atomic_fetch_or(&d->pressed, raw & ~d->told);   // now first: the main thread may look in between, and must not take a held button for a tap
    int player; gcpad_give(d, &player);
    if (fresh & ~GCPAD_HOME && player >= 0 && !again) dm_haptics_apple_pad_pressed(player);   // which of two identical pads this is
    if (raw == d->told && !what && !again && !d->pro && player >= 0) return;   // a stick on its way: the game's alone
    d->told = raw; if (what) atomic_fetch_or(&d->what, what);
    if (atomic_exchange(&d->posted, 1)) return;
    if (d->in) dispatch_async(dispatch_get_main_queue(), ^{ if (atomic_load(&d->posted)) gcpad_main(d); }); else gcpad_main(d);
}
static void gcpad_state(GcPad *d, id<GCDevicePhysicalInputState> s, int again) {
    if (!s) return;
    float axes[4]; int home; const uint64_t m = dm_pad_state_buttons(s, d->labelled, d->raw, &home, axes);
    if (!again) {   // GameController says how long ago the report came, whatever clock its own time is on
        const NSTimeInterval ago = s.lastEventLatency; const uint64_t now = now_ns();
        dm_lat_arrived(ago >= 0 && ago * 1e9 < (double)now ? now - (uint64_t)(ago * 1e9) : 0, LAT_GAMECONTROLLER);
    }
    gcpad_take(d, m | (home ? GCPAD_HOME : 0), axes, again);
    if (!again) dm_lat_arrived(0, 0);
}
static void gcpad_drain(GcPad *d) { @autoreleasepool {   // on the queue: every report that waits, in order
    GCControllerLiveInput *in = d->in;
    for (;;) {
        const uint32_t gen = atomic_load(&d->gen);
        if (d->seen != gen) {   // the gate or the player changed: what waits is from before that. The pad as it is now, instead
            for (int i = 0; i < 4 * GCPAD_DEPTH && [in nextInputState]; i++) {}
            d->seen = gen; gcpad_state(d, [in capture], 1);
        }
        for (id<GCDevicePhysicalInputState> s; atomic_load(&d->gen) == d->seen && (s = [in nextInputState]);) gcpad_state(d, s, 0);
        if (atomic_load(&d->gen) == d->seen) return;
    }
} }
static void gcpad_live(GcPad *d, NSTimeInterval at, int again) {   // main thread, a pad without a queue: as its profile has it now
    GCExtendedGamepad *g = d->c.extendedGamepad; if (!g) return;
    d->seen = atomic_load(&d->gen);
    const float axes[4] = {g.leftThumbstick.xAxis.value, g.leftThumbstick.yAxis.value, g.rightThumbstick.xAxis.value, g.rightThumbstick.yAxis.value};
    if (!again) dm_lat_arrived(at > 0 ? (uint64_t)(at * 1e9) : 0, LAT_GAMECONTROLLER);
    gcpad_take(d, dm_pad_buttons(g, d->raw) | (g.buttonHome.isPressed ? GCPAD_HOME : 0), axes, again);
    if (!again) dm_lat_arrived(0, 0);
}
static void gcpad_sync(GcPad *d) { if (d->in) dispatch_async(g_gcpad_queue, ^{ gcpad_drain(d); }); else gcpad_live(d, 0, 1); }

// ---- The main thread's side ----
// The pad is this player's from now on (-1: nobody's). What it held for the player before is the caller's to let go, after this. press: the buttons that made it one (gcpad_report), which the game gets here and
// now: the pad is read as it is next, and a quick tap is over by then
static void gcpad_join(GcPad *d, int player, uint64_t press) {
    if (!d || d->player == player) return;   // (only the main thread writes it)
    os_unfair_lock_lock(&g_gcpad_lock);
    d->player = player; atomic_fetch_add(&d->gen, 1);
    if (player >= 0 && press && g_gcpad_open) gcpad_publish((__bridge const void *)d->c, player, press & ~GCPAD_HOME, (const int32_t[4]){0});
    os_unfair_lock_unlock(&g_gcpad_lock);
    if (player >= 0) gcpad_sync(d);
}
static void gcpad_wait(void) {   // until the queue has read the pads as they are now (gcpad_sync), so that what is held can be told from a new press. Never long: 50 ms at most
    if (!g_gcpad_queue) return;
    dispatch_semaphore_t read = dispatch_semaphore_create(0); dispatch_async(g_gcpad_queue, ^{ dispatch_semaphore_signal(read); });
    dispatch_semaphore_wait(read, dispatch_time(DISPATCH_TIME_NOW, 50 * NSEC_PER_MSEC));
}
static void gcpad_assign(GcPad *d, int player) { gcpad_join(d, player, 0); }
static int gcpad_gate(int open) {   // whether the game gets their input. Once this has returned from closing it, nothing of any of these pads reaches the game. 1: it changed
    open = !!open; if (open == g_gcpad_open) return 0;
    os_unfair_lock_lock(&g_gcpad_lock);
    g_gcpad_open = open; for (GcPad *d in g_gcpads) atomic_fetch_add(&d->gen, 1);
    os_unfair_lock_unlock(&g_gcpad_lock);
    if (open) for (GcPad *d in [g_gcpads copy]) gcpad_sync(d);
    return 1;
}
static void gcpad_again(GcPad *d) { if (d->in) dispatch_async(g_gcpad_queue, ^{ int p; gcpad_give(d, &p); }); else { int p; gcpad_give(d, &p); } }   // to the game once more, as last read: nothing that waits is passed over
static void gcpad_override(GcPad *d, int mask, const int32_t st[4]) {   // the sticks its HID reports have, for those GameController leaves at 0 (motion_pro_mac.h)
    if (mask == d->over && (!mask || !memcmp(st, d->over_st, sizeof d->over_st))) return;
    os_unfair_lock_lock(&g_gcpad_lock); d->over = mask; memcpy(d->over_st, st, sizeof d->over_st); os_unfair_lock_unlock(&g_gcpad_lock);
    gcpad_again(d);
}
static GcPad *gcpad_open(GCController *c) {   // without a player yet
    GcPad *d = gcpad_of(c); if (d || !c.extendedGamepad) return d;
    static int queued = -1; if (queued < 0) { const char *e = getenv("DM_GC_QUEUE"); queued = !(e && *e && !atoi(e)); }
    if (!g_gcpads) g_gcpads = [NSMutableArray new];
    dm_pad_letters(); stick_deadzone_for(0, STICK_DEADZONE_GC_DEFAULT); stick_deadzone_for(1, STICK_DEADZONE_GC_DEFAULT);   // these read the settings once: here, before the queue asks
    d = [GcPad new]; d->c = c; d->player = -1; atomic_store(&d->gen, 1); d->labelled = dm_pad_labelled(c); d->pro = [c.productCategory isEqualToString:@"Switch Pro Controller"];
    [g_gcpads addObject:d]; __weak GcPad *weak = d;
    GCControllerLiveInput *in = queued ? c.input : nil;
    if (in) {
        if (!g_gcpad_queue) g_gcpad_queue = dispatch_queue_create("dm.pad", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0));
        d->in = in; in.queue = g_gcpad_queue; in.inputStateQueueDepth = GCPAD_DEPTH;   // the queue before the handler, as Apple asks
        in.inputStateAvailableHandler = ^(__kindof id<GCDevicePhysicalInput> i) { (void)i; GcPad *me = weak; if (me) gcpad_drain(me); };
    } else c.extendedGamepad.valueChangedHandler = ^(GCExtendedGamepad *g, GCControllerElement *el) { (void)el; GcPad *me = weak; if (me && !me->gone) gcpad_live(me, g.lastEventTimestamp, 0); };
    gcpad_sync(d);
    return d;
}
static void gcpad_close(GcPad *d) {   // it is gone, or read another way from now on. Once this has returned nothing of it reaches the game
    if (!d || d->gone) return;
    gcpad_assign(d, -1); d->gone = 1;
    if (d->in) { d->in.inputStateAvailableHandler = nil; d->in.inputStateQueueDepth = 1; } else d->c.extendedGamepad.valueChangedHandler = nil;
    [g_gcpads removeObject:d];
}
// Its buttons for the prompts (and GCPAD_HOME)
static uint64_t gcpad_buttons(const GcPad *d) { GCExtendedGamepad *g = d->in ? nil : d->c.extendedGamepad; return g ? dm_pad_buttons(g, d->raw) | (g.buttonHome.isPressed ? GCPAD_HOME : 0) : d->view; }
// ... and as the queue last read them, whatever the main thread has heard of yet
static uint64_t gcpad_held(const GcPad *d) { return d->in ? atomic_load(&d->now) : gcpad_buttons(d); }
