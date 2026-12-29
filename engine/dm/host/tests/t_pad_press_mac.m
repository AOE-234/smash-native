// Telling two identical controllers apart by a button press (pad_press_mac.h), with made-up HID devices: what a report says, press edges only, and the devices read only while a player waits
#import <Foundation/Foundation.h>
#import <IOKit/hid/IOHIDLib.h>
#import <IOKit/hidsystem/IOHIDLib.h>
#include <stdio.h>
static int checks, fails;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)
static int g_opened, g_closed, g_open_fails, g_keyboard, g_access = kIOHIDAccessTypeUnknown;
#define IOHIDDeviceOpen(d, o) (g_open_fails ? kIOReturnNotPermitted : (g_opened++, kIOReturnSuccess))
#define IOHIDDeviceClose(d, o) (g_closed++, kIOReturnSuccess)
#define IOHIDDeviceScheduleWithRunLoop(d, l, m) ((void)0)
#define IOHIDDeviceUnscheduleFromRunLoop(d, l, m) ((void)0)
// The callbacks a device has, as IOKit keeps them: one is taken back (cb NULL) by its context alone, and any other context, NULL among them, takes nothing back
typedef struct { const void *dev, *cb, *ctx; int values; } reg; static reg g_regs[32]; static int g_nregs;
static void reg_set(const void *dev, int values, const void *cb, const void *ctx) {
    int i = 0; while (i < g_nregs && !(g_regs[i].dev == dev && g_regs[i].values == values && g_regs[i].ctx == ctx)) i++;
    if (cb) { CHECK(i < 32); g_regs[i] = (reg){dev, cb, ctx, values}; if (i == g_nregs) g_nregs++; } else if (i < g_nregs) g_regs[i] = g_regs[--g_nregs];
}
static int regs_with(const void *ctx) { int n = 0; for (int i = 0; i < g_nregs; i++) n += g_regs[i].ctx == ctx; return n; }
#define IOHIDDeviceRegisterInputReportCallback(d, r, n, cb, ctx) reg_set(d, 0, (const void *)(cb), ctx)
#define IOHIDDeviceRegisterInputValueCallback(d, cb, ctx) reg_set(d, 1, (const void *)(cb), ctx)
#define IOHIDDeviceConformsTo(d, page, use) ((use) == kHIDUsage_GD_Keyboard && g_keyboard)
#define IOHIDCheckAccess(t) ((IOHIDAccessType)g_access)
#include "../pad_press_mac.h"
static uint64_t g_who[32]; static int g_n, g_pairing;
void dm_haptics_apple_hid_pressed(uint64_t entry) { if (g_n < 32) g_who[g_n++] = entry; }
int dm_haptics_apple_pairing(void) { return g_pairing; }
static IOHIDDeviceRef dev(void) { return (IOHIDDeviceRef)CFBridgingRetain([NSObject new]); }
static padpress *of(uint64_t e) { for (padpress *d = g_padpress; d; d = d->next) if (d->entry == e) return d; return NULL; }

int main(void) { @autoreleasepool {
    CHECK(padpress_model(0x054c, 0x05c4) == 0 && padpress_model(0x054c, 0x0ba0) == 0 && padpress_model(0x057e, 0x2009) == 1 && padpress_model(0x0171, 0x0419) == 4 && padpress_model(0x054c, 0x0ce6) == -1);   // a DualSense rumbles through GameController
    uint64_t m = 99; uint8_t usb[64] = {0x01, 128, 128, 128, 128, 0x08, 0, 0}, bt[78] = {0x11, 0xc0, 0x00, 128, 128, 128, 128, 0x08};
    CHECK(padpress_report(0, usb, 64, &m) && m == 0); usb[7] = 0xfd; CHECK(padpress_report(0, usb, 64, &m) && m == 0);   // the PS button and the counter are not presses
    usb[5] = 0x28; CHECK(padpress_report(0, usb, 64, &m) && m != 0); usb[5] = 0x08; usb[6] = 1; CHECK(padpress_report(0, usb, 10, &m) && m != 0); usb[5] = 0x02; usb[6] = 0; CHECK(padpress_report(0, usb, 10, &m) && m == 2);
    CHECK(padpress_report(0, bt, 78, &m) && m == 0); bt[7] = 0x48; CHECK(padpress_report(0, bt, 78, &m) && m != 0); CHECK(!padpress_report(0, bt, 8, &m) && !padpress_report(0, usb, 6, &m) && !padpress_report(0, usb, 0, &m)); bt[0] = 0x12; CHECK(!padpress_report(0, bt, 78, &m));
    uint8_t pro[64] = {0x30, 1, 0x8e, 0x08, 0, 0}, simple[12] = {0x3f, 0, 0, 8}; CHECK(padpress_report(1, pro, 64, &m) && m == DM_BTN_A); CHECK(padpress_report(1, simple, 12, &m) && m == 0); simple[1] = 2; CHECK(padpress_report(1, simple, 12, &m) && m != 0); simple[1] = 0; simple[2] = 0x10; CHECK(padpress_report(1, simple, 12, &m) && m == 0); pro[0] = 0x21; CHECK(!padpress_report(1, pro, 64, &m));
    IOHIDDeviceRef a = dev(), b = dev(), c = dev();
    // one of a model, or nobody waiting: nothing is opened
    padpress_add(a, 11, 0); padpress_add(a, 11, 0); g_pairing = 1; padpress_sync(); CHECK(!g_opened && g_padpress && !g_padpress->next);
    padpress_add(c, 33, 1); padpress_sync(); CHECK(!g_opened);   // one of each
    padpress_add(b, 22, 0); g_pairing = 0; padpress_sync(); CHECK(!g_opened); g_pairing = 1; padpress_sync(); padpress_sync(); CHECK(g_opened == 2 && of(11)->open && of(22)->open && !of(33)->open);
    CHECK(g_nregs == 2 && regs_with(of(11)) == 1 && regs_with(of(22)) == 1);
    // held at the first report: not a press. Then each press once
    uint8_t r[10] = {1, 0, 0, 0, 0, 0x28, 0, 0}; padpress *A = of(11);
    padpress_report_in(A, kIOReturnSuccess, NULL, kIOHIDReportTypeInput, 1, r, 10); CHECK(g_n == 0); r[5] = 8; padpress_report_in(A, kIOReturnSuccess, NULL, kIOHIDReportTypeInput, 1, r, 10); CHECK(g_n == 0);
    r[5] = 0x28; for (int i = 0; i < 3; i++) padpress_report_in(A, kIOReturnSuccess, NULL, kIOHIDReportTypeInput, 1, r, 10); CHECK(g_n == 1 && g_who[0] == 11);
    r[5] = 0x68; padpress_report_in(A, kIOReturnSuccess, NULL, kIOHIDReportTypeInput, 1, r, 10); CHECK(g_n == 2); r[5] = 8; padpress_report_in(A, kIOReturnError, NULL, kIOHIDReportTypeInput, 1, r, 10); CHECK(A->m != 0);
    // told apart: closed again; needed once more: what was held in between is not a press
    g_pairing = 0; padpress_sync(); CHECK(g_closed == 2 && !of(11)->open && !g_nregs); g_pairing = 1; padpress_sync(); CHECK(g_opened == 4 && !of(11)->seen);
    // one goes: closed, the other is no longer one of two
    const void *freed = of(22); CHECK(regs_with(freed) == 1); padpress_drop(22, b); CHECK(!regs_with(freed)); padpress_sync(); CHECK(!g_nregs); CHECK(g_closed == 4 && !of(22) && !of(11)->open); padpress_drop(99, NULL); CHECK(of(11) && of(33));
    // refused by macOS, or a keyboard too while macOS has not said yes: left alone, and not asked for again
    padpress_drop(11, a); padpress_drop(33, c); CHECK(!g_padpress); const int opened = g_opened; g_open_fails = 1; padpress_add(a, 1, 2); padpress_add(b, 2, 2); padpress_sync(); g_open_fails = 0; padpress_sync(); CHECK(g_opened == opened && of(1)->refused);
    padpress_drop(1, a); padpress_drop(2, b); g_keyboard = 1; padpress_add(a, 1, 2); padpress_add(b, 2, 2); padpress_sync(); CHECK(g_opened == opened && of(1)->refused); padpress_drop(1, a); padpress_drop(2, b); g_access = kIOHIDAccessTypeGranted; padpress_add(a, 1, 2); padpress_add(b, 2, 2); padpress_sync(); CHECK(g_opened == opened + 2);
    // both ways of reading: a pad that is gone and freed is in no callback any more
    CHECK(g_nregs == 2 && g_regs[0].values && g_regs[1].values); freed = of(1); padpress_drop(1, a); CHECK(!regs_with(freed)); freed = of(2); padpress_drop(2, b); CHECK(!regs_with(freed) && !g_nregs); CHECK(!g_padpress && g_opened == g_closed); CFRelease(a); CFRelease(b); CFRelease(c);
    printf("t_pad_press_mac: %d checks, %d failed\n", checks, fails);
} return fails != 0; }
