// Identical pads (pad_hid_mac.h) with fake IOKit entries and fake GameController controllers: only an entry that sends reports counts as a pad of its model, so one
// Pro Controller with a second, silent entry stays with GameController (GitHub issue #2237), while two that both stream are read as twins (GitHub issue #1218). A pad with
// Nintendo's report descriptor that GameController does not list (a PowerA NANO, PR #989) is asked for its device info, gets the handshake once it answers, is read from its
// report 0x30, and falls back to its report 0x3F when it does not answer or leaves full mode. Virtual devices must actually appear as usable GameController controllers,
// regardless of their vendor, or be read as HID after the wait (Steam Link, issue #2465). A physical Switch Pro Controller whose GameController profile stays silent
// (third-party Switch Pro-compatible pads on macOS 27.3, issue #4203) switches to report 0x30 on its first raw gameplay button press.
#import <Foundation/Foundation.h>
#import <IOKit/hid/IOHIDManager.h>
#import <IOKit/hidsystem/IOHIDLib.h>
#import <GameController/GameController.h>
#import <GameController/GCSyntheticDeviceKeys.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <os/lock.h>
#include <unistd.h>
#include <mach-o/dyld.h>
#include <spawn.h>
#include <sys/wait.h>
#include <time.h>
#include "../dm_input.h"
#include "../pad_steam.h"

@interface TestDev : NSObject
@property int vid, pid; @property long loc; @property uint64_t entry; @property NSString *transport;
@property uint8_t *buffer; @property IOHIDReportWithTimeStampCallback callback; @property void *context;
@property NSNumber *virtualDevice; @property BOOL synthetic;
@property IOHIDValueCallback valueCallback; @property void *valueContext;
@property NSString *name, *serial; @property NSArray *elements;
@property int slowUs;   // how long each of its reports takes to go out
@property IOReturn refuse, refuseGetReport; @property int opened, scheduled;   // refuse: IOHIDDeviceOpen return (0: opens); opened/scheduled: balanced open/close and schedule/unschedule counts
@end
@implementation TestDev
@end
@interface TestElem : NSObject
@property uint32_t page, usage, report, reportSize; @property int output;
@property CFIndex min, max; @property BOOL relative; @property TestElem *parent;
@end
@implementation TestElem
@end
static TestElem *elem(int output, uint32_t report, uint32_t page, uint32_t usage) {
    TestElem *e = [TestElem new]; e.output = output; e.report = report; e.page = page; e.usage = usage; e.max = 1; return e;
}
@interface TestValue : NSObject
@property TestElem *element; @property CFIndex value; @property uint64_t at;
@end
@implementation TestValue
@end
@interface TestGC : NSObject
@property NSString *productCategory, *vendorName; @property id extendedGamepad;
@end
@implementation TestGC
static NSMutableArray *g_gc; static BOOL g_supports = YES;
+ (NSArray *)controllers { return g_gc; }
+ (BOOL)supportsHIDDevice:(IOHIDDeviceRef)d { (void)d; return g_supports; }
@end

static CFTypeRef test_property(IOHIDDeviceRef device, CFStringRef key) {
    TestDev *d = (__bridge id)device;
    if (CFEqual(key, CFSTR(kIOHIDVirtualHIDevice))) return (__bridge CFTypeRef)d.virtualDevice;
    if (CFEqual(key, CFSTR(kIOHIDGCSyntheticDeviceKey))) return d.synthetic ? kCFBooleanTrue : NULL;
    if (CFEqual(key, CFSTR(kIOHIDProductKey))) return (__bridge CFTypeRef)(d.name ?: @"Pro Controller");
    if (CFEqual(key, CFSTR(kIOHIDVendorIDKey))) return (__bridge CFTypeRef)@(d.vid);
    if (CFEqual(key, CFSTR(kIOHIDProductIDKey))) return (__bridge CFTypeRef)@(d.pid);
    if (CFEqual(key, CFSTR(kIOHIDLocationIDKey))) return (__bridge CFTypeRef)@(d.loc);
    if (CFEqual(key, CFSTR(kIOHIDTransportKey))) return (__bridge CFTypeRef)d.transport;
    if (CFEqual(key, CFSTR(kIOHIDSerialNumberKey))) return (__bridge CFTypeRef)d.serial;
    return NULL;
}
static void test_report_at_cb(IOHIDDeviceRef device, uint8_t *buffer, CFIndex len, IOHIDReportWithTimeStampCallback callback, void *ctx) {
    TestDev *d = (__bridge id)device; assert(len >= 49);
    d.buffer = buffer; d.callback = callback; d.context = ctx;
}
// Only to take it back: as IOKit, which finds the registration by its context alone and leaves it in place when none has it
static void test_report_cb(IOHIDDeviceRef device, uint8_t *buffer, CFIndex len, IOHIDReportCallback callback, void *ctx) {
    TestDev *d = (__bridge id)device; assert(!callback && ctx);
    if (d.context == ctx) test_report_at_cb(device, buffer, len, NULL, NULL);
}
static uint64_t test_val_at(IOHIDValueRef v) { return ((__bridge TestValue *)v).at; }
static int g_hold_pass; static NSMutableArray *g_pass;   // the end of the run loop's pass: at once, or when a test says so
static void test_perform(CFRunLoopRef rl, CFTypeRef mode, dispatch_block_t b) { assert(rl == CFRunLoopGetMain() && CFEqual(mode, kCFRunLoopCommonModes)); if (g_hold_pass) [g_pass addObject:[b copy]]; else b(); }
// Taken back by the context it was registered with, never NULL: IOKit would leave it in place
static void test_value_cb(IOHIDDeviceRef device, IOHIDValueCallback callback, void *ctx) {
    TestDev *d = (__bridge id)device; assert(ctx);
    if (!callback) assert(!d.valueCallback || d.valueContext == ctx);
    d.valueCallback = callback; d.valueContext = callback ? ctx : NULL;
}
static IOHIDElementRef test_val_element(IOHIDValueRef v) { return (__bridge IOHIDElementRef)((__bridge TestValue *)v).element; }
static CFIndex test_val_int(IOHIDValueRef v) { return ((__bridge TestValue *)v).value; }
static CFIndex test_el_min(IOHIDElementRef e) { return ((__bridge TestElem *)e).min; }
static CFIndex test_el_max(IOHIDElementRef e) { return ((__bridge TestElem *)e).max; }
static CFArrayRef test_elements(IOHIDDeviceRef device, CFDictionaryRef match, IOOptionBits o) { (void)match; (void)o; return CFBridgingRetain(((__bridge TestDev *)device).elements ?: @[]); }
static uint32_t test_el_page(IOHIDElementRef e) { return ((__bridge TestElem *)e).page; }
static uint32_t test_el_usage(IOHIDElementRef e) { return ((__bridge TestElem *)e).usage; }
static uint32_t test_el_report(IOHIDElementRef e) { return ((__bridge TestElem *)e).report; }
static uint32_t test_el_report_size(IOHIDElementRef e) { return ((__bridge TestElem *)e).reportSize; }
static Boolean test_el_relative(IOHIDElementRef e) { return ((__bridge TestElem *)e).relative ? true : false; }
static IOHIDElementRef test_el_parent(IOHIDElementRef e) { return (__bridge IOHIDElementRef)((__bridge TestElem *)e).parent; }
static IOHIDElementType test_el_type(IOHIDElementRef e) { return ((__bridge TestElem *)e).output ? kIOHIDElementTypeOutput : kIOHIDElementTypeInput_Button; }
static io_service_t test_service(IOHIDDeviceRef device) { return (io_service_t)((__bridge TestDev *)device).entry; }
static kern_return_t test_entry_id(io_registry_entry_t e, uint64_t *id) { *id = e; return KERN_SUCCESS; }
enum { OUTS = 1024 };
static uint8_t outs[OUTS][3]; static int nouts;   // each output report: its id, subcommand and first argument byte
static uint8_t outb[OUTS][64]; static CFIndex outn[OUTS]; static uint64_t outat[OUTS]; static void *outdev[OUTS];   // its bytes, length, time and device
static uint64_t tick;
static os_unfair_lock out_lock = OS_UNFAIR_LOCK_INIT;   // two pads' queues can write at once
static int set_report_delay_us;
static uint8_t feats[64][PAD_STEAM_LEN]; static int nfeats;   // each feature report (a Steam Controller's commands)
static CFIndex feat_gets[64]; static int ngets;               // each feature report ID read via IOHIDDeviceGetReport
static IOReturn test_get_report(IOHIDDeviceRef device, IOHIDReportType t, CFIndex rid, uint8_t *r, CFIndex *n) {
    TestDev *d = (__bridge TestDev *)device;
    assert(d.opened == 1 && t == kIOHIDReportTypeFeature && r && n && *n > 0 && ngets < 64);
    if (d.slowUs) usleep((useconds_t)d.slowUs);
    feat_gets[ngets++] = rid;
    if (d.refuseGetReport) return d.refuseGetReport;
    memset(r, 0, (size_t)*n); r[0] = (uint8_t)rid;
    return kIOReturnSuccess;
}
static IOReturn test_set_report(IOHIDDeviceRef device, IOHIDReportType t, CFIndex rid, const uint8_t *r, CFIndex n) {
    TestDev *d = (__bridge TestDev *)device;
    if (set_report_delay_us) usleep((useconds_t)set_report_delay_us);
    if (d.slowUs) usleep((useconds_t)d.slowUs);
    assert(d.opened == 1);   // must never race with IOHIDDeviceClose
    if (t == kIOHIDReportTypeFeature && rid == PAD_STEAM_BLE_REPORT) {   // over Bluetooth: a command in one segment (all of ours fit), kept as its bytes
        assert(n == PAD_STEAM_BLE_LEN && r[0] == PAD_STEAM_BLE_REPORT && r[1] == (PAD_STEAM_BLE_DATA | PAD_STEAM_BLE_LAST) && nfeats < 64);
        memset(feats[nfeats], 0, PAD_STEAM_LEN); memcpy(feats[nfeats++], r + 2, PAD_STEAM_BLE_SEG); return kIOReturnSuccess;
    }
    if (t == kIOHIDReportTypeFeature) { assert(rid == 0 && n == PAD_STEAM_LEN && nfeats < 64); memcpy(feats[nfeats++], r, PAD_STEAM_LEN); return kIOReturnSuccess; }
    assert(t == kIOHIDReportTypeOutput && rid == r[0] && n >= 12 && n <= 64 && nouts < OUTS);
    os_unfair_lock_lock(&out_lock);
    memcpy(outb[nouts], r, (size_t)n); outn[nouts] = n; outat[nouts] = tick; outdev[nouts] = (__bridge void *)d;
    outs[nouts][0] = r[0]; outs[nouts][1] = r[10]; outs[nouts][2] = r[11]; nouts++; os_unfair_lock_unlock(&out_lock); return kIOReturnSuccess;
}
static int opens;   // every IOHIDDeviceOpen call, refused or not
static IOHIDAccessType g_test_access = kIOHIDAccessTypeDenied;
static IOReturn test_open(IOHIDDeviceRef device, IOOptionBits o) {
    TestDev *d = (__bridge id)device; assert(o == kIOHIDOptionsTypeNone); opens++;   // nonexclusive
    if (d.refuse) return d.refuse;
    assert(!d.opened && !d.scheduled); d.opened++; return kIOReturnSuccess;
}
static IOReturn test_close(IOHIDDeviceRef device, IOOptionBits o) {
    TestDev *d = (__bridge id)device; assert(o == kIOHIDOptionsTypeNone && d.opened == 1 && d.scheduled == 0);
    d.opened--; return kIOReturnSuccess;
}
static void test_schedule(IOHIDDeviceRef device, CFRunLoopRef rl, CFStringRef mode) {
    TestDev *d = (__bridge id)device; assert(rl == CFRunLoopGetMain() && CFEqual(mode, kCFRunLoopCommonModes));
    assert(d.opened == 1 && d.scheduled == 0); d.scheduled++;
}
static void test_unschedule(IOHIDDeviceRef device, CFRunLoopRef rl, CFStringRef mode) {
    TestDev *d = (__bridge id)device; assert(rl == CFRunLoopGetMain() && CFEqual(mode, kCFRunLoopCommonModes));
    assert(d.opened == 1 && d.scheduled == 1); d.scheduled--;
}
static IOHIDAccessType test_access(IOHIDRequestType t) { assert(t == kIOHIDRequestTypeListenEvent); return g_test_access; }

static uint64_t tick = 1000000000;   // (declared above)
uint64_t now_ns(void) { return tick; }
// The device and clock are synthetic; drive its one-shot timers by deadline too.
// Real dispatch timers can run late under CI load, so seven handshake steps did
// not reliably finish in the test's 100 ms wall-clock window.
static dispatch_time_t timer_now = 1, timer_due[128];
static __strong dispatch_block_t timer_block[128]; static int ntimers;
static dispatch_time_t test_dispatch_time(dispatch_time_t when, int64_t delta) {
    assert(when == DISPATCH_TIME_NOW && delta >= 0); return timer_now + (uint64_t)delta;
}
static void test_dispatch_after(dispatch_time_t when, dispatch_queue_t queue, dispatch_block_t block) {
    assert(queue == dispatch_get_main_queue() && ntimers < 128);
    timer_due[ntimers] = when; timer_block[ntimers++] = [block copy];
}
static void advance_timers(uint64_t ns) {
    dispatch_time_t end = timer_now + ns;
    for (;;) {
        int first = -1;
        for (int i = 0; i < ntimers; i++) if (timer_due[i] <= end && (first < 0 || timer_due[i] < timer_due[first])) first = i;
        if (first < 0) break;
        tick += timer_due[first] - timer_now; timer_now = timer_due[first];
        dispatch_block_t block = timer_block[first];
        for (int i = first; i + 1 < ntimers; i++) { timer_due[i] = timer_due[i + 1]; timer_block[i] = timer_block[i + 1]; }
        timer_block[--ntimers] = nil;
        block();
    }
    tick += end - timer_now; timer_now = end;
}
#define LOG(...) (printf(__VA_ARGS__), putchar('\n'))
#define IOHIDDeviceGetProperty test_property
#define IOHIDDeviceRegisterInputReportCallback test_report_cb
#define IOHIDDeviceRegisterInputReportWithTimeStampCallback test_report_at_cb
#define IOHIDValueGetTimeStamp test_val_at
#define CFRunLoopPerformBlock test_perform
#define IOHIDDeviceRegisterInputValueCallback test_value_cb
#define IOHIDValueGetElement test_val_element
#define IOHIDValueGetIntegerValue test_val_int
#define IOHIDElementGetLogicalMin test_el_min
#define IOHIDElementGetLogicalMax test_el_max
#define IOHIDDeviceCopyMatchingElements test_elements
#define IOHIDDeviceGetService test_service
#define IORegistryEntryGetRegistryEntryID test_entry_id
#define IOHIDDeviceSetReport test_set_report
#define IOHIDDeviceGetReport test_get_report
#define IOHIDDeviceOpen test_open
#define IOHIDDeviceClose test_close
#define IOHIDDeviceScheduleWithRunLoop test_schedule
#define IOHIDDeviceUnscheduleFromRunLoop test_unschedule
#define IOHIDCheckAccess test_access
#define IOHIDElementGetUsagePage test_el_page
#define IOHIDElementGetUsage test_el_usage
#define IOHIDElementGetReportID test_el_report
#define IOHIDElementGetReportSize test_el_report_size
#define IOHIDElementIsRelative test_el_relative
#define IOHIDElementGetParent test_el_parent
#define IOHIDElementGetType test_el_type
#define GCController TestGC
#define dispatch_time test_dispatch_time
#define dispatch_after test_dispatch_after
#define HIDPAD_NIN_STEP_NS 2000000ull
#define HIDPAD_NIN_WAIT_NS 200000000ull
static int steam_running;   // Steam holds every Steam Controller (pad_hid_mac.h hidpad_steam_held, from the I/O Registry)
static int test_steam_held(IOHIDDeviceRef d) { (void)d; return steam_running; }
#define HIDPAD_STEAM_HELD test_steam_held
#include "../pad_jc1_mac.h"   // as front_mac.m: before pad_hid_mac.h, which leaves original Joy-Cons to it
#include "../pad_hid_mac.h"
#undef dispatch_time
#undef dispatch_after

static int attached, changes, can_compare = 1;
static int hidpad_can_compare(TestGC *c) { return c && can_compare; }
static void hidpad_attach(hid_pad *d) { (void)d; attached++; }
static void hidpad_detach(hid_pad *d) { assert(!hidpad_read_by(d->hid)); attached--; }
static int reads;
static uint64_t buttons;
static int32_t sticks[4];
static void hidpad_read(hid_pad *d) {
    reads++;
    if (!hidpad_full(d)) { buttons = pad_hid_buttons(&d->st); return; }
    buttons = d->pro_m; memcpy(sticks, d->pro_s, sizeof sticks);   // hidpad_full: from its reports
}
static int motion_samples;
static float motion_acc[3], motion_rot[3];
static uint64_t motion_ns;
static void hidpad_motion(hid_pad *d, const float acc[3], const float rot[3], uint64_t ns) {
    (void)d; assert(ns > motion_ns); motion_ns = ns; motion_samples++;
    memcpy(motion_acc, acc, sizeof motion_acc); memcpy(motion_rot, rot, sizeof motion_rot);
}
static int player = -1;
static int hidpad_player(const hid_pad *d) { (void)d; return player; }
static void hidpad_models_changed(void) { changes++; hidpad_twins_eval(nil); hidpad_twins_release(); hidpad_twins_take(nil); }   // front_mac.m's pads_changed, without its slots

static IOHIDDeviceRef ref(TestDev *d) { return (__bridge IOHIDDeviceRef)d; }
static TestDev *pro(long loc, uint64_t entry, NSString *transport) { TestDev *d = [TestDev new]; d.vid = 0x057e; d.pid = 0x2009; d.loc = loc; d.entry = entry; d.transport = transport; return d; }
static void drain(void) { CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, false); }   // the dispatch_async'd recounts
static void report(TestDev *d) {
    assert(d.callback && d.buffer); memset(d.buffer, 0, 49); d.buffer[0] = 0x30;
    d.callback(d.context, kIOReturnSuccess, ref(d), kIOHIDReportTypeInput, 0x30, d.buffer, 49, 0);
    tick += 15000000; drain();
}
static void push_report(TestDev *d, const uint8_t *r, size_t n) {
    assert(d.callback && d.buffer); memcpy(d.buffer, r, n);
    d.callback(d.context, kIOReturnSuccess, ref(d), kIOHIDReportTypeInput, r[0], d.buffer, (CFIndex)n, 0);
    tick += 15000000; drain();
}
static void wait_ms(int ms) { advance_timers((uint64_t)ms * NSEC_PER_MSEC); drain(); }
static void put16(uint8_t *p, int v) { p[0] = (uint8_t)v; p[1] = (uint8_t)((uint16_t)v >> 8); }
static int twins(void) { int n = 0; for (hid_pad *d = g_hidpads; d; d = d->next) n += d->twin; return n; }
static hid_pad *find(TestDev *t) { for (int pass = 0; pass < 2; pass++) for (hid_pad *d = pass ? g_hidpads : g_hidpads_gc; d; d = d->next) if (d->hid == ref(t)) return d; return NULL; }

static TestDev *virtual_pad(NSString *name, int vid, uint64_t entry) {
    TestDev *d = [TestDev new]; d.name = name; d.vid = vid; d.pid = 0x028e; d.virtualDevice = @YES; d.entry = entry;
    d.elements = @[elem(0, 1, kHIDPage_Button, 1)]; return d;
}
static TestGC *controller(NSString *name, int usable) {
    TestGC *c = [TestGC new]; c.vendorName = name; c.extendedGamepad = usable ? @1 : nil; [g_gc addObject:c]; return c;
}
static void push_value(TestDev *d, TestElem *element, CFIndex value) {
    assert(d.valueCallback);
    TestValue *v = [TestValue new]; v.element = element; v.value = value;
    int before = reads; d.valueCallback(d.valueContext, kIOReturnSuccess, ref(d), (__bridge IOHIDValueRef)v);
    assert(reads == before + 1);
}
static void button(TestDev *d, int down) {
    push_value(d, d.elements[0], down);
    assert(buttons == (down ? DM_BTN_B : 0));
}
static void gc_fallback(void) {
    // No GameController delivery: all virtual vendors use the existing wait, even the trusted physical-controller vendors. No Steam name or product gate.
    NSArray *virtuals = @[virtual_pad(@"GamePad-1", 0x045e, 100), virtual_pad(@"Virtual Sony", 0x054c, 101),
        virtual_pad(@"Virtual Nintendo", 0x057e, 102), virtual_pad(@"Other virtual pad", 0x1234, 103)];
    for (TestDev *d in virtuals) hidpad_found(NULL, kIOReturnSuccess, NULL, ref(d));
    // Missing and false virtual flags both retain physical-controller trust, including a HID name that differs from GameController's.
    NSArray *physical = @[pro(0x41, 104, @"Bluetooth"), virtual_pad(@"Wireless Controller", 0x054c, 105), virtual_pad(@"Xbox pad", 0x045e, 106)];
    for (TestDev *d in physical) {
        d.virtualDevice = d.vid == 0x054c ? @NO : nil;
        hidpad_found(NULL, kIOReturnSuccess, NULL, ref(d));
        assert(find(d) && !d.valueCallback);
        // Only twin-able devices (Switch Pro) are opened for report listening; physical Xbox/Sony pads are never opened.
        if (d.vid == 0x057e) assert(d.opened == 1 && d.scheduled == 1);
        else assert(d.opened == 0 && d.scheduled == 0);
    }
    // Apple's synthetic devices stay excluded; a device removed during the wait must never acquire a reader or be opened.
    TestDev *synthetic = virtual_pad(@"Synthetic pad", 0x045e, 107); synthetic.synthetic = YES;
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(synthetic)); assert(!find(synthetic) && !synthetic.opened && !synthetic.scheduled);
    TestDev *removed = virtual_pad(@"Removed pad", 0x045e, 108);
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(removed)); hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(removed));
    assert(attached == 0 && !removed.opened && !removed.scheduled);
    wait_ms(2200);
    assert(attached == 4 && !g_hidpads_waiting && !removed.valueCallback && !synthetic.valueCallback);
    for (TestDev *d in virtuals) {
        assert(find(d) && !find(d)->twin && d.opened == 1 && d.scheduled == 1); button(d, 1); button(d, 0);
        hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(d)); assert(!d.valueCallback && !d.opened && !d.scheduled);
    }
    for (TestDev *d in physical) { assert(!d.valueCallback); hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(d)); assert(!d.opened && !d.scheduled); }
    assert(attached == 0 && !g_hidpads && !g_hidpads_gc);

    // An already usable controller and one published during the wait stay with GameController (observing until GC delivers an event). An unusable matching controller or an unrelated usable one cannot vouch.
    TestDev *listed = virtual_pad(@"Listed pad", 0x045e, 109), *before = virtual_pad(@"Before timeout", 0x045e, 110);
    TestDev *unusable = virtual_pad(@"Unusable pad", 0x045e, 111), *after = virtual_pad(@"After timeout", 0x045e, 112);
    TestGC *listed_gc = controller(@"Listed pad", 1); TestGC *no_profile = controller(@"Unusable pad", 0);
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(listed)); assert(find(listed) && find(listed)->observing && !g_hidpads_waiting);
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(before));
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(unusable)); hidpad_found(NULL, kIOReturnSuccess, NULL, ref(after));
    TestGC *early = controller(@"Before timeout", 1); hidpad_gc_connected(early);
    wait_ms(2200);
    assert(attached == 2 && !g_hidpads_waiting && find(listed)->observing && find(before)->observing && !hidpad_read_by(ref(listed)) && !hidpad_read_by(ref(before)));
    // Once a working GameController delivers an event, HID observation stops and closes the device.
    hidpad_gc_event(listed_gc); assert(!find(listed)->observing && !listed.valueCallback && !listed.opened && !listed.scheduled);
    hidpad_gc_event(early); assert(!find(before)->observing && !before.valueCallback && !before.opened && !before.scheduled);
    button(unusable, 1); button(after, 1);
    // A late notification without the profile front_mac.m reads must not remove the working HID reader.
    hidpad_gc_connected(no_profile); assert(attached == 2 && unusable.valueCallback && !find(unusable)->observing); button(unusable, 0);
    no_profile.extendedGamepad = @1; hidpad_gc_connected(no_profile);
    assert(attached == 1 && !hidpad_read_by(ref(unusable)) && find(unusable) && find(unusable)->observing);
    TestGC *late = controller(@"After timeout", 1); hidpad_gc_connected(late);
    assert(attached == 0 && !hidpad_read_by(ref(after)) && find(after) && find(after)->observing);
    for (TestDev *d in @[listed, before, unusable, after]) { hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(d)); assert(!d.opened && !d.scheduled); }
    for (TestGC *c in @[listed_gc, early, no_profile, late]) hidpad_gc_disconnected(c);
    [g_gc removeAllObjects];
    assert(!g_hidpads && !g_hidpads_gc && !g_hidpads_waiting && !g_hidpads_steam_idle);
    puts("t_pad_hid_mac: virtual fallback and GameController handoff passed");
}

static TestDev *virtual_xbox(void) {
    TestDev *d = virtual_pad(@"Remote controller", 0x045e, 171);
    NSMutableArray *elements = [d.elements mutableCopy];
    for (int axis = 0x30; axis <= 0x35; axis++) [elements addObject:elem(0, 1, 1, axis)];
    d.elements = elements;
    return d;
}
static void observe_button(TestDev *d, int down) {
    TestValue *v = [TestValue new]; v.element = d.elements[0]; v.value = down;
    int before = reads;
    d.valueCallback(d.valueContext, kIOReturnSuccess, ref(d), (__bridge IOHIDValueRef)v);
    assert(reads == before);   // no HID input published while GC owns the device
}
static void virtual_auto_fallback(void) {
    enum { Silent, SilentQuickTap, GCFirst, GCInFlight, LostFocus, Unplugged, Ambiguous };
    for (int scenario = Silent; scenario <= Ambiguous; scenario++) {
        TestDev *d = virtual_xbox();
        TestGC *c = controller(d.name, 1);
        if (scenario == GCFirst) hidpad_gc_event(c);   // a working profile can predate HID discovery
        if (scenario == Ambiguous) controller(d.name, 1);
        hidpad_found(NULL, kIOReturnSuccess, NULL, ref(d));
        if (scenario == GCFirst) {
            assert(!d.opened && !d.valueCallback && !find(d)->observing && !attached);
        } else {
            assert(d.opened == 1 && d.valueCallback && find(d)->observing && !attached);
            observe_button(d, 0); wait_ms(250); assert(!attached);
            observe_button(d, 1);
            if (scenario == SilentQuickTap) observe_button(d, 0);   // released before the 200 ms comparison completes
            if (scenario == GCInFlight) {
                hidpad_gc_event(c);
                assert(!find(d)->observing && !d.valueCallback && !d.opened && !d.scheduled);
            }
            if (scenario == LostFocus) can_compare = 0;
            if (scenario == Unplugged) hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(d));
            wait_ms(250);
        }
        int want_hid = scenario == Silent || scenario == SilentQuickTap;
        assert(attached == want_hid && hidpad_gc_unread(c) == want_hid);
        if (want_hid) {
            assert(find(d)->virtual_hid && !find(d)->observing);
            assert(pad_hid_buttons(&find(d)->st) == (scenario == Silent ? DM_BTN_B : 0));
            if (scenario == Silent) button(d, 0);   // the release goes to the new reader
            else { button(d, 1); button(d, 0); }    // subsequent input works after a quick-tap handoff
            TestGC *other = controller(d.name, 1);
            hidpad_gc_connected(other);
            assert(hidpad_gc_unread(c) && !hidpad_gc_unread(other) && attached == 1);
            hidpad_gc_disconnected(c); [g_gc removeObject:c];
            hidpad_gc_connected(other);   // a replacement profile gets a chance to deliver input
            assert(!hidpad_gc_unread(other) && !attached && find(d)->observing);
        }
        if (scenario != Unplugged) hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(d));
        assert(!attached && !d.valueCallback && !d.opened && !d.scheduled);
        for (TestGC *gc in [g_gc copy]) hidpad_gc_disconnected(gc);
        [g_gc removeAllObjects]; can_compare = 1;
    }

    // Any non-composite virtual HID gamepad (not only Xbox 360) gets automatic silent-profile fallback, and a twin-able
    // virtual pad keeps its report listener intact when a live GCController stops value observation.
    TestDev *other_virt = virtual_pad(@"Virtual Generic Pad", 0x1234, 172);
    TestGC *other_gc = controller(other_virt.name, 1);
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(other_virt));
    assert(find(other_virt)->observing && other_virt.valueCallback && other_virt.callback && other_virt.opened == 1);
    observe_button(other_virt, 1); wait_ms(250);
    assert(attached == 1 && find(other_virt)->virtual_hid && hidpad_gc_unread(other_gc));
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(other_virt));
    hidpad_gc_disconnected(other_gc); [g_gc removeAllObjects];

    TestDev *live_twin_virt = virtual_pad(@"Virtual Twin Pad", 0x1234, 173);
    TestGC *live_twin_gc = controller(live_twin_virt.name, 1);
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(live_twin_virt));
    assert(find(live_twin_virt)->observing && live_twin_virt.valueCallback && live_twin_virt.callback && live_twin_virt.opened == 1);
    hidpad_gc_event(live_twin_gc);
    assert(!find(live_twin_virt)->observing && !live_twin_virt.valueCallback && live_twin_virt.callback && live_twin_virt.opened == 1);
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(live_twin_virt));
    assert(!live_twin_virt.opened && !live_twin_virt.scheduled);
    hidpad_gc_disconnected(live_twin_gc); [g_gc removeAllObjects];

    // A composite virtual device that also declares a mouse/keyboard collection is not opened for observation while GC owns it,
    // avoiding Input Monitoring prompts, and a physical device with a virtual-looking name/transport is not observed either.
    TestDev *comp_virt = virtual_xbox(); comp_virt.entry = 174;
    TestElem *col_mouse = elem(0, 0, kHIDPage_GenericDesktop, kHIDUsage_GD_Mouse);
    TestElem *mbtn = elem(0, 2, kHIDPage_Button, 1); mbtn.parent = col_mouse;
    comp_virt.elements = [comp_virt.elements arrayByAddingObject:mbtn];
    TestGC *comp_gc = controller(comp_virt.name, 1);
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(comp_virt));
    assert(find(comp_virt) && !find(comp_virt)->observing && !comp_virt.opened && !comp_virt.valueCallback && !attached);
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(comp_virt));
    hidpad_gc_disconnected(comp_gc); [g_gc removeAllObjects];

    TestDev *phys = virtual_xbox(); phys.entry = 175; phys.name = @"GamePad-1"; phys.transport = @"Virtual"; phys.virtualDevice = @NO;
    TestGC *phys_gc = controller(phys.name, 1);
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(phys));
    assert(find(phys) && !find(phys)->observing && !phys.opened && !phys.valueCallback && !attached);
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(phys));
    hidpad_gc_disconnected(phys_gc); [g_gc removeAllObjects];

    assert(!g_hidpads && !g_hidpads_gc && !g_hidpads_waiting && !g_hidpads_steam_idle && !attached);
    puts("t_pad_hid_mac: silent virtual GameController fallback passed");
}

static void silent_pro_controller(void) {
    int a0 = attached, out0 = nouts;
    // Mismatched HID product string vs GameController vendorName: Switch Pro matching uses productCategory.
    TestDev *p = pro(0x01100000, 401, @"USB"); p.name = @"IINE Pro Controller";
    TestGC *c = controller(@"Pro Controller", 1); c.productCategory = @"Switch Pro Controller";
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(p));
    hid_pad *hp = find(p);
    assert(hp && hp->observing && p.opened == 1 && p.scheduled == 1 && p.callback && !p.valueCallback);
    assert(attached == a0 && !hp->twin && !hp->virtual_hid && !hidpad_gc_unread(c));
    // Non-gameplay bits (USB charging-grip 0x80, Home 0x10, Capture 0x20) and stick motion alone must never trigger takeover.
    uint8_t r[49] = {0}; r[0] = 0x30; r[4] = 0x80;
    push_report(p, r, 49); wait_ms(250);
    assert(attached == a0 && hp->observing && !hp->check_pending && !hp->virtual_hid);
    r[4] = 0x80 | 0x10 | 0x20;
    push_report(p, r, 49); wait_ms(250);
    assert(attached == a0 && hp->observing && !hp->check_pending && !hp->virtual_hid);
    r[4] = 0x80; r[6] = 0xff; r[7] = 0x0f; r[8] = 0xff;   // deflected left stick only
    push_report(p, r, 49); wait_ms(250);
    assert(attached == a0 && hp->observing && !hp->check_pending && !hp->virtual_hid);
    // A gameplay button (A: byte 3 0x08) while GameController stays silent switches to report 0x30 without setting d->twin.
    r[3] = 0x08; push_report(p, r, 49);
    wait_ms(250);
    assert(attached == a0 + 1 && !hp->twin && hp->virtual_hid && hidpad_pro_active(hp) && hidpad_full(hp));
    assert(hp->silent_profile == (__bridge CFTypeRef)c && hidpad_gc_unread(c) && !hp->observing && p.callback && !p.valueCallback);
    // The vibration on, both blocks of its sticks' calibration, then the lights (flashing: no player yet), a step apart and padded to the cable's 64 bytes
    static const uint8_t setup[4][3] = {{0x01, JC1_SUB_VIBRATION, 1}, {0x01, JC1_SUB_SPI_READ, 0x3D}, {0x01, JC1_SUB_SPI_READ, 0x10}, {0x01, JC1_SUB_LEDS, 0xF0}};
    assert(nouts == out0 + 4 && !hp->cal_busy);
    for (int i = 0; i < 4; i++) { assert(!memcmp(outs[out0 + i], setup[i], 3) && outn[out0 + i] == JC1_USB_REPORT_LEN); if (i) assert(outat[out0 + i] - outat[out0 + i - 1] >= HIDPAD_NIN_STEP_NS); }
    int out1 = nouts; hidpad_lights(hp, 0); hidpad_lights(hp, 0); assert(nouts == out1 + 1 && outs[out1][1] == JC1_SUB_LEDS && outs[out1][2] == 0x01);   // its player's light, once
    push_report(p, r, 49);
    assert(hp->pro_m == DM_BTN_A);
    // SPI stick calibration reply (0x21) and IMU samples from report 0x30 reach the active silent Pro Controller.
    uint8_t cal_rep[49] = {0x21}; cal_rep[13] = 0x90; cal_rep[14] = 0x10; cal_rep[15] = 0x3d; cal_rep[16] = 0x60; cal_rep[19] = 18;
    // Left stick factory cal (above=1600, center=2048, below=1600 for both axes): 3x 3 bytes.
    uint8_t stick_cal[9] = {0x40, 0x06, 0x64, 0x00, 0x08, 0x80, 0x40, 0x06, 0x64};
    memcpy(cal_rep + 20, stick_cal, 9);
    push_report(p, cal_rep, 49);
    assert(hp->pro.cal[0] == 1 && hp->pro.rest[0] == 2048 && hp->pro.reach[0][0] == 1600);
    motion_samples = 0; motion_ns = 0;
    r[1] = 1; put16(r + 17, 4096); put16(r + 29, 4096); put16(r + 41, 4096);
    push_report(p, r, 49);
    assert(motion_samples == 3);
    // While the silent profile is still listed, a second Pro Controller profile stays readable and does not steal the silent pad.
    TestGC *c2 = controller(@"Pro Controller", 1); c2.productCategory = @"Switch Pro Controller";
    hidpad_gc_connected(c2);
    assert(attached == a0 + 1 && hp->virtual_hid && hidpad_gc_unread(c) && !hidpad_gc_unread(c2));
    // Once the silent profile disconnects, the replacement profile gets a chance to deliver input; if silent too, it falls back again.
    hidpad_gc_disconnected(c); [g_gc removeObject:c];
    hidpad_gc_connected(c2);
    assert(attached == a0 && !hp->twin && !hp->virtual_hid && hp->observing && !p.valueCallback && p.callback && p.opened == 1);
    assert(!hidpad_gc_unread(c2));
    r[3] = 0x00; push_report(p, r, 49); r[3] = 0x08; push_report(p, r, 49); wait_ms(250);
    assert(attached == a0 + 1 && !hp->twin && hp->virtual_hid && hp->silent_profile == (__bridge CFTypeRef)c2 && hidpad_gc_unread(c2));
    // A second USB Pro Controller while the first is on virtual_hid (GameController still listing 1 of 2) counts both and takes over as a twin.
    TestDev *p2 = pro(0x01200000, 405, @"USB");
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(p2));
    report(p2);
    g_twins_due = 1; hidpad_models_changed(); g_twins_due = 0;
    assert(attached == a0 + 2 && twins() == 1 && find(p2)->twin && !hp->twin && hp->virtual_hid);
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(p2));
    assert(attached == a0 + 1 && twins() == 0 && hp->virtual_hid);
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(p));
    assert(attached == a0 && !find(p) && !p.opened && !p.scheduled && !p.callback && !p.valueCallback);
    hidpad_gc_disconnected(c2); [g_gc removeAllObjects];

    // A stale/silent second Bluetooth 057e:2009 entry (#2237) does not block silent-profile fallback for the live pad.
    TestDev *live = pro(0x69aabbcc, 406, @"Bluetooth"), *ghost = pro(0, 407, @"Bluetooth");
    TestGC *gc_bt = controller(@"Pro Controller", 1); gc_bt.productCategory = @"Switch Pro Controller";
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(live));
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(ghost));
    r[3] = 0x08; push_report(live, r, 49); wait_ms(250);
    assert(attached == a0 + 1 && find(live)->virtual_hid && hidpad_gc_unread(gc_bt) && !find(ghost)->virtual_hid);
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(live));
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(ghost));
    hidpad_gc_disconnected(gc_bt); [g_gc removeAllObjects];

    // Two live Pro Controllers with two GameController profiles stay ambiguous and do not switch via silent-profile fallback.
    TestDev *d1 = pro(0x01300000, 408, @"Bluetooth"), *d2 = pro(0x01400000, 409, @"Bluetooth");
    TestGC *g1 = controller(@"Pro Controller", 1); g1.productCategory = @"Switch Pro Controller";
    TestGC *g2 = controller(@"Pro Controller", 1); g2.productCategory = @"Switch Pro Controller";
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(d1));
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(d2));
    report(d1); report(d2);
    r[3] = 0x08; push_report(d1, r, 49); wait_ms(250);
    assert(attached == a0 && !find(d1)->virtual_hid && !hidpad_gc_unread(g1) && !hidpad_gc_unread(g2));
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(d1));
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(d2));
    hidpad_gc_disconnected(g1); hidpad_gc_disconnected(g2); [g_gc removeAllObjects];

    // A working GameController Pro Controller stops observation on its first GC event; report listening stays with twins on and closes with DM_PAD_IDENTICAL=0.
    for (int twins_off = 0; twins_off < 2; twins_off++) {
        g_twins_off = twins_off;
        TestDev *w = pro(0x01500000, 410ull + (uint64_t)twins_off, @"USB");
        TestGC *wc = controller(@"Pro Controller", 1); wc.productCategory = @"Switch Pro Controller";
        hidpad_found(NULL, kIOReturnSuccess, NULL, ref(w));
        hid_pad *wp = find(w);
        assert(wp && wp->observing && !w.valueCallback && w.callback && w.opened == 1 && attached == a0);
        // Focus loss cancels an in-flight comparison; a GC event mid-comparison cancels and stops observation.
        r[3] = 0x08; push_report(w, r, 49); assert(wp->check_pending);
        can_compare = 0; wait_ms(250); can_compare = 1;
        assert(attached == a0 && wp->observing && !wp->virtual_hid && !hidpad_gc_unread(wc));
        r[3] = 0x00; push_report(w, r, 49); r[3] = 0x08; push_report(w, r, 49); assert(wp->check_pending);
        hidpad_gc_event(wc);
        assert(!wp->observing && !wp->check_pending && !w.valueCallback && attached == a0);
        wait_ms(250);
        if (twins_off) assert(!w.callback && !w.opened && !w.scheduled);
        else assert(w.callback && w.opened == 1 && w.scheduled == 1);
        if (w.callback) { r[3] = 0x00; push_report(w, r, 49); r[3] = 0x08; push_report(w, r, 49); wait_ms(250); }
        assert(attached == a0 && !wp->twin && !wp->virtual_hid && !hidpad_gc_unread(wc));
        hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(w));
        assert(!w.opened && !w.scheduled && !w.callback);
        hidpad_gc_disconnected(wc); [g_gc removeAllObjects];
    }
    g_twins_off = 0;
    assert(!g_hidpads && !g_hidpads_gc && !g_hidpads_waiting && !g_hidpads_steam_idle && attached == a0);
    puts("t_pad_hid_mac: silent physical Switch Pro Controller fallback passed");
}

static void hid_layouts(void) {
    TestElem *x = elem(0, 1, 1, 0x30), *y = elem(0, 1, 1, 0x31);
    TestElem *z = elem(0, 1, 1, 0x32), *rz = elem(0, 1, 1, 0x35);
    TestElem *rx = elem(0, 1, 1, 0x33), *ry = elem(0, 1, 1, 0x34);
    TestElem *face = elem(0, 1, 9, 3), *simple = elem(0, 0x3F, 9, 3);
    TestElem *brake = elem(0, 1, 2, 0xC5), *accel = elem(0, 1, 2, 0xC4);
    TestDev *steam = virtual_pad(@"Remote controller", 0x045e, 113);
    TestDev *other = virtual_pad(@"Xbox ID with dedicated triggers", 0x045e, 114);
    TestDev *nin = virtual_pad(@"Xbox ID with Nintendo report", 0x045e, 115);
    steam.elements = @[x, y, z, rz, rx, ry, face];
    other.elements = @[x, y, rx, ry, brake, accel, face];
    nin.elements = @[x, y, z, rz, rx, ry, simple];   // report 0x3F discovered after the axes
    for (TestDev *d in @[steam, other, nin]) hidpad_found(NULL, kIOReturnSuccess, NULL, ref(d));
    wait_ms(2200);

    int32_t s[4];
    push_value(steam, face, 1); assert(buttons == DM_BTN_Y);
    push_value(steam, face, 0); assert(buttons == 0);
    push_value(steam, rx, 1);
    push_value(steam, z, 1); assert(buttons == DM_BTN_ZL);
    push_value(steam, rz, 1); assert(buttons == (DM_BTN_ZL | DM_BTN_ZR));
    pad_hid_sticks(&find(steam)->st, s); assert(s[2] == DM_STICK_MAX && s[3] == 0);
    push_value(steam, z, 0); assert(buttons == DM_BTN_ZR);
    push_value(steam, rz, 0); assert(buttons == 0);

    push_value(other, face, 1); assert(buttons == 0);   // the default map has no usage 3
    push_value(other, brake, 1); assert(buttons == DM_BTN_ZL);
    push_value(other, accel, 1); assert(buttons == (DM_BTN_ZL | DM_BTN_ZR));
    push_value(other, brake, 0); push_value(other, accel, 0); assert(buttons == 0);

    push_value(nin, simple, 1); assert(buttons == DM_BTN_Y);
    push_value(nin, z, 1); push_value(nin, rz, 1); assert(buttons == DM_BTN_Y);
    pad_hid_sticks(&find(nin)->st, s); assert(s[2] == DM_STICK_MAX && s[3] == -DM_STICK_MAX);
    for (TestDev *d in @[steam, other, nin]) hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(d));
    assert(!attached && !g_hidpads && !g_hidpads_gc && !g_hidpads_waiting);

    // The PS4-mode Fighting Stick Alpha (0f0d:011c) also declares button usages 1–14, in input report 1. See PR #3061 and docs/reference/services.md.
    NSMutableArray *taiko_buttons = [NSMutableArray array], *ps4_buttons = [NSMutableArray array];
    for (uint32_t u = 1; u <= 14; u++) {
        [taiko_buttons addObject:elem(0, 0, kHIDPage_Button, u)];
        [ps4_buttons addObject:elem(0, 1, kHIDPage_Button, u)];
    }
    TestDev *drum = virtual_pad(@"Taiko Controller", 0x0f0d, 116), *stick = virtual_pad(@"Fighting Stick Alpha (PS4 mode)", 0x0f0d, 117);
    drum.pid = 0x00f0; stick.pid = 0x011c; drum.virtualDevice = stick.virtualDevice = nil;
    drum.elements = [@[elem(0, 0, 1, 0x30), elem(0, 0, 1, 0x31), elem(0, 0, 1, 0x32), elem(0, 0, 1, 0x35), elem(0, 0, 1, 0x39)]
        arrayByAddingObjectsFromArray:taiko_buttons];
    stick.elements = [@[x, y, z, rz, elem(0, 1, 1, 0x39), rx, ry] arrayByAddingObjectsFromArray:ps4_buttons];
    for (TestDev *d in @[drum, stick]) hidpad_found(NULL, kIOReturnSuccess, NULL, ref(d));
    wait_ms(2200);
    push_value(drum, taiko_buttons[2], 1); assert(buttons == DM_BTN_A);
    push_value(drum, taiko_buttons[2], 0); assert(buttons == 0);
    push_value(drum, taiko_buttons[9], 1); assert(buttons == DM_BTN_PLUS);
    push_value(drum, taiko_buttons[9], 0); assert(buttons == 0);
    push_value(stick, ps4_buttons[2], 1); assert(buttons == 0);   // the default map has no usage 3
    push_value(stick, ps4_buttons[0], 1); assert(buttons == DM_BTN_B);
    push_value(stick, ps4_buttons[0], 0); assert(buttons == 0);
    for (TestDev *d in @[drum, stick]) hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(d));
    assert(!attached && !g_hidpads && !g_hidpads_gc && !g_hidpads_waiting);
    puts("t_pad_hid_mac: Xbox axis matching, Nintendo report precedence and Taiko Drum layout passed");
}

static void push_ignored_value(TestDev *d, TestElem *element, CFIndex value) {
    assert(d.valueCallback);
    TestValue *v = [TestValue new]; v.element = element; v.value = value;
    int before = reads; d.valueCallback(d.valueContext, kIOReturnSuccess, ref(d), (__bridge IOHIDValueRef)v);
    assert(reads == before);
}
static void hid_composite_and_wrapped(void) {
    // Composite gamepad (modeled on SHIELD 2015, tested with an unrelated VID:PID to prove no device gate):
    // report 1 GamePad collection (with sticks under a standard Physical Pointer collection), wrapped -1..0 16-bit axes,
    // Consumer AC Back inside GamePad, sibling Mouse collection (relative X/Y + mouse click), and sibling standalone Consumer Control collection.
    TestElem *col_pad = elem(0, 0, kHIDPage_GenericDesktop, kHIDUsage_GD_GamePad);
    TestElem *col_ptr = elem(0, 0, kHIDPage_GenericDesktop, kHIDUsage_GD_Pointer); col_ptr.parent = col_pad;
    TestElem *col_mouse = elem(0, 0, kHIDPage_GenericDesktop, kHIDUsage_GD_Mouse);
    TestElem *col_csmr = elem(0, 0, kHIDPage_Consumer, kHIDUsage_Csmr_ConsumerControl);
    TestElem *lx = elem(0, 1, 1, 0x30), *ly = elem(0, 1, 1, 0x31), *rx = elem(0, 1, 1, 0x32), *ry = elem(0, 1, 1, 0x35);
    TestElem *lt = elem(0, 1, 2, 0xC5), *rt = elem(0, 1, 2, 0xC4);
    lx.parent = ly.parent = col_ptr; rx.parent = ry.parent = lt.parent = rt.parent = col_pad;
    for (TestElem *a in @[lx, ly, rx, ry, lt, rt]) { a.min = -1; a.max = 0; a.reportSize = 16; }
    TestElem *start = elem(0, 1, kHIDPage_Button, 12); start.parent = col_pad;
    TestElem *ac_back = elem(0, 1, kHIDPage_Consumer, kHIDUsage_Csmr_ACBack); ac_back.parent = col_pad;
    TestElem *ac_home = elem(0, 1, kHIDPage_Consumer, 0x223); ac_home.parent = col_pad;
    TestElem *rel_in_pad = elem(0, 1, 1, 0x30); rel_in_pad.parent = col_pad; rel_in_pad.relative = YES; rel_in_pad.min = -127; rel_in_pad.max = 127;
    TestElem *mx = elem(0, 2, 1, 0x30), *my = elem(0, 2, 1, 0x31), *mbtn = elem(0, 2, kHIDPage_Button, 1);
    mx.parent = my.parent = mbtn.parent = col_mouse; mx.relative = my.relative = YES; mx.min = my.min = -127; mx.max = my.max = 127;
    TestElem *media_back = elem(0, 3, kHIDPage_Consumer, kHIDUsage_Csmr_ACBack); media_back.parent = col_csmr;

    TestDev *pad = [TestDev new]; pad.name = @"Composite HID Pad"; pad.vid = 0x1234; pad.pid = 0x5678; pad.entry = 120;
    pad.elements = @[lx, ly, rx, ry, lt, rt, start, ac_back, ac_home, rel_in_pad, mx, my, mbtn, media_back];
    BOOL saved_supports = g_supports; g_supports = NO;
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(pad));
    hid_pad *hp = find(pad);
    assert(hp && hp->st.has[PH_X] && hp->st.has[PH_Y] && hp->st.has[PH_Z] && hp->st.has[PH_RZ] && hp->st.has[PH_BRAKE] && hp->st.has[PH_ACCEL]);

    int32_t s[4];
    push_value(pad, lx, 0x7fff); push_value(pad, ly, -32768); push_value(pad, rx, 0x7fff); push_value(pad, ry, 0x7fff);
    pad_hid_sticks(&hp->st, s); assert(s[0] == 0 && s[1] == 0 && s[2] == 0 && s[3] == 0);
    push_value(pad, lx, -1); push_value(pad, ly, 0);
    pad_hid_sticks(&hp->st, s); assert(s[0] == DM_STICK_MAX && s[1] == DM_STICK_MAX);
    // Relative mouse X/Y, mouse click, relative axis inside GamePad, AC Home and standalone Consumer Control AC Back are all ignored.
    push_ignored_value(pad, mx, -127); push_ignored_value(pad, my, 127); push_ignored_value(pad, mbtn, 1);
    push_ignored_value(pad, rel_in_pad, -127); push_ignored_value(pad, ac_home, 1); push_ignored_value(pad, media_back, 1);
    pad_hid_sticks(&hp->st, s); assert(s[0] == DM_STICK_MAX && s[1] == DM_STICK_MAX && buttons == 0);
    // Measured trigger sweep on wrapped 16-bit Brake/Accel.
    static const long sweep[] = {0, 5305, 16397, 26314, 44624, 65535, 20445, 0};
    for (unsigned i = 0; i < sizeof sweep / sizeof *sweep; i++) {
        push_value(pad, lt, sweep[i]); assert(!!(buttons & DM_BTN_ZL) == (sweep[i] >= 16384));
        push_value(pad, rt, sweep[i]); assert(!!(buttons & DM_BTN_ZR) == (sweep[i] >= 16384));
    }
    static const struct { long raw; int down; } held[] = {{16000, 0}, {17000, 1}, {16000, 1}, {12000, 1}, {11700, 0}, {16000, 0}, {0, 0}};   // held near the threshold: no flicker
    for (unsigned i = 0; i < sizeof held / sizeof *held; i++) { push_value(pad, lt, held[i].raw); assert(!!(buttons & DM_BTN_ZL) == held[i].down); }
    push_value(pad, ac_back, 1); assert(buttons == DM_BTN_MINUS);
    push_value(pad, start, 1); assert(buttons == (DM_BTN_PLUS | DM_BTN_MINUS));
    push_value(pad, ac_back, 0); assert(buttons == DM_BTN_PLUS);
    push_value(pad, start, 0); assert(buttons == 0);
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(pad));

    // A device whose only X/Y are relative (Mouse collection) does not mark left-stick axes present.
    TestDev *rel_only = [TestDev new]; rel_only.name = @"Relative-only axes"; rel_only.vid = 0x1234; rel_only.pid = 0x5679; rel_only.entry = 121;
    rel_only.elements = @[mx, my, rel_in_pad];
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(rel_only));
    hp = find(rel_only); assert(hp && !hp->st.has[PH_X] && !hp->st.has[PH_Y]);
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(rel_only));
    g_supports = saved_supports;
    assert(!attached && !g_hidpads && !g_hidpads_gc && !g_hidpads_waiting);
    puts("t_pad_hid_mac: composite mouse filtering, wrapped unsigned axes and Consumer AC Back passed");
}

// Per-device open isolation: a keyboard/mouse-class device refused for Input Monitoring (kIOReturnNotPermitted) or seized by another app
// (kIOReturnExclusiveAccess) costs only that device; an ordinary raw HID pad discovered alongside it still opens, schedules and delivers input.
static void refused_open(void) {
    int a0 = attached, o0 = opens; BOOL supports = g_supports; g_supports = NO;
    TestDev *kbd = [TestDev new]; kbd.vid = 0x3434; kbd.pid = 0xd030; kbd.name = @"Keyboard receiver"; kbd.entry = 300; kbd.refuse = kIOReturnNotPermitted;
    TestDev *seized = [TestDev new]; seized.vid = 0x2dc8; seized.pid = 0x3010; seized.name = @"Seized pad"; seized.entry = 301; seized.refuse = kIOReturnExclusiveAccess;
    g_test_access = kIOHIDAccessTypeDenied;
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(kbd));
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(seized));
    for (TestDev *t in @[kbd, seized]) assert(!find(t) && !t.callback && !t.valueCallback && !t.opened && !t.scheduled);
    assert(opens == o0 + 2 && attached == a0 && !g_hidpads_waiting);

    // A second ordinary raw HID pad with real button and axis elements works normally alongside the denied devices.
    TestElem *btn = elem(0, 1, kHIDPage_Button, 1);
    TestElem *lx = elem(0, 1, kHIDPage_GenericDesktop, 0x30); lx.min = 0; lx.max = 255; lx.reportSize = 8;
    TestElem *ly = elem(0, 1, kHIDPage_GenericDesktop, 0x31); ly.min = 0; ly.max = 255; ly.reportSize = 8;
    TestDev *pad = [TestDev new]; pad.vid = 0x2dc8; pad.pid = 0x3011; pad.name = @"8BitDo Raw Pad"; pad.entry = 302;
    pad.elements = @[btn, lx, ly];
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(pad));
    hid_pad *hp = find(pad);
    assert(hp && pad.opened == 1 && pad.scheduled == 1 && pad.valueCallback && attached == a0 + 1);
    push_value(pad, btn, 1); assert(buttons == DM_BTN_B);
    push_value(pad, btn, 0); assert(buttons == 0);
    push_value(pad, lx, 255); push_value(pad, ly, 0);
    int32_t s[4]; pad_hid_sticks(&hp->st, s); assert(s[0] == DM_STICK_MAX && s[1] == DM_STICK_MAX);
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(pad));
    assert(!find(pad) && !pad.valueCallback && !pad.opened && !pad.scheduled && attached == a0);
    for (TestDev *t in @[kbd, seized]) hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(t));

    // A denied device that GameController initially claimed (gc_hint=YES) fails cleanly after the wait without attaching.
    g_supports = YES; g_test_access = kIOHIDAccessTypeUnknown;
    TestDev *delayed = [TestDev new]; delayed.vid = 0x3434; delayed.pid = 0xd031; delayed.name = @"Delayed denied pad"; delayed.entry = 303; delayed.refuse = kIOReturnNotPermitted;
    int o1 = opens;
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(delayed));
    assert(opens == o1 && !delayed.opened && !delayed.scheduled);   // not opened while waiting on GameController
    wait_ms(2200);
    assert(opens == o1 + 1 && !find(delayed) && !delayed.opened && !delayed.scheduled && !delayed.valueCallback && attached == a0 && !g_hidpads_waiting);

    // A GameController-listed twin-able device refused during hidpad_listen stays unopened in g_hidpads_gc and never counts as live.
    g_test_access = kIOHIDAccessTypeGranted;
    controller(@"Composite GC Pad", 1);
    TestDev *gc_denied = [TestDev new]; gc_denied.vid = 0x2dc8; gc_denied.pid = 0x3012; gc_denied.name = @"Composite GC Pad"; gc_denied.entry = 304; gc_denied.refuse = kIOReturnNotPermitted;
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(gc_denied));
    assert(find(gc_denied) && !gc_denied.opened && !gc_denied.scheduled && !gc_denied.callback && !hidpad_live(find(gc_denied), now_ns()));
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(gc_denied));
    [g_gc removeAllObjects];

    // A device gone with an output report still queued on its output queue: nobody waits for the report, and IOHIDDeviceClose runs after it.
    g_supports = NO;
    g_hidpad_async = 1;
    set_report_delay_us = 200000;
    TestDev *led = [TestDev new]; led.vid = 0x0000; led.pid = 0x0000; led.name = @"Async out pad"; led.entry = 305;
    led.elements = @[elem(0, 0x3F, 9, 1), elem(0, 0x21, 0xFF00, 1), elem(1, 0x01, 0xFF00, 1)];
    int b0 = nouts;
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(led));   // enqueues an LED output report on its queue
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(led));
    assert(nouts == b0 && led.opened == 1 && !led.scheduled && !led.callback && !led.valueCallback && !g_hidpads);   // off the list and out of the run loop at once, still open for the report
    for (int i = 0; i < 100 && led.opened; i++) usleep(10000), drain();
    assert(nouts == b0 + 1 && !led.opened && !CFDictionaryGetCount(g_hidpad_closing));
    // The same device wanted again before it is closed: it stays open, and the closing under way leaves it alone. Gone again: the second closing closes it
    int o2 = opens; hidpad_found(NULL, kIOReturnSuccess, NULL, ref(led)); hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(led)); hidpad_found(NULL, kIOReturnSuccess, NULL, ref(led));
    assert(opens == o2 + 1 && led.opened == 1 && led.scheduled == 1);
    for (int i = 0; i < 60; i++) usleep(10000), drain();
    assert(led.opened == 1 && led.scheduled == 1 && find(led));
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(led)); for (int i = 0; i < 100 && led.opened; i++) usleep(10000), drain();
    assert(!led.opened && !led.scheduled && !CFDictionaryGetCount(g_hidpad_closing));
    set_report_delay_us = 0;
    // Each pad has a queue of its own: one whose reports take half a second holds up nobody else's lights
    TestDev *slow = [TestDev new], *quick = [TestDev new]; slow.name = @"Dying pad"; quick.name = @"Good pad"; slow.entry = 306; quick.entry = 307; slow.slowUs = 500000;
    slow.elements = quick.elements = led.elements; b0 = nouts;
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(slow)); hidpad_found(NULL, kIOReturnSuccess, NULL, ref(quick));
    assert(find(slow)->out && find(quick)->out && find(slow)->out != find(quick)->out);
    for (int i = 0; i < 40 && nouts == b0; i++) usleep(5000);   // (well inside the slow one's 500 ms)
    assert(nouts == b0 + 1 && outdev[b0] == (__bridge void *)quick);
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(slow)); hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(quick));
    for (int i = 0; i < 40 && quick.opened; i++) usleep(5000), drain();
    assert(!quick.opened && slow.opened == 1);   // gone at once too, while the slow one is still waited for
    for (int i = 0; i < 100 && slow.opened; i++) usleep(10000), drain();
    assert(!slow.opened && nouts == b0 + 2 && !CFDictionaryGetCount(g_hidpad_closing));
    // A DualShock 3's start waits for the pad's answers on that queue, not on the run loop; unplugged meanwhile, it never becomes a pad
    for (int pulled = 0; pulled < 2; pulled++) {
        TestDev *ps = [TestDev new]; ps.vid = PAD_DS3_VID; ps.pid = PAD_DS3_PID; ps.name = @"PLAYSTATION(R)3 Controller"; ps.entry = 308 + (uint64_t)pulled; ps.transport = @"USB"; ps.slowUs = 100000;
        int at = attached, g = ngets;
        hidpad_found(NULL, kIOReturnSuccess, NULL, ref(ps)); assert(ngets == g && attached == at && g_hidpads_starting && !g_hidpads);
        uint8_t early[PAD_DS3_REPORT_LEN] = {PAD_DS3_REPORT, 0, 0, 1 << 5, 0, 0, 0x80, 0x80, 0x80, 0x80}; int rd = reads;
        ps.slowUs = 100000; memcpy(ps.buffer, early, sizeof early); ps.callback(ps.context, kIOReturnSuccess, ref(ps), kIOHIDReportTypeInput, 1, ps.buffer, sizeof early, 0); assert(reads == rd);   // no pad yet
        if (pulled) { hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(ps)); assert(!g_hidpads_starting); }
        for (int i = 0; i < 100 && (pulled ? ps.opened : attached == at); i++) usleep(10000), drain();
        assert(ngets == g + 2 && !g_hidpads_starting && attached == at + !pulled && !!find(ps) == !pulled);
        if (!pulled) { ps.slowUs = 0; push_report(ps, early, sizeof early); assert(buttons == DM_BTN_A); hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(ps)); for (int i = 0; i < 100 && ps.opened; i++) usleep(10000), drain(); }
        assert(!ps.opened && attached == at);
    }
    g_hidpad_async = 0;

    assert(!g_hidpads && !g_hidpads_gc && !g_hidpads_waiting && !g_hidpads_steam_idle);
    g_supports = supports; g_test_access = kIOHIDAccessTypeDenied;
    puts("t_pad_hid_mac: per-device open isolation and async close drain passed");
}

// One report's elements reach the game together: a press never goes out ahead of the rest of its report, and a report is one reading, not one an element
static void whole_reports(void) {
    BOOL supports = g_supports; g_supports = NO; [g_gc removeAllObjects]; g_pass = [NSMutableArray new];
    TestDev *d = [TestDev new]; d.vid = 0x1234; d.pid = 0x5678; d.name = @"Whole reports"; d.entry = 990;
    TestElem *b1 = elem(0, 1, kHIDPage_Button, 1), *b2 = elem(0, 1, kHIDPage_Button, 2); d.elements = @[b1, b2];
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(d)); assert(find(d));
    void (^give)(TestElem *, CFIndex, uint64_t) = ^(TestElem *e, CFIndex x, uint64_t at) { TestValue *v = [TestValue new]; v.element = e; v.value = x; v.at = at; d.valueCallback(d.valueContext, kIOReturnSuccess, ref(d), (__bridge IOHIDValueRef)v); };
    void (^pass)(void) = ^{ NSArray *w = [g_pass copy]; [g_pass removeAllObjects]; for (dispatch_block_t b in w) b(); };
    g_hold_pass = 1; int r0 = reads;
    give(b1, 1, 100); give(b2, 1, 100); assert(reads == r0 && g_pass.count == 1); pass(); assert(reads == r0 + 1 && buttons == (DM_BTN_B | DM_BTN_A));
    give(b1, 0, 200); give(b2, 0, 200); give(b1, 1, 300); assert(reads == r0 + 2 && buttons == 0);   // the next report's first element: the one before goes out whole, without it
    pass(); assert(reads == r0 + 3 && buttons == DM_BTN_B && !find(d)->fresh);
    pass(); assert(reads == r0 + 3);
    give(b1, 0, 400); hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(d)); pass(); assert(reads == r0 + 3 && !d.opened);   // gone before the pass ended
    g_hold_pass = 0; g_supports = supports;
    puts("t_pad_hid_mac: a report's elements reach the game together");
}

// Valve's first Steam Controller (pad_steam.h): read from its reports in gamepad mode unless Steam holds it or started the game with Steam Input; a receiver's controller
// from its connect event to its disconnect event; one over Bluetooth LE; lizard mode given back at exit, once
static TestDev *steam_dev(int pid, uint64_t entry) { TestDev *d = [TestDev new]; d.vid = PAD_STEAM_VID; d.pid = pid; d.name = @"Wired Controller"; d.entry = entry; return d; }
static void steam_report(TestDev *d, const uint8_t *r) { push_report(d, r, PAD_STEAM_LEN); }
static void steam_controller(void) {
    uint8_t st[PAD_STEAM_LEN] = {1, 0, PAD_STEAM_MSG_STATE, 0x3c};
    int f0 = nfeats, a0 = attached;
    assert(!g_steam_exit_registered);
    assert(hidpad_steam_gone(kIOReturnNotAttached) && hidpad_steam_gone(kIOReturnNoDevice) && hidpad_steam_gone(MACH_SEND_INVALID_DEST) && !hidpad_steam_gone(kIOReturnError));
    TestDev *wired = steam_dev(PAD_STEAM_PID_WIRED, 200);
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(wired)); hid_pad *d = find(wired);
    assert(d && d->steam && d->sc_live && hidpad_steam_owned(d) && g_steam_exit_registered && !strcmp(d->name, "Steam Controller") && attached == a0 + 1 && wired.callback && !wired.valueCallback && wired.opened == 1 && wired.scheduled == 1);
    assert(nfeats == f0 + 2 && feats[f0][0] == PAD_STEAM_CMD_CLEAR_MAPPINGS && feats[f0 + 1][0] == PAD_STEAM_CMD_SETTINGS && feats[f0 + 1][1] == 12);
    st[8] = (uint8_t)PAD_STEAM_B; steam_report(wired, st); assert(buttons == DM_BTN_A);
    st[8] = 0; st[10] = PAD_STEAM_RPAD_TOUCH >> 16; st[20] = 0xff; st[21] = 0x7f;
    steam_report(wired, st); assert(buttons == 0 && sticks[2] == DM_STICK_MAX && sticks[3] == 0);
    int r0 = reads; uint8_t battery[PAD_STEAM_LEN] = {1, 0, PAD_STEAM_MSG_STATUS, 0x0b}; steam_report(wired, battery); assert(reads == r0);
    assert(!hidpad_twin_able(d) && !hidpad_gc_unread(nil));
    // at exit: lizard mode back (the default mappings, the default settings, the right pad as the mouse), once
    f0 = nfeats; hidpad_steam_exit();
    assert(nfeats == f0 + 3 && feats[f0][0] == PAD_STEAM_CMD_DEFAULT_MAPPINGS && feats[f0 + 1][0] == PAD_STEAM_CMD_DEFAULT_SETTINGS);
    assert(feats[f0 + 2][0] == PAD_STEAM_CMD_SETTINGS && feats[f0 + 2][1] == 3 && feats[f0 + 2][2] == PAD_STEAM_SET_RPAD_MODE && !hidpad_steam_owned(d));
    f0 = nfeats; hidpad_steam_exit(); assert(nfeats == f0);
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(wired)); assert(!find(wired) && attached == a0 && !wired.opened && !wired.scheduled);

    // Steam holds it: left alone, nothing sent, not even opened; a game Steam started with Steam Input reads Steam's virtual pad instead
    steam_running = 1; f0 = nfeats; int o0 = opens;
    TestDev *held = steam_dev(PAD_STEAM_PID_WIRED, 201);
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(held)); assert(!find(held) && !held.callback && nfeats == f0 && attached == a0);
    steam_running = 0;
    setenv("SDL_GAMECONTROLLER_IGNORE_DEVICES", "0x045e/0x028e,0x28de/0x1102", 1);
    TestDev *listed = steam_dev(PAD_STEAM_PID_WIRED, 202);
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(listed)); assert(!find(listed) && !listed.callback && nfeats == f0 && attached == a0);
    unsetenv("SDL_GAMECONTROLLER_IGNORE_DEVICES");
    g_steam_pad = 0;   // DM_STEAM_PAD=0
    TestDev *off = steam_dev(PAD_STEAM_PID_WIRED, 203);
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(off)); assert(!find(off) && nfeats == f0);
    g_steam_pad = 1;
    assert(opens == o0);

    // a receiver's interface: asked whether a controller is connected; idle off g_hidpads until its connect event, back off g_hidpads on disconnect; unplugging while idle does not detach
    TestDev *rx_idle = steam_dev(PAD_STEAM_PID_RECEIVER, 207);
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(rx_idle));
    assert(!find(rx_idle) && g_hidpads_steam_idle && g_hidpads_steam_idle->hid == ref(rx_idle) && attached == a0 && nfeats == f0 + 1 && feats[f0][0] == PAD_STEAM_CMD_WIRELESS_STATE);
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(rx_idle));
    assert(!find(rx_idle) && !g_hidpads_steam_idle && attached == a0 && !rx_idle.opened && !rx_idle.scheduled);

    f0 = nfeats;
    TestDev *rx = steam_dev(PAD_STEAM_PID_RECEIVER, 204);
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(rx)); d = g_hidpads_steam_idle;
    assert(!find(rx) && d && d->hid == ref(rx) && !d->sc_live && !hidpad_steam_owned(d) && attached == a0 && nfeats == f0 + 1 && feats[f0][0] == PAD_STEAM_CMD_WIRELESS_STATE);
    uint8_t ev[PAD_STEAM_LEN] = {1, 0, PAD_STEAM_MSG_WIRELESS, 1, 2};
    steam_report(rx, ev); assert(find(rx) == d && !g_hidpads_steam_idle && d->sc_live && hidpad_steam_owned(d) && attached == a0 + 1 && nfeats == f0 + 3);
    steam_report(rx, ev); assert(attached == a0 + 1 && nfeats == f0 + 3);   // once
    memset(st + 8, 0, 16); st[8] = (uint8_t)PAD_STEAM_A; steam_report(rx, st); assert(buttons == DM_BTN_B);
    ev[4] = 1; steam_report(rx, ev); assert(!find(rx) && g_hidpads_steam_idle == d && !d->sc_live && !hidpad_steam_owned(d) && attached == a0 && buttons == 0);   // released, off g_hidpads before detach
    f0 = nfeats; hidpad_steam_exit(); assert(nfeats == f0);   // gone: nothing to give back
    steam_report(rx, st); assert(find(rx) == d && !g_hidpads_steam_idle && d->sc_live && hidpad_steam_owned(d) && attached == a0 + 1 && buttons == DM_BTN_B && nfeats == f0 + 2);   // sends before its event: connected all the same
    ev[4] = 1; steam_report(rx, ev); assert(!find(rx) && g_hidpads_steam_idle == d && !d->sc_live && attached == a0);
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(rx)); assert(!find(rx) && !g_hidpads_steam_idle && attached == a0 && !rx.opened);

    // over Bluetooth LE: a controller at once, its commands in segments of feature report 3, its state from segments; its mouse reports and its status read nothing
    TestDev *bt = steam_dev(PAD_STEAM_PID_BLE, 205); f0 = nfeats;
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(bt)); d = find(bt);
    assert(d && d->steam && d->sc_live && hidpad_steam_owned(d) && attached == a0 + 1 && nfeats == f0 + 2 && bt.opened == 1);
    assert(feats[f0][0] == PAD_STEAM_CMD_CLEAR_MAPPINGS && feats[f0 + 1][0] == PAD_STEAM_CMD_SETTINGS && feats[f0 + 1][1] == 12);
    uint8_t seg[PAD_STEAM_BLE_LEN] = {PAD_STEAM_BLE_REPORT, PAD_STEAM_BLE_DATA | PAD_STEAM_BLE_LAST, PAD_STEAM_BLE_STATE | PAD_STEAM_BLE_BUTTONS, 0, (uint8_t)PAD_STEAM_X};
    push_report(bt, seg, sizeof seg); assert(buttons == DM_BTN_Y);
    r0 = reads;
    uint8_t mouse[5] = {1, 1, 10, 0, 0}; push_report(bt, mouse, sizeof mouse);
    uint8_t status[PAD_STEAM_BLE_LEN] = {PAD_STEAM_BLE_REPORT, PAD_STEAM_BLE_DATA | PAD_STEAM_BLE_LAST, PAD_STEAM_BLE_STATUS, 0x55, 0x02};
    push_report(bt, status, sizeof status); assert(reads == r0 && buttons == DM_BTN_Y);
    seg[4] = 0; push_report(bt, seg, sizeof seg); assert(buttons == 0);
    f0 = nfeats; hidpad_steam_exit();
    assert(nfeats == f0 + 3 && feats[f0][0] == PAD_STEAM_CMD_DEFAULT_MAPPINGS && feats[f0 + 1][0] == PAD_STEAM_CMD_DEFAULT_SETTINGS && feats[f0 + 2][2] == PAD_STEAM_SET_RPAD_MODE);
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(bt)); assert(!find(bt) && attached == a0 && !bt.opened);
    // over Bluetooth in an app without Input Monitoring: its open refused, so it is not read and nothing is sent
    TestDev *denied = steam_dev(PAD_STEAM_PID_BLE, 206); denied.refuse = kIOReturnNotPermitted; f0 = nfeats; o0 = opens;
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(denied)); assert(!find(denied) && !denied.callback && nfeats == f0 && attached == a0 && opens == o0 + 1);
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(denied)); assert(!denied.opened);
    assert(!g_hidpads && !g_hidpads_gc && !g_hidpads_waiting && !g_hidpads_steam_idle);
    puts("t_pad_hid_mac: Steam Controller passed");
}

static TestDev *ds3_dev(uint64_t entry, NSString *transport) {
    TestDev *d = [TestDev new];
    d.vid = PAD_DS3_VID; d.pid = PAD_DS3_PID; d.name = @"PLAYSTATION(R)3 Controller";
    d.entry = entry; d.transport = transport;
    return d;
}
static void dualshock3(void) {
    // DM_DS3=0 leaves a DualShock 3 alone even when GameController does not claim it (must not fall through to hidpad_use).
    BOOL saved_supports = g_supports;
    g_supports = NO; g_ds3_pad = 0;
    int a0 = attached, o0 = opens, g0 = ngets, out0 = nouts;
    TestDev *off = ds3_dev(301, @"USB");
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(off));
    assert(!find(off) && !off.opened && !off.callback && !off.valueCallback && opens == o0 && ngets == g0 && nouts == out0 && attached == a0);
    g_ds3_pad = 1; g_supports = saved_supports;

    // Bluetooth is not supported: dropped before opening.
    TestDev *bt = ds3_dev(302, @"Bluetooth");
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(bt));
    assert(!find(bt) && !bt.opened && !bt.callback && opens == o0 && ngets == g0 && attached == a0);

    // Refused open or failed operational-mode feature read drops the device cleanly instead of attaching it.
    TestDev *denied = ds3_dev(303, @"USB"); denied.refuse = kIOReturnNotPermitted;
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(denied));
    assert(!find(denied) && !denied.opened && !denied.scheduled && !denied.callback && attached == a0);

    TestDev *bad = ds3_dev(304, @"USB"); bad.refuseGetReport = kIOReturnError; g0 = ngets; out0 = nouts;
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(bad));
    assert(!find(bad) && !bad.opened && !bad.scheduled && !bad.callback && ngets == g0 + 1 && feat_gets[g0] == 0xF2 && nouts == out0 && attached == a0);

    // Normal USB attach: opens, reads feature 0xF2 then 0xF5, attaches, turns lights off before joining, deduplicates by registry entry.
    TestDev *usb = ds3_dev(305, @"USB"); g0 = ngets; out0 = nouts; player = -1;
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(usb));
    hid_pad *d = find(usb);
    assert(d && d->ds3 && hidpad_full(d) && usb.opened == 1 && usb.scheduled == 1 && usb.callback && attached == a0 + 1);
    assert(ngets == g0 + 2 && feat_gets[g0] == 0xF2 && feat_gets[g0 + 1] == 0xF5);
    assert(nouts == out0 + 1 && outs[out0][0] == 0x01 && outs[out0][1] == 0x00);
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(usb));   // duplicate matching dictionary ignored
    assert(attached == a0 + 1 && ngets == g0 + 2);

    // Zeroed pre-operational report ignored; operational report sets heard, delivers buttons/sticks, and keeps post-heard (0,0,0,0) sticks.
    uint8_t r[PAD_DS3_REPORT_LEN] = {PAD_DS3_REPORT};
    int r0 = reads;
    push_report(usb, r, sizeof r);
    assert(reads == r0 && !d->heard);
    r[6] = r[7] = r[8] = r[9] = 0x80;
    push_report(usb, r, sizeof r);
    assert(reads == r0 + 1 && d->heard && buttons == 0 && !sticks[0] && !sticks[1]);
    r[3] = 1 << 5; r[6] = 0; r[7] = 0;   // Circle -> A, left stick full top-left
    push_report(usb, r, sizeof r);
    assert(buttons == DM_BTN_A && sticks[0] < -32000 && sticks[1] > 32000);
    r[3] = 0; r[8] = 0; r[9] = 0;        // both sticks full top-left, no buttons: delivered after heard
    push_report(usb, r, sizeof r);
    assert(buttons == 0 && sticks[0] < -32000 && sticks[1] > 32000 && sticks[2] < -32000 && sticks[3] > 32000);

    // Player lights: player 1, deduplicated, player 8, cleared on reassign (-1).
    out0 = nouts;
    hidpad_lights(d, 0); hidpad_lights(d, 0);
    assert(nouts == out0 + 1 && outs[out0][0] == 0x01 && outs[out0][1] == 0x02);
    hidpad_lights(d, 7);
    assert(nouts == out0 + 2 && outs[out0 + 1][1] == 0x1e);
    hidpad_lights(d, -1);
    assert(nouts == out0 + 3 && outs[out0 + 2][1] == 0x00);

    // Its player's rumble: both motors with the lights as they are, again only when it changes or after a second, then three reports of silence, then nothing
    assert(hidpad_rumbles(d)); player = 0; hidpad_lights(d, 0); out0 = nouts;
    dm_haptic_state v = {0, 1, {{0.5f, 160, 0, 320}, {0, 160, 0.6f, 320}}}; dm_hidpad_rumble(&v); hidpad_rumble_tick();
    assert(nouts == out0 + 1 && outn[out0] == PAD_DS3_OUT_LEN && outb[out0][0] == 0x01 && outb[out0][3] == 1 && outb[out0][5] == 128 && outb[out0][10] == 0x02);
    for (int i = 0; i < 40; i++) { tick += HIDPAD_RUMBLE_TICK_NS; hidpad_rumble_tick(); }
    assert(nouts == out0 + 1);
    hidpad_lights(d, 1); assert(nouts == out0 + 2 && outb[out0 + 1][5] == 128 && outb[out0 + 1][10] == 0x04);   // new lights do not stop the motors
    for (int i = 0; i < 40; i++) { tick += HIDPAD_RUMBLE_TICK_NS; hidpad_rumble_tick(); }
    assert(nouts == out0 + 3);
    v.motor[0].amplitude_low = v.motor[1].amplitude_high = 0; dm_hidpad_rumble(&v);
    for (int i = 0; i < 8; i++) { tick += HIDPAD_RUMBLE_TICK_NS; hidpad_rumble_tick(); }
    assert(nouts == out0 + 6 && !outb[nouts - 1][3] && !outb[nouts - 1][5] && outb[nouts - 1][10] == 0x04);
    player = -1;

    // Unplug detaches, unschedules, closes, and frees cleanly.
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(usb));
    assert(!find(usb) && !usb.opened && !usb.scheduled && !usb.callback && attached == a0);
    assert(!g_hidpads && !g_hidpads_gc && !g_hidpads_waiting && !g_hidpads_steam_idle);
    puts("t_pad_hid_mac: DualShock 3 passed");
}

// ---- A Pro Controller read here: lost calibrations, answers that carry input, lights and rumble ----
static hid_pad *silent_pro(TestDev *d, TestGC *__strong *gc) {   // through its silent GameController profile to its report 0x30
    *gc = controller(@"Pro Controller", 1); (*gc).productCategory = @"Switch Pro Controller";
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(d));
    uint8_t r[49] = {0x30}; r[3] = 0x08; for (int k = 0; k < 2; k++) { r[7 + 3 * k] = 0x08; r[8 + 3 * k] = 0x80; }
    push_report(d, r, 49); advance_timers(200 * NSEC_PER_MSEC);
    hid_pad *p = find(d); assert(p && hidpad_pro_active(p)); return p;
}
static void xy(uint8_t *p, int x, int y) { p[0] = (uint8_t)x; p[1] = (uint8_t)(x >> 8 | (y & 15) << 4); p[2] = (uint8_t)(y >> 4); }
static void spi_answer(TestDev *d, uint32_t at, uint8_t n, const uint8_t *data) {
    uint8_t r[49] = {0x21}; r[13] = 0x90; r[14] = 0x10; r[15] = (uint8_t)at; r[16] = (uint8_t)(at >> 8); r[19] = n; memcpy(r + 20, data, n); push_report(d, r, 49);
}
static uint32_t spi_at(int i) { return outb[i][11] | (uint32_t)outb[i][12] << 8; }
static void pro_controller_output(void) {
    for (int usb = 0; usb < 2; usb++) {
        const CFIndex len = usb ? JC1_USB_REPORT_LEN : JC1_REPORT_LEN; TestGC *gc; int o = nouts;
        TestDev *d = pro(0x02100000, 700 + (uint64_t)usb, usb ? @"USB" : @"Bluetooth"); hid_pad *p = silent_pro(d, &gc);
        advance_timers(10 * HIDPAD_NIN_STEP_NS); assert(nouts == o + 4 && p->cal_tries == 1);
        for (int i = o; i < nouts; i++) assert(outn[i] == len && outb[i][len - 1] == 0);
        // Nothing answered: both blocks again. Then the left stick's factory part comes: only the right one's is asked for, and both sticks' user part
        int a = nouts; advance_timers(HIDPAD_NIN_WAIT_NS + 5 * HIDPAD_NIN_STEP_NS);
        assert(nouts == a + 2 && spi_at(a) == 0x603D && outb[a][15] == 18 && spi_at(a + 1) == 0x8010 && outb[a + 1][15] == 22 && outat[a + 1] - outat[a] >= HIDPAD_NIN_STEP_NS);
        uint8_t left[9]; xy(left, 1500, 1500); xy(left + 3, 2010, 2020); xy(left + 6, 1500, 1500); spi_answer(d, 0x603D, 9, left);
        assert(p->pro.cal[0] == 1 && !p->pro.cal[1]);
        a = nouts; advance_timers(HIDPAD_NIN_WAIT_NS + 5 * HIDPAD_NIN_STEP_NS);
        assert(nouts == a + 2 && spi_at(a) == 0x6046 && outb[a][15] == 9 && spi_at(a + 1) == 0x8010 && outb[a + 1][15] == 22 && p->cal_tries == 3);
        uint8_t none[22]; memset(none, 0xff, sizeof none); spi_answer(d, 0x8010, 22, none);   // no user calibration: answered
        a = nouts; advance_timers(HIDPAD_NIN_WAIT_NS + 5 * HIDPAD_NIN_STEP_NS); assert(nouts == a + 1 && spi_at(a) == 0x6046);
        a = nouts; advance_timers(20 * HIDPAD_NIN_WAIT_NS); assert(nouts == a + 1 && p->cal_tries == 5 && !p->cal_busy);   // five rounds, not for ever

        // An answer carries the buttons and sticks: a press is not lost with it, and one without them (zeros) changes nothing
        uint8_t r[49] = {0x21}; r[3] = 0x04; for (int k = 0; k < 2; k++) { r[7 + 3 * k] = 0x08; r[8 + 3 * k] = 0x80; } r[13] = 0x80; r[14] = JC1_SUB_LEDS;
        push_report(d, r, 49); assert(buttons == DM_BTN_B);
        memset(r + 3, 0, 9); int rd = reads; push_report(d, r, 49); assert(reads == rd && p->pro_m == DM_BTN_B);

        // Its lights and rumble, and its motors still when GameController gets it back
        player = 2; a = nouts; hidpad_lights(p, 2); assert(nouts == a + 1 && outs[a][1] == JC1_SUB_LEDS && outs[a][2] == 0x07 && outn[a] == len);
        assert(hidpad_rumbles(p));
        dm_haptic_state v = {2, 1, {{0.8f, 160, 0, 320}, {0, 160, 0.5f, 320}}}; dm_hidpad_rumble(&v); a = nouts; hidpad_rumble_tick();
        uint8_t l[4], rr[4]; jc1_rumble_encode(&v.motor[0], l); jc1_rumble_encode(&v.motor[1], rr);
        assert(nouts == a + 1 && outb[a][0] == 0x10 && outn[a] == len && !memcmp(outb[a] + 2, l, 4) && !memcmp(outb[a] + 6, rr, 4));
        TestGC *fresh = controller(@"Pro Controller", 1); fresh.productCategory = @"Switch Pro Controller";
        hidpad_gc_disconnected(gc); [g_gc removeObject:gc]; a = nouts; hidpad_gc_connected(fresh);
        assert(!hidpad_pro_active(p) && nouts == a + 1 && outb[a][0] == 0x10 && !memcmp(outb[a] + 2, jc1_neutral_rumble, 8));
        hidpad_rumble_clear_all(); player = -1;
        a = nouts; hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(d)); advance_timers(5 * HIDPAD_NIN_WAIT_NS); assert(nouts == a && !d.opened);
        hidpad_gc_disconnected(fresh); [g_gc removeAllObjects];
    }
    assert(!attached && !g_hidpads && !g_hidpads_gc);
    puts("t_pad_hid_mac: Pro Controller setup, calibration rounds, lights and rumble passed");
}

// Both calibrations are in before the setup's first round asks for them (macOS asks an identical pad the same questions): the setup still ends, with its lights and its rumble
static void pro_early_answers(void) {
    player = 1; TestGC *gc = controller(@"Pro Controller", 1); gc.productCategory = @"Switch Pro Controller"; TestDev *d = pro(0x02300000, 720, @"USB");
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(d));
    uint8_t r[49] = {0x30}; r[3] = 0x08; for (int k = 0; k < 2; k++) { r[7 + 3 * k] = 0x08; r[8 + 3 * k] = 0x80; } push_report(d, r, 49); drain();
    hid_pad *p = find(d); for (int i = 0; i < 400 && p && !hidpad_pro_active(p); i++) { advance_timers(NSEC_PER_MSEC); p = find(d); }   // (its silent profile is given a moment)
    assert(p && hidpad_pro_active(p) && p->cal_busy && !p->cal_tries);
    uint8_t f[18], none[22]; xy(f, 1500, 1500); xy(f + 3, 2010, 2020); xy(f + 6, 1500, 1500); xy(f + 9, 2010, 2020); xy(f + 12, 1500, 1500); xy(f + 15, 1500, 1500); memset(none, 0xff, sizeof none);
    spi_answer(d, 0x603D, 18, f); spi_answer(d, 0x8010, 22, none); assert(!hidpad_cal_wanted(p));
    int o = nouts; advance_timers(20 * HIDPAD_NIN_WAIT_NS); assert(!p->cal_busy);
    assert(nouts == o + 1 && outs[o][1] == JC1_SUB_LEDS && outs[o][2] == jc1_led_pattern(1));   // asked nothing more; the lights
    dm_haptic_state v = {1, 1, {{0.8f, 160, 0, 320}, {0, 160, 0.5f, 320}}}; dm_hidpad_rumble(&v); hidpad_rumble_tick(); assert(nouts == o + 2 && outs[o + 1][0] == 0x10);
    hidpad_rumble_clear_all(); player = -1; hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(d)); hidpad_gc_disconnected(gc); [g_gc removeAllObjects]; assert(!g_hidpads && !g_hidpads_gc);
}
// What is looked for, and what is left to pad_jc1_mac.h
static void discovery(void) {
    int pad = 0, joystick = 0, axes = 0;
    for (NSDictionary *m in hidpad_matching()) if ([m[@kIOHIDDeviceUsagePageKey] intValue] == kHIDPage_GenericDesktop) {
        assert([m[@kIOHIDGCSyntheticDeviceKey] isEqual:@NO]); int u = [m[@kIOHIDDeviceUsageKey] intValue];
        pad += u == kHIDUsage_GD_GamePad; joystick += u == kHIDUsage_GD_Joystick; axes += u == kHIDUsage_GD_MultiAxisController;
    }
    assert(pad == 1 && joystick == 1 && axes == 1);
    BOOL supports = g_supports; g_supports = NO;
    TestElem *col = elem(0, 0, kHIDPage_GenericDesktop, kHIDUsage_GD_MultiAxisController), *b = elem(0, 1, kHIDPage_Button, 1); b.parent = col;
    TestDev *multi = [TestDev new]; multi.vid = 0x1234; multi.pid = 0x0008; multi.name = @"Multi-axis pad"; multi.entry = 720; multi.elements = @[b];
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(multi)); assert(find(multi)); push_value(multi, b, 1); assert(buttons == DM_BTN_B);
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(multi));
    static const int pids[4] = {0x2006, 0x2007, 0x200E, 0x2017};
    for (int on = 0; on < 2; on++) for (int i = 0; i < 4; i++) {
        g_jc1_manager = on ? (IOHIDManagerRef)(uintptr_t)1 : NULL;
        TestDev *d = [TestDev new]; d.vid = 0x057e; d.pid = pids[i]; d.name = @"Joy-Con"; d.entry = 730 + (uint64_t)i; d.elements = @[elem(0, 1, kHIDPage_Button, 1)]; int o = opens;
        hidpad_found(NULL, kIOReturnSuccess, NULL, ref(d));
        int here = !on || i == 3; assert(!!find(d) == here && opens == o + here);
        hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(d)); assert(!d.opened);
    }
    g_jc1_manager = NULL; g_supports = supports; assert(!attached && !g_hidpads && !g_hidpads_gc && !g_hidpads_waiting);
    puts("t_pad_hid_mac: multi-axis discovery and the Joy-Cons' exclusion passed");
}

// ---- Original Joy-Cons (pad_jc1_mac.h) ----
static jc1_pad *jc_slot[DM_PLAYERS]; static uint64_t jc_m[DM_PLAYERS]; static int32_t jc_s[DM_PLAYERS][4]; static int jc_models;
static uint32_t joy_sides[DM_PLAYERS]; static int joy_attaches; static uint64_t joy_btn[DM_PLAYERS][2];
void dm_joy_attach(int p, uint32_t s) { joy_sides[p] = s; joy_attaches++; }
void dm_joy_set(int p, int side, uint64_t b, int32_t x, int32_t y) { (void)x; (void)y; joy_btn[p][side] = b; }
void dm_motion_set_joy(int p, int side, const float a[3], const float w[3], uint64_t ns) { (void)p; (void)side; (void)a; (void)w; (void)ns; }
void dm_motion_clear_joy(int p, int side) { (void)p; (void)side; }
static float jc_acc[3];
void dm_motion_set_hid(int p, const float a[3], const float w[3], uint64_t ns) { (void)p; (void)w; (void)ns; memcpy(jc_acc, a, sizeof jc_acc); }
void dm_motion_clear_hid(int p) { (void)p; }
uint32_t dm_joy_npad(int p, int side) { (void)side; return (uint32_t)p; }
static int jc1pad_player(jc1_pad *p) { for (int i = 0; i < DM_PLAYERS; i++) if (jc_slot[i] == p) return i; return -1; }
static void jc1pad_read(jc1_pad *p) {
    uint64_t m; int32_t s[4]; if (!jc1_pad_state(p, &m, s)) return;
    int pl = jc1pad_player(p); for (int i = 0; pl < 0 && m && i < DM_PLAYERS; i++) if (!jc_slot[i]) jc_slot[pl = i] = p;
    if (pl >= 0) { jc_m[pl] = m; memcpy(jc_s[pl], s, sizeof s); }
}
static void jc1pad_attach(jc1_pad *p) { jc1pad_read(p); }
static void jc1pad_detach(jc1_pad *p) { int i = jc1pad_player(p); if (i >= 0) { jc_slot[i] = NULL; jc_m[i] = 0; } }
static void jc1pad_named(jc1_pad *p) { (void)p; }
static int jc1pad_blocked(void) { return 0; }
static void jc1_models_changed(void) { jc_models++; }

static TestDev *jc(int right, int n) {   // pair n's
    TestDev *d = [TestDev new]; d.vid = 0x057e; d.pid = right ? 0x2007 : 0x2006; d.entry = 800; d.transport = @"Bluetooth";
    d.serial = [NSString stringWithFormat:@"98-b6-e9-00-0%d-0%d", right + 1, n]; return d;
}
static jc1_dev *jcd(TestDev *t) { for (jc1_dev *d = g_jc1_devs; d; d = d->next) if (d->hid == ref(t)) return d; return NULL; }
static void jc_on(TestDev *d) { jc1_found(NULL, kIOReturnSuccess, NULL, ref(d)); assert(jcd(d) && d.opened == 1); }
static void jc_off(TestDev *d) { jc1_removed(NULL, kIOReturnSuccess, NULL, ref(d)); assert(!jcd(d) && !d.callback); }
static void jc_give(TestDev *d, const uint8_t *r, size_t n) { memcpy(d.buffer, r, n); d.callback(d.context, kIOReturnSuccess, ref(d), kIOHIDReportTypeInput, r[0], d.buffer, (CFIndex)n, 0); }
static uint8_t jc_counter;
static void jc_push(TestDev *d, int b3, int b5, int lx) {   // a report 0x30: right buttons, left buttons, the left stick's x; its sensor lies face up
    uint8_t r[49] = {0x30, ++jc_counter, 0, (uint8_t)b3, 0, (uint8_t)b5}; xy(r + 6, lx, 2048); xy(r + 9, 2048, 2048);
    for (int k = 0; k < 3; k++) put16(r + 17 + 12 * k, 4096);
    jc_give(d, r, 49); advance_timers(15 * NSEC_PER_MSEC);
}
static jc1_pad *jc_pad(TestDev *d) { return jcd(d)->pad; }
static void joycons(void) {
    // Connected: the console's handshake, a step apart, 49 bytes over Bluetooth, the lights last
    int o = nouts; TestDev *l1 = jc(0, 1), *r1 = jc(1, 1), *l2 = jc(0, 2), *r2 = jc(1, 2);
    jc_on(l1); advance_timers(NSEC_PER_SEC); assert(nouts == o + JC1_HANDSHAKE_SUBS + 1 && outs[nouts - 1][1] == JC1_SUB_LEDS);
    for (int i = o; i < nouts; i++) { assert(outn[i] == JC1_REPORT_LEN); if (i > o) assert(outat[i] - outat[i - 1] >= JC1_STEP_NS); }
    jc_push(l1, 0, 0, 2048); jc_on(r1); jc_push(r1, 0, 0, 2048);
    assert(jc_pad(l1) == jc_pad(r1) && jc_pad(l1)->pair);
    jc_push(r1, 0x08, 0, 2048); assert(jc_slot[0] == jc_pad(l1) && jc_m[0] == DM_BTN_A && joy_sides[0] == 3);
    jc_on(l2); jc_on(r2); jc_push(l2, 0, 0, 2048); jc_push(r2, 0x04, 0, 2048); assert(jc_pad(l2) == jc_pad(r2) && jc_pad(l2) != jc_pad(l1) && jc_slot[1] == jc_pad(l2));

    // One half drops out in the middle of a match: the other one's stick and buttons stay upright, nothing of the lost one stays pressed, and the game sees no change
    jc_push(r1, 0x08, 0, 2048); jc_push(l1, 0, 0x01, 3600); int at = joy_attaches; jc1_pad *one = jc_pad(l1);
    assert(jc_m[0] == (DM_BTN_A | DM_BTN_DOWN) && joy_btn[0][1] == DM_BTN_A);
    jc_off(r1); assert(jc_m[0] == DM_BTN_DOWN && jc_s[0][0] == DM_STICK_MAX && !jc_s[0][1] && !joy_btn[0][1] && joy_sides[0] == 3 && joy_attaches == at && one->pair && jc_slot[0] == one && !strcmp(one->name, "Joy-Con (L/R)"));
    jc_push(l1, 0, 0x02, 3600); assert(jc_m[0] == DM_BTN_UP && jc_s[0][0] == DM_STICK_MAX && !jc_s[0][1] && fabsf(jc_acc[2] + 1) < 1e-3f);
    // Back again: the same place, and not sideways for the moment before its first report either
    jc_on(r1); assert(jc_pad(r1) == one && joy_attaches == at && jc_m[0] == DM_BTN_UP && jc_s[0][0] == DM_STICK_MAX);

    // Both right ones drop and come back in the other order, with a stranger first: each finds its own pair, the stranger is a pad of its own
    jc_off(r1); jc_off(r2); TestDev *r3 = jc(1, 3); jc_on(r3); assert(!jc_pad(r3)->pair && jc_pad(r3) != one);
    jc_on(r2); jc_on(r1); assert(jc_pad(r1) == one && jc_pad(r2) == jc_pad(l2));
    jc_off(r3);
    // All four gone, the left ones back first (the newest pad is then the head of the list), the right ones in the opposite order
    for (TestDev *d in @[l1, r1, l2, r2]) jc_off(d);
    assert(!g_jc1_pads && !g_jc1_devs && !jc_slot[0] && !jc_slot[1]);
    jc_on(l1); jc_on(l2); jc_on(r2); jc_on(r1); assert(jc_pad(r1) == jc_pad(l1) && jc_pad(r2) == jc_pad(l2) && jc_pad(l1) != jc_pad(l2));
    // The right one back first, while somebody else's left one waits for a partner: neither takes the other, and the pair finds itself again
    jc_off(l1); jc_off(r1); TestDev *l6 = jc(0, 6); jc_on(l6); jc_on(r1); assert(jc_pad(r1) != jc_pad(l6) && !jc_pad(l6)->pair && !jc_pad(r1)->pair);
    jc_on(l1); assert(jc_pad(l1) == jc_pad(r1) && jc_pad(l1)->pair && !jc_pad(l6)->pair); jc_off(l6);
    // Four strangers: the one that waits longest gets the next
    for (TestDev *d in @[l1, r1, l2, r2]) jc_off(d);
    TestDev *l4 = jc(0, 4), *l5 = jc(0, 5), *r4 = jc(1, 4); jc_on(l4); jc_on(l5); jc_on(r4); assert(jc_pad(r4) == jc_pad(l4) && !jc_pad(l5)->pair);

    // SL + SR held on the half that is left: now it is one held sideways, by choice; its old partner is a pad of its own when it is back
    jc_push(l4, 0, 0x01, 2048); int pl = jc1pad_player(jc_pad(l4)); assert(pl >= 0); jc_off(r4);
    for (int i = 0; i < 210; i++) jc_push(l4, 0, 0x30, 2048);
    assert(jc_pad(l4)->alone && !jc_pad(l4)->pair && jc1pad_player(jc_pad(l4)) == pl && joy_sides[pl] == (1 | DM_JOY_ALONE));
    jc_push(l4, 0, 0, 3600); assert(!jc_s[pl][0] && jc_s[pl][1] == DM_STICK_MAX);   // toward its rail: up
    jc_off(l5); jc_on(r4); assert(jc_pad(r4) != jc_pad(l4) && !jc_pad(r4)->pair);
    // Both together again by the gesture, L on the one and R on the other; and that is a pair to come back to
    for (int i = 0; i < 210; i++) { jc_push(l4, 0, 0x40, 2048); jc_push(r4, 0x40, 0, 2048); }
    assert(jc_pad(r4) == jc_pad(l4) && jc_pad(l4)->pair && !jc_pad(l4)->alone);
    jc_off(l4); jc_on(l5); assert(jc_pad(l5) != jc_pad(r4)); jc_on(l4); assert(jc_pad(l4) == jc_pad(r4));
    for (TestDev *d in @[l4, l5, r4]) jc_off(d);

    // A subcommand's answer carries the buttons and the stick
    jc_on(l1); advance_timers(NSEC_PER_SEC); jc_push(l1, 0, 0, 2048);
    uint8_t a[49] = {0x21, 1, 0, 0, 0, 0x01}; xy(a + 6, 3600, 2048); a[13] = 0x80; a[14] = JC1_SUB_LEDS;
    jc_give(l1, a, 49); assert(jcd(l1)->buttons == DM_BTN_DOWN && jcd(l1)->st[0] == DM_STICK_MAX);
    memset(a + 3, 0, 9); jc_give(l1, a, 49); assert(jcd(l1)->buttons == DM_BTN_DOWN);   // without them: nothing let go
    // Calibrations that never came: only its own stick's blocks and the sensor's, a step apart, and no more of what has come
    o = nouts; jc1_watchdog(); advance_timers(300 * NSEC_PER_MSEC);
    assert(nouts == o + 3 && spi_at(o) == 0x603D && outb[o][15] == 9 && spi_at(o + 1) == 0x8010 && outb[o + 1][15] == 11 && spi_at(o + 2) == JC1_SPI_IMU_CAL);
    for (int i = o + 1; i < nouts; i++) assert(outat[i] - outat[i - 1] >= JC1_STEP_NS);
    uint8_t f[49] = {0x21}, imu[49] = {0x21}; f[13] = imu[13] = 0x90; f[14] = imu[14] = 0x10; f[15] = 0x3D; f[16] = 0x60; f[19] = 9; xy(f + 20, 1500, 1500); xy(f + 23, 2048, 2048); xy(f + 26, 1500, 1500);
    imu[15] = 0x20; imu[16] = 0x60; imu[19] = JC1_IMU_CAL_LEN; for (int i = 0; i < 3; i++) { put16(imu + 26 + 2 * i, 16384); put16(imu + 38 + 2 * i, 13371); }
    jc_give(l1, f, 49); jc_give(l1, imu, 49); assert(jcd(l1)->stick.cal[0] == 1 && jcd(l1)->unit.cal.have);
    int asked = 0; for (int s = 0; s < 9; s++) { o = nouts; for (int i = 0; i < 70; i++) jc_push(l1, 0, 0, 2048); jc1_watchdog(); advance_timers(200 * NSEC_PER_MSEC); for (int i = o; i < nouts; i++) { assert(spi_at(i) == 0x8010 && outb[i][15] == 11); asked++; } }
    assert(asked == 4 && jcd(l1)->cal_tries == 5);   // five rounds in all, then it is left alone
    jc_off(l1); assert(!g_jc1_pads && !g_jc1_devs && !l1.opened);
    puts("t_pad_hid_mac: Joy-Con pairs, a lost half, answers and calibration rounds passed");
}
static void jc_who(TestDev *d, int right, int n) {   // the answer to the device info: which side, and pair n's address
    uint8_t r[49] = {0x21}; r[13] = 0x82; r[14] = JC1_SUB_DEVICE_INFO; r[17] = right ? 2 : 1; const uint8_t a[6] = {0x98, 0xb6, 0xe9, 0, (uint8_t)(right + 1), (uint8_t)n}; memcpy(r + 19, a, 6); jc_give(d, r, 49);
}
static void joycon_grip(void) {
    TestDev *g[2]; for (int i = 0; i < 2; i++) { g[i] = [TestDev new]; g[i].vid = 0x057e; g[i].pid = 0x200E; g[i].transport = @"USB"; g[i].serial = @"000000000001"; }
    TestDev *l = jc(0, 1), *r = jc(1, 1); jc_on(l); jc_on(r); advance_timers(NSEC_PER_SEC); jc_push(l, 0, 0, 2048); jc_push(r, 0x08, 0, 2048); jc1_pad *p = jc_pad(l); assert(jc_slot[0] == p);
    jc_off(l);   // it goes into the grip
    // The line is opened first, then the handshake, a step apart, 64 bytes each; it is no pad until it says who it is
    int o = nouts; jc_on(g[0]); assert(!jcd(g[0])->pad && !jcd(g[0])->known);
    advance_timers(130 * NSEC_PER_MSEC); jc_push(g[0], 0, 0x01, 2048); assert(!jcd(g[0])->pad && jc_m[0] == DM_BTN_A);
    advance_timers(NSEC_PER_SEC);
    static const uint8_t line[4] = {2, 3, 2, 4};
    assert(nouts == o + JC1_USB_STEPS + JC1_HANDSHAKE_SUBS);   // no lights: it has no pad yet
    for (int i = 0; i < JC1_USB_STEPS; i++) assert(outb[o + i][0] == 0x80 && outb[o + i][1] == line[i] && !outb[o + i][2]);
    assert(outs[o + 4][0] == 0x01 && outs[o + 4][1] == JC1_SUB_DEVICE_INFO);
    for (int i = o; i < nouts; i++) { assert(outn[i] == JC1_USB_REPORT_LEN); if (i > o) assert(outat[i] - outat[i - 1] >= JC1_STEP_NS); }
    jc_who(g[0], 0, 1); assert(jc_pad(g[0]) == p && p->pair && outs[nouts - 1][1] == JC1_SUB_LEDS && outn[nouts - 1] == 64);   // back in its pair, by its address
    jc_push(g[0], 0, 0x01, 2048); assert(jc_m[0] & DM_BTN_DOWN);
    // The right one's radio link is still up when the grip shows it: one Joy-Con, one place; and the other way round when it is taken out
    jc_on(g[1]); jc_who(g[1], 1, 1); assert(jc_pad(g[1]) == p && !jc_pad(r) && jc_slot[0] == p);
    jc_push(g[1], 0x04, 0, 2048); assert(jc_m[0] & DM_BTN_B); jc_push(r, 0x01, 0, 2048); assert(!(jc_m[0] & DM_BTN_Y) && !jc_pad(r));
    jc_off(r);
    int m = jc_models; for (int i = 0; i < 80; i++) jc_push(g[0], 0, 0, 2048);
    jc1_watchdog(); assert(jc_pad(g[0]) == p && !jcd(g[1])->pad && !jcd(g[1])->known && p->pair && jc_slot[0] == p && jc_models == m + 1 && !(jc_m[0] & DM_BTN_B));   // silent: gone from the rail, its B let go
    jc_on(r); jc_push(r, 0x01, 0, 2048); assert(jc_pad(r) == p && (jc_m[0] & DM_BTN_Y));
    // Another one is put into that rail: asked again who it is, and it is not taken for the last one
    TestDev *x = g[1]; advance_timers(9ull * NSEC_PER_SEC); jc1_watchdog(); advance_timers(NSEC_PER_SEC);
    jc_who(x, 1, 7); assert(jcd(x)->known && jc_pad(x) != p && jcd(x)->addr == 0x98b6e9000207ull);
    for (TestDev *d in @[g[0], g[1], r]) jc_off(d);
    assert(!g_jc1_pads && !g_jc1_devs && !jc_slot[0]);
    puts("t_pad_hid_mac: the Joy-Con charging grip passed");
}
// Out of the grip and back on Bluetooth at once, before the grip counts as silent: its rail is asked again who is in it, so a Joy-Con put back plays from there
static void joycon_grip_quick(void) {
    TestDev *g = [TestDev new]; g.vid = 0x057e; g.pid = 0x200E; g.transport = @"USB"; g.serial = @"000000000001";
    TestDev *l = jc(0, 1); jc_on(g); advance_timers(NSEC_PER_SEC); jc_who(g, 0, 1); jc_push(g, 0, 0x01, 2048); jc1_pad *p = jc_pad(g); assert(p && jc_slot[0] == p && jc_m[0]);
    advance_timers(400 * NSEC_PER_MSEC); jc_on(l); jc_push(l, 0, 0, 2048); assert(jc_pad(l) == p && !jcd(g)->pad && jc_slot[0] == p);
    int asked = 0; for (int s = 0; s < 12; s++) { int o = nouts; for (int i = 0; i < 60; i++) jc_push(l, 0, 0, 2048); jc1_watchdog(); advance_timers(200 * NSEC_PER_MSEC); for (int i = o; i < nouts; i++) asked += outdev[i] == (__bridge void *)g; }
    assert(asked > 0 && jc_pad(l) == p);   // the one on Bluetooth plays on meanwhile
    jc_off(l); advance_timers(NSEC_PER_SEC); jc_who(g, 0, 1); jc_push(g, 0, 0x01, 2048); assert(jc_slot[0] && jc_slot[0] == jc_pad(g) && jc_m[0]);   // back in the grip: it plays from there
    jc_off(g); assert(!g_jc1_pads && !g_jc1_devs);
    puts("t_pad_hid_mac: quickly out of the grip passed");
}
static void joycon_queues(void) {
    // One Joy-Con whose reports take ages (it is dying) holds up neither its partner's nor the main thread, and is closed when its own are out
    g_jc1_async = 1; TestDev *l = jc(0, 8), *r = jc(1, 8); l.slowUs = 400000; int o = nouts;
    jc_on(l); jc_on(r); assert(jcd(l)->out && jcd(r)->out && jcd(l)->out != jcd(r)->out);
    for (int i = 0; i < 30 && nouts == o; i++) usleep(5000);
    assert(nouts == o + 1 && outdev[o] == (__bridge void *)r);
    jc_off(l); jc_off(r); assert(l.opened == 1);
    for (int i = 0; i < 30 && r.opened; i++) usleep(5000), drain();
    assert(!r.opened && l.opened == 1);
    for (int i = 0; i < 100 && l.opened; i++) usleep(10000), drain();
    assert(!l.opened && nouts == o + 2 && !g_jc1_devs); g_jc1_async = 0;
    puts("t_pad_hid_mac: a queue per Joy-Con passed");
}

// ---- The app's end (haptics_apple.m, the real one, with no controller of its own) ----
// Every pad here is in the middle of a buzz when the app quits, and its timer never runs again. Each way of ending is a process of its own, since an app ends once
extern char **environ;
void dm_haptics_apple_init(void); void dm_haptics_apple_shutdown(void); void dm_haptics_apple_set_last(void (*last)(dispatch_group_t)); void dm_haptics_apple_set_sink(int p, void (*sink)(const dm_haptic_state *));
#define NEED(c) do { if (!(c)) { printf("  not so (line %d): %s\n", __LINE__, #c); fflush(stdout); _exit(1); } } while (0)
static double real_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC_RAW, &t); return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6; }
static void quit_last(dispatch_group_t out) { static void (*const kinds[])(void) = {hidpad_rumble_tick, jc1_rumble_tick}; rumble_mail_finish(out, kinds, 2); }   // front_mac.m pads_rumble_last
static const uint8_t *last_of(TestDev *d) { const uint8_t *r = NULL; os_unfair_lock_lock(&out_lock); for (int i = 0; i < nouts; i++) if (outdev[i] == (__bridge void *)d && outs[i][0] == (d.pid == PAD_DS3_PID ? PAD_DS3_REPORT : 0x10)) r = outb[i]; os_unfair_lock_unlock(&out_lock); return r; }
static int buzzes(TestDev *d) {   // -1: no rumble was sent
    const uint8_t *r = last_of(d); if (!r) return -1;
    if (r[0] != 0x10) return r[3] || r[5];
    for (int k = 2; k < 10; k += 4) if (r[k + 1] >> 1 || r[k + 2] >> 7 || r[k + 3] != 0x40) return 1;   // (jc1_rumble_encode: the strengths; silence has any pitch)
    return 0;
}
static int quit_wait(int (^ready)(void)) { for (int i = 0; i < 400 && !ready(); i++) usleep(5000), drain(); return ready(); }
enum { QUIT_APP, QUIT_THREAD, QUIT_SLOW, QUIT_STUCK, QUIT_MINIMIZED, QUITS };
static const char *quit_names[QUITS] = {"the app's own quit", "exit on another thread, or SIGTERM", "a controller that does not answer", "a main thread that is stuck", "minimized and back"};
static int quit_run(int how) {
    g_hidpad_async = g_jc1_async = 1; player = 0;
    TestDev *ds3 = ds3_dev(901, @"USB"), *l = jc(0, 1), *r = jc(1, 1);
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(ds3)); NEED(quit_wait(^{ hid_pad *d = find(ds3); return d && d->ds3_on; }));
    TestGC *gc; TestDev *pr = pro(0x02200000, 902, @"Bluetooth"); hid_pad *p = silent_pro(pr, &gc); advance_timers(30 * HIDPAD_NIN_WAIT_NS); NEED(!p->cal_busy);
    jc_on(l); jc_on(r); advance_timers(NSEC_PER_SEC); jc_push(l, 0, 0, 2048); jc_push(r, 0x08, 0, 2048); NEED(jc_slot[0]);
    dm_haptics_apple_init(); dm_haptics_apple_set_last(quit_last);
    dm_haptics_apple_set_sink(0, dm_hidpad_rumble); dm_haptics_apple_set_sink(1, dm_jc1_rumble); jc_slot[1] = jc_slot[0]; jc_slot[0] = NULL;
    NEED(quit_wait(^{ return dm_haptics_available() == 3; }));
    void (^buzz)(void) = ^{
        dm_vibration_update u[4]; for (int i = 0; i < 4; i++) u[i] = (dm_vibration_update){i / 2, i % 2, {0.8f, 160, 0.5f, 320}};
        dm_haptics_send(u, 4); NEED(quit_wait(^{ return jc1_vibration_on(&g_hidpad_rv[0].cur[0]) && jc1_vibration_on(&g_jc1_rv[1].cur[0]); }));
        tick += NSEC_PER_SEC; hidpad_rumble_tick(); jc1_rumble_tick(); };
    NSArray<TestDev *> *all = @[ds3, pr, l, r]; int (^count)(int) = ^(int on) { int n = 0; for (TestDev *d in all) n += buzzes(d) == on; return n; };
    buzz(); NEED(quit_wait(^{ return count(1) == 4; }));
    double t = real_ms(); __block double took = 0;
    if (how == QUIT_MINIMIZED) {
        [NSNotificationCenter.defaultCenter postNotificationName:@"NSWindowDidMiniaturizeNotification" object:nil];
        NEED(!dm_haptics_active()); NEED(quit_wait(^{ return !jc1_vibration_on(&g_jc1_rv[1].cur[0]) && !jc1_vibration_on(&g_hidpad_rv[0].cur[0]); }));
        for (int i = 0; i < 2; i++) { hidpad_rumble_tick(); jc1_rumble_tick(); } NEED(quit_wait(^{ return count(0) == 4; }));
        [NSNotificationCenter.defaultCenter postNotificationName:@"NSWindowDidDeminiaturizeNotification" object:nil];
        NEED(dm_haptics_active()); buzz(); NEED(quit_wait(^{ return count(1) == 4; }));   // and it rumbles again
        return 0;
    }
    if (how == QUIT_SLOW) { l.slowUs = 2000000; jcd(l)->counter++; jc1_send(jcd(l), JC1_SUB_VIBRATION, &(uint8_t){1}, 1); }   // a report of its own is stuck, and the silence behind it
    if (how == QUIT_APP || how == QUIT_SLOW) { dm_haptics_apple_shutdown(); took = real_ms() - t; }
    else {
        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{ dm_haptics_apple_shutdown(); took = real_ms() - t; dispatch_semaphore_signal(done); });
        if (how == QUIT_STUCK) dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER); else NEED(quit_wait(^{ return took > 0; }));
    }
    printf("  %s: %.0f ms, %d of 4 silent\n", quit_names[how], took, count(0));
    // What has gone out when the shutdown returns is all there is: the process ends
    if (how == QUIT_APP || how == QUIT_THREAD) NEED(count(0) == 4 && took < 200);
    if (how == QUIT_SLOW) NEED(count(0) == 3 && buzzes(l) == 1 && took >= 240 && took < 400);
    if (how == QUIT_STUCK) NEED(took >= 240 && took < 400);
    // No rumble comes after it, from a timer that still runs either
    t = real_ms(); dm_haptics_apple_shutdown(); NEED(real_ms() - t < (how == QUIT_SLOW ? 400 : 100));   // the exit handler, after the app's own
    if (how == QUIT_THREAD) { hidpad_rumble_tick(); jc1_rumble_tick(); NEED(count(0) == 4); }
    return 0;
}
static void quits(void) {
    char me[4096]; uint32_t n = sizeof me; assert(!_NSGetExecutablePath(me, &n)); fflush(stdout);
    for (int how = 0; how < QUITS; how++) {
        char k[2] = {(char)('0' + how), 0}, *argv[] = {me, "quit", k, NULL}; pid_t pid; int st = -1;
        assert(!posix_spawn(&pid, me, NULL, NULL, argv, environ) && waitpid(pid, &st, 0) == pid);
        if (st) { printf("t_pad_hid_mac: rumble at the end FAILED: %s\n", quit_names[how]); exit(1); }
    }
    puts("t_pad_hid_mac: every motor told to stop at the end of the app, and in time, passed");
}

int main(int argc, char **argv) { @autoreleasepool {
    g_gc = [NSMutableArray new];
    if (argc == 3) { int r = quit_run(atoi(argv[2])); fflush(stdout); _exit(r); }
    gc_fallback();
    virtual_auto_fallback();
    silent_pro_controller();
    hid_layouts();
    hid_composite_and_wrapped();
    refused_open();
    whole_reports();
    steam_controller();
    dualshock3();
    pro_controller_output();
    pro_early_answers();
    discovery();
    joycons();
    joycon_grip();
    joycon_grip_quick();
    joycon_queues();
    quits();
    TestGC *gc = [TestGC new]; gc.productCategory = @"Switch Pro Controller"; gc.vendorName = @"Pro Controller"; gc.extendedGamepad = @1;
    // issue #2237: one Pro Controller over Bluetooth, which GameController lists, and a second entry of its model at location 0 that sends nothing
    [g_gc addObject:gc];
    TestDev *bt = pro(0x69aabbcc, 11, @"Bluetooth"), *ghost = pro(0, 12, @"Bluetooth");
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(bt)); hidpad_found(NULL, kIOReturnSuccess, NULL, ref(ghost));
    assert(find(bt) && find(ghost) && bt.callback && ghost.callback);   // both listened to
    report(bt); report(bt);
    g_twins_due = 1; hidpad_models_changed(); g_twins_due = 0;           // past the twin wait
    assert(twins() == 0 && attached == 0 && !hidpad_gc_unread(gc));     // GameController keeps reading the one pad
    assert(find(ghost)->shown == 1);                                    // named once as not counted
    // a pad that stops streaming without being removed is not counted at the next change: the old entry of a reconnected pad
    TestDev *bt2 = pro(0x69aabbcc, 13, @"Bluetooth");
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(bt2));
    tick += PRO_SILENT_NS; report(bt2);
    g_twins_due = 1; hidpad_models_changed(); g_twins_due = 0;
    assert(twins() == 0 && !hidpad_gc_unread(gc));
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(bt)); hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(ghost)); hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(bt2));
    assert(!g_hidpads && !g_hidpads_gc);
    // issue #1218: two Pro Controllers over USB that GameController lists as one; both stream, so both are read here, and the second only once it sends
    TestDev *u1 = pro(0x01100000, 21, @"USB"), *u2 = pro(0x01200000, 22, @"USB");
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(u1)); hidpad_found(NULL, kIOReturnSuccess, NULL, ref(u2));
    report(u1);
    g_twins_due = 1; hidpad_models_changed(); g_twins_due = 0;
    assert(twins() == 0);                                               // u2 has sent nothing yet
    report(u2);
    g_twins_due = 1; hidpad_models_changed(); g_twins_due = 0;
    assert(twins() == 2 && attached == 2 && hidpad_gc_unread(gc) && g_hidpads->hid == ref(u2));   // by USB location: u1 taken first, so u2 is at the head
    report(u1); report(u2);
    // one falls silent (no removal): at the next change it is not counted, so both go back to GameController
    tick += PRO_SILENT_NS; report(u2);
    hidpad_models_changed();
    assert(twins() == 0 && attached == 0 && !hidpad_gc_unread(gc));
    report(u1); g_twins_due = 1; hidpad_models_changed(); g_twins_due = 0;   // it streams again: read here again
    assert(twins() == 2 && attached == 2);
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(u1));
    assert(twins() == 0 && attached == 0);                              // one left: back to GameController
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(u2));
    assert(!g_hidpads && !g_hidpads_gc);
    // PR #989: a Pro Controller clone of another vendor (a PowerA NANO: HID vendor and product 0), which GameController does not list
    g_supports = NO; drain(); nouts = 0;   // the twins' calibration reads above are not counted
    hid_pad twin = {.twin = 1, .nin = PAD_NIN_PROTOCOL, .lights = -1};
    hidpad_lights(&twin, 0); assert(nouts == 0);   // widening raw-pad LED support leaves the existing twin path alone
    NSArray *nin = @[elem(0, 0x3F, 9, 1), elem(0, 0x3F, 1, 0x30), elem(0, 0x21, 0xFF00, 1), elem(0, 0x30, 0xFF00, 1), elem(1, 0x01, 0xFF00, 1), elem(1, 0x10, 0xFF00, 1)];
    TestDev *nano = [TestDev new]; nano.name = @"Lic Pro Controller"; nano.loc = 0x31; nano.entry = 31; nano.transport = @"Bluetooth"; nano.elements = nin;
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(nano));
    hid_pad *n = find(nano);
    assert(n && attached == 1 && n->proto && (n->nin & PAD_NIN_RUMBLE) && n->st.layout == PAD_HID_NINTENDO && n->st.map[0] == 2 && n->st.map[2] == 4);   // report 0x3F's numbering until then
    assert(nouts == 1 && outs[0][0] == 0x01 && outs[0][1] == JC1_SUB_DEVICE_INFO && nano.callback);
    wait_ms(300); assert(nouts == 2 && outs[1][1] == JC1_SUB_DEVICE_INFO && n->tries == 2);   // no answer yet: asked again
    uint8_t r[64] = {0x21}; r[13] = 0x82; r[14] = JC1_SUB_DEVICE_INFO;
    push_report(nano, r, 49); assert(n->talks && hidpad_rumbles(n));
    wait_ms(100);
    static const uint8_t hs[8][2] = {{0x03, 0x30}, {0x40, 1}, {0x48, 1}, {0x10, 0x20}, {0x10, 0x3D}, {0x10, 0x10}, {0x30, 0xF0}};   // the handshake, then all four lights flashing
    assert(nouts == 2 + 7 && !n->steps);
    for (int i = 0; i < 7; i++) assert(outs[2 + i][0] == 0x01 && outs[2 + i][1] == hs[i][0] && outs[2 + i][2] == hs[i][1]);
    memset(r, 0, sizeof r); r[0] = 0x30; r[1] = 1; r[3] = 0x08; for (int k = 0; k < 2; k++) { r[6 + 3 * k] = 0x00; r[7 + 3 * k] = 0x08; r[8 + 3 * k] = 0x80; }   // A, both sticks at 2048
    push_report(nano, r, 49); assert(n->full && hidpad_full(n) && n->pro_m == DM_BTN_A && n->pro_s[0] == 0 && n->pro_s[1] == 0);
    // The requested IMU calibration reaches the decoder: factory rest is zero rotation, with each axis's own sensitivity.
    uint8_t cal[64] = {0x21}; cal[13] = 0x90; cal[14] = JC1_SUB_SPI_READ; cal[15] = 0x20; cal[16] = 0x60; cal[19] = JC1_IMU_CAL_LEN;
    const int origin[3] = {100, -50, 25};
    for (int a = 0; a < 3; a++) { put16(cal + 26 + 2 * a, a == 1 ? 8192 : 16384); put16(cal + 32 + 2 * a, origin[a]); put16(cal + 38 + 2 * a, origin[a] + 13371); }
    push_report(nano, cal, 43); assert(!n->unit.cal.have);   // a truncated calibration cannot replace the defaults
    push_report(nano, cal, 44); assert(n->unit.cal.have && n->unit.cal.gyro_origin[0] == 100);
    r[1] = 2;
    for (int k = 0; k < 3; k++) { put16(r + 17 + 12 * k, 4096); for (int a = 0; a < 3; a++) put16(r + 19 + 12 * k + 2 * a, origin[a]); }
    motion_samples = 0; motion_ns = 0;
    push_report(nano, r, 49);
    assert(motion_samples == 3 && motion_acc[0] == 0 && motion_acc[1] == 0 && motion_acc[2] == -1);
    for (int a = 0; a < 3; a++) assert(fabsf(motion_rot[a]) < 1e-6f);   // previously reported 7 deg/s for the first axis at factory rest
    r[1] = 3;
    for (int k = 0; k < 3; k++) { put16(r + 15 + 12 * k, 2048); put16(r + 19 + 12 * k, origin[0] + 100); }
    push_report(nano, r, 49);
    assert(motion_samples == 6 && fabsf(motion_acc[0] - 1) < 1e-6f);
    assert(fabsf(motion_rot[1] - 100 * n->unit.cal.gyro_scale[0] * (float)M_PI / 180) < 1e-6f);
    // A map survives the automatic switch to full mode; Home and Capture still address usages 13 and 14.
    pad_hid_init(&n->st, "A=1,B=2,X=13,Y=14", PAD_HID_NINTENDO); n->st.buttons = 1u << 1 | 1u << 12 | 1u << 13;
    uint64_t mapped = pad_hid_buttons(&n->st); assert(mapped == (DM_BTN_B | DM_BTN_X | DM_BTN_Y));
    r[4] = 0x30; push_report(nano, r, 49); assert(n->pro_m == mapped);
    pad_hid_init(&n->st, NULL, PAD_HID_NINTENDO);
    player = 0; hidpad_lights(n, 0); assert(nouts == 10 && outs[9][1] == JC1_SUB_LEDS && outs[9][2] == 0x01);   // player 1 once it joins
    hidpad_lights(n, 0); assert(nouts == 10);                                                                    // sent once
    player = -1;
    memset(r, 0, sizeof r); r[0] = PAD_HID_NIN_REPORT;
    push_report(nano, r, 12); assert(!n->full && nouts == 11 && outs[10][1] == JC1_SUB_DEVICE_INFO);                 // back in report 0x3F: read from it, asked again
    wait_ms(300); assert(nouts == 12 && outs[11][1] == JC1_SUB_DEVICE_INFO && n->tries == 2);                    // that ask unanswered: asked again
    memset(r, 0, sizeof r); r[0] = 0x21; r[13] = 0x82; r[14] = JC1_SUB_DEVICE_INFO;
    push_report(nano, r, 49); wait_ms(100); assert(nouts == 12 + 7 && !n->steps && n->answered == n->asks);          // answered: the handshake again, lights included
    n->lights = -1; push_report(nano, (uint8_t[12]){PAD_HID_NIN_REPORT}, 12); assert(nouts == 19);              // not in full mode: a 0x3F asks nothing more
    // its player's rumble (output report 0x10): a buzz goes out at once and then every third tick (45 ms) while it lasts, then three reports of silence, then nothing
    player = 0; dm_haptic_state hs0 = {0, 1, {{0.8f, 160, 0.5f, 320}, {0}}}; dm_hidpad_rumble(&hs0);
    int first = nouts; hidpad_rumble_tick(); assert(nouts == first + 1 && outs[first][0] == 0x10);
    for (int i = 0; i < 6; i++) { tick += HIDPAD_RUMBLE_TICK_NS; hidpad_rumble_tick(); } assert(nouts == first + 3);
    int before = nouts - 1;
    hs0.motor[0] = (dm_vibration){0, 160, 0, 320}; dm_hidpad_rumble(&hs0);
    for (int i = 0; i < 5; i++) hidpad_rumble_tick();
    assert(nouts == before + 4);   // (the first tick still has the buzz, already sent) three of silence, then none
    player = -1;
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(nano)); assert(attached == 0 && !g_hidpads);
    int base = nouts;
    wait_ms(300); assert(nouts == base);                                                                            // gone: nothing more asked
    // buttons in report 0x3F but no subcommand reports: that report's numbering, no output
    TestDev *simple = [TestDev new]; simple.name = @"Pad"; simple.entry = 32; simple.elements = @[elem(0, 0x3F, 9, 1)];
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(simple)); n = find(simple);
    assert(n && !n->proto && n->st.layout == PAD_HID_NINTENDO && n->st.map[2] == 4 && nouts == base);
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(simple));
    // an 8BitDo (buttons in report 1): its own numbering, untouched
    TestDev *ebd = [TestDev new]; ebd.vid = PAD_HID_DEFAULT_VENDOR; ebd.name = @"8BitDo"; ebd.entry = 33; ebd.elements = @[elem(0, 1, 9, 1), elem(1, 1, 0xFF00, 1)];
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(ebd)); n = find(ebd);
    assert(n && !(n->nin & PAD_NIN_SIMPLE) && !n->proto && n->st.layout == PAD_HID_DEFAULT && n->st.map[2] == 5 && nouts == base);
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(ebd));
    // Lights are independent of full input mode: the subcommand channel alone shows its player, with no device-info handshake.
    TestDev *led = [TestDev new]; led.name = @"LED pad"; led.entry = 35;
    led.elements = @[elem(0, 0x3F, 9, 1), elem(0, 0x21, 0xFF00, 1), elem(1, 0x01, 0xFF00, 1)];
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(led)); n = find(led);
    assert(n && !n->proto && nouts == base + 1 && outs[base][1] == JC1_SUB_LEDS && outs[base][2] == 0xF0);
    hidpad_lights(n, 0); hidpad_lights(n, 0);
    assert(nouts == base + 2 && outs[base + 1][1] == JC1_SUB_LEDS && outs[base + 1][2] == 1);
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(led)); base = nouts;
    // the descriptor, but no answer: asked HIDPAD_NIN_TRIES times, then read from report 0x3F
    TestDev *mute = [TestDev new]; mute.name = @"Mute"; mute.entry = 34; mute.elements = nin;
    hidpad_found(NULL, kIOReturnSuccess, NULL, ref(mute)); n = find(mute);
    wait_ms(700); assert(n->tries == HIDPAD_NIN_TRIES && !n->talks && nouts == base + HIDPAD_NIN_TRIES + 1 && !hidpad_rumbles(n));
    assert(outs[nouts - 1][1] == JC1_SUB_LEDS && outs[nouts - 1][2] == 0xF0);   // the unanswered device info does not suppress lights
    hidpad_lights(n, 0); hidpad_lights(n, 0);
    assert(nouts == base + HIDPAD_NIN_TRIES + 2 && outs[nouts - 1][1] == JC1_SUB_LEDS && outs[nouts - 1][2] == 1);
    hidpad_removed(NULL, kIOReturnSuccess, NULL, ref(mute));
    assert(!g_hidpads && !g_hidpads_gc);
    printf("t_pad_hid_mac: passed (%d recounts)\n", changes);
} }
