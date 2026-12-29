// GameController's controllers read on a queue of their own (pad_gc_mac.h), with made-up controllers on the real queue: every report in order, taps kept for the prompts, the guard that keeps a report on its
// way from pressing a button again after a release, the way for a controller without a queue, a tap that makes a controller a player, and every controller as one player (pad_merge.h) with both threads at it
#include <stdint.h>
#define DM_LATENCY_OWNER   // the meter's calls are recorded here
#include "../latency.h"
#include "../dm.h"
#import "../pad_gc_mac.h"
#include "../pad_merge.h"
#include <pthread.h>
#include <stdio.h>
#include <unistd.h>

uint64_t now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
static _Atomic int checks, fails;
#define CHECK(c) do { atomic_fetch_add(&checks, 1); if (!(c)) { atomic_fetch_add(&fails, 1); printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)
static _Atomic int g_each;
#define EACH(c) do { atomic_fetch_add(&g_each, 1); if (!(c)) CHECK(c); } while (0)   // run as often as the timing has it: every one has to hold, and together they count as one check, at the end

@interface FBtn : NSObject
@property float value; @property BOOL pressed;
@end
@implementation FBtn
- (id)pressedInput { return self; }
- (BOOL)isPressed { return _pressed; }
@end
@interface FAxis : NSObject
@property float value;
@end
@implementation FAxis
@end
@interface FPad : NSObject
@property FAxis *xAxis, *yAxis; @property FBtn *left, *right, *up, *down;
@end
@implementation FPad
@end
@interface FState : NSObject   // one report: also what a profile without a queue shows
@property NSDictionary *buttons, *dpads; @property NSTimeInterval lastEventLatency;
@end
@implementation FState
@end
static FState *state(NSArray *down, float lt, float lx, float rx) {
    FState *s = [FState new]; NSMutableDictionary *b = [NSMutableDictionary new];
    for (NSString *k in down) { FBtn *x = [FBtn new]; x.pressed = YES; x.value = 1; b[k] = x; }
    FBtn *t = [FBtn new]; t.value = lt; b[GCInputLeftTrigger] = t;
    FPad *l = [FPad new], *r = [FPad new]; l.xAxis = [FAxis new]; l.yAxis = [FAxis new]; r.xAxis = [FAxis new]; r.yAxis = [FAxis new]; l.xAxis.value = lx; r.xAxis.value = rx;
    s.buttons = b; s.dpads = @{GCInputLeftThumbstick: l, GCInputRightThumbstick: r}; s.lastEventLatency = 0.002; return s;
}
@interface FLive : NSObject
@property dispatch_queue_t queue; @property NSInteger inputStateQueueDepth; @property (copy) void (^inputStateAvailableHandler)(id);
@end
@implementation FLive { NSMutableArray *_waiting; FState *_now; }
- (instancetype)init { self = [super init]; _waiting = [NSMutableArray new]; _now = state(@[], 0, 0, 0); return self; }
- (void)push:(FState *)s { void (^h)(id); @synchronized(self) { _now = s; if ((NSInteger)_waiting.count == MAX(1, _inputStateQueueDepth)) [_waiting removeObjectAtIndex:0]; [_waiting addObject:s]; h = _inputStateAvailableHandler; } if (h) dispatch_async(_queue, ^{ h(self); }); }
- (id)nextInputState { @synchronized(self) { FState *s = _waiting.firstObject; if (s) [_waiting removeObjectAtIndex:0]; return s; } }
- (id)capture { @synchronized(self) { return _now; } }
@end
@interface FProfile : NSObject   // GCExtendedGamepad, as far as it is read
@property (weak) id controller; @property (copy) void (^valueChangedHandler)(id, id); @property NSTimeInterval lastEventTimestamp;
@property FBtn *buttonA, *buttonB, *buttonX, *buttonY, *leftShoulder, *rightShoulder, *leftTrigger, *rightTrigger, *buttonMenu, *buttonOptions, *buttonHome, *leftThumbstickButton, *rightThumbstickButton;
@property FPad *dpad, *leftThumbstick, *rightThumbstick;
@end
@implementation FProfile
@end
@interface FCtl : NSObject
@property NSString *productCategory; @property FLive *input; @property FProfile *extendedGamepad;
@end
@implementation FCtl
@end
static FCtl *ctl(NSString *category, int live) { FCtl *c = [FCtl new]; c.productCategory = category; c.extendedGamepad = [FProfile new]; c.extendedGamepad.controller = c; c.input = live ? [FLive new] : nil; return c; }

// The game's side, as hle_hid.c keeps it
static _Atomic uint64_t g_game; static _Atomic int g_published, g_on_main; static int32_t g_st[4]; static uint64_t g_log[64]; static int g_nlog;
static _Atomic int g_arrived, g_done, g_kind; static _Atomic uint64_t g_when; static __thread int t_in;
void dm_lat_arrived(uint64_t ns, int kind) { if (ns || kind) { t_in = 1; atomic_store(&g_kind, kind); atomic_store(&g_when, ns); atomic_fetch_add(&g_arrived, 1); } else { t_in = 0; atomic_fetch_add(&g_done, 1); } }
static _Atomic int g_pad_pressed; static _Atomic int g_pressed_player = -1;
void dm_haptics_apple_pad_pressed(int p) { atomic_store(&g_pressed_player, p); atomic_fetch_add(&g_pad_pressed, 1); }
static dispatch_semaphore_t g_has, g_go;   // set: the queue stops as the game gets a report, until it is told to go on
static pad_merge g_merged; static _Atomic int g_merging, g_outs, g_torn; static uint64_t g_mb; static int32_t g_mst[4];
static void merged_out(uint64_t b, uint64_t raw, const int32_t st[4]) {   // player 1's state, one writer at a time. A DualSense here holds B and its stick together or neither, the wired pad X and its own stick
    if (b != raw || !!(b & DM_BTN_A) != (st[0] > 30000) || !!(b & DM_BTN_X) != (st[2] == 20000 && st[3] == -20000) || (!(b & DM_BTN_X) && (st[2] || st[3]))) atomic_fetch_add(&g_torn, 1);
    g_mb = b; memcpy(g_mst, st, sizeof g_mst); atomic_fetch_add(&g_outs, 1);   // (plain, so the thread sanitizer sees two at once)
}
static void gcpad_publish(const void *who, int p, uint64_t raw, const int32_t st[4]) {
    if (atomic_load(&g_merging)) { pad_merge_put(&g_merged, who, raw, raw, st, merged_out); return; }
    if (p != 0) return;
    if (g_has && !pthread_main_np()) { dispatch_semaphore_signal(g_has); dispatch_semaphore_wait(g_go, DISPATCH_TIME_FOREVER); }
    memcpy(g_st, st, sizeof g_st); atomic_store(&g_game, raw); atomic_fetch_add(&g_published, 1); if (g_nlog < 64) g_log[g_nlog++] = raw;
    if (pthread_main_np()) atomic_fetch_add(&g_on_main, 1);
}
static uint64_t g_seen[64]; static int g_what[64], g_nseen;
static int g_joins;   // a controller without a player is one with its first button, as front_mac.m does it
static void gcpad_report(GcPad *d, uint64_t s, int what) { EACH(pthread_main_np()); if (g_nseen < 64) { g_seen[g_nseen] = s; g_what[g_nseen++] = what; } if (g_joins && d->player < 0 && s & ~GCPAD_HOME) gcpad_join(d, 0, s); }

static void settle(void) { for (int i = 0; i < 3; i++) { if (g_gcpad_queue) dispatch_sync(g_gcpad_queue, ^{}); CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.005, false); } }   // the queue, then the main thread's mailbox
static void queue_only(void) { for (int i = 0; i < 3; i++) dispatch_sync(g_gcpad_queue, ^{}); }
static void forget(void) { g_nlog = g_nseen = 0; atomic_store(&g_published, 0); atomic_store(&g_on_main, 0); atomic_store(&g_pad_pressed, 0); }
#define GC(c) ((GCController *)(id)(c))

static _Atomic int g_feeding;
static void *feed(void *arg) { FLive *in = (__bridge FLive *)arg; NSArray *a = @[GCInputButtonA]; for (unsigned i = 0; atomic_load(&g_feeding); i++) @autoreleasepool { [in push:state(i % 5 ? a : @[], 0, i % 7 ? 1 : 0, 0)]; if (i % 16 == 0) usleep(20); } return NULL; }
static void *feed_both(void *arg) { FLive *in = (__bridge FLive *)arg; NSArray *a = @[GCInputButtonB]; for (unsigned i = 0; atomic_load(&g_feeding); i++) @autoreleasepool { [in push:state(i & 1 ? a : @[], 0, i & 1 ? 1 : 0, 0)]; if (i % 16 == 0) usleep(20); } return NULL; }   // the button and the stick together, or neither

int main(void) { @autoreleasepool {
    unsetenv("DM_GC_QUEUE"); unsetenv("DM_PAD_LETTERS"); setvbuf(stdout, NULL, _IONBF, 0);
    FCtl *c = ctl(@"DualSense", 1); gcpad_gate(1); GcPad *d = gcpad_open(GC(c)); settle();
    CHECK(d && gcpad_of(GC(c)) == d && gcpad_open(GC(c)) == d && g_gcpads.count == 1);
    CHECK(c.input.inputStateQueueDepth == 20 && c.input.queue == g_gcpad_queue && c.input.inputStateAvailableHandler);
    CHECK(dispatch_queue_get_qos_class(g_gcpad_queue, NULL) == QOS_CLASS_USER_INTERACTIVE);
    // without a player: the main thread hears of a button (it joins then), the game does not
    forget(); [c.input push:state(@[GCInputButtonB], 0, 0, 0)]; settle();
    CHECK(!g_published && g_nseen >= 1 && g_seen[0] == DM_BTN_A && g_what[0] & GCPAD_EVENT && gcpad_buttons(d) == DM_BTN_A && !g_pad_pressed);   // by position: the right button
    gcpad_assign(d, 0); settle(); CHECK(atomic_load(&g_game) == DM_BTN_A);   // as it is now, held
    [c.input push:state(@[], 0, 0, 0)]; settle(); CHECK(atomic_load(&g_game) == 0);
    // the main thread is busy: four reports all reach the game, in order and on the queue; afterwards the main thread still hears of the tap
    forget(); int was = g_arrived;
    [c.input push:state(@[GCInputButtonB], 0, 0, 0)]; [c.input push:state(@[], 0, 0, 0)]; [c.input push:state(@[GCInputButtonA], 0, 0.9f, 0)]; [c.input push:state(@[], 0, 0.5f, 0)]; queue_only();
    CHECK(g_nlog == 4 && g_log[0] == DM_BTN_A && g_log[1] == 0 && g_log[2] == DM_BTN_B && g_log[3] == 0 && !g_on_main && g_nseen == 0);
    CHECK(g_arrived == was + 4 && g_arrived == g_done && g_kind == LAT_GAMECONTROLLER && now_ns() - g_when > 1500000 && now_ns() - g_when < 5000000000ull);
    CHECK(g_pad_pressed == 2 && g_pressed_player == 0 && g_st[0] > 10000);
    settle(); CHECK(g_nseen == 2 && g_seen[0] == (DM_BTN_A | DM_BTN_B) && g_seen[1] == 0 && g_what[0] & GCPAD_MOVED);
    forget(); [c.input push:state(@[], 0, 0.6f, 0)]; settle(); CHECK(g_published == 1 && g_nseen == 0);   // a stick on its way is none of the main thread's business
    // Home reaches the main thread and not the game
    forget(); [c.input push:state(@[GCInputButtonHome], 0, 0, 0)]; settle(); CHECK(atomic_load(&g_game) == 0 && g_nseen == 1 && g_seen[0] == GCPAD_HOME && !g_pad_pressed); [c.input push:state(@[], 0, 0, 0)]; settle();
    // the trigger: pressed from 25 %, held to 18 %
    const float lt[] = {0.2f, 0.26f, 0.2f, 0.19f, 0.17f, 0.2f}; const int zl[] = {0, 1, 1, 1, 0, 0};
    for (int i = 0; i < 6; i++) { [c.input push:state(@[], lt[i], 0, 0)]; settle(); CHECK(!!(atomic_load(&g_game) & DM_BTN_ZL) == zl[i]); }
    // the focus goes while reports wait: none of them may press the button again
    forget(); dispatch_semaphore_t hold = dispatch_semaphore_create(0); dispatch_async(g_gcpad_queue, ^{ dispatch_semaphore_wait(hold, DISPATCH_TIME_FOREVER); });
    for (int i = 0; i < 5; i++) [c.input push:state(@[GCInputButtonB], 0, 1, 0)];
    CHECK(gcpad_gate(0) == 1 && gcpad_gate(0) == 0); atomic_store(&g_game, 0); dispatch_semaphore_signal(hold); settle();
    CHECK(!g_published && atomic_load(&g_game) == 0 && gcpad_buttons(d) == DM_BTN_A && gcpad_held(d) == DM_BTN_A);   // (the prompts still see it)
    [c.input push:state(@[], 0, 0, 0)]; settle(); CHECK(!g_published); CHECK(gcpad_gate(1) == 1); settle(); CHECK(g_published >= 1 && atomic_load(&g_game) == 0 && g_st[0] == 0);
    // and with the button held all along it is the game's again when the focus is back
    gcpad_gate(0); [c.input push:state(@[GCInputButtonB], 0, 0, 0)]; settle(); forget(); gcpad_gate(1); settle(); CHECK(atomic_load(&g_game) == DM_BTN_A && !g_pad_pressed); [c.input push:state(@[], 0, 0, 0)]; settle();
    // the same against a controller that reports without a pause, many times over
    pthread_t th; atomic_store(&g_feeding, 1); pthread_create(&th, NULL, feed, (__bridge void *)c.input);
    for (int i = 0; i < 2000; i++) {
        const int n = atomic_load(&g_published); gcpad_gate(1); for (const uint64_t t0 = now_ns(); atomic_load(&g_published) == n && now_ns() - t0 < 5000000000ull; ) usleep(5);   // as long as a busy Mac needs
        if (atomic_load(&g_published) == n) { CHECK(!"no report while the gate is open"); break; }
        if (i % 2) gcpad_gate(0); else gcpad_assign(d, -1);
        const int m = atomic_load(&g_published); atomic_store(&g_game, 0); usleep(i % 50 ? 20 : 500);
        if (atomic_load(&g_game) || atomic_load(&g_published) != m) { CHECK(!"a report after the release"); break; }
        if (!(i % 2)) gcpad_assign(d, 0);
        if (i % 64 == 0) CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0, false);
    }
    atomic_store(&g_feeding, 0); pthread_join(th, NULL); gcpad_gate(1); [c.input push:state(@[], 0, 0, 0)]; settle(); settle(); CHECK(atomic_load(&g_game) == 0);
    // sticks from the pad's HID reports, where GameController says 0
    int32_t hid[4] = {0, 0, 111, 222}; gcpad_override(d, 2, hid); settle(); CHECK(g_st[0] == 0 && g_st[2] == 111 && g_st[3] == 222);
    [c.input push:state(@[], 0, 1, 1)]; settle(); CHECK(g_st[0] > 30000 && g_st[2] > 30000); gcpad_override(d, 0, hid); [c.input push:state(@[], 0, 0, 0)]; settle(); CHECK(g_st[2] == 0);
    // handed out once more after everything of player 1 was let go
    [c.input push:state(@[GCInputButtonB], 0, 0, 0)]; settle(); atomic_store(&g_game, 0); gcpad_again(d); settle(); CHECK(atomic_load(&g_game) == DM_BTN_A);
    // gone, with reports on their way
    dispatch_async(g_gcpad_queue, ^{ dispatch_semaphore_wait(hold, DISPATCH_TIME_FOREVER); }); [c.input push:state(@[GCInputButtonA], 0, 0, 0)]; gcpad_close(d); atomic_store(&g_game, 0); forget(); dispatch_semaphore_signal(hold); settle();
    CHECK(!g_published && !g_nseen && atomic_load(&g_game) == 0 && g_gcpads.count == 0 && !gcpad_of(GC(c)) && !c.input.inputStateAvailableHandler); gcpad_close(d); gcpad_close(nil);
    // no queue in this macOS or controller: read on the main thread, through the same guard
    FCtl *o = ctl(@"Xbox One", 0); FProfile *g = o.extendedGamepad; g.buttonB = [FBtn new]; g.buttonHome = [FBtn new]; g.leftTrigger = [FBtn new]; GcPad *e = gcpad_open(GC(o)); CHECK(!e->in && g.valueChangedHandler); gcpad_assign(e, 0);
    forget(); g.buttonB.pressed = YES; g.leftTrigger.value = 0.3f; g.valueChangedHandler(g, nil); CHECK(atomic_load(&g_game) == (DM_BTN_A | DM_BTN_ZL) && g_on_main == 1 && g_nseen == 1 && gcpad_buttons(e) == (DM_BTN_A | DM_BTN_ZL));
    gcpad_gate(0); atomic_store(&g_game, 0); g.valueChangedHandler(g, nil); CHECK(atomic_load(&g_game) == 0); gcpad_gate(1); CHECK(atomic_load(&g_game) == (DM_BTN_A | DM_BTN_ZL));
    void (^late)(id, id) = g.valueChangedHandler; gcpad_close(e); atomic_store(&g_game, 0); late(g, nil); CHECK(atomic_load(&g_game) == 0 && !g.valueChangedHandler);
    // two controllers, the second one another player's: neither is given the other's
    FCtl *x = ctl(@"DualSense", 1), *y = ctl(@"Switch Pro Controller", 1); gcpad_assign(gcpad_open(GC(x)), 0); gcpad_assign(gcpad_open(GC(y)), 1); settle(); atomic_store(&g_game, 0);
    [y.input push:state(@[GCInputButtonA], 0, 0, 0)]; settle(); CHECK(atomic_load(&g_game) == 0 && gcpad_buttons(gcpad_of(GC(y))) == DM_BTN_A);   // a Nintendo pad by its labels
    gcpad_close(gcpad_of(GC(x))); gcpad_close(gcpad_of(GC(y))); settle();
    // The press that makes a controller a player: the game gets it, held or over by the time the main thread looks, and ends with the pad as it is; not while the game gets no input
    for (int how = 0; how < 3; how++) {
        FCtl *n = ctl(@"DualSense", 1); GcPad *w = gcpad_open(GC(n)); settle(); g_joins = 1; forget(); atomic_store(&g_game, 0); if (how == 2) { gcpad_gate(0); [n.input push:state(@[], 0, 0, 0)]; settle(); }   // (it looks at the pad anew after the gate has moved)
        [n.input push:state(@[GCInputButtonB], 0, 0, 0)]; if (how) [n.input push:state(@[], 0, 0, 0)]; queue_only(); CHECK(!g_published && w->player == -1);
        settle(); CHECK(w->player == 0); if (how == 2) { CHECK(!g_published); gcpad_gate(1); settle(); CHECK(atomic_load(&g_game) == 0); for (int i = 0; i < g_nlog; i++) EACH(!g_log[i]); }
        else { CHECK(g_nlog >= 2 && g_log[0] == DM_BTN_A && g_log[g_nlog - 1] == (how ? 0 : DM_BTN_A) && atomic_load(&g_game) == (how ? 0 : DM_BTN_A)); }
        g_joins = 0; gcpad_close(w); settle();
    }
    // The game has a press and the queue has not posted it yet: whoever saw it on the game's side and empties the mailboxes hears of it all the same (front_mac.m ui_turn, the guide)
    {
        FCtl *n = ctl(@"DualSense", 1); GcPad *w = gcpad_open(GC(n)); gcpad_assign(w, 0); settle(); forget(); g_go = dispatch_semaphore_create(0); g_has = dispatch_semaphore_create(0);
        [n.input push:state(@[GCInputButtonB], 0, 0, 0)]; dispatch_semaphore_wait(g_has, DISPATCH_TIME_FOREVER); CHECK(!atomic_load(&w->posted)); gcpad_flush(); CHECK(g_nseen == 1 && g_seen[0] == DM_BTN_A && gcpad_buttons(w) == DM_BTN_A);
        g_has = nil; dispatch_semaphore_signal(g_go); settle(); CHECK(atomic_load(&g_game) == DM_BTN_A && gcpad_buttons(w) == DM_BTN_A); gcpad_close(w); settle();
    }
    // Every controller is player 1: GameController's on their queue and a wired pad on the main thread, at once. What goes out is whole every time, and ends as they all are
    {
        atomic_store(&g_merging, 1); FCtl *n = ctl(@"DualSense", 1); GcPad *w = gcpad_open(GC(n)); gcpad_assign(w, 0); settle(); const int wired = 0; const int32_t far[4] = {0, 0, 20000, -20000}, rest[4] = {0};
        atomic_store(&g_feeding, 2); pthread_create(&th, NULL, feed_both, (__bridge void *)n.input);
        for (int i = 0; i < 20000; i++) { pad_merge_put(&g_merged, &wired, i & 1 ? DM_BTN_X : 0, i & 1 ? DM_BTN_X : 0, i & 1 ? far : rest, merged_out); if (i % 512 == 0) CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0, false); if (i % 64 == 0) usleep(20); }
        for (const uint64_t t0 = now_ns(); atomic_load(&g_outs) <= 20500 && now_ns() - t0 < 5000000000ull; ) usleep(100);   // 500 of the controller's own beside them: as long as a busy Mac needs
        atomic_store(&g_feeding, 0); pthread_join(th, NULL); CHECK(!g_torn && g_outs > 20500);
        [n.input push:state(@[GCInputButtonB], 0, 1, 0)]; settle(); settle(); CHECK(pad_merge_put(&g_merged, &wired, DM_BTN_X, DM_BTN_X, far, merged_out) == 0 && g_mb == (DM_BTN_A | DM_BTN_X) && g_mst[0] > 30000 && g_mst[2] == 20000);   // (held already: nothing fresh)
        // The DualSense is pulled out with a report on its way: only its own is let go, and the wired pad, which sends nothing, holds on
        dispatch_async(g_gcpad_queue, ^{ dispatch_semaphore_wait(hold, DISPATCH_TIME_FOREVER); }); [n.input push:state(@[GCInputButtonB], 0, 1, 0)]; gcpad_close(w); pad_merge_drop(&g_merged, (__bridge const void *)n, merged_out);
        CHECK(g_mb == DM_BTN_X && !g_mst[0] && g_mst[2] == 20000 && g_mst[3] == -20000); dispatch_semaphore_signal(hold); settle(); CHECK(g_mb == DM_BTN_X && !g_mst[0] && !g_torn);
        // Each stick whole, from the one pushed furthest; a full table leaves out the newest and breaks nothing
        const int32_t a[4] = {20000, 0, 0, 0}, b[4] = {1000, 21000, 0, 0}; static char many[PAD_MERGE_MAX + 4]; atomic_store(&g_torn, 0); pad_merge_clear(&g_merged, merged_out); CHECK(!g_mb && !g_mst[2]);
        CHECK(pad_merge_put(&g_merged, &many[0], 0, 0, a, merged_out) == 1); pad_merge_put(&g_merged, &many[1], 0, 0, b, merged_out); CHECK(g_mst[0] == 1000 && g_mst[1] == 21000); pad_merge_drop(&g_merged, &many[1], merged_out); CHECK(g_mst[0] == 20000 && !g_mst[1]);
        for (int i = 1; i < PAD_MERGE_MAX + 4; i++) pad_merge_put(&g_merged, &many[i], DM_BTN_Y, DM_BTN_Y, rest, merged_out); CHECK(g_mb == DM_BTN_Y); for (int i = 0; i < PAD_MERGE_MAX + 4; i++) pad_merge_drop(&g_merged, &many[i], merged_out);
        CHECK(!g_mb && !g_mst[0] && !g_mst[1]); pad_merge_drop(&g_merged, NULL, merged_out); CHECK(!pad_merge_put(&g_merged, NULL, 1, 1, rest, merged_out)); atomic_store(&g_merging, 0);
    }
    CHECK(g_each > 0);
    printf("t_pad_gc_mac: %d checks, %d failed\n", checks, fails);
} return fails != 0; }
