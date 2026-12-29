// Mac: Switch 2 controllers on a USB cable (Pro Controller 2, Joy-Con 2, the GameCube controller): 250 reports a second, no Bluetooth, no pairing. switch2_proto.h ("By cable") has the protocol and what
// it was written from. It has not been tried on a real controller here yet: tests/t_switch2_usb.c drives it with a made-up one.
//
// A controller has two sides. Its HID interface is macOS's: found, read and written through IOHIDManager as the raw HID pads are (pad_hid_mac.h). Its command interface (vendor-specific, two bulk
// pipes) no driver has: opened with IOUSBHost as the Xbox pads are (pad_gip_mac.h). The controller sends no report until it has been started up over the command interface.
//
// Nothing here waits on the main thread. Each controller has two queues of its own: q opens the command interface, sends the commands one after another and hears the answers; out writes the rumble
// reports, of which at most one waits, the newest (rumble_mail.h). The main thread gets the input reports from the run loop with the time each reached this Mac, and the controller's comings and goings.
// Once started up, and once its first report has come, a controller is a Switch 2 pad as a Bluetooth one is (dm_switch2_wired_attach). Not before: that takes the player over from its own Bluetooth connection
// and ends it, and a cable that brings no input must not cost anybody a controller that works. One that cannot be started, or sends nothing, is let go again (s2usb_let_go). As a pad: dm_switch2_pads has it, with players, lights, motion, gestures and rumble from pad_switch2_apple.m.
//
// front_mac.m: include this after pad_switch2_apple.h, and call s2usb_start() after dm_switch2_start(), whatever that returned (a cable works with the Bluetooth setting off).
// DM_SW2_USB=0 turns it off; DM_SW2_USB_LOG=1 logs the commands and their answers.
#pragma once
#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>
#import <IOKit/hid/IOHIDManager.h>
#import <IOUSBHost/IOUSBHost.h>
#include "latency.h"
#include "pad_switch2_apple.h"
#include "rumble_mail.h"
#include <stdlib.h>

#ifndef S2USB_WATCH_NS
#define S2USB_WATCH_NS (3 * (int64_t)NSEC_PER_SEC / 2)   // how long the first report may take, each time (the tests have less patience)
#endif
enum { S2USB_TRIES = 20, S2USB_STALLS = 5, S2USB_WAITING = 8, S2USB_RESTARTS = 3 };
@interface S2Usb : NSObject {
@public
    uint16_t pid; dispatch_queue_t q, out;
    // main thread
    IOHIDDeviceRef hid; void *pad; int ready, gone, restarts; uint64_t heard, tried; uint32_t held;   // pad: dm_switch2_wired_attach's; heard: reports; tried, held: s2usb_join
    s2_wired_info info; s2_side_motion motion; uint8_t report[S2_USB_REPORT], seq; int owed;
    // q
    IOUSBHostInterface *intf; IOUSBHostPipe *rx, *tx; NSMutableData *answer; NSMutableArray<NSData *> *waiting;
    s2_usb_start start; int closed, busy, told, stalls; uint8_t cmd, sub; unsigned turn;   // busy: cmd/sub is out and unanswered; turn: which command a timeout is for; told: the main thread has the start-up's result
    // both ways
    rumble_mail mail;
}
@end
@implementation S2Usb
- (void)dealloc { if (hid) CFRelease(hid); }
@end
static NSMutableArray<S2Usb *> *g_s2usb;
static IOHIDManagerRef g_s2usb_manager;
static int g_s2usb_log;
static const char *s2usb_kind(const S2Usb *d) { return d->pid == S2_PID_PRO ? "Pro Controller 2" : d->pid == S2_PID_GAMECUBE ? "GameCube Controller" : d->pid == S2_PID_JOYCON_L ? "Joy-Con 2 (L)" : "Joy-Con 2 (R)"; }

// ---- Commands (q) ----
static void s2usb_started(S2Usb *d);
static void s2usb_let_go(S2Usb *d);
static void s2usb_useless(S2Usb *d) { dispatch_async(dispatch_get_main_queue(), ^{ s2usb_let_go(d); }); }   // from q
static void s2usb_next(S2Usb *d) {   // sends the next command, when none is out: the start-up's, then what the pad asks for
    if (d->closed || d->busy || !d->tx) return;
    uint8_t f[S2_USB_FRAME]; size_t n = s2_usb_start_frame(&d->start, f, sizeof f);
    if (!n) {
        if (!d->told) { d->told = 1; int ok = s2_usb_start_done(&d->start); s2_wired_info w; s2_usb_info(&d->start, d->pid, &w); dispatch_async(dispatch_get_main_queue(), ^{ if (!d->gone) { d->info = w; d->ready = ok; s2usb_started(d); } }); }
        if (!d->waiting.count || d->start.failed) return;
        NSData *c = d->waiting[0]; [d->waiting removeObjectAtIndex:0]; n = c.length < sizeof f ? c.length : sizeof f; memcpy(f, c.bytes, n);
    }
    d->busy = 1; d->cmd = f[0]; d->sub = f[3]; unsigned mine = ++d->turn;
    if (g_s2usb_log) LOG("[sw2 usb] %s: command %02x/%02x, %zu bytes", s2usb_kind(d), f[0], f[3], n);
    NSMutableData *buf = [NSMutableData dataWithBytes:f length:n]; NSError *err = nil;
    if (![d->tx enqueueIORequestWithData:buf completionTimeout:0 error:&err completionHandler:^(IOReturn st, NSUInteger done) { (void)buf; (void)done;
            if (st == kIOReturnSuccess || d->closed || st == kIOReturnAborted) return;   // (the answer is what counts: without one the timeout below sends it again)
            LOG("[sw2 usb] %s: a command was not sent (IOReturn 0x%x)", s2usb_kind(d), st); [d->tx clearStallWithError:nil]; }]) LOG("[sw2 usb] %s: cannot send a command (%s)", s2usb_kind(d), err.localizedDescription.UTF8String);
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, S2_USB_TIMEOUT_MS * (int64_t)NSEC_PER_MSEC), d->q, ^{
        if (d->closed || !d->busy || d->turn != mine) return;
        if (g_s2usb_log) LOG("[sw2 usb] %s: command %02x/%02x got no answer", s2usb_kind(d), d->cmd, d->sub);
        d->busy = 0; if (!s2_usb_start_done(&d->start)) s2_usb_start_timeout(&d->start);
        s2usb_next(d);
    });
}
static void s2usb_answer(S2Usb *d, const uint8_t *p, size_t n) {
    if (!d->busy || !(s2_usb_start_done(&d->start) ? s2_usb_reply_is(p, n, d->cmd, d->sub) : s2_usb_start_reply(&d->start, p, n))) return;   // late, or nobody asked
    d->busy = 0; s2usb_next(d);
}
static void s2usb_listen(S2Usb *d) {   // one read waits at all times. The longest answer is 80 bytes, a packet and a bit, and every one ends in a short packet, which ends the read
    if (d->closed) return;
    NSError *err = nil;
    if (![d->rx enqueueIORequestWithData:d->answer completionTimeout:0 error:&err completionHandler:^(IOReturn st, NSUInteger n) {
            if (d->closed) return;
            if (st == kIOReturnSuccess) { d->stalls = 0; s2usb_answer(d, d->answer.bytes, n < d->answer.length ? n : d->answer.length); }
            else if (st == kIOReturnAborted || st == kIOReturnNoDevice || st == kIOReturnNotAttached || ++d->stalls > S2USB_STALLS || ![d->rx clearStallWithError:nil]) {
                LOG("[sw2 usb] %s: its answers stopped (IOReturn 0x%x)", s2usb_kind(d), st); return;   // unplugged as a rule; its reports go on without them otherwise
            }
            s2usb_listen(d); }]) LOG("[RED] [sw2 usb] %s: cannot hear its answers (%s)", s2usb_kind(d), err.localizedDescription.UTF8String);
}
// The command interface: on the same port as the HID device, with the interface number SDL uses. It can be there a moment after the HID side
static void s2usb_open(S2Usb *d, uint32_t location, int tries) {
    if (d->closed) return;
    CFMutableDictionaryRef match = IOServiceMatching("IOUSBHostInterface");
    CFDictionarySetValue(match, CFSTR(kIOPropertyMatchKey), (__bridge CFDictionaryRef)@{@"idVendor": @(S2_VENDOR_ID), @"idProduct": @(d->pid), @"locationID": @(location), @"bInterfaceNumber": @(S2_USB_INTERFACE)});
    io_service_t s = IOServiceGetMatchingService(kIOMainPortDefault, match); NSError *err = nil;
    IOUSBHostInterface *i = s ? [[IOUSBHostInterface alloc] initWithIOService:s options:IOUSBHostObjectInitOptionsNone queue:d->q error:&err interestHandler:nil] : nil;
    if (s) IOObjectRelease(s);
    if (!i) {
        if (tries > 1) dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 10), d->q, ^{ s2usb_open(d, location, tries - 1); });
        else LOG("[RED] [sw2 usb] %s: cannot open its command interface (%s); if another app reads it (Steam), quit that one and plug the controller in again", s2usb_kind(d), s ? err.localizedDescription.UTF8String : "it is not there");
        if (tries <= 1) s2usb_useless(d);
        return;
    }
    IOUSBHostPipe *rx = nil, *tx = nil; const IOUSBInterfaceDescriptor *id0 = i.interfaceDescriptor;
    for (const IOUSBDescriptorHeader *h = NULL; id0 && (h = IOUSBGetNextAssociatedDescriptorWithType(i.configurationDescriptor, (const IOUSBDescriptorHeader *)id0, h, kIOUSBDescriptorTypeEndpoint));) {
        const IOUSBEndpointDescriptor *ep = (const IOUSBEndpointDescriptor *)h;
        if ((ep->bmAttributes & 3) != kIOUSBEndpointTypeBulk) continue;
        if (ep->bEndpointAddress & 0x80) { if (!rx) rx = [i copyPipeWithAddress:ep->bEndpointAddress error:&err]; }
        else if (!tx) tx = [i copyPipeWithAddress:ep->bEndpointAddress error:&err];
    }
    NSMutableData *buf = rx && tx ? [i ioDataWithCapacity:512 error:&err] : nil;
    if (!buf) { LOG("[RED] [sw2 usb] %s: its command interface has no usable pipes (%s)", s2usb_kind(d), err.localizedDescription.UTF8String); [i destroy]; s2usb_useless(d); return; }
    d->intf = i; d->rx = rx; d->tx = tx; d->answer = buf;
    s2usb_listen(d); s2usb_next(d);
}

// ---- The pad (main thread) ----
static void s2usb_command(void *ctx, uint8_t cmd, uint8_t sub, const uint8_t *payload, size_t n) {
    S2Usb *d = (__bridge S2Usb *)ctx; uint8_t p[S2_USB_FRAME - 8] = {0}, f[S2_USB_FRAME];
    if (n > sizeof p) return;
    if (n) memcpy(p, payload, n);
    if (cmd == S2_CMD_LEDS) n = 8;   // over USB the lights' payload is eight bytes long
    size_t k = s2_usb_command(f, sizeof f, cmd, sub, p, n); NSData *c = [NSData dataWithBytes:f length:k];
    dispatch_async(d->q, ^{
        if (d->closed) return;
        if (d->waiting.count >= S2USB_WAITING) [d->waiting removeObjectAtIndex:0];   // a controller that answers slowly gets the latest
        [d->waiting addObject:c]; s2usb_next(d);
    });
}
static void s2usb_rumble(void *ctx, const s2_haptic a[3], const s2_haptic b[3]) {
    S2Usb *d = (__bridge S2Usb *)ctx; uint8_t p[S2_USB_REPORT]; size_t n = s2_usb_rumble(d->pid, p, a, b, d->seq++, &d->owed);
    if (!rumble_mail_put(&d->mail, p, n)) { rumble_mail_sent(d->out); return; }
    dispatch_async(d->out, ^{   // the write waits for the bus: a few milliseconds, which are this queue's
        uint8_t w[RUMBLE_MAIL_MAX]; size_t k = rumble_mail_take(&d->mail, w); if (!k) return;
        IOReturn e = IOHIDDeviceSetReport(d->hid, kIOHIDReportTypeOutput, w[0], w, (CFIndex)k);
        if (e != kIOReturnSuccess && g_s2usb_log) LOG("[sw2 usb] %s: a rumble report was not sent (IOReturn 0x%x)", s2usb_kind(d), e);
    });
    rumble_mail_sent(d->out);
}
static void s2usb_join(S2Usb *d) {
    static const s2_wired_ops ops = {s2usb_command, s2usb_rumble};
    d->tried = now_ns(); d->pad = dm_switch2_wired_attach(&d->info, &ops, (__bridge void *)d);
}
// The start-up is over. No report within a second and a half: the choice of the report and the start are sent again
static void s2usb_watch(S2Usb *d) {
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, S2USB_WATCH_NS), dispatch_get_main_queue(), ^{
        if (d->gone || d->heard) return;
        if (++d->restarts > S2USB_RESTARTS) { LOG("[RED] [sw2 usb] %s: it answers, but sends no reports, not used; plug it in again", s2usb_kind(d)); s2usb_let_go(d); return; }
        LOG("[sw2 usb] %s: no reports yet, started again", s2usb_kind(d));
        dispatch_async(d->q, ^{ if (!d->closed) { s2_usb_start_again(&d->start); s2usb_next(d); } });
        s2usb_watch(d);
    });
}
static void s2usb_started(S2Usb *d) {
    if (!d->ready) { LOG("[RED] [sw2 usb] %s: it does not answer over its cable, not used", s2usb_kind(d)); s2usb_let_go(d); return; }
    LOG("[sw2 usb] %s: started up over its cable, stick calibration %s", s2usb_kind(d), d->info.cal[0].valid ? "read" : "not known: typical values");
    s2usb_watch(d);   // (a player with its first report: s2usb_report)
}
static void s2usb_report(void *ctx, IOReturn result, void *sender, IOHIDReportType type, uint32_t rid, uint8_t *r, CFIndex len, uint64_t ticks) {
    (void)sender; (void)type; (void)rid; S2Usb *d = (__bridge S2Usb *)ctx; uint8_t c[63];
    if (d->gone || !d->ready || result != kIOReturnSuccess || len <= 0) return;
    uint64_t at = lat_ticks_ns(ticks);
    s2_report is; if (!s2_usb_common(d->pid, r, (size_t)len, (uint32_t)(at / 1000000ull), S2_GYRO_RAD, &d->motion, c) || !s2_report_parse(c, sizeof c, &is)) return;
    if (!d->heard++) LOG("[sw2 usb] %s: its reports come (0x%02x)", s2usb_kind(d), r[0]);
    if (!d->pad) {   // its first report: a player from here on. Every player was taken: a button pressed later asks again, once a second at most
        uint32_t b = is.buttons & 0x1FFFFFFF, fresh = b & ~d->held; d->held = b;
        if (d->tried && (!fresh || now_ns() - d->tried < 1000000000ull)) return;
        s2usb_join(d); if (!d->pad) return;
    }
    dm_switch2_wired_report(d->pad, c, sizeof c, at);
}
static S2Usb *s2usb_of(IOHIDDeviceRef hid) { for (S2Usb *d in g_s2usb) if (d->hid == hid) return d; return nil; }
static void s2usb_found(void *ctx, IOReturn result, void *sender, IOHIDDeviceRef hid) {
    (void)ctx; (void)result; (void)sender;
    int vid = [(__bridge id)IOHIDDeviceGetProperty(hid, CFSTR(kIOHIDVendorIDKey)) intValue], pid = [(__bridge id)IOHIDDeviceGetProperty(hid, CFSTR(kIOHIDProductIDKey)) intValue];
    NSString *way = (__bridge id)IOHIDDeviceGetProperty(hid, CFSTR(kIOHIDTransportKey)); NSNumber *location = (__bridge id)IOHIDDeviceGetProperty(hid, CFSTR(kIOHIDLocationIDKey));
    if (!s2_known_pid(vid, pid) || ![way isEqual:@kIOHIDTransportUSBValue] || !location || s2usb_of(hid)) return;
    S2Usb *d = [S2Usb new]; d->pid = (uint16_t)pid; d->hid = (IOHIDDeviceRef)CFRetain(hid); d->waiting = [NSMutableArray new];
    IOReturn e = IOHIDDeviceOpen(hid, kIOHIDOptionsTypeNone);
    if (e != kIOReturnSuccess) { LOG("[RED] [sw2 usb] %s: cannot open its HID side (IOReturn 0x%x)", s2usb_kind(d), e); return; }
    LOG("[sw2 usb] %s plugged in", s2usb_kind(d));
    dispatch_queue_attr_t now = dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0);
    d->q = dispatch_queue_create("dm.sw2usb", now); d->out = dispatch_queue_create("dm.sw2usb.out", now);
    [g_s2usb addObject:d];
    IOHIDDeviceRegisterInputReportWithTimeStampCallback(hid, d->report, sizeof d->report, s2usb_report, (__bridge void *)d);
    IOHIDDeviceScheduleWithRunLoop(hid, CFRunLoopGetMain(), kCFRunLoopCommonModes);
    uint32_t loc = location.unsignedIntValue; dispatch_async(d->q, ^{ s2usb_open(d, loc, S2USB_TRIES); });
}
static void s2usb_let_go(S2Usb *d) {   // unplugged, or of no use on its cable: nothing of it is left, and it is as if it had not been plugged in (a controller that plays over Bluetooth goes on). Main thread
    if (d->gone) return;
    IOHIDDeviceRef hid = d->hid; d->gone = 1; [g_s2usb removeObject:d];
    IOHIDDeviceRegisterInputReportWithTimeStampCallback(hid, d->report, sizeof d->report, NULL, (__bridge void *)d);   // (taken back by its context: hidpad_stop, pad_hid_mac.h)
    IOHIDDeviceUnscheduleFromRunLoop(hid, CFRunLoopGetMain(), kCFRunLoopCommonModes);
    void *pad = d->pad; d->pad = NULL; dm_switch2_wired_detach(pad);   // the player is free at once; the rest is let go when its queues are done with it, which keep d until then
    dispatch_async(d->q, ^{ d->closed = 1; [d->waiting removeAllObjects]; [d->intf destroy]; d->intf = nil; d->rx = d->tx = nil; });
    dispatch_async(d->out, ^{ dispatch_async(dispatch_get_main_queue(), ^{ IOHIDDeviceClose(d->hid, kIOHIDOptionsTypeNone); }); });
}
static void s2usb_removed(void *ctx, IOReturn result, void *sender, IOHIDDeviceRef hid) { (void)ctx; (void)result; (void)sender; S2Usb *d = s2usb_of(hid); if (d) s2usb_let_go(d); }
static void s2usb_start(void) {
    const char *e = getenv("DM_SW2_USB"); if (e && !atoi(e)) return;
    e = getenv("DM_SW2_USB_LOG"); g_s2usb_log = e && atoi(e);
    if (g_s2usb_manager) return;
    g_s2usb_manager = IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDManagerOptionIndependentDevices); if (!g_s2usb_manager) return;   // independent: each device is opened on its own (pad_hid_mac.h)
    g_s2usb = [NSMutableArray new];
    static const int pids[] = {S2_PID_PRO, S2_PID_JOYCON_L, S2_PID_JOYCON_R, S2_PID_GAMECUBE}; NSMutableArray *match = [NSMutableArray new];
    for (size_t i = 0; i < sizeof pids / sizeof *pids; i++) [match addObject:@{@kIOHIDVendorIDKey: @(S2_VENDOR_ID), @kIOHIDProductIDKey: @(pids[i]), @kIOHIDTransportKey: @kIOHIDTransportUSBValue}];
    IOHIDManagerSetDeviceMatchingMultiple(g_s2usb_manager, (__bridge CFArrayRef)match);
    IOHIDManagerRegisterDeviceMatchingCallback(g_s2usb_manager, s2usb_found, NULL);
    IOHIDManagerRegisterDeviceRemovalCallback(g_s2usb_manager, s2usb_removed, NULL);
    IOHIDManagerScheduleWithRunLoop(g_s2usb_manager, CFRunLoopGetMain(), kCFRunLoopCommonModes);
}
