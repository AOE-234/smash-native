// Mac: wired Xbox One (GIP, pad_gip.h) and Xbox 360 (XUSB, pad_xusb.h) controllers over USB that macOS has no driver for, read through IOUSBHost on the main queue
// alongside front_mac.m's GameController players.
// front_mac.m defines the slot side (gippad_attach / gippad_detach / gippad_read): a pad is a player from its connection, as a GameController controller is; an Xbox One pad's
// Xbox button and an Xbox 360 pad's Guide are Home (gip_pad.st.guide).
// Rumble and lights: front_mac.m tells which player a pad has (dm_gip_lights: an Xbox 360 pad's ring of light shows it, an Xbox One pad has one plain light) and hands the player's
// vibration to dm_gip_rumble; both are sent to the pad's OUT pipe without waiting. A pad without that pipe has neither (dm_gip_rumbles).
// Matched: a USB device of GIP's class (0xFF / 0x47 / 0xD0) or vendor-specific class (0xFF / 0xFF / 0xFF with an 0xFF / 0x47 / 0xD0 GIP or 0xFF / 0x5D / 0x01 XUSB interface) that no driver has GIPPAD_WAIT seconds
// after it appeared (gip_claimed), so a pad macOS's Xbox driver takes (Microsoft's) stays with GameController and is never read twice. The device is configured without matching
// drivers to its interfaces (only when not configured yet and its configuration descriptor holds a controller interface), its controller interface opened, init packets sent for
// GIP (pad_gip_init), and its interrupt IN pipe read into reusable DMA buffers, several reads queued so that a packet never waits for one; a GIP pad announcing itself again (a reset) clears its state and gets the init packets again.
// DM_GIP_PADS=0 turns GIP off, DM_GIP_LOG=1 logs non-input GIP packets; DM_XUSB=0 turns XUSB off, DM_XUSB_LOG=1 logs decoded XUSB state changes.
#pragma once
#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>
#import <IOUSBHost/IOUSBHost.h>
#include "pad_gip.h"
#include "pad_xusb.h"
#include "pad_jc1.h"   // jc1_rumble_hold: a pulse shorter than a tick still plays
#include "latency.h"
#include <os/lock.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

enum { GIP_READS = 3 };   // reads queued at once: a packet that comes while the main thread is busy has one waiting for it
typedef struct gip_pad {
    pad_gip st; pad_xusb xst; int xusb;      // xusb: 1 = wired Xbox 360 (XUSB), 0 = Xbox One (GIP); st carries the decoded Switch state for front_mac.m
    char name[64]; int vid, pid; uint64_t entry; struct gip_pad *next;
    void *dev, *intf, *in, *out, *in_buf[GIP_READS];   // IOUSBHostDevice, IOUSBHostInterface, its IOUSBHostPipe(s) and the reusable DMA read buffers, retained (CFBridgingRetain)
    int player, led;                        // its player (dm_gip_lights), -1 none; what its ring of light shows (-2: nothing sent)
    // under g_gip_lock: the strong left and weak right motor as last told; buzzing: that packet is still on its way; unsure: nothing says yet that the pad got it; tries, rest: how often it was not taken,
    // and the ticks until it is told again
    uint8_t motor[2]; int buzzing, unsure, tries, rest;
    int stalls;                             // reads that failed one after another (gip_listen)
    unsigned round;                         // how often its pipe was cleared: a read queued before that comes back unread
    int gone, pending;                      // gone: being removed, so a read that completes is not queued again; pending: requests not completed yet (freed at 0 once gone)
} gip_pad;
static gip_pad *g_gippads;   // the main thread's: it alone changes the list, under g_gip_lock, and may read it without
// exit() runs on whatever thread calls it (the game's as a rule), while the main thread goes on, and may take a pad away that very moment. What gip_rumble_exit looks at is changed under this lock only: the
// list, whether a pad is gone, its motors and its packets' numbers. Held for moments: nothing waits, and nothing of a pad is let go, inside it
static os_unfair_lock g_gip_lock = OS_UNFAIR_LOCK_INIT;
static int g_gip_exiting;    // the last packets are out: no other rumble follows them
static IONotificationPortRef g_gip_port;
static io_iterator_t g_gip_iter, g_ff_iter;
static int g_gip_log, g_xusb_log;
enum { GIP_MODE_GIP = 1, GIP_MODE_XUSB = 2, GIP_MODE_FF = 4 };
#define GIPPAD_WAIT 1.5
static void gippad_attach(gip_pad *d);
static void gippad_detach(gip_pad *d);   // d is already off g_gippads
static void gippad_read(gip_pad *d);

// A request completed: a removed pad is freed with its last one (the close aborts them, and each completion still comes, on the main queue)
static void gip_done(gip_pad *d) { if (--d->pending == 0 && d->gone) free(d); }
static void gip_rumble_told(gip_pad *d, IOReturn st);
static int gip_send_then(gip_pad *d, const uint8_t *p, size_t n, int rumble) {   // rumble: gip_rumble_told hears how it went. 0: not sent
    if (d->gone || !d->out) return 0;
    IOUSBHostPipe *out = (__bridge IOUSBHostPipe *)d->out; NSError *err = nil;
    NSMutableData *buf = [NSMutableData dataWithBytes:p length:n];
    if ([out enqueueIORequestWithData:buf completionTimeout:0 error:&err completionHandler:^(IOReturn st, NSUInteger done) { (void)buf; (void)done;
            if (st != kIOReturnSuccess && st != kIOReturnAborted && !d->gone) LOG("[RED] %s pad '%s': a packet was not sent (IOReturn 0x%x)", d->xusb ? "Xbox 360" : "Xbox One", d->name, st);
            if (rumble) gip_rumble_told(d, st);
            gip_done(d); }]) { d->pending++; return 1; }
    LOG("[RED] %s pad '%s': cannot send a packet (%s)", d->xusb ? "Xbox 360" : "Xbox One", d->name, err.localizedDescription.UTF8String);
    return 0;
}
static void gip_send(gip_pad *d, const uint8_t *p, size_t n) { gip_send_then(d, p, n, 0); }
static void gip_send_init(gip_pad *d) {
    size_t at = 0, n; uint8_t p[GIP_PACKET_MAX];
    for (;;) {
        os_unfair_lock_lock(&g_gip_lock); n = pad_gip_init(&d->st, d->vid, d->pid, &at, p); os_unfair_lock_unlock(&g_gip_lock);
        if (!n) return;
        gip_send(d, p, n);
    }
}
// ---- Rumble and lights (front_mac.m) ----
#define GIP_RUMBLE_TICK_NS 15000000ull
static jc1_rumble_hold g_gip_rv[DM_PLAYERS];   // each player's vibration, from the haptics queue
static os_unfair_lock g_gip_rv_lock = OS_UNFAIR_LOCK_INIT;
static dispatch_source_t g_gip_rumble_timer; static int g_gip_ticking, g_gip_exit_registered;
static __attribute__((unused)) int dm_gip_rumbles(const gip_pad *d) { return d->out != NULL && !d->gone; }
// The sink for a player whose pad this is (dm_haptics_apple_set_sink); called on the haptics queue, it only notes the state
static __attribute__((unused)) void dm_gip_rumble(const dm_haptic_state *st) {
    if (!st || st->player < 0 || st->player >= DM_PLAYERS) return;
    os_unfair_lock_lock(&g_gip_rv_lock); jc1_rumble_set(&g_gip_rv[st->player], st->motor); os_unfair_lock_unlock(&g_gip_rv_lock);
}
static __attribute__((unused)) void dm_gip_rumble_clear_all(void) { os_unfair_lock_lock(&g_gip_rv_lock); memset(g_gip_rv, 0, sizeof g_gip_rv); os_unfair_lock_unlock(&g_gip_rv_lock); }
// A packet that was not taken leaves the motors as they were, and a pad turns them until it is told otherwise. So it is told again, after 1, 2, 4 ... 64 ticks (15 ms to 1 s), GIP_RUMBLE_TRIES times in all
// (some 7 s); a new value from the game starts over. After that it stays unsure, for the exit
enum { GIP_RUMBLE_TRIES = 12, GIP_RUMBLE_REST = 6 };
static void gip_rumble_missed(gip_pad *d) { d->unsure = 1; d->rest = 1 << (d->tries < GIP_RUMBLE_REST ? d->tries : GIP_RUMBLE_REST); d->tries++; }   // under g_gip_lock
static int gip_rumble_unsettled(const gip_pad *d) { return d->motor[0] || d->motor[1] || d->buzzing || d->unsure; }   // its motors may turn
static void gip_rumble_sync(void) {   // main thread, never with g_gip_lock held (it does not nest): the timer runs while a pad that rumbles has a player, still turns, or may
    int any = 0; os_unfair_lock_lock(&g_gip_lock);   // (an exit() on another thread stills the motors meanwhile)
    for (gip_pad *d = g_gippads; d; d = d->next) any |= dm_gip_rumbles(d) && (d->player >= 0 || (gip_rumble_unsettled(d) && d->tries < GIP_RUMBLE_TRIES));
    os_unfair_lock_unlock(&g_gip_lock);
    if (!g_gip_rumble_timer || any == g_gip_ticking) return;
    g_gip_ticking = any;
    if (any) dispatch_resume(g_gip_rumble_timer); else dispatch_suspend(g_gip_rumble_timer);
}
static size_t gip_rumble_packet(gip_pad *d, uint8_t out[GIP_PACKET_MAX]) { return d->xusb ? pad_xusb_rumble(d->motor[0], d->motor[1], out) : pad_gip_rumble(&d->st, 0, 0, d->motor[0], d->motor[1], out); }
static uint8_t gip_motor(float a, int max) { return !(a > 0.f) ? 0 : a >= 1.f ? (uint8_t)max : (uint8_t)(a * (float)max + 0.5f); }
// These pads turn their motors by themselves until they are told otherwise, so at exit they are told. An interrupt pipe takes no timeout (IOUSBHostPipe.h), and nothing completes on the main queue
// any more: the packets are queued, and given the few milliseconds the cable needs
#ifndef GIP_EXIT_WAIT_US
#define GIP_EXIT_WAIT_US 25000
#endif
static void gip_rumble_told(gip_pad *d, IOReturn st) {   // main queue: a rumble packet went out, or did not
    int again = 0;
    os_unfair_lock_lock(&g_gip_lock);
    d->buzzing = 0;
    if (st == kIOReturnSuccess) d->unsure = d->tries = d->rest = 0; else if (!d->gone) { gip_rumble_missed(d); again = 1; }
    os_unfair_lock_unlock(&g_gip_lock);
    if (!again) return;
    if (d->tries == GIP_RUMBLE_TRIES) LOG("[RED] %s pad '%s': it did not take its rumble %d times", d->xusb ? "Xbox 360" : "Xbox One", d->name, d->tries);
    // Whatever went wrong, the pipe takes nothing until it is cleared (gip_revive)
    if (d->out && st != kIOReturnAborted && st != kIOReturnNoDevice && st != kIOReturnNotAttached) [(__bridge IOUSBHostPipe *)d->out clearStallWithError:nil];
    gip_rumble_sync();   // a pad without a player: its timer rests otherwise
}
// Any thread. The pads are the main thread's: what is needed of them is copied under the lock, with the pipes kept alive, and no pad is looked at after that
static void gip_rumble_exit(void) {
    struct { void *out; size_t n; uint8_t p[GIP_PACKET_MAX]; } stop[DM_PLAYERS * 2]; int n = 0, sent = 0;
    os_unfair_lock_lock(&g_gip_lock);
    g_gip_exiting = 1;
    for (gip_pad *d = g_gippads; d && n < (int)(sizeof stop / sizeof *stop); d = d->next) if (dm_gip_rumbles(d) && gip_rumble_unsettled(d)) {
        d->motor[0] = d->motor[1] = 0; d->unsure = 0;
        stop[n].n = gip_rumble_packet(d, stop[n].p); stop[n++].out = (void *)CFRetain(d->out);
    }
    os_unfair_lock_unlock(&g_gip_lock);
    for (int i = 0; i < n; i++) {
        IOUSBHostPipe *out = CFBridgingRelease(stop[i].out); NSMutableData *buf = [NSMutableData dataWithBytes:stop[i].p length:stop[i].n];
        for (int k = 0; k < 3; k++) {   // (one that is halted takes it once it is cleared; one that was pulled out never does)
            if ([out enqueueIORequestWithData:buf completionTimeout:0 error:nil completionHandler:^(IOReturn st, NSUInteger done) { (void)buf; (void)st; (void)done; }]) { sent++; break; }
            if (![out clearStallWithError:nil]) break;
        }
    }
    if (sent) usleep(GIP_EXIT_WAIT_US);
}
// Every 15 ms: a pad whose motors are to change gets one packet, never a second while one is on its way (the next tick then sends the newest). The strong left motor plays the low band, the weak
// right one the high band, each the stronger of the game's two
static void gip_rumble_tick(void) {
    dm_vibration m[DM_PLAYERS][2]; uint32_t taken = 0; int first = 0;
    os_unfair_lock_lock(&g_gip_lock);   // (a request that is queued never completes before this returns: that is the main queue's)
    for (gip_pad *d = g_gippads; d && !g_gip_exiting; d = d->next) {
        if (d->rest > 0) d->rest--;
        if (!dm_gip_rumbles(d) || d->buzzing) continue;
        const int p = d->player, max = d->xusb ? 255 : GIP_MOTOR_MAX; uint8_t v[2] = {0, 0};
        if (p >= 0 && p < DM_PLAYERS) {
            if (!(taken >> p & 1)) { taken |= 1u << p; os_unfair_lock_lock(&g_gip_rv_lock); jc1_rumble_take(&g_gip_rv[p], m[p]); os_unfair_lock_unlock(&g_gip_rv_lock); }
            v[0] = gip_motor(fmaxf(m[p][0].amplitude_low, m[p][1].amplitude_low), max); v[1] = gip_motor(fmaxf(m[p][0].amplitude_high, m[p][1].amplitude_high), max);
        }
        if (memcmp(v, d->motor, sizeof v)) d->tries = d->rest = 0; else if (!d->unsure || d->rest || d->tries >= GIP_RUMBLE_TRIES) continue;
        uint8_t out[GIP_PACKET_MAX]; memcpy(d->motor, v, sizeof v); d->unsure = 1; first = 1;
        if (gip_send_then(d, out, gip_rumble_packet(d, out), 1)) d->buzzing = 1; else gip_rumble_missed(d);
    }
    os_unfair_lock_unlock(&g_gip_lock);
    if (first && !g_gip_exit_registered) { g_gip_exit_registered = 1; atexit(gip_rumble_exit); }
    gip_rumble_sync();
}
// The pad's player (0-based, -1: none yet, or no longer). Cheap to call at every report: something is sent only when it changes
static __attribute__((unused)) void dm_gip_lights(gip_pad *d, int player) {
    if (d->player != player) { d->player = player; gip_rumble_sync(); }
    if (!d->xusb || d->led == player || !dm_gip_rumbles(d)) return;
    uint8_t p[XUSB_LED_LEN]; size_t n = pad_xusb_led(player, p);
    if (gip_send_then(d, p, n, 0)) d->led = player;
}
static void gip_close(gip_pad *d) {
    d->gone = 1;
    IOUSBHostInterface *intf = d->intf ? CFBridgingRelease(d->intf) : nil; IOUSBHostDevice *dev = d->dev ? CFBridgingRelease(d->dev) : nil;
    for (int k = 0; k < GIP_READS; k++) if (d->in_buf[k]) { CFBridgingRelease(d->in_buf[k]); d->in_buf[k] = NULL; }
    if (d->in) CFBridgingRelease(d->in);
    if (d->out) CFBridgingRelease(d->out);
    d->dev = d->intf = d->in = d->out = NULL;
    [intf destroy]; [dev destroy];
}
static void gip_remove(gip_pad *d) {
    gip_pad **link = &g_gippads; while (*link && *link != d) link = &(*link)->next;
    if (!*link) return;   // removed already
    os_unfair_lock_lock(&g_gip_lock); *link = d->next; d->gone = 1; os_unfair_lock_unlock(&g_gip_lock);   // from here on an exit() on another thread does not see it; only then is anything of it let go
    d->pending++;   // keep d alive if destroy completes pending requests synchronously
    gippad_detach(d);
    gip_close(d); gip_done(d); gip_rumble_sync();
}
// A read failed. Whatever the error (a stall, static on the cable), the pipe is halted until it is cleared; a pad that is still there goes on after that. Pulled out, the clearing fails too. 1: read on
#define GIP_STALLS 5
static int gip_revive(gip_pad *d, IOReturn st) {
    if (st == kIOReturnAborted || st == kIOReturnNoDevice || st == kIOReturnNotAttached || ++d->stalls > GIP_STALLS) return 0;
    NSError *err = nil; if (![(__bridge IOUSBHostPipe *)d->in clearStallWithError:&err]) return 0;
    LOG("controller '%s' (USB, %s): a read failed (IOReturn 0x%x), its pipe is cleared and it goes on", d->name, d->xusb ? "Xbox 360" : "Xbox One", st); d->round++; return 1;
}
static int gip_listen(gip_pad *d, int k) {   // queues read k; 0: it cannot be, and the pad is removed (and freed, unless a request of its is still out)
    if (d->gone || !d->in || !d->in_buf[k]) return 0;
    IOUSBHostPipe *in = (__bridge IOUSBHostPipe *)d->in; NSMutableData *buf = (__bridge NSMutableData *)d->in_buf[k]; NSError *err = nil; const unsigned round = d->round;
    if (![in enqueueIORequestWithData:buf completionTimeout:0 error:&err completionHandler:^(IOReturn st, NSUInteger n) {
            if (d->gone) { gip_done(d); return; }
            uint64_t at = now_ns();
            if (st != kIOReturnSuccess && (round != d->round || gip_revive(d, st))) { gip_listen(d, k); gip_done(d); return; }   // (clearing the pipe sends the other reads back too)
            if (st != kIOReturnSuccess) { LOG("controller '%s' (USB, %s): reading stopped (IOReturn 0x%x)", d->name, d->xusb ? "Xbox 360" : "Xbox One", st); gip_remove(d); gip_done(d); return; }
            d->stalls = 0; const uint8_t *r = buf.bytes; dm_lat_arrived(at, LAT_USB);
            if (d->xusb) {
                if (pad_xusb_decode(&d->xst, r, n)) {
                    d->st.buttons = d->xst.buttons; memcpy(d->st.s, d->xst.s, sizeof d->st.s); d->st.guide = d->xst.guide; d->st.heard = d->xst.heard;
                    if (g_xusb_log) LOG("[xusb] %s (%04x:%04x): buttons 0x%llx sticks (%d,%d) (%d,%d)", d->name, d->vid, d->pid,
                        (unsigned long long)d->st.buttons, d->st.s[0], d->st.s[1], d->st.s[2], d->st.s[3]);
                    gippad_read(d);
                }
            } else {
                uint8_t ack[GIP_PACKET_MAX]; size_t ack_len;
                if (g_gip_log && n && r[0] != GIP_CMD_INPUT) LOG("[gip] %s: packet 0x%02x, %lu bytes", d->name, r[0], (unsigned long)n);
                int act = pad_gip_decode(&d->st, r, n, ack, &ack_len);
                if (ack_len) gip_send(d, ack, ack_len);
                if (act == 2) { LOG("controller '%s' (USB, Xbox One) announced itself again: started again", d->name);
                    os_unfair_lock_lock(&g_gip_lock); pad_gip_reset(&d->st); d->motor[0] = d->motor[1] = 0; d->unsure = d->buzzing; d->tries = d->rest = 0; os_unfair_lock_unlock(&g_gip_lock);
                    gippad_read(d); gip_send_init(d); }
                if (act == 1) gippad_read(d);
            }
            dm_lat_arrived(0, 0);
            gip_listen(d, k);   // before gip_done: the pad stays allocated while a read is queued
            gip_done(d); }]) {
        LOG("[RED] %s pad '%s': cannot read its reports (%s)", d->xusb ? "Xbox 360" : "Xbox One", d->name, err.localizedDescription.UTF8String);
        gip_remove(d); return 0;
    }
    d->pending++; return 1;
}
// Whether a driver has the device already. macOS's own Xbox driver puts a service of its own on the device (XboxUSBDevice) and its HID driver on the controller interface;
// interfaces with nothing but user clients on them are a configuration without a driver, as an earlier run of this host leaves the pad (it stays configured after the process ends)
static int gip_has_driver(io_registry_entry_t s, int depth) {
    io_iterator_t it; if (IORegistryEntryGetChildIterator(s, kIOServicePlane, &it) != KERN_SUCCESS) return 1;
    int claimed = 0; io_object_t c;
    while (!claimed && (c = IOIteratorNext(it))) {
        if (IOObjectConformsTo(c, "IOUserClient")) {}
        else if (!depth && IOObjectConformsTo(c, "IOUSBHostInterface")) claimed = gip_has_driver(c, 1);
        else claimed = 1;
        IOObjectRelease(c);
    }
    IOObjectRelease(it); return claimed;
}
static int gip_claimed(io_service_t s) { return gip_has_driver(s, 0); }
static int gip_int_prop(io_service_t s, CFStringRef key) { NSNumber *n = CFBridgingRelease(IORegistryEntryCreateCFProperty(s, key, kCFAllocatorDefault, 0)); return n.intValue; }
// Returns GIP_MODE_GIP or GIP_MODE_XUSB when the interface matches an enabled protocol, 0 otherwise.
static unsigned gip_if_proto(unsigned modes, int cls, int sub, int pro) {
    if ((modes & GIP_MODE_GIP) && cls == GIP_IF_CLASS && sub == GIP_IF_SUBCLASS && pro == GIP_IF_PROTOCOL) return GIP_MODE_GIP;
    if ((modes & GIP_MODE_XUSB) && pad_xusb_interface_ok(cls, sub, pro)) return GIP_MODE_XUSB;
    return 0;
}
static unsigned gip_config_proto(const IOUSBConfigurationDescriptor *cd, unsigned modes) {
    const IOUSBInterfaceDescriptor *id = NULL;
    while ((id = IOUSBGetNextInterfaceDescriptor(cd, (const IOUSBDescriptorHeader *)id))) {
        unsigned p = gip_if_proto(modes, id->bInterfaceClass, id->bInterfaceSubClass, id->bInterfaceProtocol);
        if (p) return p;
    }
    return 0;
}
static const char *gip_mode_kind(unsigned modes) {
    unsigned p = modes & (GIP_MODE_GIP | GIP_MODE_XUSB);
    return p == GIP_MODE_GIP ? "Xbox One" : p == GIP_MODE_XUSB ? "Xbox 360" : "Xbox USB";
}
static int gip_mode_log(unsigned modes) {
    return ((modes & GIP_MODE_GIP) && g_gip_log) || ((modes & GIP_MODE_XUSB) && g_xusb_log);
}
// Finds and opens the controller interface (GIP: ff/47/d0 with IN + OUT interrupt pipes; XUSB: ff/5d/01 with IN interrupt pipe). Returns its read buffer size, or 0 if none is ready.
static NSUInteger gip_open_interface(IOUSBHostDevice *dev, gip_pad *d, unsigned modes, int *any_if, NSError **err_out) {
    *any_if = 0;
    io_iterator_t it; if (IORegistryEntryGetChildIterator(dev.ioService, kIOServicePlane, &it) != KERN_SUCCESS) return 0;
    NSUInteger in_cap = 0; io_object_t c;
    while (!in_cap && (c = IOIteratorNext(it))) {
        if (!IOObjectConformsTo(c, "IOUSBHostInterface")) { IOObjectRelease(c); continue; }
        (*any_if)++;
        int cls = gip_int_prop(c, CFSTR("bInterfaceClass")), sub = gip_int_prop(c, CFSTR("bInterfaceSubClass")), pro = gip_int_prop(c, CFSTR("bInterfaceProtocol"));
        unsigned proto = gip_if_proto(modes, cls, sub, pro);
        if (!proto) { IOObjectRelease(c); continue; }
        NSError *err = nil;
        IOUSBHostInterface *intf = [[IOUSBHostInterface alloc] initWithIOService:c options:IOUSBHostObjectInitOptionsNone queue:dispatch_get_main_queue() error:&err interestHandler:nil];
        IOObjectRelease(c);
        if (!intf) { if (err_out && !*err_out) *err_out = err; continue; }
        const IOUSBInterfaceDescriptor *id0 = intf.interfaceDescriptor;
        if (!id0 || !(proto = gip_if_proto(modes, id0->bInterfaceClass, id0->bInterfaceSubClass, id0->bInterfaceProtocol))) { [intf destroy]; continue; }
        int xusb = proto == GIP_MODE_XUSB;
        IOUSBHostPipe *in_p = nil, *out_p = nil; NSUInteger cap = 64;
        for (const IOUSBDescriptorHeader *h = NULL; (h = IOUSBGetNextAssociatedDescriptorWithType(intf.configurationDescriptor, (const IOUSBDescriptorHeader *)id0, h, kIOUSBDescriptorTypeEndpoint));) {
            const IOUSBEndpointDescriptor *ep = (const IOUSBEndpointDescriptor *)h;
            if ((ep->bmAttributes & 3) != kIOUSBEndpointTypeInterrupt) continue;
            int is_in = (ep->bEndpointAddress & 0x80) != 0;
            if ((is_in && in_p) || (!is_in && out_p)) continue;
            IOUSBHostPipe *p = [intf copyPipeWithAddress:ep->bEndpointAddress error:&err];
            if (p) {
                if (is_in) { in_p = p; NSUInteger mps = ep->wMaxPacketSize & 0x7ff; if (mps > cap) cap = mps; }
                else out_p = p;
            }
        }
        if (!in_p || (!xusb && !out_p)) {
            if (err_out && !*err_out) *err_out = err;
            [intf destroy]; continue;
        }
        d->xusb = xusb;
        d->intf = (void *)CFBridgingRetain(intf);
        d->in = (void *)CFBridgingRetain(in_p);
        if (out_p) d->out = (void *)CFBridgingRetain(out_p);
        in_cap = cap;
    }
    IOObjectRelease(it);
    return in_cap;
}
// The device, GIPPAD_WAIT after it appeared: opened, configured once if unconfigured and holding a matching interface, and started unless a driver has it
static void gip_open(uint64_t entry, unsigned modes, int tries, int configured) {
    for (gip_pad *o = g_gippads; o; o = o->next) if (o->entry == entry) return;
    io_service_t s = IOServiceGetMatchingService(kIOMainPortDefault, IORegistryEntryIDMatching(entry)); if (!s) return;   // unplugged meanwhile
    if (gip_claimed(s)) { IOObjectRelease(s); return; }   // GameController reads it (macOS's Xbox driver)
    gip_pad *d = calloc(1, sizeof *d); if (!d) { IOObjectRelease(s); LOG("[RED] Xbox USB pad: cannot allocate its state"); return; }
    const char *kind = gip_mode_kind(modes);
    d->player = -1; d->led = -2;
    d->entry = entry; d->vid = gip_int_prop(s, CFSTR("idVendor")); d->pid = gip_int_prop(s, CFSTR("idProduct"));
    NSString *name = CFBridgingRelease(IORegistryEntryCreateCFProperty(s, CFSTR("USB Product Name"), kCFAllocatorDefault, 0));
    int has_name = name.UTF8String != NULL;
    snprintf(d->name, sizeof d->name, "%s", has_name ? name.UTF8String : (modes == GIP_MODE_GIP ? "Xbox One controller" : "Xbox USB controller"));
    NSError *err = nil;
    IOUSBHostDevice *dev = [[IOUSBHostDevice alloc] initWithIOService:s options:IOUSBHostObjectInitOptionsNone queue:dispatch_get_main_queue() error:&err
        interestHandler:^(IOUSBHostObject *o, uint32_t type, void *arg) { (void)o; (void)arg;
            if (type == kIOMessageServiceIsTerminated) dispatch_async(dispatch_get_main_queue(), ^{   // by its registry entry: the pad may be freed already
                for (gip_pad *p = g_gippads; p; p = p->next) if (p->entry == entry) { LOG("controller '%s' (USB, %s) unplugged", p->name, p->xusb ? "Xbox 360" : "Xbox One"); gip_remove(p); return; } }); }];
    IOObjectRelease(s);
    if (!dev) { LOG("[RED] %s pad '%s' (%04x:%04x): cannot open it (%s)", kind, d->name, d->vid, d->pid, err.localizedDescription.UTF8String); free(d); return; }
    d->dev = (void *)CFBridgingRetain(dev);
    int any_if = 0; NSUInteger in_cap = gip_open_interface(dev, d, modes, &any_if, &err);
    if (!any_if && !configured) {   // configure once; calling configureWithValue: again tears down interfaces still registering
        const IOUSBConfigurationDescriptor *cd = [dev configurationDescriptorWithIndex:0 error:nil];
        unsigned cfg_proto = cd ? gip_config_proto(cd, modes) : 0;
        if (!cfg_proto && (cd || (modes & GIP_MODE_FF))) {
            if (gip_mode_log(modes)) LOG("controller '%s' (%04x:%04x): no %s interface in configuration, not configured", d->name, d->vid, d->pid, kind);
            gip_close(d); free(d); return;
        }
        if (cfg_proto) { kind = gip_mode_kind(cfg_proto); modes = cfg_proto | (modes & GIP_MODE_FF); }
        NSUInteger cfg_val = cd ? cd->bConfigurationValue : 1;
        if (![dev configureWithValue:cfg_val matchInterfaces:NO error:&err]) {
            LOG("[RED] %s pad '%s': cannot configure it (%s)", kind, d->name, err.localizedDescription.UTF8String); gip_close(d); free(d); return;
        }
        configured = 1;
        in_cap = gip_open_interface(dev, d, modes, &any_if, &err);
    }
    if (!in_cap) {
        if (any_if) {
            if (err) LOG("[RED] %s pad '%s': cannot open its interface (%s)", kind, d->name, err.localizedDescription.UTF8String);
            else if (!(modes & GIP_MODE_FF) || gip_mode_log(modes)) LOG("controller '%s' (%04x:%04x): no usable %s interface, not read", d->name, d->vid, d->pid, kind);
        }
        gip_close(d); free(d);
        if (!any_if) {   // the interface is registered a moment after the configuration
            if (tries > 1) dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 10), dispatch_get_main_queue(), ^{ gip_open(entry, modes, tries - 1, configured); });
            else LOG("[RED] %s pad: its interface did not appear after the configuration", kind);
        }
        return;
    }
    kind = d->xusb ? "Xbox 360" : "Xbox One";
    if (!has_name) snprintf(d->name, sizeof d->name, "%s controller", kind);
    int bufs = 0; for (NSMutableData *b; bufs < GIP_READS && (b = [(__bridge IOUSBHostInterface *)d->intf ioDataWithCapacity:in_cap error:&err]); bufs++) d->in_buf[bufs] = (void *)CFBridgingRetain(b);
    if (!bufs) { LOG("[RED] %s pad '%s': cannot allocate its read buffer (%s)", kind, d->name, err.localizedDescription.UTF8String); gip_close(d); free(d); return; }
    os_unfair_lock_lock(&g_gip_lock); d->next = g_gippads; g_gippads = d; os_unfair_lock_unlock(&g_gip_lock);
    LOG("controller '%s' (USB, %s, %04x:%04x): no macOS driver has it: read here", d->name, kind, d->vid, d->pid);
    if (!d->xusb) gip_send_init(d);
    gippad_attach(d);
    for (int k = 0; k < bufs && gip_listen(d, k); k++) {}
}
static void gip_matched(void *ctx, io_iterator_t it) {
    unsigned modes = (unsigned)(uintptr_t)ctx; io_object_t s;
    while ((s = IOIteratorNext(it))) {
        uint64_t entry = 0; IORegistryEntryGetRegistryEntryID(s, &entry); IOObjectRelease(s);
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(GIPPAD_WAIT * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{ gip_open(entry, modes, 10, 0); });
    }
}
static int gip_watch(unsigned modes, int cls, int sub, int pro, io_iterator_t *iter) {
    // By property match: +[IOUSBHostDevice createMatchingDictionary…] gives the keys a driver personality matches on, which IOServiceAddMatchingNotification does not find a device by
    NSDictionary *props = @{@"bDeviceClass": @(cls), @"bDeviceSubClass": @(sub), @"bDeviceProtocol": @(pro)};
    CFDictionaryRef match = (__bridge_retained CFDictionaryRef)@{@kIOProviderClassKey: @"IOUSBHostDevice", @kIOPropertyMatchKey: props};
    if (IOServiceAddMatchingNotification(g_gip_port, kIOFirstMatchNotification, match, gip_matched, (void *)(uintptr_t)modes, iter) != KERN_SUCCESS) return 0;
    gip_matched((void *)(uintptr_t)modes, *iter);   // the pads connected already, and arms the notification
    return 1;
}
static void gippad_start(void) {
    const char *e = getenv("DM_GIP_PADS"); int gip_on = !(e && !atoi(e));
    e = getenv("DM_XUSB"); int xusb_on = !(e && !atoi(e));
    e = getenv("DM_GIP_LOG"); g_gip_log = e && atoi(e);
    e = getenv("DM_XUSB_LOG"); g_xusb_log = e && atoi(e);
    if (!gip_on && !xusb_on) return;
    g_gip_port = IONotificationPortCreate(kIOMainPortDefault); if (!g_gip_port) return;
    IONotificationPortSetDispatchQueue(g_gip_port, dispatch_get_main_queue());
    if (!g_gip_rumble_timer) {   // resumed while there is something to do (gip_rumble_sync)
        g_gip_rumble_timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
        dispatch_source_set_timer(g_gip_rumble_timer, dispatch_time(DISPATCH_TIME_NOW, (int64_t)GIP_RUMBLE_TICK_NS), GIP_RUMBLE_TICK_NS, 1000000);
        dispatch_source_set_event_handler(g_gip_rumble_timer, ^{ gip_rumble_tick(); });
    }
    int ok = 0;
    if (gip_on) {
        if (gip_watch(GIP_MODE_GIP, GIP_IF_CLASS, GIP_IF_SUBCLASS, GIP_IF_PROTOCOL, &g_gip_iter)) ok = 1;
        else LOG("[RED] Xbox One pads: cannot watch USB devices; only GameController controllers are read");
    }
    unsigned ff_modes = (gip_on ? GIP_MODE_GIP : 0) | (xusb_on ? GIP_MODE_XUSB : 0) | GIP_MODE_FF;
    if (gip_watch(ff_modes, XUSB_DEV_CLASS, XUSB_DEV_SUBCLASS, XUSB_DEV_PROTOCOL, &g_ff_iter)) ok = 1;
    else LOG("[RED] %s pads: cannot watch vendor-specific USB devices; only GameController controllers are read", gip_mode_kind(ff_modes));
    if (!ok) { IONotificationPortDestroy(g_gip_port); g_gip_port = NULL; }
}
