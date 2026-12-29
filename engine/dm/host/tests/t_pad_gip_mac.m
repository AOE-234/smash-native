// Synthetic IOUSBHost transport, detach-race, and slot-ownership tests for pad_gip_mac.h (GIP Xbox One + XUSB Xbox 360).
#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>
#import <IOUSBHost/IOUSBHost.h>
#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../dm_input.h"
#include "../pad_slots.h"

static int checks, fails;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)
uint64_t now_ns(void) { return 1000000000ull; }
static NSMutableArray<NSString *> *g_logs;
__attribute__((format(printf, 1, 2))) static void test_log(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    NSString *s = [[NSString alloc] initWithFormat:@(fmt) arguments:ap];
    va_end(ap);
    [g_logs addObject:s];
}
#define LOG(...) test_log(__VA_ARGS__)

static dispatch_time_t test_dispatch_time(dispatch_time_t when, int64_t delta);
static void test_dispatch_after(dispatch_time_t when, dispatch_queue_t q, dispatch_block_t b);
static void test_dispatch_async(dispatch_queue_t q, dispatch_block_t b);

// Fake USB registry nodes and IOUSBHost objects
@interface TestUSBNode : NSObject
@property uint64_t entry;
@property NSString *serviceClass;
@property NSMutableDictionary *props;
@property NSMutableArray<TestUSBNode *> *children;
@property NSData *configDesc;
@property (weak) id hostDevice;
@property int openCount;
@property int configureCount;
@property (nonatomic, copy) void (^onConfigure)(TestUSBNode *node);
@end
@implementation TestUSBNode
- (instancetype)init {
    if ((self = [super init])) { _props = [NSMutableDictionary new]; _children = [NSMutableArray new]; }
    return self;
}
@end

@interface TestUSBPipe : NSObject
@property uint8_t address;
@property BOOL isIn;
@property NSMutableArray *pendingBufs;
@property NSMutableArray *pendingHandlers;
@property BOOL failNext, gone;
@property int cleared;
@end
@implementation TestUSBPipe
- (instancetype)init {
    if ((self = [super init])) { _pendingBufs = [NSMutableArray new]; _pendingHandlers = [NSMutableArray new]; }
    return self;
}
- (BOOL)enqueueIORequestWithData:(NSMutableData *)data completionTimeout:(NSTimeInterval)t error:(NSError **)err
               completionHandler:(void (^)(IOReturn, NSUInteger))handler {
    (void)t;
    if (_failNext) {
        if (err) *err = [NSError errorWithDomain:@"TestUSB" code:1 userInfo:nil];
        return NO;
    }
    @synchronized (self) {   // an exit() on another thread sends too
        [_pendingBufs addObject:data];
        [_pendingHandlers addObject:[handler copy]];
    }
    return YES;
}
- (BOOL)clearStallWithError:(NSError **)err {   // "All pending IO on the endpoint will be aborted" (IOUSBHostPipe.h)
    (void)err; if (_gone) return NO;
    _cleared++; NSArray *back; @synchronized (self) { back = [_pendingHandlers copy]; [_pendingBufs removeAllObjects]; [_pendingHandlers removeAllObjects]; }
    for (void (^h)(IOReturn, NSUInteger) in back) test_dispatch_async(dispatch_get_main_queue(), ^{ h(kIOReturnAborted, 0); });
    return YES;
}
- (void)completeNext:(IOReturn)st bytes:(const void *)bytes length:(NSUInteger)len {
    NSMutableData *buf; void (^h)(IOReturn, NSUInteger);
    @synchronized (self) {
        assert(_pendingHandlers.count > 0);
        buf = _pendingBufs[0]; h = _pendingHandlers[0];
        [_pendingBufs removeObjectAtIndex:0];
        [_pendingHandlers removeObjectAtIndex:0];
    }
    if (bytes && len) memcpy(buf.mutableBytes, bytes, len);
    h(st, len);
}
@end

// Integer handle table for Mach/IOKit 32-bit io_object_t / io_iterator_t / io_service_t handles
@interface TestIOHandle : NSObject
@property id obj;
@property int refs;
@end
@implementation TestIOHandle
@end
static NSMutableDictionary<NSNumber *, TestIOHandle *> *g_handles;
static uint32_t g_next_handle = 1;
static io_object_t io_retain_obj(id obj) {
    if (!obj) return 0;
    if (!g_handles) g_handles = [NSMutableDictionary new];
    uint32_t h = g_next_handle++;
    TestIOHandle *entry = [TestIOHandle new];
    entry.obj = obj;
    entry.refs = 1;
    g_handles[@(h)] = entry;
    return (io_object_t)h;
}
static id io_lookup(io_object_t h) {
    TestIOHandle *entry = g_handles[@(h)];
    assert(entry && entry.refs > 0);
    return entry.obj;
}
static void io_release_handle(io_object_t h) {
    if (!h) return;
    TestIOHandle *entry = g_handles[@(h)];
    assert(entry && entry.refs > 0);
    if (--entry.refs == 0) [g_handles removeObjectForKey:@(h)];
}

@interface TestUSBInterface : NSObject
@property TestUSBNode *node;
@property NSData *configDesc;
@property NSUInteger ifaceOffset;
@property NSMutableArray<TestUSBPipe *> *pipes;
@property BOOL destroyed;
@end
@implementation TestUSBInterface
- (instancetype)initWithIOService:(io_service_t)svc options:(IOUSBHostObjectInitOptions)opt queue:(dispatch_queue_t)q
                            error:(NSError **)err interestHandler:(id)ih {
    (void)opt; (void)q; (void)err; (void)ih;
    if ((self = [super init])) {
        _node = io_lookup(svc);
        _pipes = [NSMutableArray new];
        // Locate this interface's config descriptor and descriptor offset from its parent or own property
        _configDesc = _node.configDesc;
        _ifaceOffset = [_node.props[@"_ifaceOffset"] unsignedIntegerValue];
    }
    return self;
}
- (const IOUSBConfigurationDescriptor *)configurationDescriptor { return _configDesc.bytes; }
- (const IOUSBInterfaceDescriptor *)interfaceDescriptor {
    if (!_configDesc || _ifaceOffset >= _configDesc.length) return NULL;
    return (const IOUSBInterfaceDescriptor *)((const uint8_t *)_configDesc.bytes + _ifaceOffset);
}
- (TestUSBPipe *)copyPipeWithAddress:(NSUInteger)addr error:(NSError **)err {
    (void)err;
    TestUSBPipe *p = [TestUSBPipe new];
    p.address = (uint8_t)addr;
    p.isIn = (addr & 0x80) != 0;
    [_pipes addObject:p];
    return p;
}
- (NSMutableData *)ioDataWithCapacity:(NSUInteger)cap error:(NSError **)err { (void)err; return [NSMutableData dataWithLength:cap]; }
- (void)destroy {
    _destroyed = YES;
    for (TestUSBPipe *p in _pipes) @synchronized (p) {
        while (p.pendingHandlers.count > 0) {
            NSMutableData *buf = p.pendingBufs[0];
            void (^h)(IOReturn, NSUInteger) = p.pendingHandlers[0];
            [p.pendingBufs removeObjectAtIndex:0];
            [p.pendingHandlers removeObjectAtIndex:0];
            test_dispatch_async(dispatch_get_main_queue(), ^{ (void)buf; h(kIOReturnAborted, 0); });
        }
    }
}
@end

@interface TestUSBDevice : NSObject
@property TestUSBNode *node;
@property (nonatomic, copy) void (^interestHandler)(id, uint32_t, void *);
@property BOOL configured;
@property BOOL destroyed;
@property NSUInteger configuredValue;
@property (nonatomic, copy) void (^onConfigure)(TestUSBDevice *dev);
@end
@implementation TestUSBDevice { io_service_t _service; }
- (instancetype)initWithIOService:(io_service_t)svc options:(IOUSBHostObjectInitOptions)opt queue:(dispatch_queue_t)q
                            error:(NSError **)err interestHandler:(void (^)(id, uint32_t, void *))ih {
    (void)opt; (void)q; (void)err;
    if ((self = [super init])) {
        _node = io_lookup(svc);
        _node.openCount++;
        _interestHandler = [ih copy];
        _node.hostDevice = self;
    }
    return self;
}
- (io_service_t)ioService { if (!_service) _service = io_retain_obj(_node); return _service; }   // the object's own reference, as IOUSBHostObject's: its caller releases nothing, destroy does
- (const IOUSBConfigurationDescriptor *)configurationDescriptorWithIndex:(NSUInteger)idx error:(NSError **)err {
    (void)idx; (void)err;
    return _node.configDesc.bytes;
}
- (BOOL)configureWithValue:(NSUInteger)val matchInterfaces:(BOOL)m error:(NSError **)err {
    (void)m; (void)err;
    _configured = YES;
    _configuredValue = val;
    _node.configureCount++;
    if (_node.onConfigure) _node.onConfigure(_node);
    if (_onConfigure) _onConfigure(self);
    return YES;
}
- (void)destroy { _destroyed = YES; io_release_handle(_service); _service = 0; }
@end

// Registry & iterator shims
static NSMutableArray<TestUSBNode *> *g_registry;
static uint64_t g_next_entry = 100;
@interface TestIOIter : NSObject
@property NSArray *items;
@property NSUInteger idx;
@end
@implementation TestIOIter
@end

static kern_return_t test_child_iter(io_registry_entry_t e, const io_name_t plane, io_iterator_t *it) {
    (void)plane;
    TestUSBNode *n = io_lookup(e);
    TestIOIter *iter = [TestIOIter new];
    iter.items = [n.children copy];
    *it = io_retain_obj(iter);
    return KERN_SUCCESS;
}
static boolean_t test_conforms(io_object_t o, const io_name_t cls) {
    TestUSBNode *n = io_lookup(o);
    return [n.serviceClass isEqualToString:@(cls)];
}
static io_object_t test_iter_next(io_iterator_t it) {
    TestIOIter *iter = io_lookup(it);
    if (iter.idx >= iter.items.count) return 0;
    return io_retain_obj(iter.items[iter.idx++]);
}
static kern_return_t test_obj_release(io_object_t o) { io_release_handle(o); return KERN_SUCCESS; }
static CFTypeRef test_create_prop(io_registry_entry_t e, CFStringRef key, CFAllocatorRef a, IOOptionBits o) {
    (void)a; (void)o;
    TestUSBNode *n = io_lookup(e);
    id v = n.props[(__bridge NSString *)key];
    return v ? CFBridgingRetain(v) : NULL;
}
static io_service_t test_get_matching_service(mach_port_t p, CFDictionaryRef match) {
    (void)p;
    NSDictionary *d = CFBridgingRelease(match);
    uint64_t entry = [d[@kIORegistryEntryIDKey] unsignedLongLongValue];
    for (TestUSBNode *n in g_registry) if (n.entry == entry) return io_retain_obj(n);
    return 0;
}
static kern_return_t test_entry_id(io_registry_entry_t e, uint64_t *id) {
    TestUSBNode *n = io_lookup(e);
    *id = n.entry;
    return KERN_SUCCESS;
}
static IONotificationPortRef test_port_create(mach_port_t p) { (void)p; return (IONotificationPortRef)(uintptr_t)0x1234; }
static void test_port_queue(IONotificationPortRef p, dispatch_queue_t q) { (void)p; (void)q; }
static void test_port_destroy(IONotificationPortRef p) { (void)p; }
static NSMutableArray *g_watches;
static kern_return_t test_add_match(IONotificationPortRef port, const io_name_t type, CFDictionaryRef match,
                                    IOServiceMatchingCallback cb, void *ref, io_iterator_t *it) {
    (void)port; (void)type;
    NSDictionary *d = CFBridgingRelease(match);
    NSDictionary *pm = d[@kIOPropertyMatchKey];
    [g_watches addObject:@{@"props": pm, @"cb": [NSValue valueWithPointer:(void *)cb], @"ref": [NSValue valueWithPointer:ref]}];
    TestIOIter *iter = [TestIOIter new];
    NSMutableArray *matched = [NSMutableArray new];
    for (TestUSBNode *n in g_registry) {
        if ([n.props[@"bDeviceClass"] isEqual:pm[@"bDeviceClass"]] &&
            [n.props[@"bDeviceSubClass"] isEqual:pm[@"bDeviceSubClass"]] &&
            [n.props[@"bDeviceProtocol"] isEqual:pm[@"bDeviceProtocol"]]) [matched addObject:n];
    }
    iter.items = matched;
    *it = io_retain_obj(iter);
    return KERN_SUCCESS;
}

// Deterministic timer & async queue
static dispatch_time_t timer_now = 1, timer_due[128];
static __strong dispatch_block_t timer_block[128];
static int ntimers;
static dispatch_time_t test_dispatch_time(dispatch_time_t when, int64_t delta) {
    assert(when == DISPATCH_TIME_NOW && delta >= 0);
    return timer_now + (uint64_t)delta;
}
static void test_dispatch_after(dispatch_time_t when, dispatch_queue_t q, dispatch_block_t b) {
    (void)q; assert(ntimers < 128);
    timer_due[ntimers] = when; timer_block[ntimers++] = [b copy];
}
static void test_dispatch_async(dispatch_queue_t q, dispatch_block_t b) {
    test_dispatch_after(timer_now, q, b);
}
static void advance_timers(uint64_t ns) {
    dispatch_time_t end = timer_now + ns;
    for (;;) {
        int first = -1;
        for (int i = 0; i < ntimers; i++) if (timer_due[i] <= end && (first < 0 || timer_due[i] < timer_due[first])) first = i;
        if (first < 0) break;
        timer_now = timer_due[first];
        dispatch_block_t b = timer_block[first];
        for (int i = first; i + 1 < ntimers; i++) { timer_due[i] = timer_due[i + 1]; timer_block[i] = timer_block[i + 1]; }
        timer_block[--ntimers] = nil;
        b();
    }
    timer_now = end;
}
static void flush_async(void) { advance_timers(0); }

#define IOUSBHostDevice TestUSBDevice
#define IOUSBHostInterface TestUSBInterface
#define IOUSBHostPipe TestUSBPipe
#define IOUSBHostObject TestUSBDevice
#define IORegistryEntryGetChildIterator test_child_iter
#define IOObjectConformsTo test_conforms
#define IOIteratorNext test_iter_next
#define IOObjectRelease test_obj_release
#define IORegistryEntryCreateCFProperty test_create_prop
#define IOServiceGetMatchingService test_get_matching_service
#define IORegistryEntryGetRegistryEntryID test_entry_id
#define IONotificationPortCreate test_port_create
#define IONotificationPortSetDispatchQueue test_port_queue
#define IONotificationPortDestroy test_port_destroy
#define IOServiceAddMatchingNotification test_add_match
#define dispatch_time test_dispatch_time
#define dispatch_after test_dispatch_after
#define dispatch_async test_dispatch_async
static _Atomic int g_exit_waits;   // how often an exit waited for its stop packets to leave (25 ms in the app)
#define GIP_EXIT_WAIT_US (atomic_fetch_add(&g_exit_waits, 1), 0)

#include "../pad_gip_mac.h"

#undef dispatch_async
#undef dispatch_after
#undef dispatch_time
#undef IOServiceAddMatchingNotification
#undef IONotificationPortDestroy
#undef IONotificationPortSetDispatchQueue
#undef IONotificationPortCreate
#undef IORegistryEntryGetRegistryEntryID
#undef IOServiceGetMatchingService
#undef IORegistryEntryCreateCFProperty
#undef IOObjectRelease
#undef IOIteratorNext
#undef IOObjectConformsTo
#undef IORegistryEntryGetChildIterator
#undef IOUSBHostObject
#undef IOUSBHostPipe
#undef IOUSBHostInterface
#undef IOUSBHostDevice

// Front-end slot/detach/prompt counters mimicking front_mac.m
static pad_slots g_slots;
static int g_press_to_join, g_merge;
static uint64_t g_player_btn[DM_PLAYERS];
static int32_t g_player_axes[DM_PLAYERS][4];
static uint32_t g_players_mask;
static int g_cp_polls, g_reads, g_attaches, g_detaches;

static void gippad_read(gip_pad *d) {
    g_reads++;
    int p = g_merge ? 0 : pad_slot_of(&g_slots, d);
    if (p < 0 && (!g_press_to_join || !d->st.buttons || (p = pad_slot_take_lowest(&g_slots, d, d->name)) < 0)) return;
    g_players_mask = pad_slot_mask(&g_slots);
    g_player_btn[p] = d->st.buttons;
    memcpy(g_player_axes[p], d->st.s, sizeof g_player_axes[p]);
}
static void gippad_attach(gip_pad *d) {
    g_attaches++;
    if (g_press_to_join && !g_merge) { g_cp_polls++; return; }
    int p = g_merge ? 0 : pad_slot_take(&g_slots, d, d->name);
    if (p >= 0 && !g_merge) g_players_mask = pad_slot_mask(&g_slots);
    g_cp_polls++;
}
static void gippad_detach(gip_pad *d) {
    g_detaches++;
    if (g_merge) return;
    int p = pad_slot_free(&g_slots, d);
    if (p < 0) { g_cp_polls++; return; }
    memset(g_player_axes[p], 0, sizeof g_player_axes[p]);
    g_player_btn[p] = 0;
    g_players_mask = pad_slot_mask(&g_slots);
    g_cp_polls++;
}

// Config descriptor builders
static NSData *make_config(uint8_t cfg_val, uint8_t cls, uint8_t sub, uint8_t pro, uint8_t ep_in, uint8_t ep_out, NSUInteger *iface_off) {
    uint8_t buf[64]; size_t pos = 0;
    // Configuration descriptor (9 bytes)
    buf[0] = 9; buf[1] = kIOUSBDescriptorTypeConfiguration; buf[4] = 1; buf[5] = cfg_val;
    pos = 9;
    if (iface_off) *iface_off = pos;
    // Interface descriptor (9 bytes)
    buf[pos + 0] = 9; buf[pos + 1] = kIOUSBDescriptorTypeInterface;
    buf[pos + 4] = (ep_in ? 1 : 0) + (ep_out ? 1 : 0);
    buf[pos + 5] = cls; buf[pos + 6] = sub; buf[pos + 7] = pro;
    pos += 9;
    if (ep_in) {
        buf[pos + 0] = 7; buf[pos + 1] = kIOUSBDescriptorTypeEndpoint; buf[pos + 2] = ep_in; buf[pos + 3] = kIOUSBEndpointTypeInterrupt;
        buf[pos + 4] = 64; buf[pos + 5] = 0; pos += 7;
    }
    if (ep_out) {
        buf[pos + 0] = 7; buf[pos + 1] = kIOUSBDescriptorTypeEndpoint; buf[pos + 2] = ep_out; buf[pos + 3] = kIOUSBEndpointTypeInterrupt;
        buf[pos + 4] = 64; buf[pos + 5] = 0; pos += 7;
    }
    buf[2] = (uint8_t)(pos & 0xff); buf[3] = (uint8_t)(pos >> 8);
    return [NSData dataWithBytes:buf length:pos];
}

static TestUSBNode *make_usb_node(const char *name, int vid, int pid, int dc, int ds, int dp, NSData *cfg, NSUInteger iface_off, int if_cls, int if_sub, int if_pro, BOOL add_if) {
    TestUSBNode *dev = [TestUSBNode new];
    dev.entry = g_next_entry++;
    dev.serviceClass = @"IOUSBHostDevice";
    dev.configDesc = cfg;
    dev.props[@"USB Product Name"] = @(name);
    dev.props[@"idVendor"] = @(vid);
    dev.props[@"idProduct"] = @(pid);
    dev.props[@"bDeviceClass"] = @(dc);
    dev.props[@"bDeviceSubClass"] = @(ds);
    dev.props[@"bDeviceProtocol"] = @(dp);
    if (add_if) {
        TestUSBNode *ifc = [TestUSBNode new];
        ifc.entry = g_next_entry++;
        ifc.serviceClass = @"IOUSBHostInterface";
        ifc.configDesc = cfg;
        ifc.props[@"_ifaceOffset"] = @(iface_off);
        ifc.props[@"bInterfaceClass"] = @(if_cls);
        ifc.props[@"bInterfaceSubClass"] = @(if_sub);
        ifc.props[@"bInterfaceProtocol"] = @(if_pro);
        [dev.children addObject:ifc];
    }
    return dev;
}

static void reset_env(void) {
    while (g_gippads) gip_remove(g_gippads);
    flush_async();
    [g_registry removeAllObjects];
    [g_watches removeAllObjects];
    [g_logs removeAllObjects];
    ntimers = 0;
    memset(&g_slots, 0, sizeof g_slots);
    memset(g_player_btn, 0, sizeof g_player_btn);
    memset(g_player_axes, 0, sizeof g_player_axes);
    g_players_mask = 0;
    g_press_to_join = g_merge = 0;
    g_cp_polls = g_reads = g_attaches = g_detaches = 0;
    io_release_handle(g_gip_iter); io_release_handle(g_ff_iter);   // the two watches last as long as the app does
    g_gip_port = NULL; g_gip_iter = 0; g_ff_iter = 0;
    unsetenv("DM_XUSB"); unsetenv("DM_GIP_PADS"); unsetenv("DM_XUSB_LOG"); unsetenv("DM_GIP_LOG");
}

static void fire_hotplug(TestUSBNode *node, int dc, int ds, int dp) {
    [g_registry addObject:node];
    for (NSDictionary *w in g_watches) {
        NSDictionary *pm = w[@"props"];
        if ([pm[@"bDeviceClass"] intValue] == dc && [pm[@"bDeviceSubClass"] intValue] == ds && [pm[@"bDeviceProtocol"] intValue] == dp) {
            IOServiceMatchingCallback cb = [w[@"cb"] pointerValue];
            void *ref = [w[@"ref"] pointerValue];
            TestIOIter *it = [TestIOIter new]; it.items = @[node];
            io_iterator_t handle = io_retain_obj(it);
            cb(ref, handle);
            io_release_handle(handle);
        }
    }
}

static TestUSBPipe *pad_in_pipe(gip_pad *d) { return (__bridge TestUSBPipe *)d->in; }
static TestUSBPipe *pad_out_pipe(gip_pad *d) { return (__bridge TestUSBPipe *)d->out; }
static TestUSBDevice *pad_dev(gip_pad *d) { return (__bridge TestUSBDevice *)d->dev; }

static _Atomic int g_leaving, g_exits, g_step;
// At most LEAVES exits per step of the main thread: while that is held up (a busy Mac), their packets would otherwise pile up on a pad without end, and the fake queue holds 128
enum { LEAVES = 12 };
static void *leave(void *u) {
    (void)u; int step = -1, left = 0;
    while (atomic_load(&g_leaving)) @autoreleasepool {
        const int now = atomic_load(&g_step); if (now != step) { step = now; left = LEAVES; }
        if (!left) { sched_yield(); continue; }
        left--; gip_rumble_exit(); atomic_fetch_add(&g_exits, 1);
    }
    return NULL;
}

// The main thread, its pads turning: goes on once the exits are n in all (a step allows LEAVES of them, so this one comes)
static void left_at_least(int n) { while (atomic_load(&g_exits) < n) sched_yield(); }

int main(void) {
    g_registry = [NSMutableArray new];
    g_watches = [NSMutableArray new];
    g_logs = [NSMutableArray new];

    // 1. XUSB + GIP attached together; claimed Microsoft pad & ff/5d/81 wireless receiver skipped
    reset_env();
    NSUInteger xoff = 0, goff = 0, roff = 0;
    NSData *xcfg = make_config(1, 0xff, 0x5d, 0x01, 0x81, 0, &xoff);
    NSData *gcfg = make_config(1, 0xff, 0x47, 0xd0, 0x81, 0x01, &goff);
    NSData *rcfg = make_config(1, 0xff, 0x5d, 0x81, 0x81, 0, &roff);

    TestUSBNode *xnode = make_usb_node("PDP Xbox 360", 0x0e6f, 0x0301, 0xff, 0xff, 0xff, xcfg, xoff, 0xff, 0x5d, 0x01, YES);
    TestUSBNode *gnode = make_usb_node("Turtle Beach REACT-R", 0x10f5, 0x7024, 0xff, 0x47, 0xd0, gcfg, goff, 0xff, 0x47, 0xd0, YES);
    TestUSBNode *ms360 = make_usb_node("Microsoft Xbox 360", 0x045e, 0x028e, 0xff, 0xff, 0xff, xcfg, xoff, 0xff, 0x5d, 0x01, YES);
    TestUSBNode *drv = [TestUSBNode new]; drv.serviceClass = @"XboxUSBDevice"; [ms360.children addObject:drv];
    TestUSBNode *wrecv = make_usb_node("Xbox 360 Wireless Receiver", 0x045e, 0x0719, 0xff, 0xff, 0xff, rcfg, roff, 0xff, 0x5d, 0x81, YES);
    // Unconfigured wireless receiver (no children yet): configuration descriptor check must reject before configuring
    TestUSBNode *wrecv_unconf = make_usb_node("Unconfigured Receiver", 0x045e, 0x0719, 0xff, 0xff, 0xff, rcfg, roff, 0xff, 0x5d, 0x81, NO);

    [g_registry addObjectsFromArray:@[xnode, gnode, ms360, wrecv, wrecv_unconf]];
    gippad_start();
    advance_timers((uint64_t)(GIPPAD_WAIT * NSEC_PER_SEC) + 100);

    CHECK(g_attaches == 2 && g_players_mask == 0x3);
    CHECK(g_watches.count == 2 && xnode.openCount == 1 && wrecv.openCount == 1 && wrecv_unconf.openCount == 1 && wrecv_unconf.configureCount == 0);
    CHECK(!ms360.hostDevice && !wrecv.hostDevice && !wrecv_unconf.hostDevice);   // claimed & non-pad receivers skipped
    // g_gippads is prepended: GIP watched first, then XUSB watched second, so XUSB is at head and GIP is next
    gip_pad *xpad = g_gippads, *gpad = g_gippads ? g_gippads->next : NULL;
    CHECK(gpad && xpad && gpad->xusb == 0 && xpad->xusb == 1);
    if (!gpad || !xpad) return 1;
    CHECK(pad_slot_of(&g_slots, gpad) == 0 && pad_slot_of(&g_slots, xpad) == 1);
    CHECK(pad_in_pipe(xpad) != nil && pad_out_pipe(xpad) == nil);
    CHECK(pad_in_pipe(gpad) != nil && pad_in_pipe(gpad).pendingHandlers.count == GIP_READS && pad_in_pipe(gpad).pendingBufs[0] != pad_in_pipe(gpad).pendingBufs[1] && pad_out_pipe(gpad).pendingHandlers.count == 3);   // GIP: power on, light on, authentication; XUSB sends none

    // XUSB input report + dead-zone jitter deduplication (XUSB is player 1 / slot 1)
    uint8_t xr[20] = {0, 20, 0, 0x20, 0, 0, 102, 0, -443 & 0xff, (-443 >> 8) & 0xff};   // Xbox B -> Switch A
    [pad_in_pipe(xpad) completeNext:kIOReturnSuccess bytes:xr length:sizeof xr];
    CHECK(g_reads == 1 && g_player_btn[1] == DM_BTN_A);
    xr[6] = 103;   // 1-LSB change inside dead zone, buttons unchanged
    [pad_in_pipe(xpad) completeNext:kIOReturnSuccess bytes:xr length:sizeof xr];
    CHECK(g_reads == 1);   // deduplicated

    // 2. Unplug race A: read completion error fires BEFORE queued kIOMessageServiceIsTerminated
    TestUSBDevice *xdev = pad_dev(xpad);
    TestUSBPipe *xin = pad_in_pipe(xpad);
    xdev.interestHandler(xdev, kIOMessageServiceIsTerminated, NULL);   // queues async termination block
    [xin completeNext:kIOReturnAborted bytes:NULL length:0];          // read error drops first
    flush_async();                                                    // queued termination block runs safely (no UAF/double detach)
    CHECK(g_detaches == 1 && g_players_mask == 0x1 && g_player_btn[1] == 0);

    // 3. Unplug race B: kIOMessageServiceIsTerminated fires FIRST while read + out write are still pending
    TestUSBDevice *gdev = pad_dev(gpad);
    TestUSBPipe *gin = pad_in_pipe(gpad), *gout = pad_out_pipe(gpad);
    while (gout.pendingHandlers.count) [gout completeNext:kIOReturnSuccess bytes:NULL length:0];
    // Queue another write so its reads and 1 write are pending when termination fires
    const uint8_t vkey[6] = {GIP_CMD_VIRTUAL_KEY, GIP_OPT_ACK | GIP_OPT_INTERNAL, 7, 2, 1, 0};
    [gin completeNext:kIOReturnSuccess bytes:vkey length:sizeof vkey];
    CHECK(g_player_btn[0] == 0 && gpad->st.guide == 1 && gpad->pending == GIP_READS + 1);
    gdev.interestHandler(gdev, kIOMessageServiceIsTerminated, NULL);
    flush_async();   // gip_remove detaches immediately and cancels pipes (draining pending to 0)
    CHECK(g_detaches == 2 && g_players_mask == 0 && g_cp_polls >= 4);

    // 4. Reconnect slot affinity + DM_PAD_PRESS_TO_JOIN=1 unjoined detach
    TestUSBNode *xnode2 = make_usb_node("PDP Xbox 360", 0x0e6f, 0x0301, 0xff, 0xff, 0xff, xcfg, xoff, 0xff, 0x5d, 0x01, YES);
    fire_hotplug(xnode2, 0xff, 0xff, 0xff);
    advance_timers((uint64_t)(GIPPAD_WAIT * NSEC_PER_SEC) + 100);
    CHECK(g_gippads && pad_slot_of(&g_slots, g_gippads) == 1);   // reconnected PDP gets slot 1 back

    // Unjoinable / DM_PAD_PRESS_TO_JOIN=1 test: pad connects unjoined, unplugs unjoined (cp_poll still called), reconnects and joins on first button
    g_press_to_join = 1;
    TestUSBNode *p3 = make_usb_node("Third Pad", 0x0e6f, 0x0302, 0xff, 0xff, 0xff, xcfg, xoff, 0xff, 0x5d, 0x01, YES);
    int polls_before = g_cp_polls;
    fire_hotplug(p3, 0xff, 0xff, 0xff);
    advance_timers((uint64_t)(GIPPAD_WAIT * NSEC_PER_SEC) + 100);
    gip_pad *pad3 = g_gippads;
    CHECK(pad3 && pad_slot_of(&g_slots, pad3) == -1 && g_cp_polls == polls_before + 1);
    pad_dev(pad3).interestHandler(pad_dev(pad3), kIOMessageServiceIsTerminated, NULL);
    flush_async();
    CHECK(g_cp_polls == polls_before + 2 && g_players_mask == 0x2);   // cp_poll notified on unjoined unplug

    TestUSBNode *p3b = make_usb_node("Third Pad", 0x0e6f, 0x0302, 0xff, 0xff, 0xff, xcfg, xoff, 0xff, 0x5d, 0x01, YES);
    fire_hotplug(p3b, 0xff, 0xff, 0xff);
    advance_timers((uint64_t)(GIPPAD_WAIT * NSEC_PER_SEC) + 100);
    pad3 = g_gippads;
    CHECK(pad_slot_of(&g_slots, pad3) == -1);
    uint8_t xr_press[20] = {0, 20, 0, 0x10};   // Xbox A -> Switch B
    [pad_in_pipe(pad3) completeNext:kIOReturnSuccess bytes:xr_press length:sizeof xr_press];
    CHECK(pad_slot_of(&g_slots, pad3) == 0 && g_player_btn[0] == DM_BTN_B);   // took lowest free slot 0 on first press

    // 5. DM_XUSB=0 disables XUSB watch while keeping GIP active
    reset_env();
    setenv("DM_XUSB", "0", 1);
    [g_registry addObjectsFromArray:@[xnode, gnode]];
    gippad_start();
    advance_timers((uint64_t)(GIPPAD_WAIT * NSEC_PER_SEC) + 100);
    CHECK(g_attaches == 1 && g_gippads && !g_gippads->xusb && !g_gippads->next);

    // 6. DM_GIP_PADS=0 disables GIP watch while keeping XUSB active
    reset_env();
    setenv("DM_GIP_PADS", "0", 1);
    [g_registry addObjectsFromArray:@[xnode, gnode]];
    gippad_start();
    advance_timers((uint64_t)(GIPPAD_WAIT * NSEC_PER_SEC) + 100);
    CHECK(g_attaches == 1 && g_gippads && g_gippads->xusb && !g_gippads->next);

    // 7. Vendor-specific (0xFF/0xFF/0xFF) Xbox One GIP pad (e.g. PowerA 24c6:541a) alongside an XUSB pad: single watcher, single open each
    reset_env();
    TestUSBNode *pa_node = make_usb_node("Xbox ONE Pro Ex mini", 0x24c6, 0x541a, 0xff, 0xff, 0xff, gcfg, goff, 0xff, 0x47, 0xd0, YES);
    TestUSBNode *xnode_co = make_usb_node("PDP Xbox 360", 0x0e6f, 0x0301, 0xff, 0xff, 0xff, xcfg, xoff, 0xff, 0x5d, 0x01, YES);
    [g_registry addObjectsFromArray:@[pa_node, xnode_co]];
    gippad_start();
    advance_timers((uint64_t)(GIPPAD_WAIT * NSEC_PER_SEC) + 100);
    CHECK(g_attaches == 2 && g_players_mask == 0x3 && g_watches.count == 2);
    CHECK(pa_node.openCount == 1 && xnode_co.openCount == 1);
    gip_pad *xpad_co = g_gippads, *pa_pad = g_gippads ? g_gippads->next : NULL;
    CHECK(pa_pad && xpad_co && pa_pad->xusb == 0 && xpad_co->xusb == 1);
    if (pa_pad) {
        CHECK(pa_pad->vid == 0x24c6 && pa_pad->pid == 0x541a);
        CHECK(pad_out_pipe(pa_pad) != nil && pad_out_pipe(pa_pad).pendingHandlers.count == 5);   // power on, light, authentication + PowerA's rumble start & stop
        uint8_t gr[18] = {GIP_CMD_INPUT, 0, 1, 14, 0x20};   // Xbox B -> Switch A
        [pad_in_pipe(pa_pad) completeNext:kIOReturnSuccess bytes:gr length:sizeof gr];
        CHECK(g_reads == 1 && g_player_btn[0] == DM_BTN_A);
    }

    // DM_XUSB=0 still matches ff/ff/ff GIP pad; DM_GIP_PADS=0 skips it while keeping XUSB active
    reset_env();
    setenv("DM_XUSB", "0", 1);
    pa_node.openCount = xnode_co.openCount = 0;
    [g_registry addObjectsFromArray:@[pa_node, xnode_co]];
    gippad_start();
    advance_timers((uint64_t)(GIPPAD_WAIT * NSEC_PER_SEC) + 100);
    CHECK(g_attaches == 1 && g_gippads && !g_gippads->xusb && g_gippads->vid == 0x24c6 && !g_gippads->next);
    CHECK(pa_node.openCount == 1 && xnode_co.openCount == 1);

    reset_env();
    setenv("DM_GIP_PADS", "0", 1);
    pa_node.openCount = xnode_co.openCount = 0;
    [g_registry addObjectsFromArray:@[pa_node, xnode_co]];
    gippad_start();
    advance_timers((uint64_t)(GIPPAD_WAIT * NSEC_PER_SEC) + 100);
    CHECK(g_attaches == 1 && g_gippads && g_gippads->xusb && !g_gippads->next);
    CHECK(g_watches.count == 1 && pa_node.openCount == 1 && xnode_co.openCount == 1);

    // 8. Unconfigured ff/ff/ff GIP pad (interface registers asynchronously after configureWithValue:), unreadable-config ff/ff/ff skip, and interface log gating
    reset_env();
    TestUSBNode *pa_unconf = make_usb_node("Xbox ONE Pro Ex mini", 0x24c6, 0x541a, 0xff, 0xff, 0xff, gcfg, goff, 0xff, 0x47, 0xd0, NO);
    pa_unconf.onConfigure = ^(TestUSBNode *n) {
        test_dispatch_after(test_dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 20), dispatch_get_main_queue(), ^{
            TestUSBNode *ifc = [TestUSBNode new];
            ifc.entry = g_next_entry++;
            ifc.serviceClass = @"IOUSBHostInterface";
            ifc.configDesc = gcfg;
            ifc.props[@"_ifaceOffset"] = @(goff);
            ifc.props[@"bInterfaceClass"] = @(0xff);
            ifc.props[@"bInterfaceSubClass"] = @(0x47);
            ifc.props[@"bInterfaceProtocol"] = @(0xd0);
            [n.children addObject:ifc];
        });
    };
    TestUSBNode *nil_cfg = make_usb_node("Mystery Vendor USB", 0x1234, 0x5678, 0xff, 0xff, 0xff, nil, 0, 0, 0, 0, NO);
    TestUSBNode *bad_gip = make_usb_node("Broken GIP", 0x1234, 0x5679, 0xff, 0x47, 0xd0, rcfg, roff, 0xff, 0x5d, 0x81, YES);
    TestUSBNode *quiet_ff = make_usb_node("Quiet Receiver", 0x045e, 0x0719, 0xff, 0xff, 0xff, rcfg, roff, 0xff, 0x5d, 0x81, YES);
    [g_registry addObjectsFromArray:@[pa_unconf, nil_cfg, bad_gip, quiet_ff]];
    gippad_start();
    advance_timers((uint64_t)(GIPPAD_WAIT * NSEC_PER_SEC) + NSEC_PER_SEC / 2);
    CHECK(g_attaches == 1 && g_gippads && !g_gippads->xusb && g_gippads->vid == 0x24c6);
    CHECK(pa_unconf.configureCount == 1 && pad_out_pipe(g_gippads).pendingHandlers.count == 5);
    CHECK(nil_cfg.openCount == 1 && nil_cfg.configureCount == 0);   // ff/ff/ff with no config descriptor is not blindly configured
    BOOL saw_bad_gip_log = NO, saw_quiet_ff_log = NO;
    for (NSString *line in g_logs) {
        if ([line containsString:@"Broken GIP"] && [line containsString:@"no usable Xbox One interface"]) saw_bad_gip_log = YES;
        if ([line containsString:@"Quiet Receiver"] && [line containsString:@"no usable"]) saw_quiet_ff_log = YES;
    }
    CHECK(saw_bad_gip_log && !saw_quiet_ff_log);   // ff/47/d0 keeps diagnostic; ff/ff/ff stays quiet unless DM_GIP_LOG / DM_XUSB_LOG is set

    // 9. A read that fails (a stall, static on the cable): the pipe is cleared and the pad goes on; not for ever, and not when it was pulled out
    for (int pulled = 0; pulled < 2; pulled++) {
        reset_env();
        [g_registry addObjectsFromArray:@[pa_node]];
        gippad_start(); advance_timers((uint64_t)(GIPPAD_WAIT * NSEC_PER_SEC) + 100);
        CHECK(g_attaches == 1 && g_gippads); if (!g_gippads) break;
        uint8_t in[18] = {GIP_CMD_INPUT, 0, 1, 14, 0x20}; TestUSBPipe *pipe = pad_in_pipe(g_gippads);
        for (int k = 0; k < 20; k++) {
            [pipe completeNext:(IOReturn)kUSBHostReturnPipeStalled bytes:NULL length:0]; CHECK(g_gippads && g_detaches == 0 && pipe.cleared == k + 1);
            in[2]++; [pipe completeNext:kIOReturnSuccess bytes:in length:sizeof in]; CHECK(g_gippads && g_player_btn[0] == DM_BTN_A);
            if (k & 1) { flush_async(); CHECK(g_gippads && pipe.pendingHandlers.count == GIP_READS && g_gippads->stalls == 0); }   // the reads the clearing sent back wait again, and are no failures
        }
        if (pulled) { pipe.gone = YES; [pipe completeNext:(IOReturn)kUSBHostReturnPipeStalled bytes:NULL length:0]; }
        else for (int k = 0; k <= GIP_STALLS; k++) { CHECK(g_gippads != NULL); [pipe completeNext:(IOReturn)kUSBHostReturnPipeStalled bytes:NULL length:0]; }
        flush_async(); CHECK(!g_gippads && g_detaches == 1);
    }

    // 10. Rumble and lights: the player's vibration to each kind of pad, one packet at a time, only when it changes; an Xbox 360 pad's ring of light and its Guide button
    reset_env();
    {
        NSUInteger off = 0; NSData *xout = make_config(1, 0xff, 0x5d, 0x01, 0x81, 0x01, &off);
        TestUSBNode *x360 = make_usb_node("PDP Xbox 360", 0x0e6f, 0x0301, 0xff, 0xff, 0xff, xout, off, 0xff, 0x5d, 0x01, YES);
        TestUSBNode *one = make_usb_node("Turtle Beach REACT-R", 0x10f5, 0x7024, 0xff, 0x47, 0xd0, gcfg, goff, 0xff, 0x47, 0xd0, YES);
        TestUSBNode *deaf = make_usb_node("No OUT pipe", 0x0e6f, 0x0302, 0xff, 0xff, 0xff, xcfg, xoff, 0xff, 0x5d, 0x01, YES);
        [g_registry addObjectsFromArray:@[one, x360, deaf]];
        gippad_start(); advance_timers((uint64_t)(GIPPAD_WAIT * NSEC_PER_SEC) + 100);
        gip_pad *o = NULL, *x = NULL, *n = NULL; for (gip_pad *d = g_gippads; d; d = d->next) *(d->vid == 0x10f5 ? &o : d->pid == 0x0301 ? &x : &n) = d;
        CHECK(o && x && n && o->player == -1 && x->player == -1); if (!o || !x || !n) return 1;
        CHECK(dm_gip_rumbles(o) && dm_gip_rumbles(x) && !dm_gip_rumbles(n));
        TestUSBPipe *po = pad_out_pipe(o), *px = pad_out_pipe(x);
        while (po.pendingHandlers.count) [po completeNext:kIOReturnSuccess bytes:NULL length:0];
        const uint8_t *(^sent)(TestUSBPipe *, NSUInteger) = ^(TestUSBPipe *p, NSUInteger len) { CHECK(p.pendingBufs.count == 1 && [p.pendingBufs[0] length] == len); return (const uint8_t *)[p.pendingBufs.lastObject bytes]; };
        // lights: sent once per player; an Xbox One pad has none to show it
        dm_gip_lights(n, 0); dm_gip_lights(x, -1); CHECK(!memcmp(sent(px, 3), (const uint8_t[3]){1, 3, 14}, 3)); [px completeNext:kIOReturnSuccess bytes:NULL length:0];
        dm_gip_lights(o, 0); dm_gip_lights(x, 5); dm_gip_lights(x, 5); CHECK(!po.pendingBufs.count && !memcmp(sent(px, 3), (const uint8_t[3]){1, 3, 7}, 3)); [px completeNext:kIOReturnSuccess bytes:NULL length:0];
        CHECK(g_gip_ticking);
        gip_rumble_tick(); CHECK(!po.pendingBufs.count && !px.pendingBufs.count);
        // each player's own, the stronger of the two motors in each band: 0..100 for the one, 0..255 for the other
        dm_haptic_state a = {0, 1, {{0.5f, 160, 0.1f, 320}, {0.2f, 160, 0.25f, 320}}}, b = {5, 1, {{2.f, 160, 0, 320}, {0}}};
        uint8_t seq = o->st.seq; dm_gip_rumble(&a); dm_gip_rumble(&b); CHECK(!po.pendingBufs.count); gip_rumble_tick();
        CHECK(!memcmp(sent(po, 13), (const uint8_t[13]){0x09, 0, seq, 9, 0, 0x0f, 0, 0, 50, 25, 0xff, 0, 0xeb}, 13) && !memcmp(sent(px, 8), (const uint8_t[8]){0, 8, 0, 255, 0, 0, 0, 0}, 8));
        a.motor[0].amplitude_low = 0.75f; dm_gip_rumble(&a); gip_rumble_tick(); CHECK(po.pendingBufs.count == 1);   // one is on its way: nothing is queued behind it
        [po completeNext:kIOReturnSuccess bytes:NULL length:0]; [px completeNext:kIOReturnSuccess bytes:NULL length:0];
        gip_rumble_tick(); CHECK(sent(po, 13)[8] == 75 && !px.pendingBufs.count); [po completeNext:kIOReturnSuccess bytes:NULL length:0];
        gip_rumble_tick(); CHECK(!po.pendingBufs.count);
        // a packet the pipe does not take is tried again; a pulse shorter than a tick plays, then stops
        a.motor[0].amplitude_low = a.motor[1].amplitude_low = a.motor[0].amplitude_high = a.motor[1].amplitude_high = 0; dm_gip_rumble(&a); gip_rumble_tick();
        gip_rumble_tick(); po.failNext = NO; CHECK(sent(po, 13)[8] == 0); [po completeNext:kIOReturnSuccess bytes:NULL length:0];
        a.motor[0].amplitude_low = 1; dm_gip_rumble(&a); a.motor[0].amplitude_low = 0; dm_gip_rumble(&a);
        po.failNext = YES; gip_rumble_tick(); CHECK(!po.pendingBufs.count && o->unsure && !o->buzzing); po.failNext = NO;
        a.motor[0].amplitude_low = 1; dm_gip_rumble(&a); a.motor[0].amplitude_low = 0; dm_gip_rumble(&a);
        gip_rumble_tick(); CHECK(sent(po, 13)[8] == 100); [po completeNext:kIOReturnSuccess bytes:NULL length:0];
        gip_rumble_tick(); CHECK(sent(po, 13)[8] == 0); [po completeNext:kIOReturnSuccess bytes:NULL length:0];
        // no player any more: its motors stop though the game goes on; at exit every pad still turning is told to stop
        dm_gip_rumble(&b); gip_rumble_tick(); CHECK(!px.pendingBufs.count);
        dm_gip_lights(x, -1); [px completeNext:kIOReturnSuccess bytes:NULL length:0]; gip_rumble_tick(); CHECK(sent(px, 8)[3] == 0); [px completeNext:kIOReturnSuccess bytes:NULL length:0];
        dm_gip_lights(x, 5); [px completeNext:kIOReturnSuccess bytes:NULL length:0]; dm_gip_rumble(&b); gip_rumble_tick(); CHECK(sent(px, 8)[3] == 255); [px completeNext:kIOReturnSuccess bytes:NULL length:0];
        int waits = atomic_load(&g_exit_waits); gip_rumble_exit(); CHECK(sent(px, 8)[3] == 0 && !po.pendingBufs.count && atomic_load(&g_exit_waits) == waits + 1);   // told to stop, and given the time to hear it
        [px completeNext:kIOReturnSuccess bytes:NULL length:0];
        dm_gip_rumble(&b); gip_rumble_tick(); CHECK(!px.pendingBufs.count); g_gip_exiting = 0;   // and nothing starts one again behind that; (the test goes on)
        // the pad started again (it announced itself): its motors are off, and are told again
        dm_gip_rumble_clear_all(); gip_rumble_tick(); gip_rumble_tick(); a.motor[0].amplitude_low = 0.3f; dm_gip_rumble(&a); gip_rumble_tick(); CHECK(o->motor[0] == 30); [po completeNext:kIOReturnSuccess bytes:NULL length:0];
        const uint8_t hello[4] = {GIP_CMD_ANNOUNCE, GIP_OPT_INTERNAL, 1, 0}; [pad_in_pipe(o) completeNext:kIOReturnSuccess bytes:hello length:4]; CHECK(!o->motor[0] && po.pendingBufs.count == 3);
        while (po.pendingHandlers.count) [po completeNext:kIOReturnSuccess bytes:NULL length:0];
        gip_rumble_tick(); CHECK(sent(po, 13)[8] == 30);
        // Guide is Home, as an Xbox One pad's Xbox button
        uint8_t g[20] = {0, 20, 0, 4}; int rd = g_reads; [pad_in_pipe(x) completeNext:kIOReturnSuccess bytes:g length:sizeof g]; CHECK(g_reads == rd + 1 && x->st.guide == 1 && !x->st.buttons);
        g[3] = 0; [pad_in_pipe(x) completeNext:kIOReturnSuccess bytes:g length:sizeof g]; CHECK(g_reads == rd + 2 && !x->st.guide);
        // unplugged with a rumble packet on its way: nothing is left behind, and the timer rests once nobody is there
        while (g_gippads) gip_remove(g_gippads);
        flush_async(); CHECK(!g_gip_ticking); dm_gip_rumble_clear_all();
    }

    // 11. A stop that the pipe took and that failed later: the pad may still turn, so it is told again, further and further apart, until one arrives; not for ever; and the exit knows
    reset_env();
    {
        TestUSBNode *one = make_usb_node("Turtle Beach REACT-R", 0x10f5, 0x7024, 0xff, 0x47, 0xd0, gcfg, goff, 0xff, 0x47, 0xd0, YES);
        [g_registry addObject:one]; gippad_start(); advance_timers((uint64_t)(GIPPAD_WAIT * NSEC_PER_SEC) + 100);
        gip_pad *o = g_gippads; CHECK(o != NULL); if (!o) return 1; TestUSBPipe *po = pad_out_pipe(o);
        while (po.pendingHandlers.count) [po completeNext:kIOReturnSuccess bytes:NULL length:0];
        dm_haptic_state on = {0, 1, {{0.5f, 160, 0, 320}, {0}}}, off = {0};
        int (^out)(void) = ^{ return (int)po.pendingBufs.count; }; int (^strong)(void) = ^{ return (int)((const uint8_t *)[po.pendingBufs.lastObject bytes])[8]; };
        int (^wait)(int) = ^(int most) { int n = 0; while (n < most && !po.pendingBufs.count) { gip_rumble_tick(); n++; } return n; };   // ticks until something is sent
        void (^buzz)(void) = ^{ dm_haptic_state s = on; dm_gip_rumble(&s); gip_rumble_tick(); CHECK(out() == 1 && strong() == 50 && o->unsure); [po completeNext:kIOReturnSuccess bytes:NULL length:0]; CHECK(!o->unsure); };
        void (^stop)(void) = ^{ dm_haptic_state s = off; dm_gip_rumble(&s); gip_rumble_tick(); CHECK(!out()); };   // (a value plays for a tick at least: the stop goes with the next one)
        dm_gip_lights(o, 0); buzz(); stop(); gip_rumble_tick();
        for (int k = 0; k < 5; k++) {
            CHECK(out() == 1 && strong() == 0); [po completeNext:kIOReturnError bytes:NULL length:0];
            CHECK(o->unsure && !o->buzzing && po.cleared == k + 1 && !out()); CHECK(wait(100) == 1 << k);   // (the game has said nothing since)
        }
        CHECK(out() == 1 && strong() == 0); [po completeNext:kIOReturnSuccess bytes:NULL length:0]; CHECK(!o->unsure && !o->tries); CHECK(wait(500) == 500);   // it arrived: silence
        g_gip_exiting = 0; int waits = atomic_load(&g_exit_waits); gip_rumble_exit(); CHECK(!out() && atomic_load(&g_exit_waits) == waits); g_gip_exiting = 0;   // and nothing to say at the exit
        // the pipe refuses it at once: the same
        buzz(); stop(); po.failNext = YES; gip_rumble_tick(); CHECK(!out() && o->unsure); po.failNext = NO; CHECK(wait(100) == 1 && strong() == 0); [po completeNext:kIOReturnSuccess bytes:NULL length:0]; CHECK(!o->unsure);
        // one that never takes it: a fixed number of times. A new value from the game starts over; the exit still tells it to stop
        buzz(); stop(); int sends = 0; for (int i = 0; i < 5000; i++) { gip_rumble_tick(); if (out()) { CHECK(strong() == 0); sends++; [po completeNext:kIOReturnError bytes:NULL length:0]; } }
        CHECK(sends == GIP_RUMBLE_TRIES && o->unsure); gip_rumble_exit(); CHECK(out() == 1 && strong() == 0); [po completeNext:kIOReturnSuccess bytes:NULL length:0]; g_gip_exiting = 0;
        buzz(); stop(); gip_rumble_tick(); [po completeNext:kIOReturnError bytes:NULL length:0]; CHECK(wait(100) == 1); [po completeNext:kIOReturnSuccess bytes:NULL length:0]; CHECK(!o->unsure);
        // its stop still on its way as the app ends: nobody knows whether it arrives, so another follows
        buzz(); stop(); gip_rumble_tick(); CHECK(out() == 1 && o->buzzing); gip_rumble_exit(); CHECK(out() == 2 && strong() == 0); while (out()) [po completeNext:kIOReturnSuccess bytes:NULL length:0]; g_gip_exiting = 0;
        // its player went while it turned, and that stop fails: the timer goes on until one arrives, then rests
        buzz(); dm_gip_lights(o, -1); CHECK(g_gip_ticking); gip_rumble_tick(); CHECK(out() == 1 && g_gip_ticking); [po completeNext:kIOReturnError bytes:NULL length:0]; CHECK(g_gip_ticking && wait(100) == 1 && strong() == 0);
        [po completeNext:kIOReturnSuccess bytes:NULL length:0]; gip_rumble_tick(); CHECK(!g_gip_ticking && !o->unsure); dm_gip_rumble_clear_all();
    }

    // 12. exit() on the game's thread, again and again, while the main thread plugs pads in, lets them rumble and pulls them out (run under the address and the thread sanitizer: make asan, make tsan-threads)
    {
        pthread_t th; atomic_store(&g_exits, 0); atomic_store(&g_leaving, 1); pthread_create(&th, NULL, leave, NULL); int turned = 0;
        dm_haptic_state on = {0, 1, {{1, 160, 1, 320}, {0}}}; NSUInteger off = 0; NSData *xout = make_config(1, 0xff, 0x5d, 0x01, 0x81, 0x01, &off);
        for (int i = 0; i < 400; i++) @autoreleasepool {
            reset_env();
            [g_registry addObjectsFromArray:@[make_usb_node("One", 0x10f5, 0x7024, 0xff, 0x47, 0xd0, gcfg, goff, 0xff, 0x47, 0xd0, YES), make_usb_node("360", 0x0e6f, 0x0301, 0xff, 0xff, 0xff, xout, off, 0xff, 0x5d, 0x01, YES)]];
            gippad_start(); advance_timers((uint64_t)(GIPPAD_WAIT * NSEC_PER_SEC) + 100); CHECK(g_gippads && g_gippads->next);
            for (gip_pad *d = g_gippads; d; d = d->next) dm_gip_lights(d, 0);
            for (int k = 0; k < 4; k++) {
                atomic_fetch_add(&g_step, 1); os_unfair_lock_lock(&g_gip_lock); g_gip_exiting = 0; os_unfair_lock_unlock(&g_gip_lock);
                on.motor[0].amplitude_low = (float)(k % 3) / 2; dm_gip_rumble(&on); gip_rumble_tick(); if (!k) left_at_least(i + 1);
                for (gip_pad *d = g_gippads; d; d = d->next) { TestUSBPipe *p = pad_out_pipe(d); turned += d->buzzing; for (;;) { @synchronized (p) { if (!p.pendingHandlers.count) break; } [p completeNext:k == 2 ? kIOReturnError : kIOReturnSuccess bytes:NULL length:0]; } }
            }
            while (g_gippads) gip_remove(g_gippads);
            flush_async();
        }
        atomic_store(&g_leaving, 0); pthread_join(th, NULL); CHECK(atomic_load(&g_exits) > 100 && turned > 100); g_gip_exiting = 0; dm_gip_rumble_clear_all();
    }

    // 13. exit() on the game's thread while the main thread gives turning pads to other players and takes them away: the timer's own look at the motors (gip_rumble_sync) runs beside the exit that stills them
    {
        pthread_t th; atomic_store(&g_exits, 0); atomic_store(&g_leaving, 1); pthread_create(&th, NULL, leave, NULL); int turned = 0, moved = 0;
        NSUInteger off = 0; NSData *xout = make_config(1, 0xff, 0x5d, 0x01, 0x81, 0x01, &off);
        void (^drain)(gip_pad *, IOReturn) = ^(gip_pad *d, IOReturn st) { TestUSBPipe *p = pad_out_pipe(d); for (;;) { @synchronized (p) { if (!p.pendingHandlers.count) return; } [p completeNext:st bytes:NULL length:0]; } };
        for (int i = 0; i < 100; i++) @autoreleasepool {
            reset_env();
            [g_registry addObjectsFromArray:@[make_usb_node("One", 0x10f5, 0x7024, 0xff, 0x47, 0xd0, gcfg, goff, 0xff, 0x47, 0xd0, YES), make_usb_node("360", 0x0e6f, 0x0301, 0xff, 0xff, 0xff, xout, off, 0xff, 0x5d, 0x01, YES)]];
            gippad_start(); advance_timers((uint64_t)(GIPPAD_WAIT * NSEC_PER_SEC) + 100); CHECK(g_gippads && g_gippads->next); if (!g_gippads) break;
            for (int k = 0; k < 24; k++) {
                static const int8_t to[6] = {0, -1, 3, 1, -1, 2};   // a player, nobody, another player ...
                int slot = 0; for (gip_pad *d = g_gippads; d; d = d->next, slot++) {
                    const int p = to[(k + slot) % 6]; if (p != d->player) moved++;
                    dm_gip_lights(d, p); CHECK(d->player == p);
                    if (p >= 0) { dm_haptic_state on = {p, 1, {{(float)(k % 2 + 1) / 2, 160, 1, 320}, {0}}}; dm_gip_rumble(&on); }
                }
                CHECK(g_gip_ticking || (g_gippads->player < 0 && g_gippads->next->player < 0));   // a player's pad keeps the timer going
                atomic_fetch_add(&g_step, 1); os_unfair_lock_lock(&g_gip_lock); g_gip_exiting = 0; os_unfair_lock_unlock(&g_gip_lock);
                gip_rumble_tick(); if (k < 2) left_at_least(2 * i + k + 1);
                for (gip_pad *d = g_gippads; d; d = d->next) { turned += d->buzzing; dm_gip_lights(d, -1); drain(d, k % 4 == 3 ? kIOReturnError : kIOReturnSuccess); }   // (taken away with its packet on the way)
                flush_async();   // what a cleared pipe sent back
            }
            // the exit is over: pads nobody has are told to stop, and the timer rests
            if (i % 10 == 9) {
                atomic_store(&g_leaving, 0); pthread_join(th, NULL); g_gip_exiting = 0; dm_gip_rumble_clear_all();
                for (int k = 0; k < 200 && g_gip_ticking; k++) { gip_rumble_tick(); for (gip_pad *d = g_gippads; d; d = d->next) drain(d, kIOReturnSuccess); }
                CHECK(!g_gip_ticking); for (gip_pad *d = g_gippads; d; d = d->next) CHECK(!gip_rumble_unsettled(d));
                atomic_store(&g_leaving, 1); pthread_create(&th, NULL, leave, NULL);
            }
            while (g_gippads) gip_remove(g_gippads);
            flush_async(); CHECK(!g_gip_ticking);
        }
        atomic_store(&g_leaving, 0); pthread_join(th, NULL); CHECK(atomic_load(&g_exits) > 100 && turned > 100 && moved > 100); g_gip_exiting = 0; dm_gip_rumble_clear_all();
    }

    reset_env();
    CHECK(!g_handles.count);   // every service and iterator that was looked at has been released
    printf("t_pad_gip_mac: %d checks, %d failures\n", checks, fails);
    return fails != 0;
}
