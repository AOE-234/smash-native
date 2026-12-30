// The front end's side of the fake-controller suite: fake devices and the checks. test_controllers.sh says what it is and builds it
#include <sanitizer/common_interface_defs.h>
#import <Cocoa/Cocoa.h>
#import <QuartzCore/QuartzCore.h>
#import <GameController/GameController.h>
#import <GameController/GCSyntheticDeviceKeys.h>
#import <CoreBluetooth/CoreBluetooth.h>
#import <IOBluetooth/IOBluetooth.h>
#import <IOKit/hid/IOHIDManager.h>
#import <IOKit/hidsystem/IOHIDLib.h>
#import <IOUSBHost/IOUSBHost.h>
#import <objc/runtime.h>
#include "test_controllers.h"

// ---- Checks ----
static int g_checks, g_failed, g_section_checks, g_section_failed, g_noisy; static const char *g_section = "";
static int ok_(int c, int line, NSString *what) {
    g_checks++; g_section_checks++;
    if (!c) { g_failed++; g_section_failed++; printf("  FAIL (line %d) %s\n", line, what.UTF8String); }
    return c;
}
#define OK(c, ...) ok_((c) != 0, __LINE__, [NSString stringWithFormat:@__VA_ARGS__])
static void section_end(void) { if (*g_section) printf("%-4s %-72s %4d checks, %d failed\n", g_section_failed ? "FAIL" : "ok", g_section, g_section_checks, g_section_failed); g_section_checks = g_section_failed = 0; }
static void section(const char *name) { section_end(); g_section = name; }

// ---- The clock and macOS's queues: nothing runs by itself, step() moves the time and runs what is due ----
typedef struct { uint64_t due, seq; void *block; } job; static job g_jobs[4096]; static int g_njobs; static uint64_t g_t = 1, g_seq;
static void job_add(uint64_t due, dispatch_block_t b) { if (g_njobs == 4096) { puts("FAIL: more than 4096 things wait for the main thread"); _exit(1); } g_jobs[g_njobs++] = (job){due, g_seq++, (void *)CFBridgingRetain([b copy])}; }
static void step(uint64_t ns) {
    uint64_t end = g_t + ns;
    for (;;) {
        int k = -1; for (int i = 0; i < g_njobs; i++) if (g_jobs[i].due <= end && (k < 0 || g_jobs[i].due < g_jobs[k].due || (g_jobs[i].due == g_jobs[k].due && g_jobs[i].seq < g_jobs[k].seq))) k = i;
        if (k < 0) break;
        if (g_jobs[k].due > g_t) { tc_advance(g_jobs[k].due - g_t); g_t = g_jobs[k].due; }
        dispatch_block_t b = CFBridgingRelease(g_jobs[k].block); g_jobs[k] = g_jobs[--g_njobs]; b();
    }
    tc_advance(end - g_t); g_t = end;
}
#define MS 1000000ull
static uint64_t fake_time(dispatch_time_t w, int64_t d) { (void)w; return g_t + (uint64_t)d; }
static void fake_after(uint64_t due, dispatch_queue_t q, dispatch_block_t b) { (void)q; job_add(due, b); }
static void fake_async(dispatch_queue_t q, dispatch_block_t b) { if (q == dispatch_get_main_queue()) job_add(g_t, b); else b(); }   // the output queues: at once, in order
static void fake_sync(dispatch_queue_t q, dispatch_block_t b) { (void)q; b(); }

// ---- A HID device ----
@interface Dev : NSObject
@property int vid, pid; @property long loc; @property NSString *name, *transport; @property NSArray *elements;
@property uint8_t *buf; @property IOHIDReportWithTimeStampCallback cb; @property void *ctx; @property IOHIDValueCallback vcb; @property void *vctx;
@property NSMutableArray<NSData *> *out; @property int opened;
@end
@implementation Dev
@end
@interface Elem : NSObject
@property uint32_t page, usage, report, bits; @property int output; @property CFIndex min, max; @property Elem *parent;
@end
@implementation Elem
@end
@interface Val : NSObject
@property Elem *element; @property CFIndex value; @property uint64_t at;
@end
@implementation Val
@end
#define DEV(r) ((__bridge Dev *)(void *)(r))
#define ELEM(r) ((__bridge Elem *)(void *)(r))
static CFTypeRef f_prop(IOHIDDeviceRef r, CFStringRef k) {
    Dev *d = DEV(r);
    if (CFEqual(k, CFSTR(kIOHIDProductKey))) return (__bridge CFTypeRef)d.name;
    static NSMutableArray *keep; if (!keep) keep = [NSMutableArray new]; NSNumber *n = nil;
    if (CFEqual(k, CFSTR(kIOHIDVendorIDKey))) n = @(d.vid); else if (CFEqual(k, CFSTR(kIOHIDProductIDKey))) n = @(d.pid); else if (CFEqual(k, CFSTR(kIOHIDLocationIDKey))) n = @(d.loc);
    if (n) { [keep addObject:n]; return (__bridge CFTypeRef)n; }
    return CFEqual(k, CFSTR(kIOHIDTransportKey)) ? (__bridge CFTypeRef)d.transport : NULL;
}
static void f_report_at_cb(IOHIDDeviceRef r, uint8_t *b, CFIndex n, IOHIDReportWithTimeStampCallback cb, void *ctx) { (void)n; Dev *d = DEV(r); d.buf = b; d.cb = cb; d.ctx = ctx; }
static void f_report_cb(IOHIDDeviceRef r, uint8_t *b, CFIndex n, IOHIDReportCallback cb, void *ctx) { if (cb) { puts("FAIL: a report callback without a time was asked for"); _exit(1); } f_report_at_cb(r, b, n, NULL, ctx); }   // the engine only takes its callback back with this one
static void f_perform(CFRunLoopRef l, CFTypeRef m, dispatch_block_t b) { (void)l; (void)m; b(); }   // the run loop's pass ends after each element here (t_pad_hid_mac.m has whole reports)
static void f_value_cb(IOHIDDeviceRef r, IOHIDValueCallback cb, void *ctx) { DEV(r).vcb = cb; DEV(r).vctx = ctx; }
static IOReturn f_set(IOHIDDeviceRef r, IOHIDReportType t, CFIndex id, const uint8_t *b, CFIndex n) { (void)t; (void)id; [DEV(r).out addObject:[NSData dataWithBytes:b length:(NSUInteger)n]]; return kIOReturnSuccess; }
static IOReturn f_get(IOHIDDeviceRef r, IOHIDReportType t, CFIndex id, uint8_t *b, CFIndex *n) { (void)r; (void)t; memset(b, 0, (size_t)*n); b[0] = (uint8_t)id; return kIOReturnSuccess; }
static IOReturn f_open(IOHIDDeviceRef r, IOOptionBits o) { (void)o; DEV(r).opened++; return kIOReturnSuccess; }
static IOReturn f_close(IOHIDDeviceRef r, IOOptionBits o) { (void)o; DEV(r).opened--; return kIOReturnSuccess; }
static void f_sched(IOHIDDeviceRef r, CFRunLoopRef l, CFStringRef m) { (void)r; (void)l; (void)m; }
static CFArrayRef f_elements(IOHIDDeviceRef r, CFDictionaryRef m, IOOptionBits o) { (void)m; (void)o; return CFBridgingRetain(DEV(r).elements ?: @[]); }
static io_service_t f_service(IOHIDDeviceRef r) { return (io_service_t)DEV(r).loc; }
static kern_return_t f_entry(io_registry_entry_t e, uint64_t *id) { *id = e; return KERN_SUCCESS; }
static int f_not_held(IOHIDDeviceRef r) { (void)r; return 0; }

// What the engine logs (shown with -v)
void dm_log(const char *fmt, ...);
#define dispatch_time fake_time
#define dispatch_after fake_after
#define dispatch_async fake_async
#define dispatch_sync fake_sync
#define IOHIDDeviceGetProperty f_prop
#define IOHIDDeviceRegisterInputReportCallback f_report_cb
#define IOHIDDeviceRegisterInputReportWithTimeStampCallback f_report_at_cb
#define IOHIDValueGetTimeStamp(v) (((__bridge Val *)(void *)(v)).at)
#define CFRunLoopPerformBlock f_perform
#define IOHIDDeviceRegisterInputValueCallback f_value_cb
#define IOHIDValueGetElement(v) ((__bridge IOHIDElementRef)((__bridge Val *)(void *)(v)).element)
#define IOHIDValueGetIntegerValue(v) (((__bridge Val *)(void *)(v)).value)
#define IOHIDElementGetLogicalMin(e) (ELEM(e).min)
#define IOHIDElementGetLogicalMax(e) (ELEM(e).max)
#define IOHIDElementGetUsagePage(e) (ELEM(e).page)
#define IOHIDElementGetUsage(e) (ELEM(e).usage)
#define IOHIDElementGetReportID(e) (ELEM(e).report)
#define IOHIDElementGetReportSize(e) (ELEM(e).bits)
#define IOHIDElementIsRelative(e) ((void)(e), 0)
#define IOHIDElementGetParent(e) ((__bridge IOHIDElementRef)ELEM(e).parent)
#define IOHIDElementGetType(e) (ELEM(e).output ? kIOHIDElementTypeOutput : kIOHIDElementTypeInput_Button)
#define IOHIDDeviceCopyMatchingElements f_elements
#define IOHIDDeviceGetService f_service
#define IORegistryEntryGetRegistryEntryID f_entry
#define IOHIDDeviceSetReport f_set
#define IOHIDDeviceGetReport f_get
#define IOHIDDeviceOpen f_open
#define IOHIDDeviceClose f_close
#define IOHIDDeviceScheduleWithRunLoop f_sched
#define IOHIDDeviceUnscheduleFromRunLoop f_sched
#define HIDPAD_STEAM_HELD f_not_held
@interface NoDefaults : NSObject   // the gyro offsets the engine remembers: nothing is kept on this Mac
@end
@implementation NoDefaults
+ (instancetype)standardUserDefaults { static NoDefaults *d; return d ?: (d = [self new]); }
- (NSArray *)arrayForKey:(NSString *)k { (void)k; return nil; }
- (NSDictionary *)dictionaryForKey:(NSString *)k { (void)k; return nil; }
- (void)setObject:(id)o forKey:(NSString *)k { (void)o; (void)k; }
@end
#define NSUserDefaults NoDefaults

// ---- The engine: its readers of every controller, and the pieces of front_mac.m ----
#include "dm.h"
#include "front_mac_input.h"
#include "front_mac_present.h"
#include "front.h"
#include "dm_input.h"
#include "stick_deadzone.h"
#include "pad_slots.h"
#include "input_map.h"
#include "haptics_apple.h"
#include "motion_apple.h"
#include "motion_pro_mac.h"
#include "pad_jc1_mac.h"
#include "pad_apple.h"
#include "pad_gc_mac.h"
#include "pad_merge.h"
#include "pad_hid_mac.h"
#include "pad_gip_mac.h"
#include "pad_switch2_apple.h"
#include "kbd_hid_mac.h"
#include "home_quit.h"
#include "ctrl_prompt.h"
#include "swkbd_osk.h"
#include "host_dialog.h"
#include "pad_glyph.h"
#include "ctrl_guide.h"
#include "pad_gone.h"
static int s2pad_player(s2_pad *d);
static void s2pad_read(s2_pad *d);
static void (*g_merge_sink)(const dm_haptic_state *);
static void merge_rumble_to(void (*sink)(const dm_haptic_state *));
static void cursor_hide_for_input(void) {}
static void pad_log_transport(GCController *c) { (void)c; }
static int g_shots; static void shot_take(void) { g_shots++; }
static int g_web_masks; void front_web_mask(void) { g_web_masks++; }
static void hq_fade(NSView *v, int in) { (void)v; (void)in; }
static void cp_show(void) {}
static int g_shown, g_hidden, g_layer = 1;   // g_layer: there is a window
int mac_ctrl_support(int min, int max);
// What macOS has connected, as its I/O Registry would list it (front_mac.m pad_devs): GameController names these when it gets to it
static NSMutableArray<Dev *> *g_reg;
static int pad_devs(pad_dev *out, int max) { int n = 0; for (Dev *d in g_reg) if (n < max) out[n++] = (pad_dev){(uint64_t)d.loc, pad_dev_kind(d.vid, d.pid, d.name.UTF8String)}; return n; }
#define front_ctrl_support mac_ctrl_support   // tests/t_hid.c has a stand-in of that name
// The window, the quit prompt's pictures, macOS's timer and its Apple events, and what the prompt tells the rest of the engine
@interface FakeWindow : NSObject
@property NSView *contentView; @property BOOL isKeyWindow, isOnActiveSpace; @property NSUInteger styleMask; @property NSScreen *screen; @property int asked; @property NSRect frame;
@end
@implementation FakeWindow
- (void)makeKeyAndOrderFront:(id)s { (void)s; }
- (void)toggleFullScreen:(id)s {   // macOS says at once that it begins, and that it is done
    (void)s; _asked++; NSNotificationCenter *c = NSNotificationCenter.defaultCenter; [c postNotificationName:NSWindowWillEnterFullScreenNotification object:self]; _styleMask |= NSWindowStyleMaskFullScreen; [c postNotificationName:NSWindowDidEnterFullScreenNotification object:self];
}
@end
@interface FakeApp : NSObject
@property BOOL isActive;
@end
@implementation FakeApp
@end
static FakeApp *g_app; static int g_asking;   // macOS's Bluetooth question is open
@interface FakeView : NSObject
@end
@implementation FakeView
- (void)removeFromSuperview {}
@end
@interface FakeTimer : NSObject
@property BOOL off;
@end
@implementation FakeTimer
- (void)in:(uint64_t)ns every:(BOOL)again do:(void (^)(FakeTimer *))b { job_add(g_t + ns, ^{ if (self.off) return; b(self); if (again) [self in:ns every:again do:b]; }); }
+ (FakeTimer *)scheduledTimerWithTimeInterval:(double)s repeats:(BOOL)again block:(void (^)(FakeTimer *))b { FakeTimer *t = [FakeTimer new]; [t in:(uint64_t)(s * 1e9) every:again do:b]; return t; }
- (void)invalidate { _off = YES; }
@end
static id g_apple_event;
@interface FakeEvents : NSObject
@end
@implementation FakeEvents
+ (FakeEvents *)sharedAppleEventManager { static FakeEvents *e; return e ?: (e = [FakeEvents new]); }
- (id)currentAppleEvent { return g_apple_event; }
@end
static FakeWindow *g_win; static int g_focus_keep, g_focus, g_quits, g_save_waits, g_exit_section; static void (^g_sync_hold)(void);
static struct { NSString *title, *note, *quit, *cancel, *a, *b; int loses; NSString *third, *x; } g_said;   // the quit prompt as it was last built
static NSView *hq_prompt_view(NSRect r, NSString *title, NSString *note, NSString *quit, NSString *cancel, NSString *a, NSString *b, int loses) { (void)r; g_said = (typeof(g_said)){title, note, quit, cancel, a, b, loses}; return (NSView *)(id)[FakeView new]; }
static void hq_prompt_third(NSView *prompt, NSString *label, NSString *x) { (void)prompt; g_said.third = label; g_said.x = x; }
static NSView *hq_closing_view(NSRect r, NSString *title, NSString *note) { (void)r; g_said = (typeof(g_said)){title, note}; return (NSView *)(id)[FakeView new]; }
static NSView *hq_hold_view(NSRect r, NSString *label, CAShapeLayer **ring) { (void)r; (void)label; (void)ring; return (NSView *)(id)[FakeView new]; }
static void hq_hold_set(CAShapeLayer *ring, double fill) { (void)ring; (void)fill; }
void dm_focus_set(int st) { g_focus = st; }
int dm_fs_save_waiting(void) { return g_save_waits; }
int dm_oe_request_exit(void (*done)(void)) { (void)done; return g_exit_section; }
static struct { NSString *title, *text; NSArray<NSString *> *choices; } g_box;   // the notice as it was last put up
static NSString *box_string(const char *s) { return @(s ?: ""); }
static void ui_dialog_put(NSString *title, NSString *note, NSArray<NSString *> *choices, BOOL list, NSString *back) { (void)list; (void)back; g_box = (typeof(g_box)){title, note, choices}; }
// The guide as front_mac.m opens it: its pictures have a test of their own
enum { GV_BACK = CG_PAGES, GV_NEXT, GV_PLAY };
@interface GuideCard : NSObject
- (void)opened;
@end
@implementation GuideCard
- (void)opened {}
@end
@interface FakeBox : NSObject
@property GuideCard *card; @property NSView *superview;
@end
@implementation FakeBox
@end
static FakeBox *g_ui_view; static NSString *g_line; static int g_lines;   // the short line as it was last put up
static FakeBox *players_view(NSRect r, const ctrl_guide *g, NSArray *y, int letters, void (^pick)(int)) { (void)r; (void)g; (void)y; (void)letters; (void)pick; FakeBox *b = [FakeBox new]; b.card = [GuideCard new]; return b; }
static void ui_put(FakeBox *b) { g_ui_view = b; }
static NSRect ui_bounds(void) { return NSZeroRect; }
static NSArray *ui_symbols(void) { return @[]; }
static int g_back, g_other_game, g_front_app = 5; static void game_comes_back(void) { g_back++; } static int game_in_front(void) { return g_other_game; } static int front_app(void) { return g_front_app; }
static NSView *hq_line_view(NSRect r, NSString *s) { (void)r; g_line = s; g_lines++; return (NSView *)(id)[FakeView new]; }
#define NSTimer FakeTimer
#define NSAppleEventManager FakeEvents
#define CACurrentMediaTime() ((double)g_t / 1e9)
static void (^g_fs_failed)(void);
#include "front_pads.inc"
// No UI, real settings, vibration, or radio in this harness.
static void guide_click(int i) { (void)i; }
static void guide_radio(int on) { (void)on; }
static int g_fs_starting;
static void layer_opaque_sync(NSScreen *s, int on) { (void)s; (void)on; }
#pragma push_macro("NSApp")
#undef NSApp
#define NSApp g_app
#define dm_switch2_asking() g_asking
static int win_fullscreen(FakeWindow *w) { return (w.styleMask & NSWindowStyleMaskFullScreen) != 0; }
@interface Scr : NSObject
@property NSDictionary *deviceDescription; @property NSString *localizedName; @property NSRect frame;
@end
@implementation Scr
@end
static NSScreen *scr(unsigned id_) { Scr *s = [Scr new]; s.deviceDescription = @{@"NSScreenNumber": @(id_)}; s.localizedName = @"screen"; return (NSScreen *)(id)s; }
static NSScreen *g_best;   // the external screen, nil: none
static NSArray *g_scrs; static NSArray *scr_list(id c, SEL s) { (void)c; (void)s; return g_scrs; }
static NSNotificationCenter *g_nc; static NSNotificationCenter *nc_now(id c, SEL s) { (void)c; (void)s; return g_nc; }   // one of its own for each start: the app starts once, and an earlier window would go on listening
static int g_question, g_asks_front, g_to_front; static int question_is_there(void) { return g_asks_front; } static int who_is_front(void) { return g_app.isActive ? FRONT_GAME : g_asks_front ? FRONT_QUESTION : FRONT_NOBODY; } static void game_to_front(void) { g_to_front++; }
static void start_full_screen(FakeWindow *win) { g_nc = [NSNotificationCenter new];   // where it goes has a test of its own (t_front_present.c)
    NSScreen *best = g_best; NSScreen *(^best_screen)(void) = ^NSScreen *{ return g_best; }; void (^place_on)(NSScreen *) = ^(NSScreen *to) { (void)to; };
    #include "front_start.inc"
}
#undef dm_switch2_asking
#pragma pop_macro("NSApp")
#undef NSTimer
#undef CACurrentMediaTime
static void request_app_terminate(void) { g_quits++; }
static void ui_show(void) { g_shown++; }   // the boxes' drawing has a test of its own (t_osk_view_mac.m)
static void ui_hide(int over) { (void)over; g_hidden++; }
static void ui_look(int first) { (void)first; }
#include "pad_switch2_apple.m"

// Rumble's way out: the player's own output (Joy-Cons, Switch 2, Pro-like pads), else GameController's (only which controller is noted: Core Haptics has its own test)
static void (*g_sinks[DM_PLAYERS])(const dm_haptic_state *); static __strong GCController *g_hap[DM_PLAYERS]; static dm_haptic_state g_felt[DM_PLAYERS];
static void hap_out(dm_haptic_state s) { g_felt[s.player] = s; if (g_sinks[s.player]) g_sinks[s.player](&s); }
void dm_haptics_apple_set_sink(int p, void (*sink)(const dm_haptic_state *)) { g_sinks[p] = sink; dm_haptics_route(p, sink || g_hap[p]); }
void dm_haptics_apple_controller(int p, GCController *c) { if (g_hap[p] == c) return; g_hap[p] = c; dm_haptics_route(p, c || g_sinks[p]); }

static int g_gc_presses[DM_PLAYERS], g_hid_presses, g_in_match = -1; static void (^g_meanwhile)(void);   // g_meanwhile: what the main thread does just when the game has a press of GameController's and the word of it is not posted yet
void dm_haptics_apple_pad_pressed(int p) { g_gc_presses[p]++; void (^go)(void) = g_meanwhile; g_meanwhile = nil; if (go) go(); }
void dm_haptics_apple_hid_pressed(uint64_t entry) { (void)entry; g_hid_presses++; }
void dm_haptics_set_in_match(int on) { g_in_match = on; }

// ---- What the game should read ----
static uint64_t dirs(int32_t lx, int32_t ly, int32_t rx, int32_t ry) {
    const int T = 0x4000; uint64_t b = 0;
    if (lx < -T) b |= 1 << 16; if (ly > T) b |= 1 << 17; if (lx > T) b |= 1 << 18; if (ly < -T) b |= 1 << 19;
    if (rx < -T) b |= 1 << 20; if (ry > T) b |= 1 << 21; if (rx > T) b |= 1 << 22; if (ry < -T) b |= 1 << 23;
    return b;
}
static void game_is_(int line, NSString *what, uint32_t npad, uint32_t style, uint64_t btn, int32_t lx, int32_t ly, int32_t rx, int32_t ry) {
    tc_pad g = tc_read(npad); uint64_t want = btn | dirs(lx, ly, rx, ry);
    int near = abs(g.lx - lx) <= 40 && abs(g.ly - ly) <= 40 && abs(g.rx - rx) <= 40 && abs(g.ry - ry) <= 40;   // 0.1% of the way
    ok_((g.style & 0x1f) == style && g.buttons == want && near, line, [NSString stringWithFormat:@"%@: player %u reads style 0x%x buttons 0x%07llx sticks %d,%d %d,%d; should be 0x%x 0x%07llx %d,%d %d,%d", what, npad + 1, g.style,
        (unsigned long long)g.buttons, g.lx, g.ly, g.rx, g.ry, style, (unsigned long long)want, lx, ly, rx, ry]);
}
#define GAME(what, npad, style, btn, lx, ly, rx, ry) game_is_(__LINE__, what, npad, style, btn, lx, ly, rx, ry)
#define GONE(what, npad) ok_(tc_read(npad).style == 0, __LINE__, [NSString stringWithFormat:@"%@: player %d should have no controller", what, (npad) + 1])
enum { F = 32767, D = 23170 };   // a full push, and one axis of a full diagonal (on the Switch's circle)
#define S2_NAME(b) ((const char *[]){"A","B","X","Y","LS","RS","L","R","ZL","ZR","+","-","Left","Up","Right","Down"}[b])

// ---- Controllers macOS reads itself (GameController) ----
@interface Btn : NSObject
@property (getter=isPressed) BOOL pressed; @property float value; @property (copy) id pressedChangedHandler; @property NSInteger preferredSystemGestureState; @property NSString *sfSymbolsName;   // nil: macOS has no picture of its own for it
@end
@implementation Btn
@end
@interface Axis : NSObject
@property float value;
@end
@implementation Axis
@end
@interface Stick : NSObject
@property Axis *xAxis, *yAxis; @property Btn *left, *right, *up, *down;
@end
@implementation Stick
- (instancetype)init { if ((self = [super init])) { _xAxis = [Axis new]; _yAxis = [Axis new]; _left = [Btn new]; _right = [Btn new]; _up = [Btn new]; _down = [Btn new]; } return self; }
@end
@class GC;
@interface Pad : NSObject
@property NSTimeInterval lastEventTimestamp; @property (weak) GC *controller; @property (copy) GCExtendedGamepadValueChangedHandler valueChangedHandler;
@property Btn *buttonA, *buttonB, *buttonX, *buttonY, *leftShoulder, *rightShoulder, *leftTrigger, *rightTrigger, *buttonMenu, *buttonOptions, *buttonHome, *leftThumbstickButton, *rightThumbstickButton;
@property Stick *dpad, *leftThumbstick, *rightThumbstick;
@end
@implementation Pad
@end
@interface Profile : NSObject
@property NSDictionary *buttons;
@end
@implementation Profile
@end
@interface GC : NSObject
@property NSString *productCategory, *vendorName; @property Pad *extendedGamepad; @property NSInteger playerIndex; @property Profile *physicalInputProfile; @property id motion, input, haptics, light;
@end
@implementation GC
@end
// One that keeps its reports for a queue of the game's (GCControllerLiveInput). macOS's word that some wait is said() here, so a report can be on its way while something else happens
@interface LiveState : NSObject
@property NSDictionary *buttons, *dpads; @property NSTimeInterval lastEventLatency;
@end
@implementation LiveState
@end
@interface Live : NSObject
@property dispatch_queue_t queue; @property NSInteger inputStateQueueDepth; @property (copy) void (^inputStateAvailableHandler)(id); @property NSMutableArray *waiting; @property LiveState *capture;
@end
@implementation Live
- (id)nextInputState { id s = _waiting.firstObject; if (s) [_waiting removeObjectAtIndex:0]; return s; }
- (void)report:(NSArray *)down stick:(float)x {
    LiveState *s = [LiveState new]; NSMutableDictionary *b = [NSMutableDictionary new]; for (NSString *k in down) { Btn *one = [Btn new]; one.pressed = YES; one.value = 1; b[k] = one; } Stick *l = [Stick new]; l.xAxis.value = x;
    s.buttons = b; s.dpads = @{GCInputLeftThumbstick: l, GCInputRightThumbstick: [Stick new], GCInputDirectionPad: [Stick new]}; if (!_waiting) _waiting = [NSMutableArray new]; [_waiting addObject:s]; _capture = s;
}
- (void)reportPad:(Pad *)g {   // the whole pad as it is now, each button under Apple's name for its place (GCInputNames.h)
    LiveState *s = [LiveState new]; Btn *(^as)(Btn *) = ^(Btn *b) { Btn *n = [Btn new]; n.value = b.value; n.pressed = b.pressed; return n; }; Stick *(^at)(Stick *) = ^(Stick *b) { Stick *n = [Stick new]; n.xAxis.value = b.xAxis.value; n.yAxis.value = b.yAxis.value;
        n.left.pressed = b.left.pressed; n.right.pressed = b.right.pressed; n.up.pressed = b.up.pressed; n.down.pressed = b.down.pressed; return n; };
    s.buttons = @{GCInputButtonA: as(g.buttonA), GCInputButtonB: as(g.buttonB), GCInputButtonX: as(g.buttonX), GCInputButtonY: as(g.buttonY), GCInputLeftShoulder: as(g.leftShoulder), GCInputRightShoulder: as(g.rightShoulder), GCInputLeftTrigger: as(g.leftTrigger),
        GCInputRightTrigger: as(g.rightTrigger), GCInputButtonMenu: as(g.buttonMenu), GCInputButtonOptions: as(g.buttonOptions), GCInputButtonHome: as(g.buttonHome), GCInputLeftThumbstickButton: as(g.leftThumbstickButton), GCInputRightThumbstickButton: as(g.rightThumbstickButton)};
    s.dpads = @{GCInputLeftThumbstick: at(g.leftThumbstick), GCInputRightThumbstick: at(g.rightThumbstick), GCInputDirectionPad: at(g.dpad)}; if (!_waiting) _waiting = [NSMutableArray new]; [_waiting addObject:s]; _capture = s;
}
- (void)said { if (_inputStateAvailableHandler) _inputStateAvailableHandler(self); }
@end
@interface Btn (Live)
- (id)pressedInput;
@end
@implementation Btn (Live)
- (id)pressedInput { return self; }
@end
static NSMutableArray *g_gc; static Live *g_next_live;   // g_next_live: the next controller has this
static NSArray *gc_list(id s, SEL c) { (void)s; (void)c; return [g_gc copy]; }
static BOOL gc_supports(id s, SEL c, IOHIDDeviceRef r) { (void)s; (void)c; return DEV(r).vid == 0x045e || DEV(r).vid == 0x054c || DEV(r).vid == 0x057e; }
#define REAL(c) ((GCController *)(id)(c))
static GC *gc_connect(NSString *category, NSString *name) {
    GC *c = [GC new]; Pad *g = [Pad new]; c.productCategory = category; c.vendorName = name; c.playerIndex = -1; g.controller = c;
    g.buttonA = [Btn new]; g.buttonB = [Btn new]; g.buttonX = [Btn new]; g.buttonY = [Btn new]; g.leftShoulder = [Btn new]; g.rightShoulder = [Btn new]; g.leftTrigger = [Btn new]; g.rightTrigger = [Btn new];
    g.buttonMenu = [Btn new]; g.buttonOptions = [Btn new]; g.buttonHome = [Btn new]; g.leftThumbstickButton = [Btn new]; g.rightThumbstickButton = [Btn new];
    g.dpad = [Stick new]; g.leftThumbstick = [Stick new]; g.rightThumbstick = [Stick new]; c.extendedGamepad = g;
    c.physicalInputProfile = [Profile new]; c.physicalInputProfile.buttons = @{GCInputButtonHome: g.buttonHome, GCInputButtonShare: [Btn new]}; c.input = g_next_live; g_next_live = nil;
    [g_gc addObject:c]; hidpad_gc_connected(REAL(c)); pads_changed(nil);
    return c;
}
static void gc_disconnect(GC *c) { [g_gc removeObject:c]; hidpad_gc_disconnected(REAL(c)); pads_changed(REAL(c)); }
static void gc_send(GC *c) { if (c.input) { [c.input reportPad:c.extendedGamepad]; [c.input said]; step(0); return; } if (c.extendedGamepad.valueChangedHandler) c.extendedGamepad.valueChangedHandler((GCExtendedGamepad *)(id)c.extendedGamepad, (GCControllerElement *)(id)c.extendedGamepad.buttonA); }
static void press(Btn *b, float v) { b.value = v; b.pressed = v > 0; }
static void push_to(Stick *s, float x, float y) { s.xAxis.value = x; s.yAxis.value = y; }

// live: the way the app reads them, from the reports a controller keeps for it (GCControllerLiveInput); 0: the way without that interface
static void t_gamecontroller(NSString *cat, NSString *name, int nintendo, const char *title, int live) {
    char t[96]; snprintf(t, sizeof t, "%s%s", title, live ? "" : ", read on the main thread"); section(strdup(t));
    if (live) g_next_live = [Live new];
    GC *c = gc_connect(cat, name); Pad *g = c.extendedGamepad; if (live) { step(0); OK(((Live *)c.input).queue && !g.valueChangedHandler, "read from its queue"); }
    GAME(@"at rest", 0, TC_FULLKEY, 0, 0, 0, 0, 0);
    OK(c.playerIndex == 0, "player light 1");
    // by place: the right button is the Switch's A. GameController's buttonA is the bottom one, but on Nintendo's own pads the one marked A
    struct { Btn *b; uint64_t to; NSString *n; } m[] = {
        {nintendo ? g.buttonA : g.buttonB, DM_BTN_A, @"right face button"}, {nintendo ? g.buttonB : g.buttonA, DM_BTN_B, @"bottom face button"},
        {nintendo ? g.buttonX : g.buttonY, DM_BTN_X, @"top face button"}, {nintendo ? g.buttonY : g.buttonX, DM_BTN_Y, @"left face button"},
        {g.leftShoulder, DM_BTN_L, @"L"}, {g.rightShoulder, DM_BTN_R, @"R"}, {g.leftTrigger, DM_BTN_ZL, @"ZL"}, {g.rightTrigger, DM_BTN_ZR, @"ZR"},
        {g.buttonMenu, DM_BTN_PLUS, @"+"}, {g.buttonOptions, DM_BTN_MINUS, @"-"}, {g.leftThumbstickButton, DM_BTN_LS, @"left stick click"}, {g.rightThumbstickButton, DM_BTN_RS, @"right stick click"},
        {g.dpad.left, DM_BTN_LEFT, @"left"}, {g.dpad.up, DM_BTN_UP, @"up"}, {g.dpad.right, DM_BTN_RIGHT, @"right"}, {g.dpad.down, DM_BTN_DOWN, @"down"} };
    uint64_t all = 0;
    for (size_t i = 0; i < sizeof m / sizeof *m; i++) {
        press(m[i].b, 1); gc_send(c); GAME(m[i].n, 0, TC_FULLKEY, m[i].to, 0, 0, 0, 0);
        press(m[i].b, 0); gc_send(c); GAME(([m[i].n stringByAppendingString:@" let go"]), 0, TC_FULLKEY, 0, 0, 0, 0, 0);
        all |= m[i].to;
    }
    for (size_t i = 0; i < sizeof m / sizeof *m; i++) press(m[i].b, 1); gc_send(c); GAME(@"every button at once", 0, TC_FULLKEY, all, 0, 0, 0, 0);
    for (size_t i = 0; i < sizeof m / sizeof *m; i++) press(m[i].b, 0); gc_send(c);
    press(g.leftTrigger, 0.2f); gc_send(c); GAME(@"a trigger resting a little in is not ZL", 0, TC_FULLKEY, 0, 0, 0, 0, 0);
    press(g.leftTrigger, 0.3f); gc_send(c); GAME(@"a trigger pulled 30% is ZL", 0, TC_FULLKEY, DM_BTN_ZL, 0, 0, 0, 0); press(g.leftTrigger, 0);
    press(g.buttonA, 1); gc_send(c); press(g.buttonA, 0); gc_send(c); GAME(@"a tap between two of the game's reads", 0, TC_FULLKEY, nintendo ? DM_BTN_A : DM_BTN_B, 0, 0, 0, 0); GAME(@"and only once", 0, TC_FULLKEY, 0, 0, 0, 0, 0);
    static const struct { float x, y; int32_t gx, gy; const char *n; } s[] = {{1, 0, F, 0, "right"}, {-1, 0, -F, 0, "left"}, {0, 1, 0, F, "up"}, {0, -1, 0, -F, "down"},
        {1, 1, D, D, "up-right in a square gate"}, {-.7071f, .7071f, -D, D, "up-left"}, {.7071f, -.7071f, D, -D, "down-right"}, {-1, -1, -D, -D, "down-left in a square gate"},
        {.05f, -.05f, 0, 0, "drift"}, {.5f, 0, 14563, 0, "half tilt (walk)"}, {0, -.55f, 0, -16384, "a crouch's half tilt"}, {.95f, .1f, 30967, 3260, "nearly straight"}};
    for (size_t i = 0; i < sizeof s / sizeof *s; i++) {
        push_to(g.leftThumbstick, s[i].x, s[i].y); gc_send(c); GAME(([NSString stringWithFormat:@"left stick %s", s[i].n]), 0, TC_FULLKEY, 0, s[i].gx, s[i].gy, 0, 0); push_to(g.leftThumbstick, 0, 0);
        push_to(g.rightThumbstick, s[i].x, s[i].y); gc_send(c); GAME(([NSString stringWithFormat:@"right stick %s", s[i].n]), 0, TC_FULLKEY, 0, 0, 0, s[i].gx, s[i].gy); push_to(g.rightThumbstick, 0, 0);
    }
    gc_send(c); tc_vibrate(0, 1, .5f);
    OK(g_hap[0] == REAL(c) && g_felt[0].motor[0].amplitude_low == 1 && g_felt[0].motor[1].amplitude_low == .5f, "rumble reaches this controller, left and right");
    tc_vibrate(0, 0, 0); OK(g_felt[0].motor[0].amplitude_low == 0, "rumble stops");
    // Pulled out in mid-press, and back
    press(g.leftShoulder, 1); push_to(g.leftThumbstick, 1, 0); gc_send(c); GAME(@"running with L held", 0, TC_FULLKEY, DM_BTN_L, F, 0, 0, 0);
    gc_disconnect(c); GAME(@"disconnected in mid-press: nothing stays pressed", 0, TC_FULLKEY, 0, 0, 0, 0, 0);
    if (live) g_next_live = [Live new];
    c = gc_connect(cat, name); press(c.extendedGamepad.rightShoulder, 1); gc_send(c); GAME(@"back: player 1 again", 0, TC_FULLKEY, DM_BTN_R, 0, 0, 0, 0);
    gc_disconnect(c); (void)tc_read(0);
}

static void t_live(void) {
    section("GameController's reports on a queue of their own: order, taps, losing the focus, unplugging");
    Live *in = g_next_live = [Live new]; GC *c = gc_connect(@"DualSense", @"DualSense Wireless Controller"); step(0); GAME(@"at rest", 0, TC_FULLKEY, 0, 0, 0, 0, 0);
    OK(in.inputStateQueueDepth == 20 && in.queue && !c.extendedGamepad.valueChangedHandler, "read from its queue"); const int before = g_gc_presses[0];
    [in report:@[GCInputButtonB] stick:0]; [in said]; GAME(@"a press reaches the game before the main thread has looked", 0, TC_FULLKEY, DM_BTN_A, 0, 0, 0, 0); OK(g_gc_presses[0] == before + 1, "and the rumble's pairing hears of it");
    [in report:@[] stick:0]; [in said]; (void)tc_read(0); step(0); GAME(@"let go", 0, TC_FULLKEY, 0, 0, 0, 0, 0);
    [in report:@[GCInputButtonA] stick:1]; [in report:@[] stick:1]; [in said]; GAME(@"a tap between two looks, while running", 0, TC_FULLKEY, DM_BTN_B, F, 0, 0, 0); GAME(@"once", 0, TC_FULLKEY, 0, F, 0, 0, 0);
    // The window loses the focus with a press on its way
    [in report:@[GCInputButtonB] stick:1]; g_in.pad_on = 0; pads_release(); [in said]; step(0); GAME(@"the focus went first: the report behind it presses nothing", 0, TC_FULLKEY, 0, 0, 0, 0, 0);
    [in report:@[GCInputButtonB] stick:1]; [in said]; step(0); GAME(@"nor the next", 0, TC_FULLKEY, 0, 0, 0, 0, 0); [in report:@[GCInputLeftShoulder] stick:0]; g_in.pad_on = 1; pads_reread(); step(0); GAME(@"the focus is back: as it is held now", 0, TC_FULLKEY, DM_BTN_L, 0, 0, 0, 0);
    [in report:@[] stick:0]; [in said]; step(0); (void)tc_read(0);
    // Reassigned with a button held: it joins again only after that is let go
    [in report:@[GCInputButtonB] stick:0]; [in said]; pads_reassign(); step(0); OK(pad_slot_of(&g_slots, (__bridge const void *)c) < 0, "reassigned with A held: not in yet"); OK(!tc_read(0).buttons, "nothing pressed"); [in report:@[] stick:0]; [in said]; step(0);
    [in report:@[GCInputButtonB] stick:0]; [in said]; step(0); OK(pad_slot_of(&g_slots, (__bridge const void *)c) == 0, "pressed anew: in"); GAME(@"with that press", 0, TC_FULLKEY, DM_BTN_A, 0, 0, 0, 0);
    // The same with a quick tap: down and up again before the main thread has looked. The game gets the press all the same, once, and then nothing
    pads_reassign(); step(0); (void)tc_read(0); [in report:@[] stick:0]; [in said]; step(0); OK(pad_slot_of(&g_slots, (__bridge const void *)c) < 0, "reassigned: not in yet");
    [in report:@[GCInputButtonX] stick:0]; [in report:@[] stick:0]; [in said]; OK(!tc_read(0).buttons, "nobody's press yet"); step(0); OK(pad_slot_of(&g_slots, (__bridge const void *)c) == 0, "a quick tap: in");
    GAME(@"with that press, though it is over", 0, TC_FULLKEY, DM_BTN_Y, 0, 0, 0, 0); GAME(@"once", 0, TC_FULLKEY, 0, 0, 0, 0, 0); [in report:@[GCInputButtonB] stick:0]; [in said]; step(0); GAME(@"and it plays", 0, TC_FULLKEY, DM_BTN_A, 0, 0, 0, 0);
    // Unplugged with a press held and one on its way
    [in report:@[GCInputButtonX] stick:1]; gc_disconnect(c); [in said]; step(0); OK(!tc_read(0).buttons && !tc_read(0).lx && !g_gcpads.count, "unplugged: nothing stays pressed, nothing comes after"); g_press_to_join = 0; tc_reset(1); pad_slots_reset(&g_slots);
}

// ---- Switch 2 controllers over Bluetooth: a fake one answers the whole pairing, as the notes in switch2_proto.h describe ----
@interface Char : NSObject
@property CBUUID *UUID; @property NSData *value;
@end
@implementation Char
@end
@interface Svc : NSObject
@property NSArray *characteristics;
@end
@implementation Svc
@end
@interface S2 : NSObject
@property NSUUID *identifier; @property (weak) id delegate; @property NSArray *services; @property NSInteger state; @property BOOL canSendWriteWithoutResponse;
@property int pid; @property uint32_t ms, buttons; @property int lx, ly, rx, ry; @property int16_t gyro; @property uint8_t led; @property BOOL thirdParty, bonded; @property NSMutableArray<NSData *> *rumble;
@property Char *wr, *rsp, *inp, *vib, *vc, *side;
@end
@implementation S2
- (Char *)ch:(const char *)u { Char *c = [Char new]; c.UUID = [CBUUID UUIDWithString:@(u)]; return c; }
- (instancetype)initPid:(int)pid {
    if ((self = [super init])) {
        _pid = pid; _identifier = [NSUUID UUID]; _state = CBPeripheralStateConnected; _canSendWriteWithoutResponse = YES; _rumble = [NSMutableArray new];
        int r = pid == S2_PID_JOYCON_R; _wr = [self ch:S2_UUID_CMD_WR]; _rsp = [self ch:S2_UUID_CMD_RSP]; _inp = [self ch:S2_UUID_INPUT];
        _vib = [self ch:pid == S2_PID_PRO ? S2_UUID_VIB_PRO : r ? S2_UUID_VIB_JOYCON_R : S2_UUID_VIB_JOYCON_L];
        _vc = [self ch:r ? S2_UUID_VC_JOYCON_R : S2_UUID_VC_JOYCON_L]; _side = [self ch:r ? S2_UUID_SIDE_JOYCON_R : S2_UUID_SIDE_JOYCON_L];
        Svc *s = [Svc new]; s.characteristics = pid == S2_PID_PRO ? @[_inp, _wr, _rsp, _vib] : @[_inp, _wr, _rsp, _vib, _vc, _side]; _services = @[s];
        [self rest];
    }
    return self;
}
- (void)rest { _buttons = 0; _lx = _ly = _rx = _ry = 0; }
- (CBPeripheral *)me { return (CBPeripheral *)(id)self; }
- (void)discoverServices:(id)x { (void)x; [_delegate peripheral:self.me didDiscoverServices:nil]; }
- (void)discoverCharacteristics:(id)x forService:(id)s { (void)x; [_delegate peripheral:self.me didDiscoverCharacteristicsForService:s error:nil]; }
- (void)setNotifyValue:(BOOL)on forCharacteristic:(id)c { (void)on; [_delegate peripheral:self.me didUpdateNotificationStateForCharacteristic:c error:nil]; }
- (void)give:(NSData *)d on:(Char *)c { c.value = d; [_delegate peripheral:self.me didUpdateValueForCharacteristic:(CBCharacteristic *)(id)c error:nil]; }
- (void)writeValue:(NSData *)d forCharacteristic:(id)c type:(NSInteger)t {
    (void)t; const uint8_t *b = d.bytes;
    if (c == _vib) { [_rumble addObject:d]; return; }
    if (c == _wr && _thirdParty) return;   // answers only on the console's channel
    if (c == _vc) b += S2_VC_PREFIX;
    if (b[0] == S2_CMD_LEDS) _led = b[8];
    if (b[0] == S2_CMD_PAIR && b[3] == S2_SUB_PAIR_DONE) _bonded = YES;
    uint8_t r[16 + 0x80] = {b[0], 1}; size_t n = 8;
    if (b[0] == S2_CMD_MEMORY) {
        uint8_t len = b[8], *q = r + 16; uint32_t at = s2_u32(b + 12); memcpy(r + 8, b + 8, 8); n = 16u + len; memset(q, 0xff, len);
        if (at == S2_ADDR_INFO) { memset(q, 0, len); memcpy(q + 2, "TESTSERIAL0000", 14); q[18] = 0x7e; q[19] = 0x05; q[20] = (uint8_t)_pid; q[21] = (uint8_t)(_pid >> 8); }
        else if (at == S2_ADDR_GYRO_CAL) memset(q, 0, len);
        else if (at == S2_ADDR_STICK1 || at == S2_ADDR_STICK2) {   // dead zone 160, rest 2000/2100, travel 1500 every way
            memset(q, 0, len); q[0] = 1; uint32_t dz = 160 | 160 << 12, rest = 2000 | 2100 << 12, tr = 1500 | 1500 << 12;
            memcpy(q + 7, &dz, 3); memcpy(q + 0x28, &rest, 3); memcpy(q + 0x2b, &tr, 3); memcpy(q + 0x2e, &tr, 3);
        }
    }
    [self give:[NSData dataWithBytes:r length:n] on:_rsp];
}
- (void)send {
    step(15 * MS); _ms += 15;
    uint8_t d[63] = {0}; uint32_t b = _buttons | 0xE0000000u, l = (uint32_t)(2000 + _lx) | (uint32_t)(2100 + _ly) << 12, r = (uint32_t)(2000 + _rx) | (uint32_t)(2100 + _ry) << 12; int16_t raw[6] = {0, 0, 4096, 0, 0, _gyro};
    memcpy(d, &_ms, 4); memcpy(d + 4, &b, 4); memcpy(d + 10, &l, 3); memcpy(d + 13, &r, 3); memcpy(d + 0x30, raw, 12);
    [self give:[NSData dataWithBytes:d length:63] on:_inp];
}
@end
@interface Central : NSObject
@end
@implementation Central
- (NSInteger)state { return CBManagerStatePoweredOff; }   // its scan is not part of this (t_pad_switch2_apple.m)
- (void)connectPeripheral:(S2 *)p options:(id)o { (void)o; [g_delegate centralManager:(CBCentralManager *)(id)self didConnectPeripheral:p.me]; }
- (void)cancelPeripheralConnection:(S2 *)p { [g_delegate centralManager:(CBCentralManager *)(id)self didDisconnectPeripheral:p.me error:nil]; }
@end
static const uint8_t HOST[6] = {1, 2, 3, 4, 5, 6};
static void s2_advertise(S2 *p, const uint8_t *host) {   // host NULL: Sync held
    uint8_t a[26] = {0x53, 0x05}; a[5] = 0x7e; a[6] = 0x05; a[7] = (uint8_t)p.pid; a[8] = (uint8_t)(p.pid >> 8); if (host) memcpy(a + 12, host, 6);
    [g_delegate centralManager:g_central didDiscoverPeripheral:p.me advertisementData:@{CBAdvertisementDataManufacturerDataKey: [NSData dataWithBytes:a length:sizeof a]} RSSI:@-40];
}
static S2 *s2_connect(int pid) { step(4000 * MS); S2 *p = [[S2 alloc] initPid:pid]; s2_advertise(p, HOST); if (g_sessions[p.identifier]) [p send]; return p; }
static void s2_disconnect(S2 *p) { [g_delegate centralManager:g_central didDisconnectPeripheral:p.me error:nil]; }
static void s2_buzz(S2 *p, int n) { for (int i = 0; i < n; i++) { step(15 * MS); [g_sessions[p.identifier] rumbleTick]; } }
static int s2_buzzing(S2 *p) { const uint8_t *b = p.rumble.lastObject.bytes; if (!b) return 0; for (int i = 0; i < 3; i++) { const uint8_t *s = b + 2 + 5 * i; uint64_t x = 0; memcpy(&x, s, 5); if (x >> 10 & 0x3ff || x >> 30 & 0x3ff) return 1; } return 0; }

typedef struct { uint32_t raw; uint64_t to; } rawmap;
static const rawmap S2_ALL[] = {{S2_A, DM_BTN_A}, {S2_B, DM_BTN_B}, {S2_X, DM_BTN_X}, {S2_Y, DM_BTN_Y}, {S2_L, DM_BTN_L}, {S2_R, DM_BTN_R}, {S2_ZL, DM_BTN_ZL}, {S2_ZR, DM_BTN_ZR}, {S2_PLUS, DM_BTN_PLUS}, {S2_MINUS, DM_BTN_MINUS},
    {S2_LSTICK, DM_BTN_LS}, {S2_RSTICK, DM_BTN_RS}, {S2_LEFT, DM_BTN_LEFT}, {S2_UP, DM_BTN_UP}, {S2_RIGHT, DM_BTN_RIGHT}, {S2_DOWN, DM_BTN_DOWN}, {S2_HOME, 0}, {S2_CAPTURE, 0}, {S2_C, 0}, {S2_GL, 0}, {S2_GR, 0}};
#define S2_LEFT_HALF (S2_LEFT | S2_UP | S2_RIGHT | S2_DOWN | S2_L | S2_ZL | S2_MINUS | S2_LSTICK | S2_SL_L | S2_SR_L)
#define N(a) (sizeof(a) / sizeof *(a))
static void t_switch2_pro(void) {
    section("Switch 2 Pro Controller (Bluetooth): pairing, buttons, sticks, rumble, gyro");
    S2 *other = [[S2 alloc] initPid:S2_PID_PRO]; uint8_t elsewhere[6] = {9, 9, 9, 9, 9, 9}; s2_advertise(other, elsewhere); OK(!g_sessions[other.identifier], "a controller waking for a Switch 2 nearby is left alone");
    S2 *p = [[S2 alloc] initPid:S2_PID_PRO]; g_ui = UI_NONE; GC *plays = gc_connect(@"Xbox One", @"Xbox Wireless Controller"); pads_match_sync(); s2_advertise(p, NULL); OK(!g_sessions[p.identifier] && !p.bonded, "Sync held on a new one while another plays: left alone"); gc_disconnect(plays); tc_reset(1); pad_slots_reset(&g_slots); step(4000 * MS);
    g_ui = UI_GUIDE; pads_match_sync(); s2_advertise(p, NULL); g_ui = UI_NONE; pads_match_sync(); OK(g_sessions[p.identifier].live && p.bonded, "with the guide open, Sync held: paired and playing"); [p send]; OK(p.led == 1, "player light 1");
    GAME(@"at rest", 0, TC_FULLKEY, 0, 0, 0, 0, 0);
    for (size_t i = 0; i < N(S2_ALL); i++) { p.buttons = S2_ALL[i].raw; [p send]; GAME(([NSString stringWithFormat:@"raw button 0x%x", S2_ALL[i].raw]), 0, TC_FULLKEY, S2_ALL[i].to, 0, 0, 0, 0); p.buttons = 0; [p send]; GAME(@"let go", 0, TC_FULLKEY, 0, 0, 0, 0, 0); }
    OK(g_shots == 1, "the Capture button takes one screenshot (%d)", g_shots);
    static const struct { int x, y; int32_t gx, gy; } s[] = {{1500, 0, F, 0}, {-1500, 0, -F, 0}, {0, 1500, 0, F}, {0, -1500, 0, -F}, {1100, 1100, D, D}, {-1100, 1100, -D, D}, {1100, -1100, D, -D}, {-1500, -1500, -D, -D}, {60, -60, 0, 0}, {750, 0, 14430, 0}, {1700, 0, F, 0}};
    for (size_t i = 0; i < N(s); i++) {
        p.lx = s[i].x; p.ly = s[i].y; [p send]; GAME(([NSString stringWithFormat:@"left stick %d,%d", s[i].x, s[i].y]), 0, TC_FULLKEY, 0, s[i].gx, s[i].gy, 0, 0); [p rest];
        p.rx = s[i].x; p.ry = s[i].y; [p send]; GAME(([NSString stringWithFormat:@"right stick %d,%d", s[i].x, s[i].y]), 0, TC_FULLKEY, 0, 0, 0, s[i].gx, s[i].gy); [p rest];
    }
    [p send]; [p.rumble removeAllObjects]; tc_vibrate(0, 1, 1); s2_buzz(p, 4); OK(s2_buzzing(p), "rumble goes out"); tc_vibrate(0, 0, 0); s2_buzz(p, 8); OK(!s2_buzzing(p), "and stops"); NSUInteger k = p.rumble.count; s2_buzz(p, 5); OK(p.rumble.count == k, "then silence costs nothing");
    for (int i = 0; i < 4; i++) { p.gyro = (int16_t)(900 + i * 300); [p send]; } OK(tc_gyro_live(0), "its gyro reaches the game"); p.gyro = 0;
    p.buttons = S2_R | S2_A; p.lx = 1500; [p send]; GAME(@"held", 0, TC_FULLKEY, DM_BTN_R | DM_BTN_A, F, 0, 0, 0); s2_disconnect(p); GAME(@"link lost in mid-press: nothing stays pressed", 0, TC_FULLKEY, 0, 0, 0, 0, 0);
    p = s2_connect(S2_PID_PRO); OK(!p.bonded, "a paired one wakes with a button press, no Sync"); p.buttons = S2_X; [p send]; GAME(@"back: player 1", 0, TC_FULLKEY, DM_BTN_X, 0, 0, 0, 0); s2_disconnect(p); (void)tc_read(0);
}
static void t_switch2_joycons(void) {
    section("Switch 2 Joy-Con pair: buttons, sticks, rumble by side");
    S2 *l = s2_connect(S2_PID_JOYCON_L), *r = s2_connect(S2_PID_JOYCON_R);
    GAME(@"a left and a right one make one pair", 0, TC_DUAL, 0, 0, 0, 0, 0); GONE(@"pair", 1);
    for (size_t i = 0; i < N(S2_ALL); i++) {
        S2 *p = S2_ALL[i].raw & (S2_LEFT_HALF | S2_CAPTURE | S2_GL) ? l : r; p.buttons = S2_ALL[i].raw; [p send]; GAME(([NSString stringWithFormat:@"raw button 0x%x", S2_ALL[i].raw]), 0, TC_DUAL, S2_ALL[i].to, 0, 0, 0, 0); p.buttons = 0; [p send]; GAME(@"let go", 0, TC_DUAL, 0, 0, 0, 0, 0); }
    l.lx = -1500; [l send]; r.ry = 1500; [r send]; GAME(@"left stick left, right stick up", 0, TC_DUAL, 0, -F, 0, 0, F); l.lx = 0; r.ry = 0; [l send]; [r send];
    l.lx = 40; r.ry = -40; [l send]; [r send]; GAME(@"drift", 0, TC_DUAL, 0, 0, 0, 0, 0); [l rest]; [r rest]; [l send]; [r send];
    tc_vibrate(0, 1, 0); s2_buzz(l, 4); s2_buzz(r, 4); OK(s2_buzzing(l) && !s2_buzzing(r), "the left motor buzzes the left Joy-Con only"); tc_vibrate(0, 0, 0); s2_buzz(l, 8); s2_buzz(r, 8); OK(!s2_buzzing(l), "and stops");
    // One half's battery runs out in a match, and comes back
    l.buttons = S2_ZL; [l send]; (void)tc_read(0); s2_disconnect(l); tc_pad g = tc_read(0); OK(!(g.buttons & DM_BTN_ZL) && g.style, "the left one drops: its ZL is let go, player 1 stays");
    l = s2_connect(S2_PID_JOYCON_L); l.buttons = S2_UP; [l send]; GAME(@"it comes back into the pair", 0, TC_DUAL, DM_BTN_UP, 0, 0, 0, 0); l.buttons = 0; [l send]; GAME(@"let go", 0, TC_DUAL, 0, 0, 0, 0, 0);
    section("Switch 2 Joy-Cons: SL + SR held 3 s splits a pair into two players, L + R joins them");
    r.buttons = S2_SL_R | S2_SR_R; for (int i = 0; i < 150; i++) [r send]; GONE(@"2.2 s is not enough", 1); for (int i = 0; i < 60; i++) [r send]; r.buttons = 0; [r send]; [l send]; (void)tc_read(0); (void)tc_read(1);
    GAME(@"the left one alone is player 1", 0, TC_LEFT, 0, 0, 0, 0, 0); GAME(@"the right one alone is player 2", 1, TC_RIGHT, 0, 0, 0, 0, 0);
    // Sideways: the console hands the game the Joy-Con's own buttons and stick, upright, and the game turns them (hold type 1)
    static const rawmap L1[] = {{S2_LEFT, DM_BTN_LEFT}, {S2_UP, DM_BTN_UP}, {S2_RIGHT, DM_BTN_RIGHT}, {S2_DOWN, DM_BTN_DOWN}, {S2_SL_L, DM_BTN_LSL}, {S2_SR_L, DM_BTN_LSR}, {S2_MINUS, DM_BTN_MINUS}, {S2_LSTICK, DM_BTN_LS}, {S2_L, DM_BTN_L}, {S2_ZL, DM_BTN_ZL}};
    static const rawmap R1[] = {{S2_A, DM_BTN_A}, {S2_B, DM_BTN_B}, {S2_X, DM_BTN_X}, {S2_Y, DM_BTN_Y}, {S2_SL_R, DM_BTN_RSL}, {S2_SR_R, DM_BTN_RSR}, {S2_PLUS, DM_BTN_PLUS}, {S2_RSTICK, DM_BTN_RS}, {S2_R, DM_BTN_R}, {S2_ZR, DM_BTN_ZR}};
    for (size_t i = 0; i < N(L1); i++) { l.buttons = L1[i].raw; [l send]; GAME(([NSString stringWithFormat:@"left alone 0x%x", L1[i].raw]), 0, TC_LEFT, L1[i].to, 0, 0, 0, 0); l.buttons = 0; [l send];
                                         r.buttons = R1[i].raw; [r send]; GAME(([NSString stringWithFormat:@"right alone 0x%x", R1[i].raw]), 1, TC_RIGHT, R1[i].to, 0, 0, 0, 0); r.buttons = 0; [r send]; }
    l.ly = 1500; [l send]; GAME(@"left alone, stick to its top", 0, TC_LEFT, 0, 0, F, 0, 0); [l rest]; [l send]; r.rx = -1500; [r send]; GAME(@"right alone, stick to its left", 1, TC_RIGHT, 0, 0, 0, -F, 0); [r rest]; [r send];
    OK(l.led == 1 && r.led == 3, "lights: player 1 and player 2"); 
    l.buttons = S2_L; r.buttons = S2_R; for (int i = 0; i < 110; i++) { [l send]; [r send]; } l.buttons = r.buttons = 0; [l send]; [r send]; (void)tc_read(0);
    GAME(@"L + R held: one pair again", 0, TC_DUAL, 0, 0, 0, 0, 0); GONE(@"joined", 1);
    s2_disconnect(l); s2_disconnect(r); tc_reset(1);
    section("Switch 2 Joy-Con made by another company (answers only on the console's channel)");
    S2 *t = [[S2 alloc] initPid:S2_PID_JOYCON_R]; t.thirdParty = YES; step(4000 * MS); s2_advertise(t, HOST); step(2100 * MS);
    OK(g_sessions[t.identifier].live, "connects through the other channel");
    uint8_t d[63] = {0}; d[2] = 0x02; uint32_t st = 2048 | 2048 << 12; memcpy(d + 5, &st, 3); [t give:[NSData dataWithBytes:d length:63] on:t.side]; GAME(@"its A", 0, TC_RIGHT, DM_BTN_A, 0, 0, 0, 0);
    d[2] = 0; d[3] = 0x80; [t give:[NSData dataWithBytes:d length:63] on:t.side]; GAME(@"its SL", 0, TC_RIGHT, DM_BTN_RSL, 0, 0, 0, 0);
    s2_disconnect(t); tc_reset(1);
}

// ---- Switch 1 Joy-Cons over Bluetooth ----
static long g_loc = 100;
static Dev *dev_new(int vid, int pid, NSString *name, NSString *transport) { Dev *d = [Dev new]; d.vid = vid; d.pid = pid; d.name = name; d.transport = transport; d.loc = ++g_loc; d.out = [NSMutableArray new]; return d; }
static void dev_report(Dev *d, const uint8_t *r, size_t n) { if (!d.cb) return; memcpy(d.buf, r, n); d.cb(d.ctx, kIOReturnSuccess, NULL, kIOHIDReportTypeInput, r[0], d.buf, (CFIndex)n, 0); }
static uint8_t g_count;
static void nin_report(Dev *d, uint32_t b, int lx, int ly, int rx, int ry) {   // report 0x30, sticks from a rest of 2000/2100
    step(15 * MS); uint8_t r[64] = {0x30, ++g_count, 0x8e, (uint8_t)b, (uint8_t)(b >> 8), (uint8_t)(b >> 16)};
    int v[4] = {2000 + lx, 2100 + ly, 2000 + rx, 2100 + ry};
    for (int s = 0; s < 2; s++) { r[6 + 3 * s] = (uint8_t)v[2 * s]; r[7 + 3 * s] = (uint8_t)(v[2 * s] >> 8 | v[2 * s + 1] << 4); r[8 + 3 * s] = (uint8_t)(v[2 * s + 1] >> 4); }
    for (int k = 0; k < 3; k++) { r[13 + 12 * k + 5] = 0x10; r[13 + 12 * k + 6] = 3; }   // 1 G on z, a still gyro
    dev_report(d, r, d.pid == 0x2009 ? 64 : 49);
}
static void nin_calibration(Dev *d) {   // the factory's stick calibration: rest 2000/2100, 1400 every way
    uint8_t r[64] = {0x21, 0}; r[13] = 0x90; r[14] = 0x10; r[15] = 0x3d; r[16] = 0x60; r[19] = 18;
    uint32_t c = 2000 | 2100 << 12, w = 1400 | 1400 << 12, blk[6] = {w, c, w, c, w, w}; for (int i = 0; i < 6; i++) memcpy(r + 20 + 3 * i, &blk[i], 3); dev_report(d, r, 49);
}
enum { J_Y = 1, J_X = 2, J_B = 4, J_A = 8, J_SRR = 0x10, J_SLR = 0x20, J_R = 0x40, J_ZR = 0x80, J_MINUS = 0x100, J_PLUS = 0x200, J_RS = 0x400, J_LS = 0x800, J_HOME = 0x1000, J_CAP = 0x2000,
       J_DOWN = 0x10000, J_UP = 0x20000, J_RIGHT = 0x40000, J_LEFT = 0x80000, J_SRL = 0x100000, J_SLL = 0x200000, J_L = 0x400000, J_ZL = 0x800000 };
static const rawmap J_ALL[] = {{J_A, DM_BTN_A}, {J_B, DM_BTN_B}, {J_X, DM_BTN_X}, {J_Y, DM_BTN_Y}, {J_R, DM_BTN_R}, {J_ZR, DM_BTN_ZR}, {J_PLUS, DM_BTN_PLUS}, {J_RS, DM_BTN_RS},
    {J_DOWN, DM_BTN_DOWN}, {J_UP, DM_BTN_UP}, {J_RIGHT, DM_BTN_RIGHT}, {J_LEFT, DM_BTN_LEFT}, {J_L, DM_BTN_L}, {J_ZL, DM_BTN_ZL}, {J_MINUS, DM_BTN_MINUS}, {J_LS, DM_BTN_LS}};
static Dev *jc_connect(int right) { Dev *d = dev_new(0x057e, right ? 0x2007 : 0x2006, right ? @"Joy-Con (R)" : @"Joy-Con (L)", @"Bluetooth"); jc1_found(NULL, 0, NULL, (__bridge IOHIDDeviceRef)d); step(600 * MS); nin_calibration(d); nin_report(d, 0, 0, 0, 0, 0); step(0); return d; }
static void jc_disconnect(Dev *d) { jc1_removed(NULL, 0, NULL, (__bridge IOHIDDeviceRef)d); step(0); OK(d.opened == 0, "the device is closed again"); }
static int dev_light(Dev *d) { for (NSData *o in d.out.reverseObjectEnumerator) { const uint8_t *b = o.bytes; if (b[0] == 1 && b[10] == JC1_SUB_LEDS) return b[11]; } return -1; }
static int dev_buzz(Dev *d, void (*tick)(void)) { [d.out removeAllObjects]; step(15 * MS); tick(); for (NSData *o in d.out) { const uint8_t *b = o.bytes; if (b[0] == 0x10) return memcmp(b + 2, jc1_neutral_rumble, 4) != 0 || memcmp(b + 6, jc1_neutral_rumble + 4, 4) != 0; } return 0; }
static void t_joycons(void) {
    section("Switch 1 Joy-Con pair: buttons, sticks, rumble by side, lights");
    Dev *l = jc_connect(0), *r = jc_connect(1);
    OK(dev_light(l) == 0xF0, "before the first press all four lights flash");
    nin_report(r, J_A, 0, 0, 0, 0); GAME(@"the first press joins as player 1", 0, TC_DUAL, DM_BTN_A, 0, 0, 0, 0); nin_report(r, 0, 0, 0, 0, 0); GAME(@"let go", 0, TC_DUAL, 0, 0, 0, 0, 0); GONE(@"pair", 1);
    OK(dev_light(l) == 1 && dev_light(r) == 1, "both show player 1");
    for (size_t i = 0; i < N(J_ALL); i++) { Dev *d = i < 8 ? r : l; nin_report(d, J_ALL[i].raw, 0, 0, 0, 0); GAME(([NSString stringWithFormat:@"raw button 0x%x", J_ALL[i].raw]), 0, TC_DUAL, J_ALL[i].to, 0, 0, 0, 0); nin_report(d, 0, 0, 0, 0, 0); GAME(@"let go", 0, TC_DUAL, 0, 0, 0, 0, 0); }
    nin_report(l, 0, 1400, 0, 0, 0); nin_report(r, 0, 0, 0, 0, -1400); GAME(@"left stick right, right stick down", 0, TC_DUAL, 0, F, 0, 0, -F);
    nin_report(l, 0, 1400, 1400, 0, 0); nin_report(r, 0, 0, 0, 700, 0); GAME(@"left stick diagonal, right stick half", 0, TC_DUAL, 0, D, D, 15150, 0);
    nin_report(l, 0, 60, -60, 0, 0); nin_report(r, 0, 0, 0, -60, 60); GAME(@"drift", 0, TC_DUAL, 0, 0, 0, 0, 0);
    tc_vibrate(0, 0, 1); OK(dev_buzz(r, jc1_rumble_tick), "the right motor buzzes the right Joy-Con"); tc_vibrate(0, 0, 1); OK(!dev_buzz(l, jc1_rumble_tick), "and not the left"); tc_vibrate(0, 0, 0); for (int i = 0; i < 5; i++) dev_buzz(r, jc1_rumble_tick); OK(!dev_buzz(r, jc1_rumble_tick), "and stops");
    nin_report(l, J_ZL, -1400, 0, 0, 0); (void)tc_read(0); jc_disconnect(l); tc_pad g = tc_read(0); OK(g.style && !(g.buttons & DM_BTN_ZL) && g.lx == 0, "the left one drops in mid-press: nothing of it stays pressed");
    l = jc_connect(0); nin_report(l, J_UP, 0, 0, 0, 0); GAME(@"it comes back into the pair", 0, TC_DUAL, DM_BTN_UP, 0, 0, 0, 0); nin_report(l, 0, 0, 0, 0, 0); (void)tc_read(0);
    section("Switch 1 Joy-Cons one each, sideways: SL + SR splits, L + R joins");
    for (int i = 0; i < 215; i++) nin_report(l, J_SLL | J_SRL, 0, 0, 0, 0); nin_report(l, 0, 0, 0, 0, 0); nin_report(r, 0, 0, 0, 0, 0); (void)tc_read(0); (void)tc_read(1);
    GAME(@"the right one stays player 1", 0, TC_RIGHT, 0, 0, 0, 0, 0); GAME(@"the left one is player 2", 1, TC_LEFT, 0, 0, 0, 0, 0);
    static const rawmap LS[] = {{J_DOWN, DM_BTN_DOWN}, {J_UP, DM_BTN_UP}, {J_RIGHT, DM_BTN_RIGHT}, {J_LEFT, DM_BTN_LEFT}, {J_SLL, DM_BTN_LSL}, {J_SRL, DM_BTN_LSR}, {J_MINUS, DM_BTN_MINUS}, {J_LS, DM_BTN_LS}}, RS[] = {{J_A, DM_BTN_A}, {J_B, DM_BTN_B}, {J_X, DM_BTN_X}, {J_Y, DM_BTN_Y}, {J_SLR, DM_BTN_RSL}, {J_SRR, DM_BTN_RSR}, {J_PLUS, DM_BTN_PLUS}, {J_RS, DM_BTN_RS}};
    for (size_t i = 0; i < 8; i++) { nin_report(l, LS[i].raw, 0, 0, 0, 0); GAME(([NSString stringWithFormat:@"left alone 0x%x", LS[i].raw]), 1, TC_LEFT, LS[i].to, 0, 0, 0, 0); nin_report(l, 0, 0, 0, 0, 0); nin_report(r, RS[i].raw, 0, 0, 0, 0); GAME(([NSString stringWithFormat:@"right alone 0x%x", RS[i].raw]), 0, TC_RIGHT, RS[i].to, 0, 0, 0, 0); nin_report(r, 0, 0, 0, 0, 0); }
    nin_report(l, 0, 0, 1400, 0, 0); GAME(@"left alone, stick to its top", 1, TC_LEFT, 0, 0, F, 0, 0); nin_report(l, 0, 0, 0, 0, 0);
    for (int i = 0; i < 110; i++) { nin_report(l, J_L, 0, 0, 0, 0); nin_report(r, J_R, 0, 0, 0, 0); } nin_report(l, 0, 0, 0, 0, 0); nin_report(r, 0, 0, 0, 0, 0); (void)tc_read(0);
    GAME(@"L + R held: one pair, player 1", 0, TC_DUAL, 0, 0, 0, 0, 0); GONE(@"joined", 1);
    jc_disconnect(l); jc_disconnect(r); tc_reset(1);
}

// ---- Controllers read as plain USB / Bluetooth gamepads ----
static NSArray *elements(int buttons, int nintendo, int triggers) {
    Elem *top = [Elem new]; top.page = 1; top.usage = 5; NSMutableArray *a = [NSMutableArray new];
    Elem *(^add)(uint32_t, uint32_t, CFIndex, uint32_t, int) = ^(uint32_t page, uint32_t usage, CFIndex max, uint32_t rep, int out) { Elem *e = [Elem new]; e.page = page; e.usage = usage; e.max = max; e.report = rep; e.output = out; e.bits = max > 255 ? 16 : max > 15 ? 8 : max > 1 ? 4 : 1; e.parent = top; [a addObject:e]; return e; };
    uint32_t rep = nintendo ? 0x3f : 0; CFIndex m = nintendo ? 65535 : 255;
    for (int i = 1; i <= buttons; i++) add(9, (uint32_t)i, 1, rep, 0);
    add(1, 0x39, 7, rep, 0); add(1, 0x30, m, rep, 0); add(1, 0x31, m, rep, 0); add(1, nintendo ? 0x33 : 0x32, m, rep, 0); add(1, nintendo ? 0x34 : 0x35, m, rep, 0);
    if (triggers) { add(2, 0xC5, 255, 0, 0); add(2, 0xC4, 255, 0, 0); }
    if (nintendo) { add(0xff00, 1, 255, 0x21, 0); add(0xff00, 1, 255, 0x30, 0); add(0xff00, 1, 255, 0x01, 1); add(0xff00, 1, 255, 0x10, 1); }
    return a;
}
static void hid_value(Dev *d, uint32_t page, uint32_t usage, CFIndex v) { for (Elem *e in d.elements) if (e.page == page && e.usage == usage) { Val *x = [Val new]; x.element = e; x.value = v; if (d.vcb) d.vcb(d.vctx, kIOReturnSuccess, NULL, (__bridge IOHIDValueRef)x); return; } }
static Dev *hid_connect_by(NSString *by, int vid, int pid, NSString *name, NSArray *els) { Dev *d = dev_new(vid, pid, name, by); d.elements = els; hidpad_found(NULL, 0, NULL, (__bridge IOHIDDeviceRef)d); step(0); return d; }
static Dev *hid_connect(int vid, int pid, NSString *name, NSArray *els) { return hid_connect_by(@"USB", vid, pid, name, els); }
static void hid_disconnect(Dev *d) { hidpad_removed(NULL, 0, NULL, (__bridge IOHIDDeviceRef)d); step(0); OK(d.opened == 0, "the device is closed again"); }
// The buttons of a pad: which HID button number each Switch button has on it, in the order A B X Y LS RS L R ZL ZR + - (0: none)
static void t_plain(const char *title, int vid, int pid, const uint8_t num[12]) {
    section(title);
    Dev *d = hid_connect(vid, pid, @(title), elements(16, 0, 0)); for (uint32_t u = 0x30; u <= 0x35; u++) hid_value(d, 1, u, 128); hid_value(d, 1, 0x39, 8);
    for (int b = 0; b < 12; b++) { hid_value(d, 9, num[b], 1); GAME(([NSString stringWithFormat:@"%s", S2_NAME(b)]), 0, TC_FULLKEY, 1ull << b, 0, 0, 0, 0); hid_value(d, 9, num[b], 0); (void)tc_read(0); }
    static const uint64_t hat[8] = {DM_BTN_UP, DM_BTN_UP | DM_BTN_RIGHT, DM_BTN_RIGHT, DM_BTN_RIGHT | DM_BTN_DOWN, DM_BTN_DOWN, DM_BTN_DOWN | DM_BTN_LEFT, DM_BTN_LEFT, DM_BTN_LEFT | DM_BTN_UP};
    for (int i = 0; i < 8; i++) { hid_value(d, 1, 0x39, i); GAME(([NSString stringWithFormat:@"d-pad %d", i]), 0, TC_FULLKEY, hat[i], 0, 0, 0, 0); hid_value(d, 1, 0x39, 8); (void)tc_read(0); }
    hid_value(d, 1, 0x31, 0); hid_value(d, 1, 0x32, 255); GAME(@"left stick up, right stick right", 0, TC_FULLKEY, 0, 128, F, F, -128); hid_value(d, 1, 0x31, 128); hid_value(d, 1, 0x32, 136); GAME(@"drift", 0, TC_FULLKEY, 0, 0, 0, 0, 0);
    hid_disconnect(d); GAME(@"unplugged", 0, TC_FULLKEY, 0, 0, 0, 0, 0); tc_reset(1); pad_slots_reset(&g_slots);
}
static void t_nintendo_like(void) {
    section("Pro Controller copy that speaks Nintendo's protocol (PowerA NANO)");
    Dev *d = hid_connect(0, 0, @"Lic Pro Controller", elements(14, 1, 0));
    uint8_t info[49] = {0x21}; info[13] = 0x82; info[14] = 0x02; dev_report(d, info, 49); step(600 * MS); nin_calibration(d); nin_report(d, 0, 0, 0, 0, 0);
    for (size_t i = 0; i < N(J_ALL); i++) { nin_report(d, J_ALL[i].raw, 0, 0, 0, 0); GAME(([NSString stringWithFormat:@"raw button 0x%x", J_ALL[i].raw]), 0, TC_FULLKEY, J_ALL[i].to, 0, 0, 0, 0); nin_report(d, 0, 0, 0, 0, 0); (void)tc_read(0); }
    nin_report(d, 0, -1400, 0, 0, 1400); GAME(@"sticks", 0, TC_FULLKEY, 0, -F, 0, 0, F); nin_report(d, 0, 0, 0, 0, 0);
    OK(dev_light(d) == 1, "player light 1"); tc_vibrate(0, 1, 1); OK(dev_buzz(d, hidpad_rumble_tick), "rumble goes out"); hid_disconnect(d); tc_reset(1); pad_slots_reset(&g_slots);

    section("Two Switch Pro Controllers by USB, of which macOS lists only one");
    GC *c = gc_connect(@"Switch Pro Controller", @"Pro Controller"); Dev *a = hid_connect(0x057e, 0x2009, @"Pro Controller", @[]), *b = hid_connect(0x057e, 0x2009, @"Pro Controller", @[]);
    for (int i = 0; i < 230; i++) { nin_report(a, 0, 0, 0, 0, 0); nin_report(b, 0, 0, 0, 0, 0); } nin_calibration(a); nin_calibration(b); (void)tc_read(0); (void)tc_read(1);
    nin_report(a, J_A, 1400, 0, 0, 0); nin_report(b, J_B, 0, -1400, 0, 0); GAME(@"the first", 0, TC_FULLKEY, DM_BTN_A, F, 0, 0, 0); GAME(@"the second", 1, TC_FULLKEY, DM_BTN_B, 0, -F, 0, 0); GONE(@"no third", 2);
    hid_disconnect(b); step(4000 * MS); hid_disconnect(a); gc_disconnect(c); tc_reset(1); pad_slots_reset(&g_slots);
}
static void t_ds3(void) {
    section("DualShock 3 (USB)");
    Dev *d = hid_connect(0x054c, 0x0268, @"PLAYSTATION(R)3 Controller", nil); uint8_t r[49] = {1}; r[6] = r[7] = r[8] = r[9] = 128; dev_report(d, r, 49);
    static const struct { uint8_t at, bit; uint64_t to; } m[] = {{2, 0, DM_BTN_MINUS}, {2, 1, DM_BTN_LS}, {2, 2, DM_BTN_RS}, {2, 3, DM_BTN_PLUS}, {2, 4, DM_BTN_UP}, {2, 5, DM_BTN_RIGHT}, {2, 6, DM_BTN_DOWN}, {2, 7, DM_BTN_LEFT}, {3, 2, DM_BTN_L}, {3, 3, DM_BTN_R}, {3, 4, DM_BTN_X}, {3, 5, DM_BTN_A}, {3, 6, DM_BTN_B}, {3, 7, DM_BTN_Y}};
    for (size_t i = 0; i < N(m); i++) { r[m[i].at] = (uint8_t)(1 << m[i].bit); dev_report(d, r, 49); GAME(([NSString stringWithFormat:@"byte %d bit %d", m[i].at, m[i].bit]), 0, TC_FULLKEY, m[i].to, 0, 0, 0, 0); r[m[i].at] = 0; dev_report(d, r, 49); (void)tc_read(0); }
    r[18] = 200; r[6] = 255; r[9] = 0; dev_report(d, r, 49); GAME(@"L2, left stick right, right stick up", 0, TC_FULLKEY, DM_BTN_ZL, F, 0, 0, F); hid_disconnect(d); (void)tc_read(0); GAME(@"unplugged", 0, TC_FULLKEY, 0, 0, 0, 0, 0); tc_reset(1); pad_slots_reset(&g_slots);
}
static void t_steam(void) {
    section("Steam Controller (2015, by cable)");
    Dev *d = hid_connect(PAD_STEAM_VID, PAD_STEAM_PID_WIRED, @"Steam Controller", nil); uint8_t r[64] = {1, 0, 1, 60};
    static const rawmap m[] = {{PAD_STEAM_B, DM_BTN_A}, {PAD_STEAM_A, DM_BTN_B}, {PAD_STEAM_Y, DM_BTN_X}, {PAD_STEAM_X, DM_BTN_Y}, {PAD_STEAM_LB, DM_BTN_L}, {PAD_STEAM_RB, DM_BTN_R}, {PAD_STEAM_LT, DM_BTN_ZL}, {PAD_STEAM_RT, DM_BTN_ZR}, {PAD_STEAM_START, DM_BTN_PLUS}, {PAD_STEAM_BACK, DM_BTN_MINUS}, {PAD_STEAM_STICK_CLICK, DM_BTN_LS}, {PAD_STEAM_LPAD_CLICK | PAD_STEAM_LPAD_TOUCH | PAD_STEAM_LPAD_UP, DM_BTN_UP}};
    for (size_t i = 0; i < N(m); i++) { memcpy(r + 8, &m[i].raw, 3); dev_report(d, r, 64); GAME(([NSString stringWithFormat:@"bits 0x%x", m[i].raw]), 0, TC_FULLKEY, m[i].to, 0, 0, 0, 0); memset(r + 8, 0, 3); dev_report(d, r, 64); (void)tc_read(0); }
    int16_t x = 32767; memcpy(r + 16, &x, 2); dev_report(d, r, 64); GAME(@"stick right", 0, TC_FULLKEY, 0, F, 0, 0, 0); hid_disconnect(d); tc_reset(1); pad_slots_reset(&g_slots);
}
// USB Xbox pads macOS has no driver for: as pad_gip_mac.h's read loop does it, from the packet on
static gip_pad *usb_xbox(int xusb, const char *name) { gip_pad *d = calloc(1, sizeof *d); d->xusb = xusb; snprintf(d->name, sizeof d->name, "%s", name); d->next = g_gippads; g_gippads = d; gippad_attach(d); return d; }
static void usb_xbox_packet(gip_pad *d, const uint8_t *r, size_t n) {
    if (d->xusb) { if (pad_xusb_decode(&d->xst, r, n)) { d->st.buttons = d->xst.buttons; memcpy(d->st.s, d->xst.s, sizeof d->st.s); gippad_read(d); } return; }
    uint8_t ack[GIP_PACKET_MAX]; size_t k; if (pad_gip_decode(&d->st, r, n, ack, &k) == 1) gippad_read(d);
}
static void t_usb_xbox(void) {
    static const struct { uint8_t bit; uint64_t to; } gip[] = {{2, DM_BTN_PLUS}, {3, DM_BTN_MINUS}, {4, DM_BTN_B}, {5, DM_BTN_A}, {6, DM_BTN_Y}, {7, DM_BTN_X}, {8, DM_BTN_UP}, {9, DM_BTN_DOWN}, {10, DM_BTN_LEFT}, {11, DM_BTN_RIGHT}, {12, DM_BTN_L}, {13, DM_BTN_R}, {14, DM_BTN_LS}, {15, DM_BTN_RS}},
        xu[] = {{0, DM_BTN_UP}, {1, DM_BTN_DOWN}, {2, DM_BTN_LEFT}, {3, DM_BTN_RIGHT}, {4, DM_BTN_PLUS}, {5, DM_BTN_MINUS}, {6, DM_BTN_LS}, {7, DM_BTN_RS}, {8, DM_BTN_L}, {9, DM_BTN_R}, {10, 0}, {12, DM_BTN_B}, {13, DM_BTN_A}, {14, DM_BTN_Y}, {15, DM_BTN_X}};
    for (int x = 0; x < 2; x++) {
        section(x ? "Xbox 360 pad by USB (XUSB)" : "Xbox One pad of another company by USB (GIP)");
        gip_pad *d = usb_xbox(x, "USB pad"); uint8_t r[20] = {x ? 0 : 0x20, x ? 20 : 0, 0, x ? 0 : 14}; size_t n = x ? 20 : 18; int at = x ? 2 : 4, st = x ? 6 : 10; usb_xbox_packet(d, r, n);
        for (size_t i = 0; i < (x ? N(xu) : N(gip)); i++) { uint8_t bit = x ? xu[i].bit : gip[i].bit; r[at + bit / 8] = (uint8_t)(1 << bit % 8); usb_xbox_packet(d, r, n); GAME(([NSString stringWithFormat:@"bit %d", bit]), 0, TC_FULLKEY, x ? xu[i].to : gip[i].to, 0, 0, 0, 0); r[at + bit / 8] = 0; usb_xbox_packet(d, r, n); (void)tc_read(0); }
        if (x) r[5] = 128; else { r[8] = 0; r[9] = 2; } int16_t v = 32767; memcpy(r + st + 2, &v, 2); v = -32768; memcpy(r + st + 4, &v, 2); usb_xbox_packet(d, r, n); GAME(@"right trigger, left stick up, right stick left", 0, TC_FULLKEY, DM_BTN_ZR, 0, F, -F, 0);
        g_gippads = d->next; gippad_detach(d); free(d); (void)tc_read(0); GAME(@"unplugged", 0, TC_FULLKEY, 0, 0, 0, 0, 0); tc_reset(1); pad_slots_reset(&g_slots);
    }
}

// ---- Eight players, coming and going ----
static void t_eight(void) {
    section("Eight controllers of five kinds at once, a ninth, pulled out and back in a match");
    GC *xb = gc_connect(@"Xbox One", @"Xbox Wireless Controller"), *ds = gc_connect(@"DualSense", @"DualSense Wireless Controller"), *pro = gc_connect(@"Switch Pro Controller", @"Pro Controller"), *ds4 = gc_connect(@"DualShock 4", @"DUALSHOCK 4 Wireless Controller");
    S2 *s2 = s2_connect(S2_PID_PRO), *l = s2_connect(S2_PID_JOYCON_L), *r = s2_connect(S2_PID_JOYCON_R);
    Dev *hid = hid_connect(0x2dc8, 0x301b, @"8BitDo Ultimate 2C", elements(16, 0, 0)); for (uint32_t u = 0x30; u <= 0x35; u++) hid_value(hid, 1, u, 128); hid_value(hid, 1, 0x39, 8);
    GONE(@"a plain HID pad before its first press", 6); hid_value(hid, 9, 2, 1); hid_value(hid, 9, 2, 0); (void)tc_read(6);
    gip_pad *gip = usb_xbox(0, "PDP Wired Controller"); uint8_t g[18] = {0x20, 0, 0, 14}; usb_xbox_packet(gip, g, 18);
    OK(dm_players_reported() == 8, "eight players (%d)", dm_players_reported());
    press(xb.extendedGamepad.buttonB, 1); gc_send(xb); press(ds.extendedGamepad.buttonA, 1); gc_send(ds); press(pro.extendedGamepad.buttonX, 1); gc_send(pro); press(ds4.extendedGamepad.buttonX, 1); gc_send(ds4); s2.buttons = S2_L; [s2 send]; r.buttons = S2_R; [r send]; hid_value(hid, 9, 2, 1); g[4] = 4; usb_xbox_packet(gip, g, 18);
    static const uint64_t w[8] = {DM_BTN_A, DM_BTN_B, DM_BTN_X, DM_BTN_Y, DM_BTN_L, DM_BTN_R, DM_BTN_A, DM_BTN_PLUS};
    for (uint32_t p = 0; p < 8; p++) GAME(@"each presses its own button, no other player sees it", p, p == 5 ? TC_DUAL : TC_FULLKEY, w[p], 0, 0, 0, 0);
    for (int p = 0; p < 4; p++) OK(((GC *)@[xb, ds, pro, ds4][(NSUInteger)p]).playerIndex == p, "light of player %d", p + 1);
    OK(s2.led == 0x09 && l.led == 0x05 && r.led == 0x05, "Switch 2 lights show players 5 (first and last lit) and 6 (first and third), as on the console: 0x%02x, 0x%02x, 0x%02x", s2.led, l.led, r.led);
    GC *ninth = gc_connect(@"Xbox One", @"Ninth"); press(ninth.extendedGamepad.buttonA, 1); gc_send(ninth); S2 *tenth = s2_connect(S2_PID_PRO); OK(!g_sessions[tenth.identifier], "a Switch 2 controller with no player free is let go");
    for (uint32_t p = 0; p < 8; p++) GAME(@"a ninth controller changes nothing", p, p == 5 ? TC_DUAL : TC_FULLKEY, w[p], 0, 0, 0, 0); gc_disconnect(ninth);
    // Three drop in mid-press and return in another order
    gc_disconnect(ds); s2_disconnect(s2); gc_disconnect(xb); GONE(@"player 2 dropped", 1); GONE(@"player 5 dropped", 4); GAME(@"player 1 dropped: nothing pressed", 0, TC_FULLKEY, 0, 0, 0, 0, 0); GAME(@"player 3 plays on", 2, TC_FULLKEY, DM_BTN_X, 0, 0, 0, 0);
    s2 = s2_connect(S2_PID_PRO); xb = gc_connect(@"Xbox One", @"Xbox Wireless Controller"); ds = gc_connect(@"DualSense", @"DualSense Wireless Controller"); (void)tc_read(0);
    s2.buttons = S2_UP; [s2 send]; press(xb.extendedGamepad.leftShoulder, 1); gc_send(xb); press(ds.extendedGamepad.rightShoulder, 1); gc_send(ds);
    GAME(@"the Xbox pad is player 1 again", 0, TC_FULLKEY, DM_BTN_L, 0, 0, 0, 0); GAME(@"the DualSense is player 2 again", 1, TC_FULLKEY, DM_BTN_R, 0, 0, 0, 0); GAME(@"the Switch 2 Pro is player 5 again", 4, TC_FULLKEY, DM_BTN_UP, 0, 0, 0, 0);
    section("Click away, come back: all eight let go and are read again");
    input_sync(0, 0); for (uint32_t p = 0; p < 8; p++) GAME(@"another app in front", p, p == 5 ? TC_DUAL : TC_FULLKEY, 0, 0, 0, 0, 0);
    gc_send(xb); [s2 send]; [r send]; GAME(@"and nothing gets through", 0, TC_FULLKEY, 0, 0, 0, 0, 0); GAME(@"and nothing gets through", 4, TC_FULLKEY, 0, 0, 0, 0, 0); GAME(@"and nothing gets through", 5, TC_DUAL, 0, 0, 0, 0, 0);
    input_sync(1, 0); [r send]; GAME(@"back: what is held counts", 0, TC_FULLKEY, DM_BTN_L, 0, 0, 0, 0); GAME(@"back: what is held counts", 5, TC_DUAL, DM_BTN_R, 0, 0, 0, 0);
    for (uint32_t p = 0; p < 8; p++) (void)tc_read(p);
    section("Reassign Players: everyone presses a button in a new order");
    pads_reassign(); step(0); press(ds4.extendedGamepad.buttonX, 0); gc_send(ds4); press(pro.extendedGamepad.buttonX, 0); gc_send(pro);
    press(ds4.extendedGamepad.rightShoulder, 1); gc_send(ds4); GAME(@"the DualShock 4 is player 1 now", 0, TC_FULLKEY, DM_BTN_R, 0, 0, 0, 0); press(pro.extendedGamepad.leftShoulder, 1); gc_send(pro); GAME(@"the Pro Controller is player 2 now", 1, TC_FULLKEY, DM_BTN_L, 0, 0, 0, 0);
    r.buttons = 0; [r send]; r.buttons = S2_A; [r send]; GAME(@"the Joy-Con pair is player 3 now", 2, TC_DUAL, DM_BTN_A, 0, 0, 0, 0); GONE(@"nobody else yet", 3); [l send]; OK(l.led == 7 && r.led == 7, "its lights follow (left %d, right %d; player 3 is 7)", l.led, r.led); g_press_to_join = 0;
    for (GC *c in @[xb, ds, pro, ds4]) gc_disconnect(c); s2_disconnect(s2); s2_disconnect(l); s2_disconnect(r); hid_disconnect(hid); g_gippads = gip->next; gippad_detach(gip); free(gip); pad_slots_reset(&g_slots); tc_reset(1);
}
static void t_home(void) {
    section("Home held two seconds: the quit prompt takes the controllers, B closes it");
    S2 *p = s2_connect(S2_PID_PRO); p.buttons = S2_HOME; for (int i = 0; i < 145; i++) [p send]; OK(g_hq.phase == HQ_PROMPT, "the prompt is open"); p.buttons = S2_B; [p send]; GAME(@"the B that closes it", 0, TC_FULLKEY, 0, 0, 0, 0, 0);
    p.buttons = 0; [p send]; [p send]; p.buttons = S2_B; [p send]; GAME(@"then the game has the controller again", 0, TC_FULLKEY, DM_BTN_B, 0, 0, 0, 0); s2_disconnect(p); tc_reset(1); pad_slots_reset(&g_slots);
}

// ---- The quit question: who may answer it, what is left of it, and what it says while a save waits ----
enum { H_NONE, H_HOME, H_A, H_B, H_X, H_PLAY };
typedef struct { const char *name; pad_kind kind; void (^set)(int); void (^gone)(void); } holder;
static holder holder_new(int k) {   // one controller of each way they are read
    static uint8_t usb[18]; static gip_pad *wired;
    if (k == 0) { GC *c = gc_connect(@"DualSense", @"DualSense Wireless Controller"); Pad *g = c.extendedGamepad;
        return (holder){"DualSense", PAD_PLAYSTATION, ^(int w) { press(g.buttonHome, w == H_HOME); press(g.buttonB, w == H_A); press(g.buttonA, w == H_B); press(g.buttonY, w == H_X); press(g.buttonMenu,w==H_PLAY); gc_send(c); }, ^{ gc_disconnect(c); }}; }
    if (k == 1) { S2 *p = s2_connect(S2_PID_PRO); return (holder){"Switch 2 Pro Controller", PAD_PRO2, ^(int w) { p.buttons = w == H_HOME ? S2_HOME : w == H_A ? S2_A : w == H_B ? S2_B : w == H_X ? S2_X : w==H_PLAY ? S2_PLUS : 0; [p send]; }, ^{ s2_disconnect(p); }}; }
    if (k == 2) {   // macOS lists these too, and has the word of a button before the Joy-Con's own report is read
        GC *c = gc_connect(@"Nintendo Switch Joy-Con (L/R)", @"Joy-Con (L/R)"); Dev *l = jc_connect(0), *r = jc_connect(1); nin_report(r, J_X, 0, 0, 0, 0); nin_report(r, 0, 0, 0, 0, 0); Pad *g = c.extendedGamepad;
        return (holder){"Joy-Con pair, listed by macOS as well", PAD_JOYCONS, ^(int w) { press(g.buttonHome, w == H_HOME); press(g.buttonA, w == H_A); press(g.buttonB, w == H_B); press(g.buttonX, w == H_X); gc_send(c); nin_report(r, w == H_HOME ? J_HOME : w == H_A ? J_A : w == H_B ? J_B : w == H_X ? J_X : w==H_PLAY ? J_PLUS : 0, 0, 0, 0, 0); }, ^{ jc_disconnect(l); jc_disconnect(r); gc_disconnect(c); }}; }
    if (k == 3) { Dev *d = hid_connect(0x0f0d, 0x00c1, @"HORIPAD S", elements(16, 0, 0)); for (uint32_t u = 0x30; u <= 0x35; u++) hid_value(d, 1, u, 128); hid_value(d, 1, 0x39, 8); hid_value(d, 9, 5, 1); hid_value(d, 9, 5, 0);
        return (holder){"HORIPAD by USB", PAD_PRO, ^(int w) { hid_value(d, 9, 13, w == H_HOME); hid_value(d, 9, 3, w == H_A); hid_value(d, 9, 2, w == H_B); hid_value(d, 9, 4, w == H_X); hid_value(d,9,10,w==H_PLAY); }, ^{ hid_disconnect(d); }}; }
    memset(usb, 0, sizeof usb); usb[0] = 0x20; usb[3] = 14; wired = usb_xbox(0, "USB pad"); usb_xbox_packet(wired, usb, 18);
    return (holder){"Xbox pad by USB", PAD_XBOX, ^(int w) { const uint8_t home[6] = {0x07, 0x20, 1, 2, w == H_HOME, 0x5b}; usb_xbox_packet(wired, home, 6); usb[4] = w == H_A ? 1 << 5 : w == H_B ? 1 << 4 : w == H_X ? 1 << 7 : w==H_PLAY ? 4 : 0; usb_xbox_packet(wired, usb, 18); }, ^{ g_gippads = wired->next; gippad_detach(wired); free(wired); }};
}
static void other_a(GC *c, int on) { press(c.extendedGamepad.buttonB, on); gc_send(c); }   // an Xbox pad's right button: the Switch's A
static void tapping(GC *c, double hz, double s) {   // it is held for 80 ms each time
    const uint64_t t0 = g_t; int down = 0; while (g_t - t0 < (uint64_t)(s * 1e9)) { const double at = (double)(g_t - t0) / 1e9; const int on = at * hz - floor(at * hz) < .08 * hz; if (on != down) other_a(c, down = on); step(8 * MS); }
    if (down) other_a(c, 0);
}
static void home_up(holder h) { const uint64_t t0 = g_t; while (g_t - t0 < 2100 * MS) { h.set(H_HOME); step(8 * MS); } h.set(H_NONE); }
static void prompt_over(void) { g_hq = (home_quit){0}; g_quits = 0; g_ui_leaving = 0; pads_reread(); step(0); }
static void t_owner(void) {
    section("QUIT: only the controller that held Home says Quit; everybody can close it; gone, every A counts");
    enum { ITS_A, OTHERS_B, OTHERS_HOME, GONE_THEN_A, WAYS };
    for (int k = 0; k < 5; k++) for (int way = 0; way < WAYS; way++) {
        holder h = holder_new(k); GC *other = gc_connect(@"Xbox One", @"Xbox Wireless Controller"); other_a(other, 1); other_a(other, 0); Pad *g = other.extendedGamepad;
        home_up(h); OK(g_hq.phase == HQ_PROMPT && g_focus == 2, "%s: the prompt is open", h.name);
        static const double hz[] = {1, 2, 5, 8}; if (way == ITS_A) for (int i = 0; i < 4; i++) { tapping(other, hz[i], 10); OK(g_hq.phase == HQ_PROMPT && !g_quits, "%s: another player's A, %.0f times a second for 10 s, answers nothing", h.name, hz[i]); }
        other_a(other, 1); other_a(other, 0); OK([g_said.a isEqual:@(pad_glyph(h.kind, 0, PG_A))] && [g_said.b isEqual:@(pad_glyph(h.kind, 0, PG_B))], "%s: it shows the buttons of the one that may answer (%@, %@)", h.name, g_said.a, g_said.b);
        int gone = 0;
        if (way == ITS_A) { h.set(H_A); OK(g_hq.phase == HQ_QUIT && g_quits == 1, "%s: its own A quits", h.name); h.set(H_NONE); }
        else if (way == OTHERS_B) { press(g.buttonA, 1); gc_send(other); OK(g_hq.phase == HQ_SETTLE && !g_quits && g_focus == 1, "%s: another one's B closes it", h.name); press(g.buttonA, 0); gc_send(other); }
        else if (way == OTHERS_HOME) { press(g.buttonHome, 1); gc_send(other); OK(g_hq.phase == HQ_SETTLE && !g_quits, "%s: another one's Home too", h.name); press(g.buttonHome, 0); gc_send(other); }
        else {
            other_a(other, 1); h.gone(); gone = 1; gc_send(other); step(16 * MS); gc_send(other); OK(g_hq.phase == HQ_PROMPT, "%s: gone while another one holds A: that press is not meant for it", h.name); other_a(other, 0);
            other_a(other, 1); OK(g_hq.phase == HQ_QUIT && g_quits == 1, "%s: the next one is", h.name); other_a(other, 0);
        }
        prompt_over(); if (!gone) h.gone(); gc_disconnect(other); tc_reset(1); pad_slots_reset(&g_slots); g_last = (pad_last){0};
    }
}
static void t_home_turns(void) {
    section("QUIT: two players press Home in turns: nobody held it; the one who goes on is asked after two seconds of his own");
    for (int k = 0; k < 5; k++) {
        holder h = holder_new(k); GC *other = gc_connect(@"Xbox One", @"Xbox Wireless Controller"); Btn *hb = other.extendedGamepad.buttonHome; step(16 * MS);
        for (int i = 0; i < 4; i++) { h.set(H_HOME); step(900 * MS); press(hb, 1); gc_send(other); step(300 * MS); h.set(H_NONE); step(900 * MS); if (i < 3) { h.set(H_HOME); step(300 * MS); press(hb, 0); gc_send(other); step(16 * MS); } }
        OK(g_hq.phase != HQ_PROMPT, "%s and another one, each for just over a second, always one down: no question", h.name); step(900 * MS); OK(g_hq.phase == HQ_HOLDING, "the other one goes on"); step(500 * MS); OK(g_hq.phase == HQ_PROMPT, "%s: and is asked", h.name);
        press(hb, 0); gc_send(other); prompt_over(); h.gone(); gc_disconnect(other); tc_reset(1); pad_slots_reset(&g_slots); g_last = (pad_last){0};
    }
}
static void t_window_left(void) {
    section("QUIT: the window is left with the prompt open and X held: the game reads nothing of it");
    for (int minimized = 0; minimized < 2; minimized++) {
        Live *in = g_next_live = [Live new]; GC *c = gc_connect(@"DualSense", @"DualSense Wireless Controller"); step(0); [in report:@[GCInputButtonHome] stick:0]; [in said]; step(2100 * MS); OK(g_hq.phase == HQ_PROMPT, "the prompt is open");
        [in report:@[GCInputButtonY] stick:0]; [in said]; step(0); GAME(@"behind the prompt", 0, TC_FULLKEY, 0, 0, 0, 0, 0);
        window_left(minimized, minimized); step(0); OK(g_hq.phase == HQ_IDLE, "it is closed"); GAME(@"the window is left", 0, TC_FULLKEY, 0, 0, 0, 0, 0); GAME(@"and after that", 0, TC_FULLKEY, 0, 0, 0, 0, 0);
        [in report:@[] stick:0]; [in said]; step(0); input_sync(1, 0); step(0); GAME(@"back, X let go meanwhile", 0, TC_FULLKEY, 0, 0, 0, 0, 0);
        gc_disconnect(c); prompt_over(); tc_reset(1); pad_slots_reset(&g_slots);
    }
}
static NSApplicationTerminateReply command_q(void) { return [[DmAppDelegate new] applicationShouldTerminate:(NSApplication *)(id)[NSObject new]]; }
static void t_quit_asks(void) {
    section("QUIT: while a save waits the question says so, and Command-Q asks it too");
    holder h = holder_new(0); GC *other = gc_connect(@"Xbox One", @"Xbox Wireless Controller");
    home_up(h); OK([g_said.title isEqual:@"Quit " DM_GAME_NAME "?"] && [g_said.note isEqual:@"Unsaved progress will be lost."] && [g_said.quit isEqual:@"Quit"] && [g_said.cancel isEqual:@"Cancel"] && !g_said.loses, "nothing waits: the question as it always was");
    g_save_waits = 1; h.set(H_NONE); OK([g_said.title isEqual:@"Quit Smash without saving?"] && [g_said.note isEqual:@"Quitting now loses everything you played since your last save. Smash has not finished saving yet. Your earlier save is safe."] && [g_said.quit isEqual:@"Quit anyway"] && [g_said.cancel isEqual:@"Cancel"] && g_said.loses, "a save begins to wait: it says so");
    g_save_waits = 0; h.set(H_NONE); OK([g_said.quit isEqual:@"Quit"] && !g_said.loses, "written after all: as before"); prompt_over();
    g_save_waits = 1; home_up(h); OK([g_said.title isEqual:@"Quit Smash without saving?"] && g_hq.phase == HQ_PROMPT, "it waited before the question"); h.set(H_A); OK(g_quits == 1 && command_q() == NSTerminateNow, "its A quits, and nothing asks a second time"); h.set(H_NONE); prompt_over();

    // Smash is given time to finish its save after the answer: the question makes room at once for a card without buttons, and none answers
    for (int waits = 0; waits < 2; waits++) for (int by_key = 0; by_key < 1 + waits; by_key++) {
        g_save_waits = waits; g_exit_section = 1; if (by_key) OK(command_q() == NSTerminateCancel, "(the question, by Command-Q)"); else home_up(h); OK(g_said.quit != nil, "(the question is there)");
        if (by_key) hq_key(1); else { h.set(H_A); h.set(H_NONE); }
        OK([g_said.title isEqual:@"Smash is closing"] && !g_said.quit && !g_said.cancel, "the answer is Quit: the question is gone and the card says that Smash is closing (%@)", g_said.title);
        OK([g_said.note isEqual:waits ? @"Smash is trying to finish saving. This takes up to 15 seconds." : @"This takes a few seconds."], "how long it takes, and that it tries to save only if a save waits (%@)", g_said.note);
        OK(command_q() == NSTerminateLater && !g_quit_replied, "the app waits for Smash"); tapping(other, 5, 5); h.set(H_B); h.set(H_NONE); hq_key(0); OK([g_said.title isEqual:@"Smash is closing"] && g_hq.phase == HQ_QUIT, "no button brings the question back");
        step(9800 * MS); OK(!g_quit_replied, "still waiting before 15 s"); step(400 * MS); OK(g_quit_replied, "it ends after 15 s"); g_exit_section = 0; g_quit_waiting = g_quit_replied = 0; prompt_over();
    }
    // The controller that asked goes away while a save waits: another player's next A would lose the evening, so the question closes
    {   holder gone = holder_new(1); g_save_waits = 1; home_up(gone); OK(g_hq.phase == HQ_PROMPT && g_said.loses, "(the question is there)"); gone.gone(); other_a(other, 1); other_a(other, 0); step(16 * MS); other_a(other, 1); OK(!g_quits && g_hq.phase != HQ_PROMPT && g_hq.phase != HQ_QUIT, "its controller is gone while a save waits: the question closes, and nobody's A quits"); other_a(other, 0); prompt_over(); }

    g_save_waits = 0; OK(command_q() == NSTerminateNow && g_hq.phase == HQ_IDLE, "Command-Q, nothing waits: at once, as ever"); prompt_over();
    g_save_waits = 1; OK(command_q() == NSTerminateCancel && g_hq.phase == HQ_PROMPT && [g_said.quit isEqual:@"Quit anyway"] && [g_said.a isEqual:@"return"] && [g_said.b isEqual:@"escape"], "a save waits: the question, for the keyboard");
    for (NSString *s in @[g_said.a, g_said.b]) OK([NSImage imageWithSystemSymbolName:s accessibilityDescription:nil] != nil, "macOS has a picture of the %@ key", s);
    tapping(other, 5, 10); h.set(H_A); h.set(H_NONE); OK(g_hq.phase == HQ_PROMPT && !g_quits, "no controller's A quits"); OK(command_q() == NSTerminateCancel && !g_quits, "nor a second Command-Q");
    hq_key(0); OK(g_hq.phase == HQ_SETTLE && !g_quits, "Escape: he plays on"); step(2100 * MS); hq_poll(); OK(g_hq.phase == HQ_IDLE && g_focus == 1, "over");
    OK(command_q() == NSTerminateCancel, "asked again"); h.set(H_B); OK(g_hq.phase == HQ_SETTLE && !g_quits, "a controller's B closes it as well"); h.set(H_NONE); step(2100 * MS); hq_poll();
    OK(command_q() == NSTerminateCancel, "and again"); hq_key(1); OK(g_quits == 1 && command_q() == NSTerminateNow, "Return quits"); prompt_over();
    // What must never wait for an answer: macOS shutting down or logging out, the Dock (Apple events), a window nobody looks at
    g_apple_event = [NSObject new]; OK(command_q() == NSTerminateNow && g_hq.phase == HQ_IDLE, "an Apple event: at once"); prompt_over(); OK(command_q() == NSTerminateNow, "still"); prompt_over(); g_apple_event = nil; OK(command_q() == NSTerminateCancel, "(the question is open)"); g_apple_event = [NSObject new]; OK(command_q() == NSTerminateNow, "one that comes while the question is open"); prompt_over();
    g_exit_section = 1; OK(command_q() == NSTerminateLater && !g_quit_replied, "while Smash writes its save"); step(14900 * MS); OK(!g_quit_replied, "it has 15 s"); step(200 * MS); OK(g_quit_replied, "and no more"); g_exit_section = 0; g_quit_waiting = g_quit_replied = 0; g_apple_event = nil; prompt_over();
    g_win.isKeyWindow = NO; OK(command_q() == NSTerminateNow, "the window is not in front: at once"); g_win.isKeyWindow = YES; prompt_over();
    g_save_waits = 0; h.gone(); gc_disconnect(other); tc_reset(1); pad_slots_reset(&g_slots); g_last = (pad_last){0};
}

// ---- Edges found by reading the code ----
static void t_edges(void) {
    section("EDGE A: Joy-Cons that were player 1 go away: no old presses reach the game");
    S2 *l = s2_connect(S2_PID_JOYCON_L), *r = s2_connect(S2_PID_JOYCON_R);
    for (size_t i = 0; i < 16; i++) { S2 *p = S2_ALL[i].raw & S2_LEFT_HALF ? l : r; p.buttons = S2_ALL[i].raw; [p send]; (void)tc_read(0); p.buttons = 0; [p send]; (void)tc_read(0); }
    GAME(@"a match later, nothing held", 0, TC_DUAL, 0, 0, 0, 0, 0); s2_disconnect(r); s2_disconnect(l); GAME(@"Switch 2 Joy-Cons gone", 0, TC_FULLKEY, 0, 0, 0, 0, 0); GAME(@"the read after", 0, TC_FULLKEY, 0, 0, 0, 0, 0); tc_reset(1); pad_slots_reset(&g_slots);
    Dev *a = jc_connect(0), *b = jc_connect(1); nin_report(b, J_PLUS, 0, 0, 0, 0); (void)tc_read(0); nin_report(b, 0, 0, 0, 0, 0); (void)tc_read(0); jc_disconnect(a); jc_disconnect(b); GAME(@"Switch 1 Joy-Cons gone (the + of long ago)", 0, TC_FULLKEY, 0, 0, 0, 0, 0); tc_reset(1); pad_slots_reset(&g_slots);
    l = s2_connect(S2_PID_JOYCON_L); r = s2_connect(S2_PID_JOYCON_R); r.buttons = S2_PLUS; [r send]; (void)tc_read(0); r.buttons = 0; [r send]; (void)tc_read(0); s2_disconnect(l); s2_disconnect(r); S2 *pro = s2_connect(S2_PID_PRO); GAME(@"a Pro Controller takes over from them", 0, TC_FULLKEY, 0, 0, 0, 0, 0); s2_disconnect(pro); tc_reset(1); pad_slots_reset(&g_slots);
    section("EDGE B: a help page is open: Joy-Con presses do not reach the game behind it");
    GC *c = gc_connect(@"Xbox One", @"Xbox Wireless Controller"); dm_input_hold(1); press(c.extendedGamepad.buttonB, 1); gc_send(c); GAME(@"an Xbox pad", 0, TC_FULLKEY, 0, 0, 0, 0, 0); press(c.extendedGamepad.buttonB, 0); gc_send(c); dm_input_hold(0); (void)tc_read(0); gc_disconnect(c); tc_reset(1); pad_slots_reset(&g_slots);
    l = s2_connect(S2_PID_JOYCON_L); r = s2_connect(S2_PID_JOYCON_R); dm_input_hold(1); r.buttons = S2_A; [r send]; l.ly = -1500; [l send]; GAME(@"a Joy-Con pair", 0, TC_DUAL, 0, 0, 0, 0, 0);
    r.buttons = 0; [r send]; [l rest]; [l send]; r.buttons = S2_B; [r send]; r.buttons = 0; [r send]; dm_input_hold(0); GAME(@"the B that closed the page", 0, TC_DUAL, 0, 0, 0, 0, 0);
    section("EDGE C: the keyboard still plays as player 1 while Joy-Cons are player 1");
    key_map_default(&g_keys); key_state_event(&g_key_state, &g_keys, 38, 1, 0); push(); GAME(@"J (A) on the keyboard", 0, TC_DUAL, DM_BTN_A, 0, 0, 0, 0); key_state_event(&g_key_state, &g_keys, 38, 0, 0); push(); s2_disconnect(l); s2_disconnect(r); tc_reset(1); pad_slots_reset(&g_slots);
    section("EDGE D: a second player's Joy-Cons return right one first: player 2 again");
    c = gc_connect(@"Xbox One", @"Xbox Wireless Controller"); a = jc_connect(0); nin_report(a, J_L, 0, 0, 0, 0); nin_report(a, 0, 0, 0, 0, 0); b = jc_connect(1); (void)tc_read(1); GAME(@"a pair, player 2", 1, TC_DUAL, 0, 0, 0, 0, 0);
    jc_disconnect(a); jc_disconnect(b); b = jc_connect(1); nin_report(b, J_A, 0, 0, 0, 0); OK(tc_read(1).buttons == DM_BTN_A, "back as player 2 (it is player %d)", jc1pad_player(g_jc1_pads) + 1); jc_disconnect(b); gc_disconnect(c); tc_reset(1); pad_slots_reset(&g_slots);
    section("EDGE E: a press in the instant a controller drops does not return with the next controller");
    c = gc_connect(@"Xbox One", @"Xbox Wireless Controller"); GC *e = gc_connect(@"DualSense", @"DualSense Wireless Controller"); press(e.extendedGamepad.buttonMenu, 1); gc_send(e); gc_disconnect(e); GONE(@"dropped", 1); step(5000 * MS);
    e = gc_connect(@"DualSense", @"DualSense Wireless Controller"); GAME(@"back, nothing pressed", 1, TC_FULLKEY, 0, 0, 0, 0, 0); gc_disconnect(e); (void)tc_read(1);
    l = s2_connect(S2_PID_JOYCON_L); r = s2_connect(S2_PID_JOYCON_R); (void)tc_read(2); r.buttons = S2_PLUS; [r send]; s2_disconnect(r); s2_disconnect(l); (void)tc_read(2); step(5000 * MS); l = s2_connect(S2_PID_JOYCON_L); r = s2_connect(S2_PID_JOYCON_R); GAME(@"the same with a Joy-Con pair (player 3)", 2, TC_DUAL, 0, 0, 0, 0, 0); s2_disconnect(l); s2_disconnect(r); gc_disconnect(c); tc_reset(1); pad_slots_reset(&g_slots);
}

// ---- The boxes over the game: the on-screen keyboard and the dialogs, from the controllers' own reports to the answer ----
static int g_answers, g_answer;   // how often the game's thread was let go, and with what
static void t_first_start(void) {
    section("START: macOS's Bluetooth question holds full screen up for five seconds at most");
    Method nc = class_getClassMethod(NSNotificationCenter.class, @selector(defaultCenter)); IMP real_nc = method_setImplementation(nc, (IMP)nc_now);
    enum { NEVER = 100 }; static const double answered[] = {0, 1, 4, NEVER}; g_app = [FakeApp new]; g_app.isActive = YES;
    for (int i = 0; i < 4; i++) {
        const double at = answered[i], due = at == NEVER ? 5 : at; double when = -1; FakeWindow *w = [FakeWindow new]; w.isOnActiveSpace = YES; g_asking = at > 0; start_full_screen(w);
        for (int ms = 0; ms < 8000; ms += 10) { if (ms >= at * 1000) g_asking = 0; step(10 * MS); if (w.asked && when < 0) when = ms / 1000.; }
        OK(when >= due - .02 && when <= due + .5 && w.asked == 1, "%s: full screen asked for after %.2f s, %d times", at == NEVER ? "never answered" : at > 0 ? [NSString stringWithFormat:@"answered after %.1f s", at].UTF8String : "no question", when, w.asked);
        g_asking = 0; step(6000 * MS); g_fs_failed = nil;
    }
    section("START: another program's question of macOS's is in front as Smash opens, and nobody answers it");
    step(30000 * MS); {   g_app.isActive = NO; g_asks_front = 1; FakeWindow *w = [FakeWindow new]; w.isOnActiveSpace = YES; start_full_screen(w); step(4800 * MS); OK(!g_to_front && !w.asked && g_question, "for five seconds nothing"); step(700 * MS); OK(g_to_front == 1 && !w.asked, "then it is brought to the front (%d)", g_to_front);
        g_app.isActive = YES; step(500 * MS); OK(w.asked == 1 && g_question, "and full screen, with the question still open (%d)", w.asked); step(40000 * MS); OK(g_to_front == 1 && w.asked == 1, "once"); g_asks_front = g_question = 0; g_fs_failed = nil; }
    section("START: Smash taken off the TV in Mission Control while macOS tells of brightness or refresh rate");
    step(30000 * MS); g_best = scr(7); Method m = class_getClassMethod(NSScreen.class, @selector(screens)); IMP real = method_setImplementation(m, (IMP)scr_list); g_scrs = @[g_best, scr(1)]; FakeWindow *w = [FakeWindow new]; w.isOnActiveSpace = YES; w.screen = g_best; start_full_screen(w); step(4000 * MS); OK(w.asked == 1, "full screen on the TV (%d)", w.asked);
    w.screen = scr(1); for (int i = 0; i < 4; i++) { [NSNotificationCenter.defaultCenter postNotificationName:NSApplicationDidChangeScreenParametersNotification object:nil]; step(100 * MS); }
    step(10000 * MS); OK(w.asked == 1, "the same screens as before: it stays where he put it (%d)", w.asked); step(20000 * MS); g_fs_failed = nil;
    section("START: the Mac's screen comes on beside the TV, and he takes Smash there two seconds later");
    g_scrs = @[g_best]; w = [FakeWindow new]; w.isOnActiveSpace = YES; w.screen = g_best; start_full_screen(w); step(5000 * MS); OK(w.asked == 1, "full screen on the TV (%d)", w.asked);
    g_scrs = @[g_best, scr(1)]; [NSNotificationCenter.defaultCenter postNotificationName:NSApplicationDidChangeScreenParametersNotification object:nil]; step(2000 * MS); w.screen = scr(1); step(12000 * MS); OK(w.asked == 1, "the TV was there all the time: it stays where he put it (%d)", w.asked); step(20000 * MS); g_fs_failed = nil;
    g_scrs = @[g_best, scr(1)]; w = [FakeWindow new]; w.isOnActiveSpace = YES; w.screen = g_best; start_full_screen(w); step(5000 * MS); g_scrs = @[scr(1)]; w.screen = scr(1); [NSNotificationCenter.defaultCenter postNotificationName:NSApplicationDidChangeScreenParametersNotification object:nil]; g_scrs = @[g_best, scr(1)]; step(12000 * MS);
    OK(w.asked >= 2, "the TV was gone for an instant, and macOS moved the window: back to the TV (%d)", w.asked); step(30000 * MS); method_setImplementation(m, real); method_setImplementation(nc, real_nc); g_best = nil; g_fs_failed = nil;
}
static void tick(int n) { while (n--) { step(16 * MS); ui_turn((double)g_t / 1e9); } }   // as g_ui_timer
static void osk_up(int max, int min) {   // as front_text_input opens it on the main thread
    uint64_t b; int32_t a[4]; g_answers = 0; g_answer = -1; g_ui_answer = ^{ g_answers++; g_answer = g_osk.ok; };
    ui_take(UI_KEYBOARD, &b, a); osk_open(&g_osk, NULL, 0, max, min, b, a);
}
static void error_up(void) { uint64_t b; int32_t a[4]; g_answers = 0; g_answer = -1; g_ui_answer = ^{ g_answers++; g_answer = g_dlg.choice; }; ui_take(UI_DIALOG, &b, a); hd_open_error(&g_dlg, b, a); tick(66); }   // and it has stood for the second that no answer counts (t_notices)
static void guide_up(void) { uint64_t b; int32_t a[4]; g_answers = 0; g_ui_answer = ^{ g_answers++; }; ui_take(UI_GUIDE, &b, a); guide_begin((double)g_t / 1e9, b, a); }
// Home held on one controller until the quit prompt is up, then its B (the button that is B in the game): the prompt closes, the app does not quit. has_home: a left Joy-Con has no Home
enum { Q_NONE, Q_HOME, Q_BACK };
static void quit_with(const char *name, void (^set)(uint32_t), int has_home) {
    if (!has_home) { g_hq = (home_quit){.phase = HQ_PROMPT, .a_up = 1, .b_up = 1}; } else { for (int i = 0; i < 145; i++) { set(Q_HOME); tick(1); } }
    OK(g_hq.phase == HQ_PROMPT, "%s: the quit prompt is open", name); set(Q_NONE); tick(1); set(Q_BACK); tick(1); hq_poll(); OK(g_hq.phase == HQ_SETTLE, "%s: B closes it (phase %d)", name, g_hq.phase); set(Q_NONE); tick(1); hq_poll(); OK(g_hq.phase == HQ_IDLE, "%s: over", name);
}
// front_ctrl_support as the game's thread calls it; lost: 1 the GPU is lost before the main thread has come to it, 2 before the call
static int g_support; static _Atomic int g_support_done;
static void *support_thread(void *u) { (void)u; g_support = front_ctrl_support(0, 0); g_support_done = 1; return NULL; }
static int ctrl_support_with(int lost) {   // 99: the game's thread still waits after 2 s
    int was = g_njobs; pthread_t t; g_support_done = 0; if (lost == 2) g_ui_dead = 1;
    pthread_create(&t, NULL, support_thread, NULL); for (int i = 0; i < 2000 && !g_support_done && *(volatile int *)&g_njobs == was; i++) usleep(1000);
    if (lost == 1) g_ui_dead = 1;
    if (lost < 2) { usleep(20000); step(16 * MS); }
    for (int i = 0; i < 2000 && !g_support_done; i++) usleep(1000);
    if (!g_support_done) { pthread_detach(t); return 99; }
    pthread_join(t, NULL); return g_support;
}
static NSString *typed(void) { return [NSString stringWithCharacters:g_osk.text length:(NSUInteger)g_osk.len]; }
#define TYPED(s) OK([typed() isEqual:@s], "the text should be '%s' and is '%s'", s, typed().UTF8String)
// One controller, whatever its kind, goes one key right of G, types, deletes, types and is done, and answers an error; set: its A, B, right and nothing, as it sends them.
// The game reads nothing from the first press on until all is let go, and everything after that
typedef enum { NONE, RIGHT, A_, B_ } what;
static void t_box_with(const char *name, uint32_t npad, uint32_t style, uint64_t a_in_game, void (^set)(what)) {
#define PRESS(w) do { set(w); tick(1); QUIET(); set(NONE); tick(1); } while (0)
#define QUIET() do { tc_pad g_ = tc_read(npad); OK(g_.style == style && !g_.buttons && !g_.lx && !g_.ly && !g_.rx && !g_.ry, "%s: the game behind reads 0x%llx %d,%d", name, (unsigned long long)g_.buttons, g_.lx, g_.ly); } while (0)
    set(A_); (void)tc_read(npad); osk_up(10, 0); tick(60); TYPED(""); QUIET();   // the A that opened it, held for a second
    set(NONE); tick(2); PRESS(A_); TYPED("g"); PRESS(RIGHT); PRESS(A_); TYPED("gh"); PRESS(B_); TYPED("g"); PRESS(A_); TYPED("gh"); QUIET();
    osk_key k; int n = 0; do { PRESS(RIGHT); k = osk_key_at(g_osk.focus); } while (k.kind != OSK_CANCEL && n++ < 20); OK(k.kind == OSK_CANCEL, "%s: goes along the row to its end", name);
    g_osk.focus = OSK_CHARS + 4; set(A_); tick(1); OK(g_answers == 1 && g_answer == 1, "%s: A on Done answers once (%d times, %d)", name, g_answers, g_answer); tick(30); QUIET(); OK(ui_open() == 0 && g_ui, "%s: the A is still held: not over yet", name);
    set(NONE); tick(2); OK(!g_ui && g_answers == 1, "%s: let go: over", name); QUIET();
    set(A_); OK(tc_read(npad).buttons == a_in_game, "%s: then the game reads it again", name); set(NONE); (void)tc_read(npad);
    error_up(); tick(1); PRESS(RIGHT); OK(g_dlg.focus == HD_ERROR_QUIT, "%s: right in the error dialog", name); set(B_); tick(1); OK(g_answers == 1 && g_answer == HD_ERROR_OK, "%s: B closes the error without quitting", name); QUIET(); set(NONE); tick(2); QUIET();
    osk_up(10, 0); tick(1); PRESS(B_); OK(g_answers == 1 && g_answer == 0 && !g_ui, "%s: B on the empty text cancels", name);
    for (int i=0;i<2;i++) {
        guide_up(); tick(2); PRESS(RIGHT); OK(!g_guide.page && ui_open(),"%s: direction only lights",name);
        cg_go(&g_guide,CG_PRO); tick(2); set(i?B_:A_); tick(1);
        OK(i ? ui_open() && g_guide.mode==CG_CONNECT && !g_answers : !ui_open() && g_answers==1,"%s: B goes back, A plays from help",name);
        QUIET(); ui_cancel(); tick(40); QUIET(); OK(g_ui,"%s: still held",name);
        set(NONE);tick(2);OK(!g_ui && g_answers==1,"%s: over",name);QUIET();
    }
#undef PRESS
}
// One physical switch goes through the real reader, game HID, hand glyph,
// Connect, More help and Lineup. Also keep holding it past the settle timeout.
static void guide_confirm(const char *path,NSString *glyph,void (^set)(int)) {
    set(1); tick(2);
    OK(tc_read(0).buttons==DM_BTN_A,"%s: the game receives A",path);
    pad_hand hand=hand_now(NULL);
    OK([hand_symbols(hand)[PG_A] isEqual:glyph],"%s: printed confirm glyph %@",path,glyph);
    guide_up(); tick(5); guide_seats(hand.who); tick(5);
    OK(ui_open() && !g_guide.sweep,"%s: held on open",path);
    set(0); tick(3); cg_connect(&g_guide); tick(3); set(1); tick(60);
    OK(ui_open() && g_guide.page==CG_XBOX && !g_guide.sweep,"%s: holding A from Connect cannot play",path);
    set(0); tick(3); set(1); tick(1);
    OK(g_guide.sweep && !g_guide.page,"%s: a fresh A on help plays",path);
    tick(180); OK(!g_ui && !tc_read(0).buttons,"%s: still held after settle",path);
    set(1); tick(2); OK(!tc_read(0).buttons,"%s: another held report stays masked",path);
    set(0); tick(3); set(1); OK(tc_read(0).buttons==DM_BTN_A,"%s: a fresh press reaches the game",path);
    set(0); tick(3); guide_up(); tick(3); guide_seats(hand.who); set(1); tick(1);
    OK(g_guide.sweep && !tc_read(0).buttons,"%s: A starts the lineup sweep",path);
    set(0); tick(45); OK(!g_ui && !tc_read(0).buttons,"%s: released during sweep",path);
}
static void t_guide_paths(void) {
    section("GUIDE: physical confirm on each input path, by place and by letter");
    for(int letters=0;letters<2;letters++) {
        setenv("DM_PAD_LETTERS",letters?"1":"0",1); dm_pad_letters_reset();
        NSString *glyph=letters?@"a.circle":@"b.circle";
        GC *gc=gc_connect(@"Xbox One",@"Xbox Wireless Controller"); Pad *g=gc.extendedGamepad;
        guide_confirm("GameController",glyph,^(int held){press(letters?g.buttonA:g.buttonB,held);gc_send(gc);});
        osk_up(10,0); tick(2);
        Btn *space=letters?g.buttonY:g.buttonX,*del=letters?g.buttonX:g.buttonY;
        press(space,1);gc_send(gc);tick(1);press(space,0);gc_send(gc);tick(1);TYPED(" ");
        press(del,1);gc_send(gc);tick(1);press(del,0);gc_send(gc);tick(1);TYPED("");
        ui_cancel();tick(3);gc_disconnect(gc);tc_reset(1);pad_slots_reset(&g_slots);
        Dev *raw=hid_connect(0x2dc8,0x301b,@"8BitDo",elements(16,0,0));
        for(uint32_t u=0x30;u<=0x35;u++)hid_value(raw,1,u,128);
        hid_value(raw,1,0x39,8);
        guide_confirm("raw HID",letters?@"circle.grid.cross.down.filled":@"circle.grid.cross.right.filled",
            ^(int held){hid_value(raw,9,letters?1:2,held);});
        hid_disconnect(raw);tc_reset(1);pad_slots_reset(&g_slots);
        for(int x=0;x<2;x++) {
            gip_pad *usb=usb_xbox(x,"USB pad");
            guide_confirm(x?"XUSB":"GIP",glyph,^(int held){
                uint8_t r[20]={x?0:0x20,x?20:0,0,x?0:14};
                r[x?3:4]=held<<(letters?4:5);usb_xbox_packet(usb,r,x?20:18);
            });
            g_gippads=usb->next;gippad_detach(usb);free(usb);tc_reset(1);pad_slots_reset(&g_slots);
        }
        Dev *steam=hid_connect(PAD_STEAM_VID,PAD_STEAM_PID_WIRED,@"Steam Controller",nil);
        guide_confirm("Steam",glyph,^(int held){
            uint8_t r[64]={1,0,1,60};uint32_t bits=held?(letters?PAD_STEAM_A:PAD_STEAM_B):0;
            memcpy(r+8,&bits,3);dev_report(steam,r,64);
        });
        hid_disconnect(steam);tc_reset(1);pad_slots_reset(&g_slots);
    }
    unsetenv("DM_PAD_LETTERS");dm_pad_letters_reset();
}
static void t_boxes(void) {
    section("BOX: every kind of controller types a name, answers an error; the game behind reads nothing");
    for (int nin = 0; nin < 2; nin++) {
        GC *c = nin ? gc_connect(@"Switch Pro Controller", @"Pro Controller") : gc_connect(@"DualSense", @"DualSense Wireless Controller"); Pad *g = c.extendedGamepad;
        t_box_with(nin ? "Pro Controller" : "DualSense", 0, TC_FULLKEY, DM_BTN_A, ^(what w) { press(nin ? g.buttonA : g.buttonB, w == A_); press(nin ? g.buttonB : g.buttonA, w == B_); push_to(g.leftThumbstick, w == RIGHT, 0); gc_send(c); }); gc_disconnect(c); tc_reset(1); pad_slots_reset(&g_slots);
    }
    S2 *p = s2_connect(S2_PID_PRO); t_box_with("Switch 2 Pro Controller", 0, TC_FULLKEY, DM_BTN_A, ^(what w) { p.buttons = w == A_ ? S2_A : w == B_ ? S2_B : 0; p.lx = w == RIGHT ? 1500 : 0; [p send]; }); s2_disconnect(p); tc_reset(1); pad_slots_reset(&g_slots);
    S2 *l = s2_connect(S2_PID_JOYCON_L), *r = s2_connect(S2_PID_JOYCON_R); t_box_with("Joy-Con 2 pair", 0, TC_DUAL, DM_BTN_A, ^(what w) { l.lx = w == RIGHT ? 1500 : 0; [l send]; r.buttons = w == A_ ? S2_A : w == B_ ? S2_B : 0; [r send]; }); s2_disconnect(r); s2_disconnect(l); tc_reset(1); pad_slots_reset(&g_slots);
    Dev *d = jc_connect(0), *e = jc_connect(1); nin_report(e, J_R, 0, 0, 0, 0); nin_report(e, 0, 0, 0, 0, 0); (void)tc_read(0);
    t_box_with("Joy-Con pair", 0, TC_DUAL, DM_BTN_A, ^(what w) { nin_report(d, 0, w == RIGHT ? 1400 : 0, 0, 0, 0); nin_report(e, w == A_ ? J_A : w == B_ ? J_B : 0, 0, 0, 0, 0); }); jc_disconnect(d); jc_disconnect(e); tc_reset(1); pad_slots_reset(&g_slots);
    Dev *h = hid_connect(0x0f0d, 0x00c1, @"HORIPAD S", elements(16, 0, 0)); for (uint32_t u = 0x30; u <= 0x35; u++) hid_value(h, 1, u, 128); hid_value(h, 1, 0x39, 8); hid_value(h, 9, 5, 1); hid_value(h, 9, 5, 0); (void)tc_read(0);
    t_box_with("HORIPAD by USB", 0, TC_FULLKEY, DM_BTN_A, ^(what w) { hid_value(h, 9, 3, w == A_); hid_value(h, 9, 2, w == B_); hid_value(h, 1, 0x30, w == RIGHT ? 255 : 128); }); hid_disconnect(h); tc_reset(1); pad_slots_reset(&g_slots);
    gip_pad *x = usb_xbox(0, "USB pad"); __block uint8_t *rep = calloc(1, 18); rep[0] = 0x20; rep[3] = 14; usb_xbox_packet(x, rep, 18);
    t_box_with("Xbox pad by USB", 0, TC_FULLKEY, DM_BTN_A, ^(what w) { rep[4] = w == A_ ? 1 << 5 : w == B_ ? 1 << 4 : 0; rep[10] = 0; rep[11] = w == RIGHT ? 0x7f : 0; usb_xbox_packet(x, rep, 18); });
    // Its d-pad left and right walk through the letters, and the key in focus stays where it is
    osk_up(10, 0); tick(1); for (int i = 0; i < 2; i++) { rep[4] = 1 << 5; usb_xbox_packet(x, rep, 18); tick(1); rep[4] = 0; usb_xbox_packet(x, rep, 18); tick(1); } int key = g_osk.focus; TYPED("gg");
    for (int i = 0; i < 2; i++) { rep[5] = i ? 1 << 3 : 1 << 2; usb_xbox_packet(x, rep, 18); tick(1); rep[5] = 0; usb_xbox_packet(x, rep, 18); tick(1); OK(g_osk.caret == 1 + i && g_osk.focus == key, "d-pad %s: before letter %d, on key %d", i ? "right" : "left", g_osk.caret, g_osk.focus); }
    osk_up(10, 0); tick(1); rep[4] = 1 << 4; usb_xbox_packet(x, rep, 18); tick(1); rep[4] = 0; usb_xbox_packet(x, rep, 18); tick(2); OK(!g_ui, "closed again"); free(rep); g_gippads = x->next; gippad_detach(x); free(x); tc_reset(1); pad_slots_reset(&g_slots);

    section("BOX: one Joy-Con alone, held sideways, left or right, Switch 1 or 2");
    for (int right = 0; right < 2; right++) {
        // Sideways: the button in A's place is the left one's down, the right one's X; B's is left and A; pushed to the right the stick goes to the left one's bottom, the right one's top
        Dev *j = jc_connect(right); nin_report(j, right ? J_SLR : J_SLL, 0, 0, 0, 0); nin_report(j, 0, 0, 0, 0, 0); (void)tc_read(0); uint32_t st = right ? TC_RIGHT : TC_LEFT;
        t_box_with(right ? "Joy-Con (R)" : "Joy-Con (L)", 0, st, right ? DM_BTN_X : DM_BTN_DOWN, ^(what w) { uint32_t b = w == A_ ? (right ? J_X : J_DOWN) : w == B_ ? (right ? J_A : J_LEFT) : 0; int y = w == RIGHT ? (right ? 1400 : -1400) : 0; nin_report(j, b, 0, right ? 0 : y, 0, right ? y : 0); });
        nin_report(j, right ? J_X : J_DOWN, 0, 0, 0, 0); int a = 0, b = 0, home; const void *who = NULL; hq_buttons(&home, &a, &b, &who); OK(a && !b && !home, "its A answers the quit prompt"); a = b = 0; cp_buttons(&a, &b); OK(a && !b, "and the player prompt");
        nin_report(j, right ? J_A : J_LEFT, 0, 0, 0, 0); hq_buttons(&home, &a, &b, &who); OK(!a && b, "its B too"); a = b = 0; cp_buttons(&a, &b); OK(!a && b, "and there");
        nin_report(j, right ? J_B | J_Y : J_UP | J_RIGHT, 0, 0, 0, 0); hq_buttons(&home, &a, &b, &who); OK(!a && !b, "its X and Y answer nothing"); nin_report(j, 0, 0, 0, 0, 0);
        quit_with(right ? "Joy-Con (R)" : "Joy-Con (L)", ^(uint32_t w) { nin_report(j, w == Q_HOME ? (right ? J_HOME : J_CAP) : w == Q_BACK ? (right ? J_A : J_LEFT) : 0, 0, 0, 0, 0); }, right); jc_disconnect(j); tc_reset(1); pad_slots_reset(&g_slots);
        S2 *s = s2_connect(right ? S2_PID_JOYCON_R : S2_PID_JOYCON_L); (void)tc_read(0);
        t_box_with(right ? "Joy-Con 2 (R)" : "Joy-Con 2 (L)", 0, st, right ? DM_BTN_X : DM_BTN_DOWN, ^(what w) { s.buttons = w == A_ ? (right ? S2_X : S2_DOWN) : w == B_ ? (right ? S2_A : S2_LEFT) : 0; int y = w == RIGHT ? (right ? 1500 : -1500) : 0; if (right) s.ry = y; else s.ly = y; [s send]; });
        s.buttons = right ? S2_X : S2_DOWN; [s send]; hq_buttons(&home, &a, &b, &who); OK(a && !b, "its A answers the quit prompt"); a = b = 0; cp_buttons(&a, &b); OK(a && !b, "and the player prompt");
        s.buttons = right ? S2_A : S2_LEFT; [s send]; hq_buttons(&home, &a, &b, &who); OK(!a && b, "its B too"); a = b = 0; cp_buttons(&a, &b); OK(!a && b, "and there"); s.buttons = 0; [s send];
        quit_with(right ? "Joy-Con 2 (R)" : "Joy-Con 2 (L)", ^(uint32_t w) { s.buttons = w == Q_HOME ? S2_HOME : w == Q_BACK ? (right ? S2_A : S2_LEFT) : 0; [s send]; }, 1); s2_disconnect(s); tc_reset(1); pad_slots_reset(&g_slots);
    }

    section("BOX: a split Joy-Con pair that macOS still lists as one controller: the right one's B is no A");
    {
        GC *both = gc_connect(@"Nintendo Switch Joy-Con (L/R)", @"Joy-Con (L/R)"); Dev *l = jc_connect(0), *r = jc_connect(1); nin_report(l, J_SLL, 0, 0, 0, 0); nin_report(r, J_SRR, 0, 0, 0, 0); nin_report(l, 0, 0, 0, 0, 0); nin_report(r, 0, 0, 0, 0, 0);
        for (int i = 0; i < 215; i++) nin_report(l, J_SLL | J_SRL, 0, 0, 0, 0);
        nin_report(l, 0, 0, 0, 0, 0); OK(jc1_gc_unread(REAL(both)) && g_jc1_pads && g_jc1_pads->next, "two pads here, one in macOS's list");
        press(both.extendedGamepad.buttonA, 1); gc_send(both); int a = 0, b = 0, home; const void *who = NULL; hq_buttons(&home, &a, &b, &who); OK(!a && !b, "macOS's word of its A comes first: no answer"); cp_buttons(&a, &b); OK(!a && !b, "nor for the player prompt");
        nin_report(r, J_A, 0, 0, 0, 0); hq_buttons(&home, &a, &b, &who); OK(!a && b, "the printed A of the right one, sideways, is B"); a = b = 0; cp_buttons(&a, &b); OK(!a && b, "there too");
        press(both.extendedGamepad.buttonA, 0); gc_send(both); nin_report(r, 0, 0, 0, 0, 0); jc_disconnect(l); jc_disconnect(r); gc_disconnect(both); tc_reset(1); pad_slots_reset(&g_slots);
    }

    section("BOX: a stuck button on a spare controller keeps the others from the game for 2 s, not for good");
    {
        GC *play = gc_connect(@"Xbox One", @"Xbox Wireless Controller"); S2 *spare = s2_connect(S2_PID_PRO); (void)tc_read(1); spare.buttons = S2_ZL; [spare send];
        for (int i = 0; i < 2; i++) {
            if (i) error_up(); else osk_up(10, 0);
            tick(2); press(play.extendedGamepad.buttonB, 1); gc_send(play); tick(1); press(play.extendedGamepad.buttonB, 0); gc_send(play); tick(1);
            if (!i) { press(play.extendedGamepad.buttonMenu, 1); gc_send(play); tick(1); press(play.extendedGamepad.buttonMenu, 0); gc_send(play); }
            OK(g_answers == 1 && g_ui, "answered, the spare one's ZL is down"); tick(110); OK(g_ui, "for less than 2 s the game waits"); tick(20); OK(!g_ui, "then it has its input");
            press(play.extendedGamepad.buttonB, 1); gc_send(play); OK(tc_read(0).buttons != 0, "player 1's press reaches the game"); press(play.extendedGamepad.buttonB, 0); gc_send(play);
        }
        spare.buttons = 0; [spare send]; s2_disconnect(spare); gc_disconnect(play); tc_reset(1); pad_slots_reset(&g_slots);
    }

    section("BOX: the GPU is lost: the game's wish for more players takes nothing from the notice");
    {
        OK(ctrl_support_with(0) == 1 && g_cp.phase != CP_OPEN, "as always: the prompt opens and answers");
        OK(ctrl_support_with(1) == -1 && g_cp.phase == CP_IDLE, "lost while the wish is on its way: no prompt"); OK(ctrl_support_with(2) == -1 && g_cp.phase == CP_IDLE, "lost before: no prompt");
        g_ui_dead = 0; tc_reset(1); pad_slots_reset(&g_slots);
    }

    section("BOX: a controller drops in mid-word with A held, comes back, another one types on");
    GC *c = gc_connect(@"Xbox One", @"Xbox Wireless Controller"); osk_up(10, 0); tick(1); press(c.extendedGamepad.buttonB, 1); push_to(c.extendedGamepad.leftThumbstick, 1, 0); gc_send(c); tick(1); TYPED("h"); int at = g_osk.focus;
    gc_disconnect(c); tick(120); TYPED("h"); OK(g_osk.focus == at && ui_open(), "nothing repeats while it is gone"); GAME(@"the game behind", 0, TC_FULLKEY, 0, 0, 0, 0, 0);
    p = s2_connect(S2_PID_PRO); tick(1); p.buttons = S2_LSTICK; [p send]; tick(1); p.buttons = 0; [p send]; tick(1); p.buttons = S2_A; [p send]; tick(1); p.buttons = 0; [p send]; tick(1); TYPED("hH"); s2_disconnect(p);
    c = gc_connect(@"Xbox One", @"Xbox Wireless Controller"); press(c.extendedGamepad.buttonMenu, 1); gc_send(c); tick(1); OK(g_answers == 1 && g_answer == 1, "+ on the one that came back: done"); gc_disconnect(c); tick(2); OK(!g_ui, "it drops with + held: the input is the game's again"); GAME(@"and nothing is left of it", 0, TC_FULLKEY, 0, 0, 0, 0, 0);

    section("BOX: the quit prompt over the keyboard, another app in front, a real keyboard, quitting");
    p = s2_connect(S2_PID_PRO); osk_up(10, 0); tick(1); p.buttons = S2_A; [p send]; tick(1); p.buttons = 0; [p send]; tick(1); TYPED("g");
    p.buttons = S2_HOME; for (int i = 0; i < 145; i++) { [p send]; tick(1); } OK(g_hq.phase == HQ_PROMPT && ui_open(), "Home held: the quit prompt"); p.buttons = 0; [p send]; tick(1); p.lx = 1500; p.buttons = S2_Y; [p send]; tick(60); TYPED("g");
    p.buttons = S2_B | S2_Y; [p send]; tick(3); p.buttons = S2_Y; [p send]; tick(60); OK(g_hq.phase == HQ_IDLE && ui_open() && g_osk.focus == 26, "B closes the prompt, what is held across it does nothing to the keyboard"); TYPED("g");
    p.buttons = 0; p.lx = 0; [p send]; tick(1); p.buttons = S2_Y; [p send]; tick(1); TYPED("g "); GAME(@"the game behind", 0, TC_FULLKEY, 0, 0, 0, 0, 0);
    input_sync(0, 0); tick(60); TYPED("g "); input_sync(1, 0); tick(60); TYPED("g "); p.buttons = 0; [p send]; tick(1); OK(ui_open(), "another app in front with Y held, and back: no space more");
    ui_typed(38, (uint16_t[]){'j'}, 1, 0); ui_typed(6, (uint16_t[]){0xD83D, 0xDE00}, 2, 0); ui_typed(122, (uint16_t[]){0xF704}, 1, 0); ui_typed(UI_KEY_TAB, (uint16_t[]){'\t'}, 1, 0); TYPED("g j\U0001F600"); ui_typed(UI_KEY_DELETE, (uint16_t[]){0x7F}, 1, 1); TYPED("g j"); GAME(@"a j typed is no A", 0, TC_FULLKEY, 0, 0, 0, 0, 0);
    ui_typed(UI_KEY_RETURN, (uint16_t[]){'\r'}, 1, 1); OK(!g_answers, "a Return held from before does not close it"); ui_typed(UI_KEY_HOME, NULL, 0, 0); ui_typed(38, (uint16_t[]){'M'}, 1, 0); ui_typed(UI_KEY_RETURN, (uint16_t[]){'\r'}, 1, 0); OK(g_answers == 1 && g_answer == 1, "Return: done"); TYPED("Mg j"); tick(2); OK(!g_ui, "over");
    osk_up(10, 0); ui_typed(UI_KEY_ESCAPE, (uint16_t[]){27}, 1, 0); OK(g_answers == 1 && !g_answer, "Escape: canceled"); osk_up(10, 3); OK(ui_open() && !g_answers, "asked again before the first one's keys are up"); ui_typed(UI_KEY_RETURN, NULL, 0, 0); OK(ui_open() && g_osk.note == OSK_NOTE_SHORT, "Return on too short a text"); ui_cancel(); ui_cancel(); tick(3); OK(g_answers == 1 && !g_answer && !g_ui, "the app quits: the game's thread is let go once");
    error_up(); ui_typed(UI_KEY_RIGHT, NULL, 0, 0); ui_typed(UI_KEY_ESCAPE, NULL, 0, 0); OK(g_answers == 1 && g_answer == HD_ERROR_OK, "Escape on the error is OK"); tick(2); error_up(); ui_typed(UI_KEY_RIGHT, NULL, 0, 0); ui_typed(UI_KEY_RETURN, NULL, 0, 0); OK(g_answer == HD_ERROR_QUIT, "Return takes the choice in focus"); tick(2);
    dm_input_hold(1); osk_up(10, 0); ui_cancel(); tick(2); p.buttons = S2_A; [p send]; GAME(@"a page still open behind the box keeps the input", 0, TC_FULLKEY, 0, 0, 0, 0, 0); p.buttons = 0; [p send]; dm_input_hold(0); s2_disconnect(p); tc_reset(1); pad_slots_reset(&g_slots);

    section("BOX: the buttons are called as the controller used last calls them, however it is read");
    {
        OK(hand_now(NULL).kind == PAD_KEYBOARD, "none there: the keyboard"); g_last = (pad_last){0};
        GC *xb = gc_connect(@"Xbox One", @"Xbox Wireless Controller"), *ds = gc_connect(@"DualSense", @"DualSense Wireless Controller"); OK(hand_now(NULL).kind == PAD_XBOX, "before any press: player 1's");
        press(ds.extendedGamepad.dpad.up, 1); gc_send(ds); pad_hand n = hand_now(NULL); OK(n.kind == PAD_PLAYSTATION && n.player == 2, "the DualSense's first press"); press(ds.extendedGamepad.dpad.up, 0); gc_send(ds); gc_send(xb); OK(hand_now(NULL).kind == PAD_PLAYSTATION, "a report without a press changes nothing");
        gip_pad *wired = usb_xbox(0, "USB pad"); uint8_t *b = calloc(1, 18); b[0] = 0x20; b[3] = 14; b[4] = 1 << 5; usb_xbox_packet(wired, b, 18); n = hand_now(NULL); OK(n.kind == PAD_XBOX && n.who == wired, "the wired Xbox pad"); NSArray *sy = hand_symbols(n); OK([sy[PG_A] isEqual:@"b.circle"] && [sy[PG_B] isEqual:@"a.circle"] && [sy[PG_L] hasPrefix:@"lb."], "and its own letters, not Nintendo's");
        S2 *s2 = s2_connect(S2_PID_PRO); s2.buttons = S2_ZR; [s2 send]; s2.buttons = 0; [s2 send]; OK(hand_now(NULL).kind == PAD_PRO2, "the Switch 2 Pro Controller"); S2 *jl = s2_connect(S2_PID_JOYCON_L); jl.buttons = S2_LEFT; [jl send]; jl.buttons = 0; [jl send]; OK(hand_now(NULL).kind == PAD_JOYCON2_L, "one Joy-Con 2");
        Dev *l = jc_connect(0); nin_report(l, J_L, 0, 0, 0, 0); nin_report(l, 0, 0, 0, 0, 0); OK(hand_now(NULL).kind == PAD_JOYCON_L, "one Joy-Con"); Dev *r = jc_connect(1); nin_report(r, 0, 0, 0, 0, 0); uint32_t there = 0; n = hand_now(&there); OK(n.kind == PAD_JOYCONS, "its other half joins: a pair, without a press");
        Dev *o = hid_connect(0x0f0d, 0x00c1, @"HORIPAD S", elements(16, 0, 0)); for (uint32_t u = 0x30; u <= 0x35; u++) hid_value(o, 1, u, 128); hid_value(o, 1, 0x39, 8); OK(hand_now(NULL).kind == PAD_JOYCONS, "a HORIPAD only plugged in"); hid_value(o, 9, 5, 1); hid_value(o, 9, 5, 0); OK(hand_now(NULL).kind == PAD_PRO, "and pressed");
        OK(there == (1u << CG_XBOX | 1u << CG_PLAYSTATION | 1u << CG_SWITCH2 | 1u << CG_JOYCON), "the kinds the guide has pages for: 0x%x", there); pad_last_press(&g_last, &g_key_who, 1); pad_last_press(&g_last, &g_key_who, 0); OK(hand_now(NULL).kind == PAD_KEYBOARD, "a key: the keyboard");
        press(xb.extendedGamepad.buttonHome, 1); gc_send(xb); OK(hand_now(NULL).kind == PAD_XBOX, "Home counts, so the quit prompt has its letters"); press(xb.extendedGamepad.buttonHome, 0); gc_send(xb); gc_disconnect(xb); n = hand_now(NULL); OK(n.kind == PAD_PLAYSTATION, "it goes: the next player's");
        jc_disconnect(l); jc_disconnect(r); s2_disconnect(jl); s2_disconnect(s2); hid_disconnect(o); g_gippads = wired->next; gippad_detach(wired); free(wired); free(b); gc_disconnect(ds); OK(hand_now(NULL).kind == PAD_KEYBOARD, "all gone"); tc_reset(1); pad_slots_reset(&g_slots); g_last = (pad_last){0};
    }

    section("BOX: the two middle buttons are called as they are printed on a PS4, PS3 and wired Xbox 360 controller");
    {
        #define MIDDLE(who, plus, minus) do { NSArray *m_ = hand_symbols(hand_now(NULL)); OK([m_[PG_PLUS] isEqual:plus] && [m_[PG_MINUS] isEqual:minus], who ": '%@' and '%@'", m_[PG_PLUS], m_[PG_MINUS]); } while (0)
        GC *p5 = gc_connect(@"DualSense", @"DualSense Wireless Controller"); MIDDLE("PS5", @"=Options", @"=Create"); gc_disconnect(p5);
        GC *p4 = gc_connect(@"DualShock 4", @"DUALSHOCK 4 Wireless Controller"); MIDDLE("PS4", @"=Options", @"=Share"); gc_disconnect(p4);
        Dev *p3 = hid_connect(0x054c, 0x0268, @"PLAYSTATION(R)3 Controller", nil); uint8_t r[49] = {1}; r[6] = r[7] = r[8] = r[9] = 128; r[3] = 1 << 5; dev_report(p3, r, 49); r[3] = 0; dev_report(p3, r, 49); MIDDLE("PS3", @"=Start", @"=Select"); hid_disconnect(p3);
        for (int x = 0; x < 2; x++) { gip_pad *d = usb_xbox(x, "USB pad"); if (x) MIDDLE("Xbox 360", @"=Start", @"=Back"); else MIDDLE("Xbox One", @"line.3.horizontal.circle", @"rectangle.on.rectangle.circle"); g_gippads = d->next; gippad_detach(d); free(d); }
        OK(hand_now(NULL).kind == PAD_KEYBOARD, "all gone"); tc_reset(1); pad_slots_reset(&g_slots); g_last = (pad_last){0};
    }

    section("BOX: face buttons on arriving controllers do not play; one macOS does not know is no Xbox pad");
    {
        #define OPEN(s) OK(ui_open() && g_guide.page == CG_NONE, s)
        g_last = (pad_last){0}; GC *xb = gc_connect(@"Xbox One", @"Xbox Wireless Controller"); guide_up(); tick(200);
        GC *mf = gc_connect(@"MFi", @"Some Gamepad"); uint32_t there = 0; hand_now(&there); OK(there == (1u << CG_XBOX | CG_ELSE), "an MFi pad beside it: 0x%x", there); press(mf.extendedGamepad.buttonB, 1); gc_send(mf); tick(30); OPEN("GameController's: its first press"); OK(hand_now(NULL).kind == PAD_GENERIC && !strcmp(pad_glyph(hand_now(NULL).kind, 0, PG_A), "b.circle"), "it has the usual letters"); press(mf.extendedGamepad.buttonB, 0); gc_send(mf); tick(10); OPEN("let go");
        gip_pad *wired = usb_xbox(0, "USB pad"); uint8_t *b = calloc(1, 18); b[0] = 0x20; b[3] = 14; b[4] = 1 << 4; tick(5); usb_xbox_packet(wired, b, 18); tick(30); OPEN("a wired Xbox pad's"); b[4] = 0; usb_xbox_packet(wired, b, 18); tick(10);
        Dev *o = hid_connect(0x2dc8, 0x301b, @"8BitDo", elements(16, 0, 0)); for (uint32_t u = 0x30; u <= 0x35; u++) hid_value(o, 1, u, 128); hid_value(o, 1, 0x39, 8); tick(5); __block int named = 0; hands(^(pad_hand h, int waiting) { (void)waiting; named += h.kind == PAD_OTHER; }); OK(!named, "not named yet"); hid_value(o, 9, 2, 1); tick(30); OPEN("a plain HID pad's, which is a player from it on"); pad_hand own = hand_now(&there); OK(own.kind == PAD_OTHER && own.there == CG_ELSE && !(there >> (CG_PAGES + 1)), "and it is in hand: 0x%x", there); hid_value(o, 9, 2, 0); tick(10); OPEN("and let go");
        S2 *s2 = s2_connect(S2_PID_PRO); s2.buttons = S2_A; [s2 send]; tick(30); OPEN("a Switch 2 Pro Controller's"); s2.buttons = 0; [s2 send]; tick(65); s2.buttons = S2_PLUS; [s2 send]; tick(2); OK(!ui_open(), "its second press starts the game"); s2.buttons = 0; [s2 send]; tick(3); OK(!g_ui, "over");
        guide_up(); tick(5); press(mf.extendedGamepad.buttonMenu, 1); gc_send(mf); tick(2); OK(!ui_open(), "opened again, the MFi pad is known: one press"); press(mf.extendedGamepad.buttonMenu, 0); gc_send(mf); tick(3); OK(!g_ui, "over");
        guide_up(); tick(200); S2 *jl = s2_connect(S2_PID_JOYCON_L); tick(5); press(xb.extendedGamepad.buttonMenu, 1); gc_send(xb); tick(2); OK(!ui_open(), "one that was there closes it while another has just come"); press(xb.extendedGamepad.buttonMenu, 0); gc_send(xb); tick(3);
        s2_disconnect(jl); s2_disconnect(s2); hid_disconnect(o); g_gippads = wired->next; gippad_detach(wired); free(wired); free(b); gc_disconnect(mf); gc_disconnect(xb); tc_reset(1); pad_slots_reset(&g_slots); g_last = (pad_last){0};
        #undef OPEN
    }

    section("BOX: a controller can play as soon as macOS has named it");
    {
        static const int ms[] = {16, 500, 1900, 5000}; g_reg = [NSMutableArray new]; g_last = (pad_last){0};
        static const struct { const char *category, *name; int vid, pid; } kind[] = {{"Xbox One", "Xbox Wireless Controller", 0x045e, 0x0b13}, {"DualSense", "DualSense Wireless Controller", 0x054c, 0x0ce6}, {"Switch Pro Controller", "Pro Controller", 0x057e, 0x2009}, {"MFi", "Some Gamepad", 0x1234, 1}};
        Dev *other = dev_new(0x0b05, 1, @"Some Other Pad", @"USB");   // one GameController never names, there all along
        for (int k = 0; k < 4; k++) for (int t = 0; t < 4; t++) for (int there = 0; there < 2; there++) for (int beside = 0; beside < 2; beside++) {
            Dev *d = dev_new(kind[k].vid, kind[k].pid, @(kind[k].name), @"Bluetooth"); [g_reg removeAllObjects]; if (beside) [g_reg addObject:other]; if (there) [g_reg addObject:d];
            guide_up(); step((uint64_t)ms[t] * MS); tick(1); if (!there) [g_reg addObject:d]; GC *c = gc_connect(@(kind[k].category), @(kind[k].name)); tick(5); Btn *b = c.extendedGamepad.buttonMenu;
            press(b, 1); gc_send(c); tick(1); OK(!ui_open(), "%s after %d ms, connected before %d: Menu plays", kind[k].category, ms[t], there);
            press(b, 0); gc_send(c); tick(8); OK(!g_ui, "over"); gc_disconnect(c); tc_reset(1); pad_slots_reset(&g_slots); g_last = (pad_last){0};
        }
        // Two alike, one there and one new, both named at once: neither is taken for the one that was there. A wired Xbox pad read here goes by its own entry
        [g_reg removeAllObjects]; Dev *a = dev_new(0x045e, 0x0b13, @"Xbox Wireless Controller", @"Bluetooth"), *z = dev_new(0x045e, 0x0b13, @"Xbox Wireless Controller", @"Bluetooth"); [g_reg addObject:a]; guide_up(); tick(30); [g_reg addObject:z]; GC *one = gc_connect(@"Xbox One", @"Xbox Wireless Controller");
        press(one.extendedGamepad.buttonB, 1); gc_send(one); tick(2); OK(ui_open(), "one of two alike, one of them new"); press(one.extendedGamepad.buttonB, 0); gc_send(one); tick(8); ui_cancel(); tick(2); gc_disconnect(one); tc_reset(1); pad_slots_reset(&g_slots);
        for (int there = 0; there < 2; there++) {
            [g_reg removeAllObjects]; Dev *u = dev_new(0x0e6f, 1, @"USB pad", @"USB"); if (there) [g_reg addObject:u]; guide_up(); tick(94); if (!there) [g_reg addObject:u]; gip_pad *w = usb_xbox(0, "USB pad"); w->entry = (uint64_t)u.loc; uint8_t *r = calloc(1, 18); r[0] = 0x20; r[3] = 14; tick(3);
            r[4] = 4; usb_xbox_packet(w, r, 18); tick(1); OK(!ui_open(), "a wired Xbox pad named 1.5 s after, connected before %d", there); r[4] = 0; usb_xbox_packet(w, r, 18); tick(8); ui_cancel(); tick(2); OK(!g_ui, "over"); g_gippads = w->next; gippad_detach(w); free(w); free(r); tc_reset(1); pad_slots_reset(&g_slots);
        }
        g_reg = nil; g_last = (pad_last){0};
    }

    section("BOX: two controllers nobody knows, one on a cable and one on Bluetooth: the guide goes by the one in hand");
    {
        Dev *pad[2]; for (int i = 0; i < 2; i++) { pad[i] = hid_connect_by(i ? @"Bluetooth" : @"USB", 0x2dc8, 0x301b + i, i ? @"Pad by air" : @"Pad by wire", elements(16, 0, 0)); for (uint32_t u = 0x30; u <= 0x35; u++) hid_value(pad[i], 1, u, 128); hid_value(pad[i], 1, 0x39, 8); hid_value(pad[i], 9, 8, 1); hid_value(pad[i], 9, 8, 0); }
        guide_up(); tick(2);
        for (int i = 0; i < 6; i++) {
            int air = i & 1; hid_value(pad[air], 9, 8, 1); hid_value(pad[air], 9, 8, 0); tick(1); uint32_t there; pad_hand h = hand_now(&there); cg_hands(&g_guide, h.kind, h.player, there, h.there);   // as ui_look
            guide_seats(h.who); OK(there == CG_ELSE && h.kind == PAD_OTHER && h.player == 1 + air, "both are there (0x%x), player %d is in hand", there, h.player); OK(g_guide.nseats == 2 && g_guide.used == h.who && g_guide.player == 1 + air && g_guide.mine == CG_ELSE, "each has a seat, and the one %s is the one used last", air ? "on Bluetooth" : "on a cable");
        }
        ui_cancel(); tick(3); for (int i = 0; i < 2; i++) hid_disconnect(pad[i]); tc_reset(1); pad_slots_reset(&g_slots); g_last = (pad_last){0};
    }

    section("BOX: L and R held to join two Joy-Con, with L mapped to Left or A in the game: the guide stays as it is");
    for (int i = 0; i < 3; i++) for (int two = 0; two < 2; two++) {
        static const char *const map[3] = {"", "L=Left", "L=A"}; static const uint64_t l_is[3] = {DM_BTN_L, DM_BTN_LEFT, DM_BTN_A}; pad_map_default(&g_padmap); if (i) OK(!pad_map_parse(&g_padmap, map[i]), "%s", map[i]);
        Dev *l = nil, *r = nil; S2 *l2 = nil, *r2 = nil; void (^send)(int, int);
        if (two) { l2 = s2_connect(S2_PID_JOYCON_L); r2 = s2_connect(S2_PID_JOYCON_R); S2 *a = l2, *b = r2; send = ^(int L, int R) { step(16 * MS); a.buttons = L ? S2_L : 0; b.buttons = R ? S2_R : 0; [a send]; [b send]; }; }
        else { l = jc_connect(0); r = jc_connect(1); nin_report(r, J_X, 0, 0, 0, 0); nin_report(r, 0, 0, 0, 0, 0); Dev *a = l, *b = r; send = ^(int L, int R) { nin_report(a, L ? J_L : 0, 0, 0, 0, 0); nin_report(b, R ? J_R : 0, 0, 0, 0, 0); }; }
        uint64_t seen; int32_t ax[4]; send(0, 0); (void)tc_read(0); dm_input_peek(&seen, ax); (void)dm_input_peek_raw(); send(1, 0); dm_input_peek(&seen, ax); OK(seen == l_is[i] && dm_input_peek_raw() == DM_BTN_L, "%s: what the other boxes read is as the player made it (0x%llx), the guide's is L", map[i], (unsigned long long)seen); send(0, 0); (void)tc_read(0);
        for (int apart = 0; apart < 40; apart += 13) for (int last = 0; last < 2; last++) {
            guide_up(); tick(2); g_guide.page = CG_JOYCON; for (int n = 0; n <= apart; n++) { send(1, 0); tick(1); } for (int n = 0; n < 190; n++) { send(1, 1); tick(1); } for (int n = 0; n < 5; n++) { send(!last, last); tick(1); } for (int n = 0; n < 5; n++) { send(0, 0); tick(1); }
            OK(ui_open() && g_guide.page == CG_JOYCON, "%s, Joy-Con%s: open %d, page %d", map[i], two ? " 2" : "", ui_open(), g_guide.page);
            send(0, 1); tick(3); send(0, 0); tick(2); OK(g_guide.page == CG_JOYCON + 1, "R alone turns the page"); send(1, 0); tick(3); send(0, 0); tick(2); OK(ui_open() && g_guide.page == CG_JOYCON, "and L, as printed, turns it back"); ui_cancel(); tick(3); OK(!g_ui, "over");
        }
        // Held as the guide closes: what it is in the game is waited for too
        guide_up(); tick(2); send(1, 0); tick(1); ui_cancel(); tick(5); OK(g_ui && !ui_open() && !tc_read(0).buttons, "closed with L held: the game waits"); send(0, 0); tick(3); OK(!g_ui, "until it is let go");
        if (two) { s2_disconnect(l2); s2_disconnect(r2); } else { jc_disconnect(l); jc_disconnect(r); } tc_reset(1); pad_slots_reset(&g_slots); g_last = (pad_last){0}; pad_map_default(&g_padmap);
    }

    section("BOX: what the game asks for waits behind the controller guide; the keyboard closes it");
    {
        __block int ran = 0; after_guide(^{ ran++; }); OK(ran == 1, "no guide: at once"); guide_up(); after_guide(^{ ran += 10; }); tick(5); OK(ran == 1, "it waits"); ui_cancel(); tick(2); OK(ran == 11 && !g_ui, "and comes once it is over");
        guide_up(); cg_go(&g_guide,CG_PLAYSTATION); ui_typed(UI_KEY_RIGHT, NULL, 0, 0); ui_typed(UI_KEY_TAB, (uint16_t[]){'\t'}, 1, 0); OK(g_guide.page == 2, "the arrow and Tab"); ui_typed(UI_KEY_TAB, (uint16_t[]){0x19}, 1, 0); ui_typed(UI_KEY_LEFT, NULL, 0, 0); ui_typed(UI_KEY_LEFT, NULL, 0, 0); OK(g_guide.page == CG_XBOX, "back and round");
        static const unsigned close_with[] = {UI_KEY_RETURN, UI_KEY_ENTER, UI_KEY_SPACE, UI_KEY_ESCAPE}; ui_cancel(); tick(2); for (int i = 0; i < 4; i++) { guide_up(); ui_typed(close_with[i], NULL, 0, 1); OK(ui_open(), "held from before: no"); ui_typed(close_with[i], NULL, 0, 0); OK(!ui_open(), "key %u closes it", close_with[i]); tick(2); OK(!g_ui && g_answers == 1, "over"); }
    }

    section("BOX: quitting behind the open guide with a button held: what the game asked for is refused at once, and nobody waits");
    {
        S2 *q = s2_connect(S2_PID_PRO); guide_up(); const int was = g_njobs; pthread_t t; g_support_done = 0; pthread_create(&t, NULL, support_thread, NULL); for (int i = 0; i < 2000 && *(volatile int *)&g_njobs == was; i++) usleep(1000);
        usleep(20000); tick(2); OK(ui_open() && !g_support_done && g_cp.phase == CP_IDLE, "the game's wish for players waits behind the guide");
        for (int i = 0; i < 145; i++) { q.buttons = S2_HOME; [q send]; tick(1); } q.buttons = S2_Y; [q send]; tick(1); q.buttons = S2_Y | S2_A; [q send]; tick(1); OK(g_quits == 1, "Home, then A with Y held: it quits");
        OK(command_q() == NSTerminateNow, "nothing holds the app"); tick(2); for (int i = 0; i < 500 && !g_support_done; i++) usleep(1000);
        OK(!g_ui, "the guide is gone, though the buttons are still down"); OK(g_support_done && g_support == -1 && g_cp.phase == CP_IDLE, "the wish is refused, not opened (%s, %d)", g_support_done ? "answered" : "the game's thread still waits", g_support);
        q.buttons = 0; [q send]; prompt_over(); tick(3); pthread_join(t, NULL); s2_disconnect(q); tc_reset(1); pad_slots_reset(&g_slots);
    }

    section("BOX: an Xbox pad and a DualSense answer the quit prompt as they answer the game: right quits, bottom goes back");
    for (int i = 0; i < 2; i++) {
        GC *c2 = i ? gc_connect(@"DualSense", @"DualSense Wireless Controller") : gc_connect(@"Xbox One", @"Xbox Wireless Controller"); int a = 0, b = 0, home; const void *who = NULL;
        press(c2.extendedGamepad.buttonB, 1); hq_buttons(&home, &a, &b, &who); OK(a && !b, "the right button is A"); a = b = 0; cp_buttons(&a, &b); OK(a && !b, "for the player prompt too"); press(c2.extendedGamepad.buttonB, 0); press(c2.extendedGamepad.buttonA, 1); hq_buttons(&home, &a, &b, &who); OK(!a && b, "the bottom one is B"); a = b = 0; cp_buttons(&a, &b); OK(!a && b, "there too");
        press(c2.extendedGamepad.buttonA, 0); gc_disconnect(c2); tc_reset(1); pad_slots_reset(&g_slots);
    }

    section("Home on controllers read as plain HID: held, it opens the quit prompt, B closes it");
    h = hid_connect(0x0f0d, 0x00c1, @"HORIPAD S", elements(16, 0, 0)); for (uint32_t u = 0x30; u <= 0x35; u++) hid_value(h, 1, u, 128); hid_value(h, 1, 0x39, 8); hid_value(h, 9, 5, 1); GAME(@"its L reaches the game", 0, TC_FULLKEY, DM_BTN_L, 0, 0, 0, 0); hid_value(h, 9, 5, 0); (void)tc_read(0);
    for (int i = 0; i < 140; i++) { hid_value(h, 9, 13, 1); step(16 * MS); } OK(g_hq.phase == HQ_PROMPT, "open"); hid_value(h, 9, 13, 0); hid_value(h, 9, 2, 1); OK(g_hq.phase == HQ_SETTLE, "B closes it"); GAME(@"and does not reach the game", 0, TC_FULLKEY, 0, 0, 0, 0, 0); hid_value(h, 9, 2, 0); OK(g_hq.phase == HQ_IDLE, "over");
    hid_disconnect(h); tc_reset(1); pad_slots_reset(&g_slots);
}

// ---- The notices, as the game's threads put them up (front_message, front_save_failed) ----
typedef struct { int save, err, waits; pthread_t t; _Atomic int over; } notice;   // save 0: an error of the game's
static void *notice_thread(void *p) { notice *n = p; if (n->save) front_save_failed(n->err, n->waits); else front_message("2162-0001", "Something went wrong."); n->over = 1; return NULL; }
static void notice_up(notice *n) { const int was = g_njobs; n->over = 0; pthread_create(&n->t, NULL, notice_thread, n); for (int i = 0; i < 2000 && *(volatile int *)&g_njobs == was; i++) usleep(1000); usleep(20000); step(0); }
static int notice_over(notice *n) { tick(3); for (int i = 0; i < 2000 && !n->over; i++) usleep(1000); if (!n->over) { OK(0, "the game's thread still waits"); return 0; } pthread_join(n->t, NULL); g_quits = 0; g_hq = (home_quit){0}; return 1; }
static double tapped(GC *c, double hz, double s) {   // until the box is answered, at most s seconds: when that was
    const uint64_t t0 = g_t; int down = 0; while (ui_open() && g_t - t0 < (uint64_t)(s * 1e9)) { const double at = (double)(g_t - t0) / 1e9; const int on = at * hz - floor(at * hz) < .08 * hz; if (on != down) other_a(c, down = on); tick(1); }
    if (down) other_a(c, 0); return (double)(g_t - t0) / 1e9;
}
static void t_notices(void) {
    section("BOX: a notice stands until the players pause; one player's stick and another's A quit nothing by accident");
    GC *a = gc_connect(@"Xbox One", @"Xbox Wireless Controller"), *b = gc_connect(@"Xbox One", @"Xbox Wireless Controller"); step(0);
    for (int save = 0; save < 2; save++) {
        const char *is = save ? "a save waits" : "an error of the game's"; notice n = {.save = save, .err = ENOSPC, .waits = 1};
        for (int hz = 2; hz <= 8; hz *= 2) {
            tapping(a, hz, 1); notice_up(&n); const double t = tapped(a, hz, 4.9); OK(ui_open(), "%s, A %d times a second: open after 4.9 s (%.2f)", is, hz, t); tick(50); OK(ui_open(), "%s: nobody has answered yet", is); other_a(a, 1); tick(1); OK(!ui_open() && !g_quits, "%s: after a pause of 0.8 s the next A does", is); other_a(a, 0); if (!notice_over(&n)) return; }
        notice_up(&n); const double t = tapped(a, 10, 20); OK(t > 4.9 && t < 5.3, "%s, a button that never pauses: answered after %.2f s, 5 at most", is, t); if (!notice_over(&n)) return;
        notice_up(&n); tick(30); other_a(a, 1); tick(1); OK(ui_open(), "%s: an A after half a second is too soon", is); other_a(a, 0); tick(30); OK(ui_open(), "%s", is); tick(20); other_a(a, 1); tick(1); OK(!ui_open(), "%s: read, then A: closed", is); other_a(a, 0); if (!notice_over(&n)) return;
        // The stick while nobody can answer yet, the stick and A at once, and one player's stick before another's A
        push_to(b.extendedGamepad.leftThumbstick, 1, 0); gc_send(b); notice_up(&n); tick(2); push_to(b.extendedGamepad.leftThumbstick, 0, 0); gc_send(b); tick(2); push_to(b.extendedGamepad.leftThumbstick, 1, 0); gc_send(b); tick(5); push_to(b.extendedGamepad.leftThumbstick, 0, 0); gc_send(b); tick(80); OK(g_dlg.focus == HD_ERROR_OK, "%s: the stick of somebody who plays on moves nothing", is);
        push_to(b.extendedGamepad.leftThumbstick, 1, 0); other_a(b, 1); tick(1); OK(!ui_open() && !g_quits, "%s: stick and A at once take the choice that was in focus", is); push_to(b.extendedGamepad.leftThumbstick, 0, 0); other_a(b, 0); if (!notice_over(&n)) return;
        notice_up(&n); tick(80); push_to(b.extendedGamepad.leftThumbstick, 1, 0); gc_send(b); tick(2); push_to(b.extendedGamepad.leftThumbstick, 0, 0); gc_send(b); tick(2); OK(g_box.choices.count == (save ? 1 : 2), "%s: %d choices", is, (int)g_box.choices.count); other_a(a, 1); tick(1);
        OK(!ui_open() && g_quits == !save, "%s: %s", is, save ? "it has no Quit, so no A can take it" : "it can still be left by going to Quit"); g_save_waits = 1; if (!save) OK(command_q() == NSTerminateNow, "and nothing asks again"); g_save_waits = g_ui_leaving = 0; other_a(a, 0); if (!notice_over(&n)) return;
    }
    static const struct { int err, waits; const char *title; } says[] = {{ENOSPC, 1, "Not enough space to save"}, {EDQUOT, 1, "Not enough space to save"}, {EIO, 1, "Smash cannot save yet"}, {ENOSPC, 0, "Smash could not save"}, {EIO, 0, "Smash could not save"}};
    for (size_t i = 0; i < N(says); i++) { notice n = {.save = 1, .err = says[i].err, .waits = says[i].waits}; notice_up(&n); OK([g_box.title isEqual:@(says[i].title)], "errno %d, %s: '%@'", says[i].err, says[i].waits ? "it waits" : "refused", g_box.title); ui_typed(UI_KEY_RETURN, NULL, 0, 0); OK(!ui_open(), "Return closes it at once"); if (!notice_over(&n)) return; }
    gc_disconnect(a); gc_disconnect(b); tc_reset(1); pad_slots_reset(&g_slots); g_last = (pad_last){0};
}

// ---- The guide and the first press of a controller GameController reads on its own queue ----
static void t_guide_first_press(void) {
    NSArray *key = @[GCInputButtonB, GCInputButtonA];   // the Switch's A and B
    for (int k = 0; k < 2; k++) for (int late = 0; late < 2; late++) for (int joins = 0; joins < 2; joins++) for (int tap = 0; tap < 2; tap++) {
        section("GUIDE: a new controller's first press closes nothing, wherever the main thread is just then");
        const char *is = [[NSString stringWithFormat:@"%s%s%s%s", k ? "B" : "A", late ? ", the main thread late" : "", joins ? ", joining with it" : "", tap ? ", a quick tap" : ""] UTF8String];
        g_last = (pad_last){0}; g_press_to_join = joins; guide_up(); tick(5); Live *in = g_next_live = [Live new];
        [g_reg removeAllObjects]; [g_reg addObject:dev_new(0x054c, 0x0ce6, @"DualSense Wireless Controller", @"Bluetooth")]; GC *c = gc_connect(@"DualSense", @"DualSense Wireless Controller"); step(0);
        // The box's clock comes round when the game's side has the press and the mailbox's word of it has not gone out; one without a player gives the game nothing then
        __block int came = 0; if (!joins) g_meanwhile = ^{ came = 1; ui_turn((double)g_t / 1e9); };
        [in report:@[key[(NSUInteger)k]] stick:0]; if (tap && joins) [in report:@[] stick:0]; [in said]; OK(joins || came, "%s: in between", is); OK(ui_open(), "%s: still open", is);
        if (tap && !joins) { [in report:@[] stick:0]; [in said]; }
        ui_turn((double)g_t / 1e9); OK(ui_open(), "%s: the next turn", is); if (late) step(700 * MS);
        tick(1); OK(ui_open(), "%s: and the next", is); tick(4); OK(ui_open() && g_guide.page == CG_NONE, "%s: open", is); OK(pad_slot_of(&g_slots, (__bridge const void *)c) == 0, "%s: it is player 1", is);
        [in report:@[] stick:0]; [in said]; tick(3); OK(ui_open(), "%s: let go: open", is); tick(65); [in report:@[GCInputButtonMenu] stick:0]; [in said]; tick(1); OK(!ui_open(), "%s: its next press closes the guide", is);
        [in report:@[] stick:0]; [in said]; tick(3); OK(!g_ui, "%s: over", is); g_meanwhile = nil; gc_disconnect(c); [g_reg removeAllObjects]; g_press_to_join = 0; tc_reset(1); pad_slots_reset(&g_slots);
    }
}

// ---- DM_PAD_MERGE: every controller is player 1 ----
static void t_merge(void) {
    section("DM_PAD_MERGE: one player on five kinds of controller; one that goes takes only its own with it");
    g_merge = 1; g_jc1_joy = 0; const int joy = g_joy; g_joy = 0; tc_reset(1);
    Live *in = g_next_live = [Live new]; GC *ds = gc_connect(@"DualSense", @"DualSense Wireless Controller"), *xb = gc_connect(@"Xbox One", @"Xbox Wireless Controller"); S2 *s2 = s2_connect(S2_PID_PRO); Dev *jr = jc_connect(1);
    Dev *hid = hid_connect(0x2dc8, 0x301b, @"8BitDo Ultimate 2C", elements(16, 0, 0)); for (uint32_t u = 0x30; u <= 0x35; u++) hid_value(hid, 1, u, 128); hid_value(hid, 1, 0x39, 8);
    gip_pad *gip = usb_xbox(0, "PDP Wired Controller"); uint8_t g[18] = {0x20, 0, 0, 14}; usb_xbox_packet(gip, g, 18); step(0); GAME(@"at rest", 0, TC_FULLKEY, 0, 0, 0, 0, 0);
    // Each holds something of its own, and none of them sends another report after that
    int16_t v = 32767; g[4] = 4; memcpy(g + 12, &v, 2); usb_xbox_packet(gip, g, 18); hid_value(hid, 9, 2, 1); s2.buttons = S2_L; [s2 send]; nin_report(jr, J_ZR, 0, 0, 0, 0); press(xb.extendedGamepad.buttonY, 1); push_to(xb.extendedGamepad.rightThumbstick, -1, 0); gc_send(xb);
    [in report:@[GCInputButtonA, GCInputLeftThumbstickButton] stick:.5f]; [in said]; step(0); const uint64_t held = DM_BTN_PLUS | DM_BTN_A | DM_BTN_L | DM_BTN_ZR | DM_BTN_X;
    GAME(@"everything any of them holds, the stick pushed furthest", 0, TC_FULLKEY, held | DM_BTN_B | DM_BTN_LS, 0, F, -F, 0); GAME(@"and again", 0, TC_FULLKEY, held | DM_BTN_B | DM_BTN_LS, 0, F, -F, 0);
    gc_disconnect(ds); GAME(@"the DualSense goes: the others hold on, without a report", 0, TC_FULLKEY, held, 0, F, -F, 0); step(0); GAME(@"and stay", 0, TC_FULLKEY, held, 0, F, -F, 0);
    // The focus goes and comes back
    g_in.pad_on = 0; pads_release(); GAME(@"another app in front", 0, TC_FULLKEY, 0, 0, 0, 0, 0); g_in.pad_on = 1; pads_reread(); step(0); GAME(@"back: what is held counts", 0, TC_FULLKEY, held, 0, F, -F, 0);
    g_gippads = gip->next; gippad_detach(gip); free(gip); GAME(@"the wired Xbox pad goes, its stick with it", 0, TC_FULLKEY, held & ~DM_BTN_PLUS, 0, 0, -F, 0);
    s2_disconnect(s2); GAME(@"the Switch 2 one goes", 0, TC_FULLKEY, DM_BTN_A | DM_BTN_ZR | DM_BTN_X, 0, 0, -F, 0); jc_disconnect(jr); GAME(@"the Joy-Con goes", 0, TC_FULLKEY, DM_BTN_A | DM_BTN_X, 0, 0, -F, 0);
    // Two hold the same button: it is up when both have let go
    press(xb.extendedGamepad.buttonY, 0); press(xb.extendedGamepad.buttonB, 1); push_to(xb.extendedGamepad.rightThumbstick, 0, 0); gc_send(xb); GAME(@"A on both", 0, TC_FULLKEY, DM_BTN_A, 0, 0, 0, 0); hid_value(hid, 9, 2, 0); GAME(@"one lets go", 0, TC_FULLKEY, DM_BTN_A, 0, 0, 0, 0);
    hid_disconnect(hid); GAME(@"and goes", 0, TC_FULLKEY, DM_BTN_A, 0, 0, 0, 0); gc_disconnect(xb); GAME(@"the last one goes: nothing stays pressed", 0, TC_FULLKEY, 0, 0, 0, 0, 0);
    g_merge = 0; g_jc1_joy = 1; g_joy = joy; tc_reset(1); pad_slots_reset(&g_slots);
}

// ---- A controller is gone while Smash plays ----
static void looks(double s) { for (int i = 0; i < (int)(s * 4 + .5); i++) { step(250 * MS); pads_gone_look(); if (g_ui) ui_turn((double)g_t / 1e9); } }   // as the timer in pads_start
static void gone_over(void) { g_watch = (pad_watch){0}; g_ui = UI_NONE; g_ui_answer = nil; g_guide = (ctrl_guide){0}; g_guide_paused = 0; g_line = nil; g_lines = 0; dm_input_hold_by(DM_HOLD_FRONT, 0); prompt_over(); tc_reset(1); pad_slots_reset(&g_slots); g_last = (pad_last){0}; g_focus = 1; }
static void t_guide_close(void) {
    section("GUIDE: two Joy-Con reports in either order have one place without pressing");
    for(int side=0;side<2;side++) {
        gone_over();g_press_to_join=0;guide_up();tick(3);
        Dev *first=jc_connect(side);tick(3);const void *owner=g_slots.owner[0];
        OK(owner && pad_slot_mask(&g_slots)==1,"first side %d",side);
        Dev *second=jc_connect(!side);tick(3);
        OK(g_slots.owner[0]==owner && pad_slot_mask(&g_slots)==1 && hand_now(NULL).kind==PAD_JOYCONS,"pair keeps its slot");
        ui_cancel();tick(3);jc_disconnect(second);jc_disconnect(first);
    }
    gone_over();guide_up();tick(2);
    Dev *receiver=hid_connect(0x3434,0xd030,@"Keychron Link",elements(16,0,0));tick(3);
    OK(!pad_slot_mask(&g_slots) && !g_guide.previousCount,"idle receiver never gets a panel");
    Dev *raw=hid_connect(0,0,@"Lic Pro Controller",elements(14,1,0));tick(2);
    OK(!pad_slot_mask(&g_slots) && g_guide.previousCount==1,"identifiable protocol waits for response");
    uint8_t info[49]={0x21};info[13]=0x82;info[14]=0x02;dev_report(raw,info,49);step(600*MS);nin_calibration(raw);nin_report(raw,0,0,0,0,0);tick(2);
    OK(pad_slot_mask(&g_slots)==1 && g_guide.previousCount==1,"real report assigns a slot");
    ui_cancel();tick(3);hid_disconnect(raw);hid_disconnect(receiver);
    for(int steam=0;steam<=1;steam++) {
        gone_over();guide_up();tick(2);
        Dev *pad=steam?hid_connect(PAD_STEAM_VID,PAD_STEAM_PID_WIRED,@"Steam Controller",nil):
            hid_connect(0x054c,0x0268,@"PLAYSTATION(R)3 Controller",nil);
        uint8_t report[64]={1,0,1,60}; if(!steam) { report[2]=report[3]=0; memset(report+6,128,4); }
        dev_report(pad,report,steam?64:49);tick(3);
        OK(pad_slot_mask(&g_slots)==1 && g_guide.previousCount==1,"neutral report, Steam %d",steam);
        ui_cancel();tick(3);hid_disconnect(pad);
    }
    section("GUIDE: leave Controls or Connect, including a controller going away");
    for(int i=0;i<5;i++) {
        gone_over(); g_press_to_join=0; g_save_waits=0;
        holder h=holder_new(0); guide_open(1); tick(3);
        h.set(H_X); tick(2); h.set(H_NONE); tick(2);
        OK(g_guide.mode==CG_TEST && g_focus==2 && ui_open(),"Controls on release");
        if(i==0)ui_cancel(); // Command-G while the guide is up
        if(i==1){h.gone(); tick(3); OK(g_guide.mode==CG_LINEUP,"owner gone"); ui_cancel();}
        if(i==2) {h.set(H_B);tick(55);h.set(H_NONE);tick(2);
            OK(ui_open() && g_guide.mode==CG_LINEUP,"held Back");
            h.set(H_PLAY); tick(40); OK(g_ui && !tc_read(0).buttons,"held Play cannot reach game");h.set(H_NONE);}
        if(i==3){cg_connect(&g_guide);tick(2);h.set(H_PLAY);tick(3);h.set(H_NONE);}
        if(i==4){ui_typed(UI_KEY_ESCAPE,NULL,0,0); OK(g_guide.mode==CG_LINEUP && ui_open(),"Escape leaves Controls");
            ui_typed(UI_KEY_ESCAPE,NULL,0,0);}
        tick(45); OK(!g_ui && g_focus==1,"closed %d",i); if(i!=1)h.gone();
    }
    gone_over();
}
static void t_gone(void) {
    section("GONE: the only controller goes: the guide keeps the lost panel while Smash waits");
    g_watch_on = 1; gone_over();
    for (int k = 0; k < 5; k++) {
        holder h = holder_new(k); h.set(H_A); h.set(H_NONE); looks(1); OK(!g_ui && g_focus == 1, "%s is there: nothing", h.name); h.gone(); looks(2.5); OK(!g_ui && g_focus == 1, "%s: gone for a moment", h.name);
        looks(1); OK(g_ui == UI_GUIDE && ui_open() && g_focus == 2 && !g_lines && g_guide.lost==1, "%s: after 3 s the guide keeps the lost panel and Smash waits", h.name);
        h = holder_new(k); tick(5); OK(ui_open() && g_focus == 2, "%s: back: still open", h.name); h.set(H_B); tick(2); h.set(H_NONE); tick(10); OK(ui_open() && g_focus == 2, "%s: back button stays in guide", h.name); OK(!g_guide.lost,"%s: live panel restored",h.name);
        OK(!tc_read(0).buttons, "and the game reads nothing of it"); tick(65); h.set(H_PLAY); tick(2); h.set(H_NONE); tick(5); OK(!g_ui && g_focus == 1, "%s: the second closes the guide, and Smash goes on", h.name); looks(5); OK(!g_ui, "and that was all"); h.gone(); gone_over();
    }
    section("GONE: one of several pauses too");
    GC *a=gc_connect(@"Xbox One",@"Xbox Wireless Controller"), *b=gc_connect(@"DualSense",@"DualSense Wireless Controller"), *c=gc_connect(@"Switch Pro Controller",@"Pro Controller");
    looks(1); gc_disconnect(c); looks(2.5); OK(!g_ui,"brief gap"); looks(1);
    OK(ui_open() && g_focus==2 && g_guide.lost==4,"P3 away"); ui_cancel();tick(3);looks(20);OK(!g_ui,"once");
    pads_reassign();looks(10);OK(!g_ui,"reassign");g_press_to_join=0;pads_changed(nil);looks(5);
    input_sync(0,0);gc_disconnect(b);looks(20);OK(!g_ui,"away");input_sync(1,0);looks(4);
    OK(ui_open() && g_focus==2 && g_guide.lost==2,"P2 away"); ui_cancel();tick(3);gc_disconnect(a);looks(4);OK(ui_open() && g_guide.lost==1,"last controller");
    window_left(0, 0); g_focus = 2; input_sync(1, 0); looks(1); OK(ui_open(), "it is open still after another app was in front"); ui_cancel(); tick(2); OK(!g_ui && g_focus == 1, "closed with the mouse: Smash goes on"); looks(20); OK(!g_ui, "and it does not come back by itself"); gone_over();
    section("GONE: two Joy-Con join, the quit question is open, the keyboard plays");
    Dev *l = jc_connect(0), *r = jc_connect(1); nin_report(l, J_L, 0, 0, 0, 0); nin_report(l, 0, 0, 0, 0, 0); looks(1); jc_disconnect(l); looks(10); OK(!g_ui, "one half of a pair is gone: the other plays on"); jc_disconnect(r); looks(4); OK(g_ui == UI_GUIDE, "both"); gone_over();
    a = gc_connect(@"Xbox One", @"Xbox Wireless Controller"); looks(1); press(a.extendedGamepad.buttonHome, 1); gc_send(a); step(2100 * MS); OK(g_hq.phase == HQ_PROMPT, "the question"); gc_disconnect(a); looks(10); OK(!g_ui, "it stays the only one there"); hq_key(0); step(2100 * MS); hq_poll(); looks(1); OK(g_ui == UI_GUIDE && g_focus == 2, "then the guide"); gone_over();
    a = gc_connect(@"Xbox One", @"Xbox Wireless Controller"); looks(1); pad_last_press(&g_last, &g_key_who, 1); gc_disconnect(a); looks(10); OK(!g_ui, "who plays with the keyboard is left alone"); gone_over(); g_watch_on = 0;
}
// The only controller goes while one of the pages is open, and all there is, is a Switch 2 controller that this Mac has never seen: Sync brings it in, and its own buttons lead back to the game, without a key
static int g_page_b; static void web_poll(void) { uint64_t b; int32_t a[4]; dm_input_peek(&b, a); if (b & DM_BTN_B) g_page_b = 1; }   // as web_apple.m reads for the help page, which closes with B
static void t_stranger(void) {
    enum { QUESTION, NAME, USER, NOTICE, HELP, NOTHING, PAGES }; static const char *const page[] = {"the quit question", "a name entry", "the choice of a user", "a notice", "a help page", "no page"};
    section("GONE: behind each of the pages, and only a controller this Mac has never seen is left");
    g_watch_on = 1; for (int silent = 0; silent < 2; silent++) {   // the second time with a keyboard's receiver attached all the while, which calls itself a gamepad and never sends (a Keychron Link)
    if (silent) section("GONE: the same, with a receiver there that only calls itself a gamepad");
    Dev *link = silent ? hid_connect(0x3434, 0xd030, @"Keychron Link", elements(16, 0, 0)) : nil; gone_over(); static const front_user users[2] = {{.slot = 0, .open = 1, .nickname = "One"}, {.slot = 1, .nickname = "Two"}};
    for (int k = 0; k < PAGES; k++) {
        GC *c = gc_connect(@"Xbox One", @"Xbox Wireless Controller"); other_a(c, 1); other_a(c, 0); looks(1); notice n = {.save = 1, .err = ENOSPC, .waits = 1}; uint64_t b; int32_t ax[4]; g_answers = 0; g_page_b = 0;
        S2 *early = [[S2 alloc] initPid:S2_PID_PRO]; pads_match_sync(); s2_advertise(early, NULL); OK(!g_sessions[early.identifier], "%s: while a controller plays, a new one is left alone", page[k]);
        if (k == QUESTION) { press(c.extendedGamepad.buttonHome, 1); gc_send(c); step(2100 * MS); press(c.extendedGamepad.buttonHome, 0); gc_send(c); OK(g_hq.phase == HQ_PROMPT, "(open)"); }
        else if (k == NAME) { osk_up(10, 0); osk_insert(&g_osk, 'E'); osk_insert(&g_osk, 'l'); osk_insert(&g_osk, 'i'); }
        else if (k == USER) { g_ui_answer = ^{ g_answers++; }; ui_take(UI_DIALOG, &b, ax); hd_open_users(&g_dlg, users, 2, 1, 1, b, ax); }
        else if (k == NOTICE) notice_up(&n);
        else if (k == HELP) { g_web_up = 1; dm_input_hold(1); }
        gc_disconnect(c); looks(4); OK(k == NOTHING ? g_ui == UI_GUIDE : g_ui != UI_GUIDE, "%s: it is the page that is there", page[k]); OK(g_scan_hint.pads == 0, "nobody is there");
        step(4000 * MS); S2 *new_ = [[S2 alloc] initPid:S2_PID_PRO]; s2_advertise(new_, NULL); OK(g_sessions[new_.identifier].live && new_.bonded, "%s: Sync held on a new one: it is in", page[k]); [new_ send]; looks(1);
        if (k == NAME) OK(g_osk.len == 3 && ui_open(), "what he had typed is still there"); if (k == QUESTION) OK(g_hq.phase == HQ_PROMPT && !g_quits, "the question too");
        for (int i = 0; i < 8 && (k == HELP ? !g_page_b : g_hq.phase != HQ_IDLE || g_ui); i++) { new_.buttons = g_ui==UI_GUIDE ? S2_PLUS : S2_B; [new_ send]; if (k == HELP) web_poll(); tick(3); if (k == NAME || k == QUESTION) hq_poll(); new_.buttons = 0; [new_ send]; tick(50); hq_poll(); }
        if (k == HELP) { OK(g_page_b, "its B reaches the page"); g_web_up = 0; dm_input_hold(0); }
        if (k == NOTICE && !notice_over(&n)) return;
        looks(5); OK(!g_ui && g_hq.phase == HQ_IDLE && !g_quits, "%s: closed with its own key, and nothing else opens", page[k]); (void)tc_read(0); new_.buttons = S2_X; [new_ send]; GAME(@"and it plays", 0, TC_FULLKEY, DM_BTN_X, 0, 0, 0, 0); new_.buttons = 0; [new_ send]; OK(g_focus == 1, "Smash goes on");
        s2_disconnect(new_); gone_over();
    }
    if (silent) {   // a real pad of the same sort counts from its first press on, also when its place is free again and somebody types
        Dev *pad = hid_connect(0x0f0d, 0x00c1, @"HORIPAD S", elements(16, 0, 0)); OK(!pads_there(), "two at rest: nobody can tell that one is a controller"); hid_value(pad, 9, 5, 1); hid_value(pad, 9, 5, 0); OK(pads_there() == 1, "a press: one is");
        pads_reassign(); pad_last_press(&g_last, &g_key_who, 1); pad_last_press(&g_last, &g_key_who, 0); pads_match_sync(); OK(pads_there() == 1 && g_scan_hint.pads == 1, "its place is free and the keyboard was used last: it is still there");
        S2 *s = [[S2 alloc] initPid:S2_PID_PRO]; s2_advertise(s, NULL); OK(!g_sessions[s.identifier], "and keeps a new one out"); g_press_to_join = 0; hid_disconnect(pad); OK(!pads_there(), "gone: nobody"); hid_disconnect(link); gone_over();
    } }
    section("GONE: just as the guide closes");
    for (int k = 0; k < 5; k++) { holder h = holder_new(k); h.set(H_A); h.set(H_NONE); looks(1); guide_open(1); tick(5); h.set(H_PLAY); tick(2); OK(g_guide.phase == CG_SETTLE, "%s: its Menu closes it, and is still down", h.name); pads_gone_look(); h.gone(); pads_gone_look(); tick(5); looks(2.5); OK(!g_ui, "%s: gone", h.name); looks(1.5); OK(g_ui == UI_GUIDE && ui_open() && g_focus == 2, "%s: after 3 s the guide is there again", h.name); gone_over(); }
    g_watch_on = 0;
}
// ---- The controller guide from the quit question, and new places from the guide ----
static void t_third(void) {
    section("QUIT: the third choice: the controller guide, and Smash waits all the time");
    gone_over();
    for (int k = 0; k < 5; k++) for (int waits = 0; waits < 2; waits++) {
        g_save_waits = waits; GC *other = gc_connect(@"Xbox One", @"Xbox Wireless Controller"); holder h = holder_new(k); (void)tc_read(0); (void)tc_read(1); home_up(h); OK(g_hq.phase == HQ_PROMPT && [g_said.third isEqual:@"Controllers"] && [g_said.x isEqual:@(pad_glyph(h.kind, 0, PG_X))] && g_said.loses == waits, "%s: the question names it (%@)", h.name, g_said.x);
        press(other.extendedGamepad.buttonY, 1); gc_send(other); OK(g_hq.phase == HQ_PROMPT, "%s: another player's top button answers nothing", h.name); press(other.extendedGamepad.buttonY, 0); gc_send(other);
        uint64_t r0 = tc_read(0).buttons, r1 = tc_read(1).buttons; h.set(H_X); step(16 * MS); uint64_t r2 = tc_read(0).buttons, r3 = tc_read(1).buttons; OK(!g_ui && g_focus == 2 && !r0 && !r1 && !r2 && !r3, "%s: pressed: Smash still waits and reads nothing (guide %d, focus %d, phase %d, %llx %llx)", h.name, g_ui, g_focus, g_hq.phase, r0 << 32 | r1, r2 << 32 | r3); h.set(H_NONE); step(16 * MS); hq_poll();
        OK(g_ui == UI_GUIDE && ui_open() && g_focus == 2 && g_hq.phase == HQ_IDLE && !g_quits, "%s: let go: the guide is open", h.name); tick(30); OK(ui_open() && !tc_read(0).buttons && !tc_read(1).buttons, "%s: it stays", h.name);
        h.set(H_PLAY); tick(2); h.set(H_NONE); tick(5); OK(!g_ui && g_focus == 1, "%s: Menu closes it, and Smash goes on", h.name); h.gone(); gc_disconnect(other); gone_over(); g_save_waits = 0;
    }
    holder h = holder_new(0); home_up(h); h.set(H_X); window_left(0, 0); g_focus = 2; step(16 * MS); h.set(H_NONE); input_sync(1, 0); step(16 * MS); OK(!g_ui && g_hq.phase == HQ_IDLE && !g_hq.third, "the window is left meanwhile: no guide"); g_focus = 1;
    g_save_waits = 1; OK(command_q() == NSTerminateCancel && g_hq.phase == HQ_PROMPT && !g_said.third, "asked from the keyboard: the two choices as before"); h.set(H_X); h.set(H_NONE); OK(g_hq.phase == HQ_PROMPT, "and no third"); hq_key(0); h.gone(); gone_over(); g_save_waits = 0;
    section("GUIDE: a long hold never changes places");
    GC *a=gc_connect(@"Xbox One", @"Xbox Wireless Controller"), *b=gc_connect(@"DualSense", @"DualSense Wireless Controller");
    guide_open(1);tick(5);
    press(a.extendedGamepad.buttonY,1);gc_send(a);tick(75);press(a.extendedGamepad.buttonY,0);gc_send(a);tick(5);
    OK(ui_open() && g_guide.mode==CG_LINEUP && g_slots.owner[0]==(__bridge const void*)REAL(a) &&
        g_slots.owner[1]==(__bridge const void*)REAL(b),"held top button leaves both in place");
    ui_cancel();tick(3);gc_disconnect(a);gc_disconnect(b);g_press_to_join=0;gone_over();
}
// ---- Home while the window is left ----
@interface Running : NSObject
@property NSURL *bundleURL; @property NSString *bundleIdentifier;
@end
@implementation Running
@end
static void t_in_front(void) {
    section("HOME: what is in front, as its own Info.plist says it");
    static const struct { const char *is; NSString *__unsafe_unretained kind, *__unsafe_unretained name; int bundle, stays; } app[] = {{"a program without a bundle (Java)", nil, nil, 0, 1}, {"one that says nothing", nil, @"com.example.steam", 1, 1}, {"a game", @"public.app-category.games", @"local.game", 1, 1}, {"a browser", @"public.app-category.productivity", @"com.example.browser", 1, 0}, {"Finder", nil, @"com.apple.finder", 1, 0}, {"macOS's Chess", @"public.app-category.board-games", @"com.apple.Chess", 1, 1}, {"macOS's Games", @"public.app-category.games", @"com.apple.games", 1, 0}};
    OK(app_may_be_game(nil), "nobody knows what is in front: Smash stays back");
    for (size_t i = 0; i < sizeof app / sizeof *app; i++) {
        Running *r = [Running new]; r.bundleIdentifier = app[i].name; NSString *at = [NSTemporaryDirectory() stringByAppendingPathComponent:[NSString stringWithFormat:@"front%d.app", (int)i]];
        if (app[i].bundle) { [NSFileManager.defaultManager createDirectoryAtPath:[at stringByAppendingPathComponent:@"Contents"] withIntermediateDirectories:YES attributes:nil error:nil]; NSMutableDictionary *d = [@{@"CFBundleIdentifier": app[i].name} mutableCopy]; d[@"LSApplicationCategoryType"] = app[i].kind; [d writeToURL:[NSURL fileURLWithPath:[at stringByAppendingPathComponent:@"Contents/Info.plist"]] error:nil]; r.bundleURL = [NSURL fileURLWithPath:at]; }
        int stays = -1; @try { stays = app_may_be_game((NSRunningApplication *)(id)r); } @catch (NSException *e) { (void)e; } OK(stays == app[i].stays, "%s: %d", app[i].is, stays);
    }
}
static void t_home_back(void) {
    section("HOME: another app is in front, or the window is minimized: Home alone is heard, held for a second");
    gone_over(); g_in.home_back = 1; g_back = 0;
    for (int k = 0; k < 5; k++) for (int small = 0; small < 2; small++) {
        holder h = holder_new(k); (void)tc_read(0); step(16 * MS); g_back = 0; window_left(0, small); (void)tc_read(0);
#define AWAY(s) for (int i_ = 0; i_ < (int)((s) * 4 + .5); i_++) { step(250 * MS); home_back_look(); }
        AWAY(1); h.set(H_A); AWAY(3); h.set(H_X); AWAY(3); h.set(H_NONE); OK(!g_back && !tc_read(0).buttons, "%s: other buttons do nothing, and Smash reads none", h.name);
        h.set(H_HOME); AWAY(.5); h.set(H_NONE); AWAY(2); OK(!g_back, "%s: a short press of Home does nothing", h.name);
        h.set(H_HOME); AWAY(1.5); OK(g_back == 1, "%s: held for a second it brings Smash back (%d)", h.name, g_back); AWAY(5); OK(g_back == 1, "once");
        input_sync(1, 0); for (int i = 0; i < 40; i++) { h.set(H_HOME); step(100 * MS); hq_poll(); } OK(g_hq.phase == HQ_IDLE, "%s: still held in Smash: no quit question (%d)", h.name, g_hq.phase); h.set(H_NONE); step(16 * MS); hq_poll(); OK(!tc_read(0).buttons, "nothing is pressed");
        home_up(h); OK(g_hq.phase == HQ_PROMPT, "%s: a new hold asks as ever", h.name); h.gone(); gone_over();
    }
    holder h = holder_new(0); step(16 * MS); g_back = 0; for (int i = 0; i < 3; i++) { h.set(H_HOME); step(16 * MS); } window_left(0, 0); AWAY(5); OK(!g_back, "Home down as Smash is left (macOS opened something for it): not meant"); h.set(H_NONE); AWAY(1);
    h.set(H_HOME); AWAY(.5); g_front_app = 6; AWAY(3); OK(!g_back, "another app comes to the front during the hold: nothing"); h.set(H_NONE); AWAY(1); h.set(H_HOME); AWAY(1.5); OK(g_back == 1, "let go and held anew: back"); g_back = 0; h.set(H_NONE); AWAY(1);
    {   GC *two = gc_connect(@"Xbox One", @"Xbox Wireless Controller"); step(16 * MS); Btn *hb = two.extendedGamepad.buttonHome;
        for (int i = 0; i < 6; i++) { h.set(H_HOME); AWAY(.5); press(hb, 1); gc_send(two); AWAY(.25); h.set(H_NONE); AWAY(.5); h.set(H_HOME); AWAY(.25); press(hb, 0); gc_send(two); AWAY(.25); h.set(H_NONE); press(hb, 1); gc_send(two); AWAY(.25); h.set(H_HOME); press(hb, 0); gc_send(two); }
        OK(!g_back, "two controllers' Home in turns, always one down: nothing (%d)", g_back); h.set(H_NONE); AWAY(1); g_back = 0; gc_disconnect(two); }
    g_other_game = 1; h.set(H_HOME); AWAY(3); OK(!g_back, "another game is in front: Home is that one's"); g_other_game = 0; AWAY(3); OK(!g_back, "also when it is closed with that same hold"); h.set(H_NONE); AWAY(1);
    g_ui_leaving = 1; h.set(H_HOME); AWAY(3); OK(!g_back, "not while Smash closes"); g_ui_leaving = 0; h.set(H_NONE); g_in.home_back = 0; AWAY(1); h.set(H_HOME); AWAY(3); OK(!g_back, "a test run without a player does not come forward"); h.set(H_NONE);
    input_sync(1, 0); h.gone(); gone_over();
}
// ---- The box that says why Smash cannot start: there before any controller is ----
static void t_start_box(void) {
    section("BOX: Smash cannot start: any controller's A or B closes the box");
    for (int k = 0; k < 5; k++) for (int with_b = 0; with_b < 2; with_b++) for (int late = 0; late < 2; late++) {
        gone_over(); g_box_only = 1; uint64_t b; int32_t a[4]; g_answers = 0; holder h = {0}; if (!late) { h = holder_new(k); h.set(H_A); }
        g_ui_answer = ^{ g_answers++; }; ui_take(UI_DIALOG, &b, a); hd_open_notice(&g_dlg, b, a); tick(200);
        if (late) { OK(ui_open(), "it waits, however long"); h = holder_new(k); h.set(H_A); }
        tick(200); OK(ui_open() && !g_answers, "%s, its button down since %s: that is no answer", h.name, late ? "it connected" : "before the box"); h.set(H_NONE); tick(5); OK(ui_open(), "nor letting it go");
        h.set(H_X); tick(3); h.set(H_NONE); tick(3); OK(ui_open(), "%s: another button closes nothing", h.name); h.set(with_b ? H_B : H_A); tick(2); OK(!ui_open() && g_answers == 1, "%s: its %c closes it", h.name, with_b ? 'B' : 'A'); h.set(H_NONE); tick(3); h.gone(); g_box_only = 0;
    }
    gone_over();
}
// ---- Every hold ends as the window is left, none goes on while it is away, and what is held as it is back has to be let go first ----
static void t_holds_end(void) {
    section("LEFT: the top button in the guide, two players");
    for (int k = 0; k < 5; k++) for (int small = 0; small < 2; small++) {
        gone_over(); g_press_to_join = 0; GC *o = gc_connect(@"Xbox One", @"Xbox Wireless Controller"); holder h = holder_new(k); h.set(H_X); h.set(H_NONE); Btn *ox = o.extendedGamepad.buttonY; press(ox, 1); gc_send(o); press(ox, 0); gc_send(o); const uint32_t both = pad_slot_mask(&g_slots);
        OK(__builtin_popcount(both) == 2, "(two players)"); guide_open(1); tick(5); guide_seats(NULL);
#define KEEP(...) OK(ui_open() && pad_slot_mask(&g_slots) == both, __VA_ARGS__)
        h.set(H_X); tick(20); window_left(0, small); tick(5); h.set(H_NONE); tick(200); KEEP("%s: let go while away: everyone keeps their place", h.name); input_sync(1, 0); tick(100); KEEP("%s: and as Smash is back", h.name);
        press(ox, 1); gc_send(o); tick(20); window_left(0, small); tick(200); KEEP("%s: held on while away: nothing", h.name); input_sync(1, 0); tick(100); KEEP("%s: held on in Smash: nothing", h.name); press(ox, 0); gc_send(o); tick(5);
        window_left(0, small); tick(5); h.set(H_X); tick(100); input_sync(1, 0); tick(100); KEEP("%s: pressed while away and held on: nothing", h.name); h.set(H_NONE); tick(5);
        h.set(H_X); tick(40); window_left(0, small); input_sync(1, 0); tick(40); KEEP("%s: left and back between two looks: the hold is over", h.name); h.set(H_NONE); tick(5);
        press(o.extendedGamepad.leftShoulder, 1); gc_send(o); tick(5); window_left(0, small); tick(5); press(o.extendedGamepad.leftShoulder, 0); gc_send(o); input_sync(1, 0); tick(5); OK(g_guide.page == CG_NONE, "%s: an L cut short turns no page", h.name);
        h.set(H_X); tick(65); OK(ui_open() && pad_slot_mask(&g_slots)==both && g_guide.mode==CG_LINEUP, "%s: another hold leaves places unchanged", h.name); h.set(H_NONE); tick(5); g_press_to_join = 0; h.gone(); gc_disconnect(o);
    }
    gone_over();
    {   Live *in = g_next_live = [Live new]; GC *c = gc_connect(@"DualSense", @"DualSense Wireless Controller"); step(0); [in report:@[GCInputButtonY] stick:0]; [in said]; step(0); [in report:@[] stick:0]; [in said]; step(0); guide_open(1); tick(5); guide_seats(NULL); window_left(0, 0); tick(5); [in report:@[GCInputButtonY] stick:0]; [in said]; tick(5);
        input_sync(1, 0); tick(100); OK(ui_open() && pad_slot_mask(&g_slots), "one that is read on a queue, held as Smash is back: nothing"); gc_disconnect(c); gone_over(); }
    section("LEFT: Home");
    for (int k = 0; k < 5; k++) for (int small = 0; small < 2; small++) {
        holder h = holder_new(k); GC *o = gc_connect(@"Xbox One", @"Xbox Wireless Controller"); Btn *hb = o.extendedGamepad.buttonHome; step(16 * MS);
        h.set(H_HOME); step(500 * MS); press(hb, 1); gc_send(o); step(100 * MS); h.set(H_NONE); window_left(0, small); int asked = 0; for (int i = 0; i < 40; i++) { step(100 * MS); asked |= g_hq.phase != HQ_IDLE; } OK(!asked, "%s lets go, the other holds on, and the window is left: no hold begins", h.name);
        input_sync(1, 0); for (int i = 0; i < 40; i++) { step(100 * MS); hq_poll(); asked |= g_hq.phase != HQ_IDLE; } OK(!asked, "%s: nor as Smash is back with it still down", h.name); press(hb, 0); gc_send(o); step(100 * MS);
        window_left(0, small); step(100 * MS); h.set(H_HOME); step(100 * MS); input_sync(1, 0); for (int i = 0; i < 40; i++) { step(100 * MS); hq_poll(); asked |= g_hq.phase != HQ_IDLE; } OK(!asked, "%s: pressed while away and held on: nothing", h.name); h.set(H_NONE); step(16 * MS);
        window_left(0, small); step(100 * MS); input_sync(1, 0); step(16 * MS); home_up(h); OK(g_hq.phase == HQ_PROMPT, "%s: the first hold after it is back asks as ever", h.name); h.gone(); gc_disconnect(o); gone_over();
    }
    section("LEFT: the card that asks for more players");
    for (int k = 0; k < 5; k++) {
        Dev *link = hid_connect(0x3434, 0xd030, @"Keychron Link", elements(16, 0, 0)); holder h = holder_new(k); h.set(H_X); h.set(H_NONE); step(16 * MS); g_cp_done = dispatch_semaphore_create(0); g_cp_ok = -1; cp_open(&g_cp, 1, 8, dm_players_reported(), 0, 0); cp_poll(); OK(g_cp.phase == CP_OPEN, "%s: (open)", h.name);
        window_left(0, 0); h.set(H_A); Dev *o = jc_connect(0); step(16 * MS); OK(g_cp.phase == CP_OPEN, "%s: an A in another app answers nothing, though a controller comes", h.name); input_sync(1, 0); step(16 * MS); cp_poll(); OK(g_cp.phase == CP_OPEN, "%s: nor held as Smash is back", h.name);
        h.set(H_NONE); step(16 * MS); h.set(H_A); step(16 * MS); cp_poll(); OK(g_cp.phase != CP_OPEN && g_cp_ok == 1, "%s: pressed anew it does", h.name); h.set(H_NONE); step(2100 * MS); cp_poll(); h.gone(); jc_disconnect(o); hid_disconnect(link); g_cp = (ctrl_prompt){0}; gone_over();
    }
    section("LEFT: Capture, the keys of a box, the help page");
    {   S2 *p = s2_connect(S2_PID_PRO); int was = g_shots; p.buttons = S2_CAPTURE; [p send]; OK(g_shots == was + 1, "(it takes one)"); window_left(0, 0); [p send]; input_sync(1, 0); [p send]; OK(g_shots == was + 1, "held over it: not a second"); p.buttons = 0; [p send];
        window_left(0, 0); p.buttons = S2_CAPTURE; [p send]; input_sync(1, 0); [p send]; OK(g_shots == was + 1, "pressed while away: none"); p.buttons = 0; [p send]; p.buttons = S2_CAPTURE; [p send]; OK(g_shots == was + 2, "anew: one"); p.buttons = 0; [p send]; s2_disconnect(p);
        g_ui_down[UI_KEY_DELETE] = 1; window_left(0, 0); OK(!g_ui_down[UI_KEY_DELETE], "a key held as the window is left does not repeat later"); was = g_web_masks; input_sync(1, 0); OK(g_web_masks == was + 1, "the page is told"); gone_over(); }
    section("LEFT: the Joy-Con gestures");
    {   Dev *l = jc_connect(0), *r = jc_connect(1); nin_report(r, J_A, 0, 0, 0, 0); nin_report(r, 0, 0, 0, 0, 0);
        for (int i = 0; i < 100; i++) nin_report(l, J_SLL | J_SRL, 0, 0, 0, 0); window_left(0, 0); for (int i = 0; i < 230; i++) nin_report(l, J_SLL | J_SRL, 0, 0, 0, 0); OK(pads_there() == 2 && !g_jc1_pads->next, "SL + SR held while away: still a pair");
        input_sync(1, 0); for (int i = 0; i < 230; i++) nin_report(l, J_SLL | J_SRL, 0, 0, 0, 0); OK(!g_jc1_pads->next, "held on in Smash: still"); nin_report(l, 0, 0, 0, 0, 0); for (int i = 0; i < 230; i++) nin_report(l, J_SLL | J_SRL, 0, 0, 0, 0); OK(g_jc1_pads->next != NULL, "anew: one each"); nin_report(l, 0, 0, 0, 0, 0);
        window_left(0, 0); for (int i = 0; i < 230; i++) { nin_report(l, J_L, 0, 0, 0, 0); nin_report(r, J_R, 0, 0, 0, 0); } OK(g_jc1_pads->next != NULL, "L + R while away: still one each"); input_sync(1, 0); nin_report(l, 0, 0, 0, 0, 0); nin_report(r, 0, 0, 0, 0, 0);
        for (int i = 0; i < 230; i++) { nin_report(l, J_L, 0, 0, 0, 0); nin_report(r, J_R, 0, 0, 0, 0); } OK(!g_jc1_pads->next, "anew: a pair"); jc_disconnect(l); jc_disconnect(r); gone_over(); }
    {   S2 *l = s2_connect(S2_PID_JOYCON_L), *r = s2_connect(S2_PID_JOYCON_R); const uint32_t split = S2_SL_R | S2_SR_R;
#define SEND(a, b, n) do { l.buttons = (a); r.buttons = (b); for (int i_ = 0; i_ < (n); i_++) { [l send]; [r send]; } } while (0)
        SEND(0, split, 50); window_left(0, 0); SEND(0, split, 250); OK(!dm_switch2_pads()->next, "Switch 2: SL + SR held while away: still a pair"); input_sync(1, 0); SEND(0, split, 250); OK(!dm_switch2_pads()->next, "held on in Smash: still"); SEND(0, 0, 1); SEND(0, split, 250); OK(dm_switch2_pads()->next != NULL, "anew: one each"); SEND(0, 0, 1);
        window_left(0, 0); SEND(S2_L, S2_R, 250); OK(dm_switch2_pads()->next != NULL, "L + R while away: still one each"); input_sync(1, 0); SEND(0, 0, 1); SEND(S2_L, S2_R, 250); OK(!dm_switch2_pads()->next, "anew: a pair"); SEND(0, 0, 1); s2_disconnect(l); s2_disconnect(r); gone_over(); }
}
int main(int argc, char **argv) { @autoreleasepool { @try {
    g_noisy = argc > 1 && !strcmp(argv[1], "-v"); setvbuf(stdout, NULL, _IOLBF, 0); if (!g_noisy) { __sanitizer_set_report_fd((void *)(intptr_t)dup(2)); freopen("/dev/null", "w", stderr); }   // (what the sanitizers find is still told)
    g_gc = [NSMutableArray new]; g_win = [FakeWindow new]; g_win.isKeyWindow = YES; hq_start();
    method_setImplementation(class_getClassMethod(GCController.class, @selector(controllers)), (IMP)gc_list); method_setImplementation(class_getClassMethod(GCController.class, @selector(supportsHIDDevice:)), (IMP)gc_supports);
    pad_map_default(&g_padmap); key_map_default(&g_keys); tc_reset(1); dm_haptics_init(hap_out, 1);
    g_jc1_manager = (IOHIDManagerRef)CFBridgingRetain([NSObject new]);
    g_sessions = [NSMutableDictionary new]; g_delegate = [S2Central new]; g_central = (CBCentralManager *)(id)[Central new]; memcpy(g_host, HOST, 6); g_host_known = 1;
    g_front = (dm_switch2_front){s2pad_attach, s2pad_detach, s2pad_read, s2pad_player, s2pad_blocked, &g_padmap, NULL};
    for (int live = 1; live >= 0; live--) {
        t_gamecontroller(@"Xbox One", @"Xbox Wireless Controller", 0, "Xbox Wireless Controller", live); tc_reset(1);
        t_gamecontroller(@"DualSense", @"DualSense Wireless Controller", 0, "DualSense (PS5)", live); tc_reset(1);
        t_gamecontroller(@"DualShock 4", @"DUALSHOCK 4 Wireless Controller", 0, "DualShock 4 (PS4)", live); tc_reset(1);
        t_gamecontroller(@"Switch Pro Controller", @"Pro Controller", 1, "Switch Pro Controller", live); tc_reset(1);
        t_gamecontroller(@"MFi", @"Backbone One", 0, "MFi / other pads macOS lists", live); tc_reset(1); pad_slots_reset(&g_slots);
    }
    t_live(); t_switch2_pro(); tc_reset(1); pad_slots_reset(&g_slots); t_switch2_joycons(); pad_slots_reset(&g_slots); t_joycons(); pad_slots_reset(&g_slots);
    static const uint8_t dinput[12] = {2, 1, 5, 4, 14, 15, 7, 8, 9, 10, 12, 11}, wired[12] = {3, 2, 4, 1, 11, 12, 5, 6, 7, 8, 10, 9};
    t_plain("8BitDo pad in its own mode", 0x2dc8, 0x301b, dinput);
    t_plain("PowerA wired pad for Switch, also the GameCube-style one", 0x20d6, 0xa711, wired);
    t_plain("PDP Wired Fight Pad Pro (GameCube-style)", 0x0e6f, 0x0185, wired);
    t_plain("EDGE F: HORIPAD for Switch by USB, if macOS does not list it", 0x0f0d, 0x00c1, wired);
    t_nintendo_like(); t_ds3(); t_steam(); t_usb_xbox(); t_eight(); t_home(); t_owner(); t_home_turns(); t_window_left(); t_quit_asks(); t_edges(); t_guide_paths(); t_boxes(); t_notices(); t_guide_first_press(); t_merge(); t_first_start(); t_guide_close(); t_gone(); t_stranger(); t_third(); t_in_front(); t_home_back(); t_holds_end(); t_start_box();
    section_end(); printf("\nfake controllers: %d checks, %d passed, %d failed\n", g_checks, g_checks - g_failed, g_failed);
} @catch (NSException *e) { g_failed++; printf("  FAIL in '%s': a fake device was asked for what it does not have: %s\n", g_section, e.reason.UTF8String); }   // an exit code, no crash report
} fflush(stdout); _exit(g_failed != 0); }
