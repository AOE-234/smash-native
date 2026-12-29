// Mac: which of two identical controllers is whose, for the rumble. A DualShock 4, Switch Pro, 8BitDo Ultimate 2, Stadia or Luna controller rumbles through its HID device, and with two of a kind GameController
// does not say which device is which player's. A button pressed on one is seen on both sides at the same moment, which settles it (haptics_apple.m). GameController's side comes from pad_gc_mac.h; the device's
// side comes from here: while a player waits to be told apart, and only then, the devices of a model there are two of are read as well, for nothing but "a button went down". Main thread.
// Devices of their own (independent), so nothing here touches how the other readers have them open. A device that is also a keyboard or a mouse is read only if macOS already allows that: no question is asked
// for this. front_mac.m: padpress_start() once, then padpress_sync() a few times a second.
#pragma once
#import <Foundation/Foundation.h>
#import <IOKit/hid/IOHIDLib.h>
#import <IOKit/hidsystem/IOHIDLib.h>   // IOHIDCheckAccess
#include <stdlib.h>
#include "haptics_apple.h"
#include "pad_pro.h"

static const struct { uint16_t vid, pid; uint8_t model; } g_padpress_ids[] = {   // haptics_apple.m's hid_specs
    {0x054c, 0x05c4, 0}, {0x054c, 0x09cc, 0}, {0x054c, 0x0ba0, 0}, {0x057e, 0x2009, 1}, {0x2dc8, 0x6012, 2}, {0x18d1, 0x9400, 3}, {0x0171, 0x0419, 4}};
enum { PADPRESS_DS4, PADPRESS_PRO, PADPRESS_MODELS = 5 };   // these two are read by their reports: over Bluetooth theirs are not in the descriptor. The others by their elements
static int padpress_model(int vid, int pid) { for (size_t i = 0; i < sizeof g_padpress_ids / sizeof *g_padpress_ids; i++) if (g_padpress_ids[i].vid == vid && g_padpress_ids[i].pid == pid) return g_padpress_ids[i].model; return -1; }
static uint32_t padpress_hat(int v) { static const uint8_t to[8] = {1, 3, 2, 6, 4, 12, 8, 9}; return v >= 0 && v < 8 ? to[v] : 0; }   // up, right, down, left
// The buttons a report says are down, a bit each; 0 if it says nothing of buttons. The PlayStation and Home buttons and the DualShock's report counter are left out: GameController's side does not count them either
static int padpress_report(int model, const uint8_t *r, size_t n, uint64_t *m) {
    if (model == PADPRESS_DS4 && n >= 1) {
        const size_t at = r[0] == 0x01 ? 5 : r[0] == 0x11 ? 7 : 0; if (!at || n < at + 2) return 0;
        *m = padpress_hat(r[at] & 15) | (uint64_t)(r[at] >> 4) << 4 | (uint64_t)r[at + 1] << 8; return 1;
    }
    if (model == PADPRESS_PRO && n >= 6 && r[0] == 0x30) { *m = pad_pro_buttons(r); return 1; }
    if (model == PADPRESS_PRO && n >= 4 && r[0] == 0x3f) { *m = padpress_hat(r[3] & 15) | (uint64_t)r[1] << 8 | (uint64_t)(r[2] & 15) << 16; return 1; }
    return 0;
}
typedef struct padpress { struct padpress *next; IOHIDDeviceRef hid; uint64_t entry, m; int model, open, seen, refused; uint8_t report[128]; } padpress;
static padpress *g_padpress;
static IOHIDManagerRef g_padpress_manager;
static void padpress_note(padpress *d, uint64_t m) {   // the first report only says what is held already
    const uint64_t fresh = d->seen ? m & ~d->m : 0; d->m = m; d->seen = 1;
    if (fresh) dm_haptics_apple_hid_pressed(d->entry);
}
static void padpress_report_in(void *ctx, IOReturn result, void *sender, IOHIDReportType type, uint32_t rid, uint8_t *r, CFIndex n) {
    (void)sender; (void)type; (void)rid; padpress *d = ctx; uint64_t m;
    if (result == kIOReturnSuccess && n > 0 && padpress_report(d->model, r, (size_t)n, &m)) padpress_note(d, m);
}
static void padpress_value_in(void *ctx, IOReturn result, void *sender, IOHIDValueRef v) {   // only what changed is reported
    (void)sender; padpress *d = ctx; if (result != kIOReturnSuccess) return;
    IOHIDElementRef e = IOHIDValueGetElement(v); const uint32_t page = IOHIDElementGetUsagePage(e), use = IOHIDElementGetUsage(e); const CFIndex is = IOHIDValueGetLength(v) <= 8 ? IOHIDValueGetIntegerValue(v) : 0;
    d->seen = 1;
    if (page == kHIDPage_Button && use >= 1 && use <= 32) padpress_note(d, is ? d->m | 16ull << use : d->m & ~(16ull << use));
    else if (page == kHIDPage_GenericDesktop && use == kHIDUsage_GD_Hatswitch) padpress_note(d, (d->m & ~15ull) | padpress_hat((int)(is - IOHIDElementGetLogicalMin(e))));
}
static void padpress_shut(padpress *d) {
    if (!d->open) return;
    d->open = 0;
    // Taken back by its context: IOKit compares nothing else (__IOHIDDeviceCallbackBaseDataIsEqual, for both kinds), so with NULL there the callback would stay, with d in it after d is freed
    if (d->model <= PADPRESS_PRO) IOHIDDeviceRegisterInputReportCallback(d->hid, d->report, sizeof d->report, NULL, d); else IOHIDDeviceRegisterInputValueCallback(d->hid, NULL, d);
    IOHIDDeviceUnscheduleFromRunLoop(d->hid, CFRunLoopGetMain(), kCFRunLoopCommonModes); IOHIDDeviceClose(d->hid, kIOHIDOptionsTypeNone);
}
static void padpress_read(padpress *d) {
    if (d->open || d->refused) return;
    if ((IOHIDDeviceConformsTo(d->hid, kHIDPage_GenericDesktop, kHIDUsage_GD_Keyboard) || IOHIDDeviceConformsTo(d->hid, kHIDPage_GenericDesktop, kHIDUsage_GD_Mouse)) && IOHIDCheckAccess(kIOHIDRequestTypeListenEvent) != kIOHIDAccessTypeGranted) { d->refused = 1; return; }
    if (IOHIDDeviceOpen(d->hid, kIOHIDOptionsTypeNone) != kIOReturnSuccess) { d->refused = 1; return; }   // not asked again: its player keeps Core Haptics, as without this file
    d->open = 1; d->seen = 0; d->m = 0;
    if (d->model <= PADPRESS_PRO) IOHIDDeviceRegisterInputReportCallback(d->hid, d->report, sizeof d->report, padpress_report_in, d); else IOHIDDeviceRegisterInputValueCallback(d->hid, padpress_value_in, d);
    IOHIDDeviceScheduleWithRunLoop(d->hid, CFRunLoopGetMain(), kCFRunLoopCommonModes);
}
static void padpress_sync(void) {   // reads the devices that matter now, and leaves the others alone
    if (!g_padpress) return;
    int n[PADPRESS_MODELS] = {0}; const int pairing = dm_haptics_apple_pairing();
    for (padpress *d = g_padpress; d; d = d->next) n[d->model]++;
    for (padpress *d = g_padpress; d; d = d->next) if (pairing && n[d->model] > 1) padpress_read(d); else padpress_shut(d);
}
static void padpress_add(IOHIDDeviceRef hid, uint64_t entry, int model) {
    for (padpress *d = g_padpress; d; d = d->next) if (d->entry == entry) return;
    padpress *d = calloc(1, sizeof *d); if (!d) return;
    d->hid = (IOHIDDeviceRef)CFRetain(hid); d->entry = entry; d->model = model; d->next = g_padpress; g_padpress = d;
}
static void padpress_drop(uint64_t entry, IOHIDDeviceRef hid) {
    for (padpress **at = &g_padpress; *at; at = &(*at)->next) if ((*at)->hid == hid || (entry && (*at)->entry == entry)) { padpress *d = *at; *at = d->next; padpress_shut(d); CFRelease(d->hid); free(d); return; }
}
static uint64_t padpress_entry(IOHIDDeviceRef hid) { uint64_t id = 0; IORegistryEntryGetRegistryEntryID(IOHIDDeviceGetService(hid), &id); return id; }
static void padpress_found(void *ctx, IOReturn result, void *sender, IOHIDDeviceRef hid) {
    (void)ctx; (void)sender; if (result != kIOReturnSuccess || IOHIDDeviceGetProperty(hid, CFSTR(kIOHIDGCSyntheticDeviceKey)) == kCFBooleanTrue) return;
    const int model = padpress_model([(__bridge NSNumber *)IOHIDDeviceGetProperty(hid, CFSTR(kIOHIDVendorIDKey)) intValue], [(__bridge NSNumber *)IOHIDDeviceGetProperty(hid, CFSTR(kIOHIDProductIDKey)) intValue]);
    if (model < 0 || !(IOHIDDeviceConformsTo(hid, kHIDPage_GenericDesktop, kHIDUsage_GD_GamePad) || IOHIDDeviceConformsTo(hid, kHIDPage_GenericDesktop, kHIDUsage_GD_Joystick))) return;
    const uint64_t entry = padpress_entry(hid); if (entry) padpress_add(hid, entry, model);
    padpress_sync();
}
static void padpress_gone(void *ctx, IOReturn result, void *sender, IOHIDDeviceRef hid) { (void)ctx; (void)result; (void)sender; padpress_drop(padpress_entry(hid), hid); padpress_sync(); }
static void padpress_start(void) {
    if (g_padpress_manager) return;
    g_padpress_manager = IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDManagerOptionIndependentDevices); if (!g_padpress_manager) return;
    NSMutableArray *match = [NSMutableArray new];
    for (size_t i = 0; i < sizeof g_padpress_ids / sizeof *g_padpress_ids; i++) [match addObject:@{@kIOHIDVendorIDKey: @(g_padpress_ids[i].vid), @kIOHIDProductIDKey: @(g_padpress_ids[i].pid)}];
    IOHIDManagerSetDeviceMatchingMultiple(g_padpress_manager, (__bridge CFArrayRef)match);
    IOHIDManagerRegisterDeviceMatchingCallback(g_padpress_manager, padpress_found, NULL); IOHIDManagerRegisterDeviceRemovalCallback(g_padpress_manager, padpress_gone, NULL);
    IOHIDManagerScheduleWithRunLoop(g_padpress_manager, CFRunLoopGetMain(), kCFRunLoopCommonModes);
}
