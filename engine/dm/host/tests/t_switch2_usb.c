// Switch 2 controllers on a USB cable. Built as C: the protocol of switch2_proto.h, "By cable" (commands, the start-up, report offsets, calibration, rumble). Built as Objective-C
// (-x objective-c -fobjc-arc, frameworks Foundation, IOKit, IOUSBHost, CoreBluetooth and IOBluetooth): also pad_switch2_usb_mac.h and pad_switch2_apple.m against a made-up controller, on real queues
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include "../switch2_proto.h"

static _Atomic int checks, fails;   // (the made-up controller checks what reaches it on the driver's queues)
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)
static size_t unhex(const char *h, uint8_t *out) { size_t n = 0; for (; h[0] && h[1]; h += 2) { unsigned v; sscanf(h, "%2x", &v); out[n++] = (uint8_t)v; } return n; }

// A controller's memory, as far as it is read: SERIAL, colours, factory calibrations and, where asked for, the user's
typedef struct { uint16_t pid; const char *serial; int user1, user2_nd, user2_sdl; } chip;
static void chip_read(const chip *c, uint32_t at, uint8_t out[0x40]) {
    memset(out, 0xFF, 0x40);
    static const char *factory[2] = {"01add99a555665a0000aa0000ae2200ee2200e9aadd99aadd90aa5500aa5502ff6622ff6620affff" "b36783" "2e665e" "3a065f",
                                     "01add99a555665a0000aa0000ae2200ee2200e9aadd99aadd90aa5500aa5502ff6622ff6620affff" "2c0884" "d16563" "2a2662"};   // (memory_layout.md)
    if (at == 0x13000) { out[0] = 1; out[1] = 0; memset(out + 2, 0, 16); memcpy(out + 2, c->serial, 14); out[18] = 0x7E; out[19] = 0x05; out[20] = (uint8_t)c->pid; out[21] = (uint8_t)(c->pid >> 8); unhex("323232aaaaaaff8c5f", out + 0x19); }
    if (at == 0x13040) unhex("8882d24154afec3a4d5abbbce3ccfcbb", out);
    if (at == 0x13080) unhex(factory[0], out);
    if (at == 0x130C0) unhex(factory[1], out);
    if (at == 0x1FC040 && c->user1) unhex("b2a12ff87c97944c9d9446", out);
    if (at == 0x1FC040 && c->user2_nd) unhex("b2a130f87c97944c9d9446", out + 0x20);
    if (at == 0x1FC080 && c->user2_sdl) unhex("b2a131f87c97944c9d9446", out);
}
// What it answers to a command, as over USB: 0x01 for done, transport 0, the command's own numbers
static size_t chip_answer(const chip *c, const uint8_t *f, size_t n, uint8_t out[80]) {
    if (n < 8 || f[1] != 0x91 || f[2] != 0 || n != 8u + f[5]) return 0;   // over USB the transport byte is 0
    const uint8_t head[8] = {f[0], 0x01, 0x00, f[3], 0x00, 0xF8, 0, 0}; memcpy(out, head, 8);
    if (f[0] != 2) return 8;
    if (f[3] != 1 || f[5] != 8) return 0;
    out[8] = 0x40; out[9] = out[10] = out[11] = 0; memcpy(out + 12, f + 12, 4); chip_read(c, s2_u32(f + 12), out + 16);
    return 80;
}

static void t_start(void) {
    // Every command, in order, byte for byte as SDL_hidapi_switch2.c sends it
    static const char *want[] = {
        "0291000100080000" "0000000000300100", "0291000100080000" "0000000040300100", "0291000100080000" "0000000080300100", "0291000100080000" "00000000c0300100", "0291000100080000" "0000000040c01f00", "0291000100080000" "0000000080c01f00",
        "0791000100000000", "0c91000200040000" "27000000", "1191000100000000", "0a91000800140000" "01ffffffffffffffff35004600000000" "00000000", "0c91000400040000" "27000000", "0191000c00000000", "0191000100000000", "0891000200040000" "01000000",
        "0391000a00040000" "05000000", "0391000d00080000" "0100ffffffffffff"};
    const chip c = {S2_PID_PRO, "HEJ00000000001", 0, 0, 0};
    s2_usb_start h; memset(&h, 0, sizeof h); uint8_t f[S2_USB_FRAME], w[S2_USB_FRAME], a[80]; size_t steps = 0;
    for (size_t n; (n = s2_usb_start_frame(&h, f, sizeof f)); steps++) {
        CHECK(steps < sizeof want / sizeof *want && unhex(want[steps], w) == n && !memcmp(f, w, n)); if (steps >= sizeof want / sizeof *want) return;
        size_t k = chip_answer(&c, f, n, a); CHECK(k);
        uint8_t other[80]; memcpy(other, a, 80); other[3] ^= 0x40; CHECK(!s2_usb_start_reply(&h, other, k));   // another command's
        if (k == 80) { memcpy(other, a, 80); other[13] ^= 1; CHECK(!s2_usb_start_reply(&h, other, k) && !s2_usb_start_reply(&h, a, 79)); }   // another block's; cut short
        CHECK(s2_usb_start_reply(&h, a, k));
    }
    CHECK(steps == S2_USB_STEPS && s2_usb_start_done(&h) && h.got == 0x3F && !s2_usb_start_reply(&h, a, 8));
    s2_wired_info i; s2_usb_info(&h, S2_PID_PRO, &i);
    CHECK(!strcmp(i.serial, "HEJ00000000001") && !strcmp(i.name, "Pro Controller 2") && i.colored && i.rgb[6] == 0xFF && !i.gyro_known);
    CHECK(i.cal[0].valid && i.cal[0].cx == 1971 && i.cal[0].dead == 160.f && i.cal[1].valid && i.cal[1].cx == 2092 && i.cal[1].cy == 2112 && i.cal[1].dead == 160.f);
    // Started again: the report's choice and the start only
    s2_usb_start_again(&h); CHECK(!s2_usb_start_done(&h) && s2_usb_start_frame(&h, f, sizeof f) == 12 && f[0] == 3 && f[3] == 0x0A);

    // Calibrations a player made: the first stick's, and the second's at either address. The two user blocks are the same for the start-up as over Bluetooth
    static const struct { int u1, nd, sdl; float x0, x1; } made[] = {{0, 0, 0, 1971, 2092}, {1, 0, 0, 2095, 2092}, {0, 1, 0, 1971, 2096}, {0, 0, 1, 1971, 2097}, {1, 1, 1, 2095, 2096}};
    for (int k = 0; k < 5; k++) {
        const chip u = {S2_PID_PRO, "HEJ00000000001", made[k].u1, made[k].nd, made[k].sdl}; memset(&h, 0, sizeof h);
        for (size_t n; (n = s2_usb_start_frame(&h, f, sizeof f));) if (!s2_usb_start_reply(&h, a, chip_answer(&u, f, n, a))) break;
        s2_usb_info(&h, S2_PID_PRO, &i); CHECK(s2_usb_start_done(&h) && i.cal[0].cx == made[k].x0 && i.cal[1].cx == made[k].x1);
    }
    // Commands that are not answered: sent three times each, then passed over; the sticks take the typical travel
    memset(&h, 0, sizeof h); unhex(want[0], w); size_t k = chip_answer(&c, w, 16, a); CHECK(s2_usb_start_reply(&h, a, k));
    int sent = 0; while (s2_usb_start_frame(&h, f, sizeof f)) { sent++; CHECK(s2_usb_start_timeout(&h)); }
    CHECK(sent == 3 * (S2_USB_STEPS - 1) && s2_usb_start_done(&h)); s2_usb_info(&h, S2_PID_JOYCON_R, &i);
    CHECK(i.serial[0] == 'H' && !i.cal[0].valid && !i.cal[1].valid && !i.gyro_known);
    // The identity is: three times, and the controller is given up
    memset(&h, 0, sizeof h); CHECK(s2_usb_start_timeout(&h) && s2_usb_start_timeout(&h) && !s2_usb_start_timeout(&h) && !s2_usb_start_done(&h) && !s2_usb_start_frame(&h, f, sizeof f));
    CHECK(s2_known_pid(0x057E, 0x2069) && s2_known_pid(0x057E, 0x2066) && s2_known_pid(0x057E, 0x2067) && s2_known_pid(0x057E, 0x2073) && !s2_known_pid(0x057E, 0x2009) && !s2_known_pid(0x045E, 0x2069));
}

static void t_reports(void) {
    uint8_t d[64], c[63], n9[64]; s2_report r; uint64_t m; int32_t st[4];
    // The common report recorded over Bluetooth (t_switch2.c), with its ID in front: the same buttons, sticks, sensor and battery
    d[0] = 0x05; CHECK(unhex("722e0000080000e0ff0ffff77ff2a77d000000000000000000a000160002ff880d002608000000000001af628a00fdff000000000000000000000000000000", d + 1) == 63);
    CHECK(s2_usb_common(S2_PID_JOYCON_R, d, 64, 7, S2_GYRO_RAD, NULL, c) && s2_report_parse(c, 63, &r) && r.buttons == (0xE0000000u | S2_A) && r.rx == 2034 && r.ry == 2010 && r.battery_mv == s2_u16(d + 0x20));
    CHECK(!s2_usb_common(S2_PID_JOYCON_R, d, 63, 7, S2_GYRO_RAD, NULL, c) && !s2_usb_common(S2_PID_JOYCON_R, NULL, 64, 7, S2_GYRO_RAD, NULL, c));
    d[0] = 0x3F; CHECK(!s2_usb_common(S2_PID_JOYCON_R, d, 64, 7, S2_GYRO_RAD, NULL, c));
    // SDL's offsets, counted from the ID: buttons 5..8, left stick 11..13, right 14..16, acceleration 0x31, rotation 0x37
    memset(d, 0, sizeof d); d[0] = 0x05; d[5] = 0x04; d[6] = 0x12; d[7] = 0x41; d[8] = 0x03; d[11] = 0x23; d[12] = 0x61; d[13] = 0x45; d[14] = 0x89; d[15] = 0xC7; d[16] = 0xAB; d[0x31] = 0x34; d[0x32] = 0x12; d[0x3B] = 0x78; d[0x3C] = 0x56;
    CHECK(s2_usb_common(S2_PID_PRO, d, 64, 0, S2_GYRO_RAD, NULL, c) && s2_report_parse(c, 63, &r));
    CHECK(r.buttons == (S2_B | S2_PLUS | S2_HOME | S2_DOWN | S2_L | S2_GR | S2_GL) && r.lx == 0x123 && r.ly == 0x456 && r.rx == 0x789 && r.ry == 0xABC && r.raw[0] == 0x1234 && r.raw[5] == 0x5678);
    // The Pro Controller 2's own report (0x09), if the choice did not take: each button and both sticks
    static const uint32_t bit[21] = {S2_B, S2_A, S2_Y, S2_X, S2_R, S2_ZR, S2_PLUS, S2_RSTICK, S2_DOWN, S2_RIGHT, S2_LEFT, S2_UP, S2_L, S2_ZL, S2_MINUS, S2_LSTICK, S2_HOME, S2_CAPTURE, S2_GR, S2_GL, S2_C};
    for (int i = 0; i < 21; i++) {
        memset(n9, 0, sizeof n9); n9[0] = 0x09; n9[3 + i / 8] = (uint8_t)(1u << i % 8); memcpy(n9 + 6, d + 11, 6);
        CHECK(s2_usb_common(S2_PID_PRO, n9, 64, 0x01020304, S2_GYRO_RAD, NULL, c) && s2_report_parse(c, 63, &r) && r.buttons == (0xE0000000u | bit[i]) && r.lx == 0x123 && r.ly == 0x456 && r.rx == 0x789 && r.ry == 0xABC && r.clock_ms == 0x01020304);
    }
    CHECK(!s2_usb_common(S2_PID_JOYCON_L, n9, 64, 0, S2_GYRO_RAD, NULL, c));   // not another controller's
    // A right Joy-Con 2's own report (0x08), and its motion in the Pro Controller 2's place (a byte earlier): the same acceleration and rates
    static const char *turn[2] = {"a81c00000700f87f000000000000001ec688010c01cc10e401a7ca9c808fb3ac0000b5f9000055010000d9f100000000000000000000000000000000000000", "ad1c00000700f87f000000000000001e3e89010c016c23a001259e5380f134fe0000c5fb0000800d00000d0000000000000000000000000000000000000000"};
    s2_side_motion sj = {0}, sp = {0}; s2_report rj = {0}, rp = {0}; uint8_t j[64];
    for (int i = 0; i < 2; i++) {
        j[0] = 0x08; unhex(turn[i], j + 1); CHECK(s2_usb_common(S2_PID_JOYCON_R, j, 64, 0, S2_GYRO_RAD, &sj, c) && s2_report_parse(c, 63, &rj));
        memset(n9, 0, sizeof n9); n9[0] = 0x09; memcpy(n9 + 1 + 0x0E, j + 1 + 0x0F, 31); CHECK(s2_usb_common(S2_PID_PRO, n9, 64, 0, S2_GYRO_RAD, &sp, c) && s2_report_parse(c, 63, &rp));
    }
    CHECK(abs(rj.raw[3] + 6309) <= 3 && rj.raw[1] == 3456 && !memcmp(rj.raw, rp.raw, sizeof rj.raw));
    // The GameCube controller, as the pad reads it: the triggers' click shields (ZL / ZR), Z and ZL grab (R / L)
    static const struct { uint32_t raw; uint64_t is; } gc[] = {{S2_L, DM_BTN_ZL}, {S2_R, DM_BTN_ZR}, {S2_ZL, DM_BTN_L}, {S2_ZR, DM_BTN_R}, {S2_A | S2_UP, DM_BTN_A | DM_BTN_UP}, {S2_PLUS, DM_BTN_PLUS}};
    for (size_t i = 0; i < sizeof gc / sizeof *gc; i++) {
        memset(d, 0, sizeof d); d[0] = 0x05; for (int k = 0; k < 4; k++) d[5 + k] = (uint8_t)(gc[i].raw >> 8 * k);
        s2_pad_state p; memset(&p, 0, sizeof p); p.pro.have = 1; CHECK(s2_usb_common(S2_PID_GAMECUBE, d, 64, 0, S2_GYRO_RAD, NULL, c) && s2_report_parse(c, 63, &p.pro.r) && s2_pad_input(&p, &m, st) && m == gc[i].is);
    }
}

static void t_rumble(void) {
    s2_haptic q = s2_haptic_from(0, 160, 0, 320), l = s2_haptic_from(1, 160, 0.5f, 320), h = s2_haptic_from(0.25f, 100, 1, 400); uint8_t p[S2_USB_REPORT], one[5], z[S2_USB_REPORT] = {0}; int owed = 0;
    s2_haptic a[3] = {l, q, l}, b[3] = {h, h, q}, quiet[3] = {q, q, q};
    CHECK(s2_usb_rumble(S2_PID_PRO, p, a, b, 0x1B, &owed) == 64 && p[0] == 0x02 && p[1] == 0x7B && p[0x11] == 0x7B && !memcmp(p + 0x21, z, 31));   // ID, the left grip's block, the right's, zeros
    s2_haptic_pack(&l, one); CHECK(!memcmp(p + 2, one, 5) && !memcmp(p + 12, one, 5)); s2_haptic_pack(&h, one); CHECK(!memcmp(p + 0x12, one, 5));
    CHECK(s2_usb_rumble(S2_PID_JOYCON_L, p, a, b, 2, &owed) == 64 && p[0] == 0x01 && p[1] == 0x72 && !memcmp(p + 0x11, z, 47));   // one block only
    // The GameCube controller's motor: on for a share of the packets that is its strength, stopped at once when all is quiet
    s2_haptic half[3] = {{385, 512, 481, 0}, q, q}, full[3] = {{385, 1023, 481, 0}, q, q}; int on = 0;
    for (int i = 0; i < 100; i++) { s2_usb_rumble(S2_PID_GAMECUBE, p, half, quiet, (uint8_t)i, &owed); on += p[2] == 1; CHECK(p[0] == 0x03 && p[1] == (0x50 | (i & 15)) && p[2] <= 1); }
    CHECK(on >= 49 && on <= 51); s2_usb_rumble(S2_PID_GAMECUBE, p, quiet, quiet, 0, &owed); CHECK(p[2] == 2 && !owed);
    for (int i = 0; i < 5; i++) { s2_usb_rumble(S2_PID_GAMECUBE, p, full, quiet, 0, &owed); CHECK(p[2] == 1); }
    // The same motor over Bluetooth: the same bytes after another report ID
    int cable = 0, air = 0; uint8_t k[33]; for (int i = 0; i < 50; i++) { const s2_haptic *v = i < 40 ? half : quiet; s2_usb_rumble(S2_PID_GAMECUBE, p, v, quiet, (uint8_t)i, &cable); s2_cube_packet(k, v, quiet, (uint8_t)i, &air); CHECK(!k[0] && !memcmp(k + 1, p + 1, 32) && cable == air); }
}

#ifndef __OBJC__
int main(void) {
    t_start(); t_reports(); t_rumble();
    printf("t_switch2_usb: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
#else
#import <Foundation/Foundation.h>
#import <CoreBluetooth/CoreBluetooth.h>
#import <IOKit/hid/IOHIDManager.h>
#import <IOUSBHost/IOUSBHost.h>
#include <mach/mach_time.h>
#include <pthread.h>

// ---- The made-up controller: a HID side and a command interface ----
@interface FakePad : NSObject {
@public
    chip c; uint32_t location; void (^hears)(IOReturn, NSUInteger); NSMutableData *into; dispatch_queue_t q;   // hears: the read that waits
    _Atomic int commands, mute, started, common, asleep; NSMutableArray<NSData *> *leds, *buzz; _Atomic int destroyed, opened, closed, hid_main_writes, main_io;   // mute: how many commands go unanswered; asleep: how many starts bring no reports
    IOHIDReportWithTimeStampCallback report; uint8_t *buf; void *ctx; _Atomic double slow;   // slow: how long a rumble write takes
}
@end
@implementation FakePad
@end
static NSMutableArray<FakePad *> *g_bus;
static int g_interface_late;   // how many times the command interface is not there yet

@interface FakePipe : NSObject { @public FakePad *pad; int in; }
@end
@implementation FakePipe
- (BOOL)enqueueIORequestWithData:(NSMutableData *)data completionTimeout:(NSTimeInterval)t error:(NSError **)err completionHandler:(void (^)(IOReturn, NSUInteger))h {
    (void)t; (void)err; FakePad *p = pad; if (pthread_main_np()) p->main_io++;
    if (in) { p->hears = [h copy]; p->into = data; return YES; }
    dispatch_async(p->q, ^{ h(kIOReturnSuccess, data.length); });
    const uint8_t *f = data.bytes; uint8_t a[80]; size_t n = chip_answer(&p->c, f, data.length, a);
    p->commands++; if (!n) return YES;
    if (p->mute > 0) { p->mute--; return YES; }
    if (f[0] == 9) @synchronized (p) { [p->leds addObject:[data copy]]; }
    if (f[0] == 3 && f[3] == 0x0A) p->common = f[8] == 5;
    if (f[0] == 3 && f[3] == 0x0D) { if (p->asleep > 0) p->asleep--; else p->started = 1; }
    NSData *ans = [NSData dataWithBytes:a length:n];
    dispatch_async(p->q, ^{ void (^w)(IOReturn, NSUInteger) = p->hears; if (!w) return; p->hears = nil; memcpy(p->into.mutableBytes, ans.bytes, ans.length); w(kIOReturnSuccess, ans.length); });
    return YES;
}
- (BOOL)clearStallWithError:(NSError **)e { (void)e; return YES; }
@end
// The configuration of descriptors.md, as far as the command interface goes: bulk OUT 0x02 and IN 0x82, after an interrupt pipe that must not be taken for one
static const uint8_t g_config[] = {9, 2, 39, 0, 2, 1, 0, 0xC0, 0xFA, 9, 4, 1, 0, 3, 0xFF, 0, 0, 0, 7, 5, 0x81, 3, 64, 0, 4, 7, 5, 0x02, 2, 64, 0, 0, 7, 5, 0x82, 2, 64, 0, 0};
@interface FakeInterface : NSObject { @public FakePad *pad; }
@end
@implementation FakeInterface
- (instancetype)initWithIOService:(io_service_t)s options:(IOUSBHostObjectInitOptions)o queue:(dispatch_queue_t)q error:(NSError **)e interestHandler:(id)i {
    (void)o; (void)e; (void)i; if ((self = [super init])) { pad = g_bus[s - 1]; pad->q = q; pad->opened++; if (pthread_main_np()) pad->main_io++; } return self;
}
- (const IOUSBConfigurationDescriptor *)configurationDescriptor { return (const IOUSBConfigurationDescriptor *)g_config; }
- (const IOUSBInterfaceDescriptor *)interfaceDescriptor { return (const IOUSBInterfaceDescriptor *)(g_config + 9); }
- (FakePipe *)copyPipeWithAddress:(NSUInteger)a error:(NSError **)e { (void)e; CHECK(a == 0x02 || a == 0x82); FakePipe *p = [FakePipe new]; p->pad = pad; p->in = a >> 7 & 1; return p; }
- (NSMutableData *)ioDataWithCapacity:(NSUInteger)n error:(NSError **)e { (void)e; return [NSMutableData dataWithLength:n]; }
- (void)destroy { pad->destroyed++; void (^w)(IOReturn, NSUInteger) = pad->hears; pad->hears = nil; if (w) dispatch_async(pad->q, ^{ w(kIOReturnAborted, 0); }); }
@end
static io_service_t fake_service(mach_port_t p, CFDictionaryRef match) {
    (void)p; NSDictionary *m = CFBridgingRelease(match), *want = m[@kIOPropertyMatchKey];
    CHECK([want[@"bInterfaceNumber"] intValue] == 1 && [want[@"idVendor"] intValue] == 0x057E);
    @synchronized (g_bus) {
        if (g_interface_late > 0) { g_interface_late--; return 0; }
        for (NSUInteger i = 0; i < g_bus.count; i++) if (g_bus[i]->location == [want[@"locationID"] unsignedIntValue] && g_bus[i]->c.pid == [want[@"idProduct"] intValue]) return (io_service_t)(i + 1);
    }
    return 0;
}
static CFTypeRef fake_hid_property(IOHIDDeviceRef d, CFStringRef k) {
    FakePad *p = (__bridge FakePad *)(void *)d; NSString *key = (__bridge NSString *)k; id v = nil;
    if ([key isEqual:@kIOHIDVendorIDKey]) v = @0x057E; if ([key isEqual:@kIOHIDProductIDKey]) v = @(p->c.pid); if ([key isEqual:@kIOHIDTransportKey]) v = @"USB"; if ([key isEqual:@kIOHIDLocationIDKey]) v = @(p->location);
    return v ? CFAutorelease(CFBridgingRetain(v)) : NULL;
}
static IOReturn fake_hid_open(IOHIDDeviceRef d, IOOptionBits o) { (void)d; (void)o; return kIOReturnSuccess; }
static IOReturn fake_hid_close(IOHIDDeviceRef d, IOOptionBits o) { (void)o; ((__bridge FakePad *)(void *)d)->closed++; return kIOReturnSuccess; }
static void fake_hid_register(IOHIDDeviceRef d, uint8_t *b, CFIndex n, IOHIDReportWithTimeStampCallback cb, void *ctx) { (void)n; FakePad *p = (__bridge FakePad *)(void *)d; if (cb || p->ctx == ctx) { p->report = cb; p->buf = b; p->ctx = ctx; } }
static void fake_hid_loop(IOHIDDeviceRef d, CFRunLoopRef l, CFStringRef m) { (void)d; (void)l; (void)m; }
static _Atomic int g_each;
#define EACH(c) do { g_each++; if (!(c)) CHECK(c); } while (0)   // run as often as the timing has it: every one has to hold, and together they count as one check, at the end
static IOReturn fake_hid_set(IOHIDDeviceRef d, IOHIDReportType t, CFIndex id, const uint8_t *b, CFIndex n) {
    FakePad *p = (__bridge FakePad *)(void *)d; (void)t; if (pthread_main_np()) p->hid_main_writes++;
    EACH(id == b[0] && n == 64); if (p->slow > 0) [NSThread sleepForTimeInterval:p->slow];
    @synchronized (p) { [p->buzz addObject:[NSData dataWithBytes:b length:(NSUInteger)n]]; }
    return kIOReturnSuccess;
}
static int g_manager; static IOHIDManagerRef fake_manager(CFAllocatorRef a, IOOptionBits o) { (void)a; (void)o; g_manager++; return (IOHIDManagerRef)(void *)CFRetain(CFSTR("manager")); }
static NSArray *g_match; static void fake_manager_match(IOHIDManagerRef m, CFArrayRef a) { (void)m; g_match = [(__bridge NSArray *)a copy]; }
static void fake_manager_cb(IOHIDManagerRef m, IOHIDDeviceCallback cb, void *ctx) { (void)m; (void)cb; (void)ctx; }
static void fake_manager_loop(IOHIDManagerRef m, CFRunLoopRef l, CFStringRef s) { (void)m; (void)l; (void)s; }

// Preferences of its own, in memory: a run leaves nothing behind, and starts without what the last one learned
@interface FakeDefaults : NSObject @end
@implementation FakeDefaults
+ (NSUserDefaults *)standardUserDefaults { static FakeDefaults *d; if (!d) d = [FakeDefaults new]; return (NSUserDefaults *)(id)d; }
static NSMutableDictionary *g_defaults;
- (void)setObject:(id)o forKey:(NSString *)k { if (!g_defaults) g_defaults = [NSMutableDictionary new]; g_defaults[k] = [o copy]; }
- (NSArray *)arrayForKey:(NSString *)k { return g_defaults[k]; }
- (NSDictionary *)dictionaryForKey:(NSString *)k { return g_defaults[k]; }
@end
#define NSUserDefaults FakeDefaults
#include "../pad_switch2_apple.m"
#undef NSUserDefaults
#define IOUSBHostInterface FakeInterface
#define IOUSBHostPipe FakePipe
#define IOServiceGetMatchingService fake_service
#undef IOObjectRelease
#define IOObjectRelease(x) ((void)(x))
#define IOHIDDeviceGetProperty fake_hid_property
#define IOHIDDeviceOpen fake_hid_open
#define IOHIDDeviceClose fake_hid_close
#define IOHIDDeviceRegisterInputReportWithTimeStampCallback fake_hid_register
#define IOHIDDeviceScheduleWithRunLoop fake_hid_loop
#define IOHIDDeviceUnscheduleFromRunLoop fake_hid_loop
#define IOHIDDeviceSetReport fake_hid_set
#define IOHIDManagerCreate fake_manager
#define IOHIDManagerSetDeviceMatchingMultiple fake_manager_match
#define IOHIDManagerRegisterDeviceMatchingCallback fake_manager_cb
#define IOHIDManagerRegisterDeviceRemovalCallback fake_manager_cb
#define IOHIDManagerScheduleWithRunLoop fake_manager_loop
#define S2USB_WATCH_NS (300 * (int64_t)NSEC_PER_MSEC)
#include "../pad_switch2_usb_mac.h"

// ---- The host's side ----
uint64_t now_ns(void) { return lat_ticks_ns(mach_absolute_time()); }
uint32_t dm_player_npad(int p) { return (uint32_t)p; }
uint32_t dm_joy_npad(int p, int right) { (void)right; return (uint32_t)p; }
static uint32_t g_sides[DM_PLAYERS]; void dm_joy_attach(int p, uint32_t s) { g_sides[p] = s; }
static uint64_t g_joyb[DM_PLAYERS][2]; void dm_joy_set(int p, int s, uint64_t b, int32_t x, int32_t y) { (void)x; (void)y; g_joyb[p][s] = b; }
void dm_joy_colors(int p, int s, const uint8_t *c) { (void)p; (void)s; (void)c; }
void dm_joy_mouse(int p, int s, int32_t x, int32_t y, uint32_t f) { (void)p; (void)s; (void)x; (void)y; (void)f; }
int dm_joy_mouse_wanted(void) { return 0; }
static uint64_t g_motion_last, g_motion_n, g_motion_back; void dm_motion_set_hid(int p, const float a[3], const float r[3], uint64_t t) { (void)p; (void)a; (void)r; g_motion_n++; if (t <= g_motion_last) g_motion_back++; g_motion_last = t; }
void dm_motion_set_joy(int p, int s, const float a[3], const float r[3], uint64_t t) { (void)p; (void)s; (void)a; (void)r; (void)t; }
void dm_motion_clear_hid(int p) { (void)p; }
void dm_motion_clear_joy(int p, int s) { (void)p; (void)s; }
static s2_pad *g_slot[DM_PLAYERS]; static int g_seats = DM_PLAYERS, g_asked;
static int f_attach(s2_pad *p) { g_asked++; for (int i = 0; i < g_seats; i++) if (!g_slot[i]) { g_slot[i] = p; return 1; } return 0; }
static int f_player(s2_pad *p) { for (int i = 0; i < DM_PLAYERS; i++) if (g_slot[i] == p) return i; return -1; }
static void f_detach(s2_pad *p) { int i = f_player(p); if (i >= 0) g_slot[i] = NULL; }

static void run(double s) { NSDate *end = [NSDate dateWithTimeIntervalSinceNow:s]; while (end.timeIntervalSinceNow > 0) @autoreleasepool { [NSRunLoop.mainRunLoop runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.005]]; } }
#define UNTIL(c, secs) do { for (int k_ = 0; k_ < (int)((secs) * 100) && !(c); k_++) run(0.01); CHECK(c); } while (0)
static IOHIDDeviceRef H(FakePad *p) { return (IOHIDDeviceRef)(__bridge void *)p; }
static FakePad *plug(uint16_t pid, const char *serial) {
    static uint32_t port = 0x01100000; FakePad *p = [FakePad new]; p->c = (chip){pid, serial, 0, 0, 0}; p->location = port += 0x100000; p->leds = [NSMutableArray new]; p->buzz = [NSMutableArray new];
    @synchronized (g_bus) { [g_bus addObject:p]; } return p;
}
static void found(FakePad *p) { s2usb_found(NULL, kIOReturnSuccess, NULL, H(p)); }
static void gone(FakePad *p) { s2usb_removed(NULL, kIOReturnSuccess, NULL, H(p)); }
static void send(FakePad *p, uint32_t buttons) {   // a report, if the controller was started
    if (!p->report || !p->started) return;
    uint8_t *b = p->buf; memset(b, 0, 64); b[0] = 0x05; uint32_t v = 0xE0000000u | buttons; memcpy(b + 5, &v, 4); static const uint8_t mid[6] = {0x00, 0x08, 0x80, 0x00, 0x08, 0x80}; memcpy(b + 11, mid, 6); b[0x36] = 0x10;
    p->report(p->ctx, kIOReturnSuccess, NULL, kIOHIDReportTypeInput, 5, b, 64, mach_absolute_time());
}
static s2_pad *pad_of(FakePad *p) { S2Usb *d = s2usb_of(H(p)); return d && d->pad ? ((__bridge S2Session *)d->pad).pad : NULL; }
static int ready(FakePad *p) { S2Usb *d = s2usb_of(H(p)); return d && d->ready; }
#define PLAYS(p, secs) do { for (int k_ = 0; k_ < (int)((secs) * 100) && (send(p, 0), !pad_of(p)); k_++) run(0.01); CHECK(pad_of(p) != NULL); } while (0)   // its reports come, and with the first one it is a pad
static NSUInteger n_leds(FakePad *p) { @synchronized (p) { return p->leds.count; } }
static NSUInteger n_buzz(FakePad *p) { @synchronized (p) { return p->buzz.count; } }
static NSData *last_buzz(FakePad *p) { @synchronized (p) { return p->buzz.lastObject; } }

@interface FakeDev : NSObject   // a controller over Bluetooth, as t_pad_switch2_apple.m's
@property NSUUID *identifier; @property (weak) id delegate; @property NSInteger state; @property BOOL canSendWriteWithoutResponse; @property int writes;
@end
@implementation FakeDev
- (instancetype)init { if ((self = [super init])) _identifier = [NSUUID UUID]; return self; }
- (void)discoverServices:(id)x { (void)x; }
- (void)setNotifyValue:(BOOL)on forCharacteristic:(id)c { (void)on; (void)c; }
- (void)writeValue:(NSData *)d forCharacteristic:(id)c type:(NSInteger)t { (void)d; (void)c; (void)t; _writes++; }
@end
@interface FakeRadio : NSObject
@property NSInteger state; @property int scans, listening, cancels;
@end
@implementation FakeRadio
- (void)scanForPeripheralsWithServices:(id)s options:(id)o { (void)s; (void)o; _scans++; _listening = 1; }
- (void)stopScan { _listening = 0; }
- (void)cancelPeripheralConnection:(id)p { (void)p; _cancels++; }
@end
@implementation S2Session (Test)
- (void)called:(const char *)serial { strncpy(_serial, serial, 14); }
- (int)rested { return _rest.have; }
@end
static S2Session *ble(uint16_t pid, const char *serial) {
    FakeDev *v = [FakeDev new]; v.state = CBPeripheralStateConnected; v.canSendWriteWithoutResponse = YES; static NSMutableArray *keep; if (!keep) keep = [NSMutableArray new]; [keep addObject:v];
    S2Session *s = [[S2Session alloc] initWith:(CBPeripheral *)(id)v pid:pid use:S2_ADV_WAKE]; [s called:serial]; g_sessions[s.key] = s; [s attachPad]; return s;
}
static void press(S2Session *s, uint32_t b) { uint8_t r[63] = {0}; uint32_t v = 0xE0000000u | b; static uint32_t clock; clock += 15; memcpy(r, &clock, 4); memcpy(r + 4, &v, 4); static const uint8_t mid[6] = {0x00, 0x08, 0x80, 0x00, 0x08, 0x80}; memcpy(r + 10, mid, 6); [s take:r len:63 at:0]; }

static void t_cable(void) {
    // Bluetooth is off (no DM_SW2): a cable works all the same
    static const dm_switch2_front front = {f_attach, f_detach, NULL, f_player, NULL, NULL, NULL}; unsetenv("DM_SW2"); CHECK(!dm_switch2_start(&front) && g_partners && !g_partners.count);
    CHECK(!g_s2usb_manager); s2usb_start(); s2usb_start(); CHECK(g_manager == 1 && g_match.count == 4 && g_s2usb_manager);

    // Plugged in: started up without the main thread doing any of it, then a pad with a player, its lights set
    FakePad *a = plug(S2_PID_PRO, "HEJ00000000001"); a->c.user2_sdl = 1; g_interface_late = 2; found(a); found(a); CHECK(g_s2usb.count == 1);
    UNTIL(a->started && ready(a), 3); run(0.05); CHECK(!pad_of(a) && !g_asked && !dm_switch2_pads());   // started up, but no report yet: nobody's controller
    PLAYS(a, 1); s2_pad *pa = pad_of(a); if (!pa) return;
    CHECK(a->started && a->common && a->opened == 1 && !a->main_io && f_player(pa) == 0 && pa->wired && !strcmp(pa->name, "Pro Controller 2") && pa->st.pro.cal[1].cx == 2097 && dm_switch2_pads() == pa);
    UNTIL(n_leds(a) >= 1, 1); { NSData *is; @synchronized (a) { is = a->leds[0]; } const uint8_t *l = is.bytes; CHECK(is.length == 16 && l[5] == 8 && l[8] == s2_led_pattern[0]); }
    NSUInteger lights = n_leds(a); run(1.3); CHECK(n_leds(a) == lights);   // nothing more to say: no traffic to keep it alive
    #define LIGHTS(a) ({ NSData *is_; @synchronized (a) { is_ = a->leds.lastObject; } ((const uint8_t *)is_.bytes)[8]; })
    g_slot[0] = NULL; UNTIL(n_leds(a) == lights + 1, 2); CHECK(LIGHTS(a) == 0);   // Reassign Players: no player, no light
    g_slot[0] = pa; UNTIL(n_leds(a) == lights + 2, 2); CHECK(LIGHTS(a) == s2_led_pattern[0]);
    // Reports: buttons at once; motion with times that always go on; a second at rest is 250 samples
    send(a, S2_A | S2_GL); uint64_t m; int32_t st[4]; CHECK(s2_pad_input(&pa->st, &m, st) && m == (DM_BTN_A | DM_BTN_GL));
    for (int i = 0; i < 247; i++) send(a, 0);
    CHECK(!((__bridge S2Session *)s2usb_of(H(a))->pad).rested); send(a, 0); CHECK(((__bridge S2Session *)s2usb_of(H(a))->pad).rested && g_motion_n == 250 && !g_motion_back);
    // Rumble: its reports leave from their own queue, a slow bus keeps nobody waiting and gets the newest, and it ends in silence
    static dm_haptic_state buzz; buzz.motor[0] = buzz.motor[1] = (dm_vibration){.5f, 160, .5f, 320}; dm_switch2_rumble(&buzz); UNTIL(n_buzz(a) >= 8, 3); CHECK(!a->hid_main_writes);
    { NSData *is = last_buzz(a); const uint8_t *b = is.bytes; CHECK(b[0] == 2 && (b[1] & 0xF0) == 0x70); }
    a->slow = 0.1; NSUInteger before = n_buzz(a); uint64_t t0 = now_ns(); S2Session *sa = (__bridge S2Session *)s2usb_of(H(a))->pad; for (int i = 0; i < 40; i++) { dm_switch2_rumble(&buzz); [sa rumbleTick]; } CHECK(now_ns() - t0 < 1000000000ull); run(0.3); CHECK(n_buzz(a) - before <= 5);
    a->slow = 0; memset(buzz.motor, 0, sizeof buzz.motor); dm_switch2_rumble(&buzz); run(0.4); s2_haptic q = {0}; { NSData *is = last_buzz(a); const uint8_t *b = is.bytes; uint64_t v = 0; memcpy(&v, b + 12, 5); q.lf_amp = v >> 10 & 0x3FF; q.hf_amp = v >> 30 & 0x3FF; CHECK(!s2_haptic_on(&q)); }
    before = n_buzz(a); run(0.1); CHECK(n_buzz(a) == before);

    // One that answers late, and one whose first start brings no reports: both come through. One that never answers is not used
    FakePad *b = plug(S2_PID_GAMECUBE, "HGC00000000001"); b->mute = 2; b->asleep = 1; found(b); UNTIL(ready(b), 4); send(b, 0); CHECK(!b->started && !pad_of(b));
    PLAYS(b, 3); CHECK(b->started); if (!pad_of(b)) return; CHECK(!strcmp(pad_of(b)->name, "GameCube Controller") && f_player(pad_of(b)) == 1 && pad_of(b)->st.pro.have); send(b, S2_R); CHECK(s2_pad_input(&pad_of(b)->st, &m, st) && m == DM_BTN_ZR);
    // Its triggers before their click: a light pull shields, as over Bluetooth
    { S2Session *sb = (__bridge S2Session *)s2usb_of(H(b))->pad; CHECK(sb.model == S2_PID_GAMECUBE && sb.pid == S2_PID_PRO); static const struct { uint8_t l, r; uint64_t is; } pull[] = {{36, 36, 0}, {80, 36, 0}, {90, 36, DM_BTN_ZL}, {75, 36, DM_BTN_ZL}, {60, 120, DM_BTN_ZR}, {36, 36, 0}};
      for (size_t i = 0; i < sizeof pull / sizeof *pull; i++) { uint8_t r[63] = {0}; r[0x3C] = pull[i].l; r[0x3D] = pull[i].r; [sb take:r len:63 at:now_ns()]; CHECK(s2_pad_input(&pad_of(b)->st, &m, st) && m == pull[i].is); }
      send(b, S2_ZR); CHECK(s2_pad_input(&pad_of(b)->st, &m, st) && m == DM_BTN_R); }
    FakePad *dead = plug(S2_PID_PRO, "HEJ00000000009"); dead->mute = 1000; found(dead); run(1.4); CHECK(!pad_of(dead) && dead->commands == 3 && !s2usb_of(H(dead)) && !dead->report && dead->destroyed == 1 && dead->closed == 1); gone(dead); CHECK(g_s2usb.count == 2);   // (let go already)

    // Unplugged: the player is free at once and everything is let go; plugged in again, it plays again
    gone(a); CHECK(!g_slot[0] && g_s2usb.count == 1 && !a->report); UNTIL(a->destroyed == 1 && a->closed == 1, 1);
    FakePad *a2 = plug(S2_PID_PRO, "HEJ00000000001"); found(a2); PLAYS(a2, 2); CHECK(pad_of(a2) && f_player(pad_of(a2)) == 0);
    // Pulled out in the middle of its start-up
    for (int i = 0; i < 20; i++) { FakePad *x = plug(S2_PID_JOYCON_L, "HBW00000000005"); found(x); run(0.0005 * i); gone(x); run(0.01); UNTIL(x->destroyed == x->opened, 1); }
    CHECK(g_s2usb.count == 2 && !g_slot[2]);
    // No free player: it asks again when a button is pressed, not at every report
    g_seats = 2; FakePad *late = plug(S2_PID_PRO, "HEJ00000000003"); int asked = g_asked; found(late); UNTIL(late->started && ready(late), 2); run(0.05); CHECK(!pad_of(late) && g_asked == asked); send(late, 0); CHECK(!pad_of(late) && g_asked == asked + 1);
    for (int i = 0; i < 100; i++) send(late, 0); send(late, S2_A); CHECK(g_asked == asked + 1); run(1.0); g_seats = 8; for (int i = 0; i < 5; i++) send(late, S2_A); CHECK(!pad_of(late)); send(late, 0); send(late, S2_A); CHECK(pad_of(late) && f_player(pad_of(late)) == 2);
    gone(late); gone(b); gone(a2); CHECK(!g_pads && !g_sessions.count && !g_rumble_timer);
}

static void t_pairs(void) {
    // Bluetooth now, for a controller that is plugged in while it plays: the same pad and player go on over the cable, its Bluetooth connection is let go
    FakeRadio *radio = [FakeRadio new]; radio.state = CBManagerStatePoweredOn; g_central = (CBCentralManager *)(id)radio; uint64_t m; int32_t st[4];
    S2Session *w = ble(S2_PID_PRO, "HEJ00000000007"); s2_pad *p = w.pad; CHECK(p && f_player(p) == 0 && !p->wired);
    FakePad *u = plug(S2_PID_PRO, "HEJ00000000007"); found(u);
    UNTIL(u->started && ready(u), 2); run(0.1); u->buf[0] = 0x3F; u->report(u->ctx, kIOReturnSuccess, NULL, kIOHIDReportTypeInput, 0x3F, u->buf, 64, mach_absolute_time());   // started up, and a report that says nothing: Bluetooth plays on
    CHECK(!pad_of(u) && !p->wired && w.pad == p && w.live && !radio.cancels && g_slot[0] == p); press(w, S2_A); CHECK(s2_pad_input(&p->st, &m, st) && m == DM_BTN_A);
    PLAYS(u, 1); CHECK(pad_of(u) == p && p->wired && g_slot[0] == p && !w.pad && !w.live && radio.cancels == 1 && g_sessions.count == 1 && !g_slot[1]); send(u, S2_B); CHECK(s2_pad_input(&p->st, &m, st) && m == DM_BTN_B);
    S2Central *central = [S2Central new]; radio.state = CBManagerStatePoweredOff; [central centralManagerDidUpdateState:g_central]; CHECK(pad_of(u) == p); radio.state = CBManagerStatePoweredOn;   // Bluetooth goes off: the cable stays
    gone(u); CHECK(!g_slot[0] && !g_missing.count);
    // A cable that brings no input costs nobody the controller: it answers and stays silent; it does not answer; its command interface never comes. Each is let go, and Bluetooth plays on all the while
    static const char *serial[3] = {"HEJ00000000011", "HEJ00000000012", "HEJ00000000013"}; S2Session *bt[3]; FakePad *bad[3]; s2_pad *of[3]; const int cancels = radio.cancels; int silent = 0;
    for (int i = 0; i < 3; i++) { bt[i] = ble(S2_PID_PRO, serial[i]); of[i] = bt[i].pad; bad[i] = plug(S2_PID_PRO, serial[i]); CHECK(of[i] && f_player(of[i]) == i); }
    bad[0]->asleep = 1000; bad[1]->mute = 1000; // (the last one's interface is looked for at a place where there is none; the lock: not before its own place is back)
    @synchronized (g_bus) { const uint32_t there = bad[2]->location; bad[2]->location = 0; for (int i = 0; i < 3; i++) { found(bad[i]); CHECK(s2usb_of(H(bad[i])) != nil); } bad[2]->location = there; }
    for (int n = 0; n < 9 * 20 && g_s2usb.count; n++) {
        run(0.05); silent += s2usb_of(H(bad[0])) != nil;
        for (int i = 0; i < 3; i++) { press(bt[i], n & 1 ? S2_X : 0); if (bt[i].pad != of[i] || !bt[i].live || of[i]->wired || !s2_pad_input(&of[i]->st, &m, st) || m != (n & 1 ? DM_BTN_X : 0)) { CHECK(!"Bluetooth plays on"); n = 1000; break; } }
    }
    CHECK(!g_s2usb.count && silent >= 20 &&  radio.cancels == cancels && g_sessions.count == 3);
    for (int i = 0; i < 3; i++) { UNTIL(bad[i]->closed == 1 && bad[i]->destroyed == bad[i]->opened, 1); CHECK(!bad[i]->report && g_slot[i] == of[i] && !of[i]->wired && bad[i]->opened == (i < 2)); gone(bad[i]); s2_session_closed(bt[i]); }
    CHECK(!g_slot[0] && !g_pads); [g_missing removeAllObjects];

    // Two friends' new pairs, one after the other: the Joy-Con that waits longest gets the first partner
    S2Session *l1 = ble(S2_PID_JOYCON_L, "HBW00000000001"), *l2 = ble(S2_PID_JOYCON_L, "HBW00000000002"), *r1 = ble(S2_PID_JOYCON_R, "HCW00000000001"), *r2 = ble(S2_PID_JOYCON_R, "HCW00000000002");
    CHECK(r1.pad == l1.pad && r2.pad == l2.pad && l1.pad != l2.pad && [g_defaults[@"sw2.partners"] isEqual:g_partners] && g_sides[0] == (3 | DM_JOY_2) && g_sides[1] == (3 | DM_JOY_2) && g_partners.count == 4);
    // One drops off in a match: the other stays as it was held, for the game too; it comes back to its own pad, whoever else is waiting
    press(r1, S2_X); press(l1, S2_UP); s2_pad *one = l1.pad; s2_session_closed(r1); CHECK(l1.pad == one && one->st.pair && !one->alone && f_player(one) == 0 && g_sides[0] == (3 | DM_JOY_2) && g_joyb[0][1] == 0);
    CHECK(s2_pad_input(&one->st, &m, st) && m == DM_BTN_UP);
    s2_session_closed(r2); S2Session *stranger = ble(S2_PID_JOYCON_R, "HCW00000000003"); CHECK(stranger.pad != l1.pad && stranger.pad != l2.pad);   // somebody else's stays out of both
    r2 = ble(S2_PID_JOYCON_R, "HCW00000000002"); CHECK(r2.pad == l2.pad); r1 = ble(S2_PID_JOYCON_R, "HCW00000000001"); CHECK(r1.pad == one);
    // The whole evening again in the worst order: known pairs, the wrong halves first
    for (S2Session *s in @[l1, r1, l2, r2, stranger]) s2_session_closed(s);
    CHECK(!g_pads); l1 = ble(S2_PID_JOYCON_L, "HBW00000000001"); r2 = ble(S2_PID_JOYCON_R, "HCW00000000002"); CHECK(l1.pad != r2.pad); l2 = ble(S2_PID_JOYCON_L, "HBW00000000002"); r1 = ble(S2_PID_JOYCON_R, "HCW00000000001"); CHECK(l1.pad == r1.pad && l2.pad == r2.pad);
    // Split on purpose with the other one gone: sideways, with its player; with both there: two players
    s2_session_closed(r1); [l1 leavePair]; press(l1, S2_LEFT); CHECK(f_player(l1.pad) >= 0 && l1.pad->alone && !l1.pad->st.pair && g_sides[f_player(l1.pad)] == (1 | DM_JOY_2 | DM_JOY_ALONE) && s2_pad_input(&l1.pad->st, &m, st) && m == DM_BTN_B);
    [r2 leavePair]; CHECK(r2.pad != l2.pad && r2.pad->alone && l2.pad->alone && !l2.pad->st.pair && f_player(r2.pad) >= 0);
    // L and R held: whoever does it plays together from now on, and the old partners are free
    [r2 joinPadOf:l1]; CHECK(r2.pad == l1.pad && l1.pad->st.pair && !l1.pad->alone && [g_partners[@"HBW00000000001"] isEqual:@"HCW00000000002"] && !g_partners[@"HBW00000000002"] && !g_partners[@"HCW00000000001"]);
    // One half on a cable, the other over Bluetooth: a pair like any other
    s2_session_closed(l2); s2_session_closed(r2); FakePad *c = plug(S2_PID_JOYCON_R, "HCW00000000002"); found(c); PLAYS(c, 2); CHECK(pad_of(c) == l1.pad && l1.pad->wired); gone(c); CHECK(l1.pad && !l1.pad->wired && l1.pad->st.pair);
    s2_session_closed(l1); CHECK(!g_pads && !g_sessions.count);

    // The scan, with the front end's word
    [g_missing removeAllObjects]; g_scan_full = 0; radio.listening = 0; g_scanning = 0;
    dm_switch2_set_scan_hint(0, 0, 0); CHECK(radio.listening); int scans = radio.scans; dm_switch2_set_scan_hint(0, 0, 0); CHECK(radio.scans == scans);   // nobody plays: at once, and once
    dm_switch2_set_scan_hint(1, 0, 2); CHECK(!radio.listening); dm_switch2_set_scan_hint(0, 1, 2); CHECK(radio.listening);   // a match; the guide
    dm_switch2_set_scan_hint(0, 0, 2); run(0.45); s2_scan_step(); CHECK(!radio.listening); run(0.5); s2_scan_step(); CHECK(!radio.listening);   // the menus: quiet
    S2Session *half = ble(S2_PID_JOYCON_L, "HBW00000000004"); s2_scan_full(); s2_scan_step(); CHECK(radio.listening); dm_switch2_set_scan_hint(1, 0, 2); CHECK(!radio.listening); dm_switch2_set_scan_hint(0, 0, 2); s2_session_closed(half);   // half a pair: its other half is on its way
    dm_switch2_set_scan_hint(1, 0, 2); CHECK(radio.listening); [g_missing removeAllObjects]; s2_scan_step(); CHECK(!radio.listening);   // one dropped off in a match is listened for; back, the match has the air
    static _Atomic int off; dispatch_async(dispatch_get_global_queue(0, 0), ^{ dm_switch2_set_scan_hint(0, 1, 2); off = 1; }); UNTIL(off && radio.listening, 1);   // from another thread
}

// The app quits in the middle of a buzz: the main thread writes the last reports and waits for them, and no timer runs any more
static void s2_rumble_last(void) { dm_switch2_rumble_last(g_rumble_last); }   // as front_mac.m has it
static void t_last(void) {
    FakePad *p[2] = {plug(S2_PID_PRO, "HEJ00000000021"), plug(S2_PID_GAMECUBE, "HGC00000000022")}; static dm_haptic_state buzz; buzz.motor[0] = buzz.motor[1] = (dm_vibration){1, 160, 1, 320};
    for (int i = 0; i < 2; i++) { found(p[i]); PLAYS(p[i], 3); if (!pad_of(p[i])) return; buzz.player = f_player(pad_of(p[i])); dm_switch2_rumble(&buzz); }
    UNTIL(n_buzz(p[0]) >= 4 && n_buzz(p[1]) >= 4, 3); p[0]->slow = p[1]->slow = 0.02; run(0.05);
    static void (*const kinds[])(void) = {s2_rumble_last}; dispatch_group_t out = dispatch_group_create(); rumble_mail_finish(out, kinds, 1);
    CHECK(!dispatch_group_wait(out, dispatch_time(DISPATCH_TIME_NOW, 250 * NSEC_PER_MSEC)));
    { NSData *is = last_buzz(p[0]); const uint8_t *b = is.bytes; uint64_t v = 0; memcpy(&v, b + 12, 5); s2_haptic q = {0}; q.lf_amp = v >> 10 & 0x3FF; q.hf_amp = v >> 30 & 0x3FF; CHECK(!s2_haptic_on(&q)); }
    { NSData *is = last_buzz(p[1]); CHECK(((const uint8_t *)is.bytes)[2] == 2); }   // braked
    for (int i = 0; i < 2; i++) gone(p[i]);
}
int main(void) { @autoreleasepool {
    g_bus = [NSMutableArray new];
    t_start(); t_reports(); t_rumble(); t_cable(); t_pairs(); t_last();
    CHECK(g_each > 0);
    printf("t_switch2_usb: %d checks, %d failed\n", checks, fails);
} return fails != 0; }
#endif
