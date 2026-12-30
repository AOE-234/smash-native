// Mac front end: with DM_WINDOW=1 open a window (CAMetalLayer, for the graphics backend to present frames) + keyboard and controllers → dm_input; the guest runs on a large-stack thread instead and the main thread belongs to AppKit.
// Without DM_WINDOW: run the guest on the current thread with the default application task role (front_role.h).
// The window is fullscreen-capable (the green button and ⌃⌘F); DM_FULLSCREEN=1 starts it that way. ⌘Q quits, and so does a controller's Home button held for 2 s and
// confirmed with A (home_quit.h); Escape leaves full screen (mac_keys.h); the left mouse button is the touchscreen. The controller guide (ctrl_guide.h) opens with the app and from
// the menu bar (⌘G, ⌘?); DM_NO_GUIDE=1 keeps it from opening by itself.
// Key map (Nintendo layout): WASD left stick, arrow keys D-pad (with Shift held: the right stick, for the camera), J=A K=B U=X I=Y, Q=L E=R, Z=ZL C=ZR, F=press left stick G=press right stick, Return=+ Tab=−, [ ]=SL SR, Space=shake the controller;
// DM_KEYMAP moves a function to another key (the right stick too), DM_PAD_MAP changes what a controller's buttons send (input_map.h).
// Controllers: face buttons as on the iPhone, by position (right A, bottom B, top X, left Y) or on a Nintendo pad by its labels (pad_apple.h), shoulders L R, triggers ZL ZR, Menu + Options −, both sticks and their presses.
// Each controller is a player of its own (local co-op): the first one connected is player 1, together with the keyboard, the next player 2, and so on up to 8 (pad_slots.h);
// DM_PAD_MERGE=1 merges every controller into player 1 instead, DM_KBD_PLAYER=own makes the keyboard player 1 on its own, with the controllers from player 2 on,
// DM_KBD_PLAYER=separate lets all keyboards share one player slot claimed on first mapped key press, and DM_KBD_PLAYER=each gives each physical keyboard a player of its own (kbd_hid_mac.h).
#import <Cocoa/Cocoa.h>
#import <ImageIO/ImageIO.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <QuartzCore/CAMetalLayer.h>
#import <Metal/Metal.h>
#import <IOKit/graphics/IOGraphicsTypes.h>
#import <GameController/GameController.h>
#include <dlfcn.h>
#include "dm.h"
#include "front_role.h"
#include "front_mac_present.h"
#include "front_mac_input.h"
#include "latency.h"
#import "front_hdr_apple.h"
#import "front_mac_prefs.h"
#include "dm_input.h"
#include "stick_deadzone.h"
#include "front.h"
#include "hle.h"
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
#include "pad_switch2_usb_mac.h"
#include "pad_press_mac.h"
#include "kbd_hid_mac.h"
static int s2pad_player(s2_pad *d);   // the Switch 2 pads' player slots (below, beside the raw HID pads')
static void s2pad_read(s2_pad *d);
static void (*g_merge_sink)(const dm_haptic_state *);   // DM_PAD_MERGE: where player 1's rumble goes, the pads last used (merge_rumble_to): NULL for GameController's
static void merge_rumble_to(void (*sink)(const dm_haptic_state *));
#include "home_quit.h"
#include "home_quit_mac.h"
#include "ctrl_prompt.h"
#include "swkbd_osk.h"
#include "osk_view_mac.h"
#include "host_dialog_mac.h"
#include "pad_glyph.h"
#include "ctrl_players_mac.h"
#include "ctrl_pair_mac.h"
#include "pad_gone.h"
#include "mac_keys.h"
#include <errno.h>
#include <signal.h>
#include <stdatomic.h>
#include <math.h>
#include <sys/stat.h>
#include <unistd.h>

static CAMetalLayer *g_layer;
static key_map g_keys;         // keyboard bindings (DM_KEYMAP, input_map.h)
static key_state g_key_state;  // per-physical-key held state (input_map.h)
static uint8_t g_ui_down[256]; // the keys pressed since a box over the game opened (ui_key): one held from before does not repeat into it
static front_mac_input g_in = {.key = 1, .kbd_on = 1, .pad_on = 1};   // main thread: keyboard/mouse vs. controller routing across focus, minimize and modals (front_mac_input.h)
static int g_focus_keep;   // keep Horizon FocusState InFocus when the window resigns key

void *front_metal_layer(void) { return (__bridge void *)g_layer; }
static _Atomic int g_screen_fps;   // the window's screen's maximumFramesPerSecond, kept up to date when the window moves to another screen
static _Atomic int g_screen_native_fps;   // the screen's own rate before front_screen_match temporarily switched it in fullscreen
// DM_TEST_SCREEN_HZ=<Hz>[,<from>,<to>] (test runs): the game is told the screen runs at that rate, always or between two times (seconds since the first question), so a 60 Hz TV can be tried without
// touching a real screen's mode
static int test_screen_hz(void) {
    static int hz = -1; static double from, to = 1e18; static double t0;
    if (hz < 0) { const char *e = getenv("DM_TEST_SCREEN_HZ"); int v = 0; int n = e ? sscanf(e, "%d,%lf,%lf", &v, &from, &to) : 0; if (n < 3) { from = 0; to = 1e18; } t0 = CACurrentMediaTime(); hz = n > 0 && v > 0 ? v : 0; if (hz) LOG("front end: DM_TEST_SCREEN_HZ: the screen passes for a %d Hz one", hz); }
    if (!hz) return 0;
    double t = CACurrentMediaTime() - t0; return t >= from && t < to ? hz : 0;
}
int front_screen_max_fps(void) { int t = test_screen_hz(); return t ? t : g_screen_fps; }
int front_screen_capable_fps(void) { int hz = g_screen_native_fps; return hz > 0 ? hz : g_screen_fps; }
static _Atomic CGDirectDisplayID g_screen_id;   // the window's screen (screen_refresh); 0 until the window is up, then the main display stands in
int front_display_pixels(int *w, int *h) {
    CGDirectDisplayID id = g_screen_id; CGDisplayModeRef m = CGDisplayCopyDisplayMode(id ? id : CGMainDisplayID()); if (!m) return 0;
    int a = (int)CGDisplayModeGetPixelWidth(m), b = (int)CGDisplayModeGetPixelHeight(m); CGDisplayModeRelease(m);
    if (a <= 0 || b <= 0) return 0;
    *w = a; *h = b; return 1;
}
static _Atomic int g_screen_variable_refresh;
int front_screen_variable_refresh(void) { return g_screen_variable_refresh; }
static _Atomic int g_screen_builtin = 1;
int front_screen_builtin(void) { return g_screen_builtin; }
static CGDirectDisplayID g_match_id; static CGDisplayModeRef g_match_orig; static int g_match_orig_vrr;   // main thread: the screen this host switched, its own mode (NULL = none switched) and whether that mode is variable-refresh
static int32_t g_match_pick; static int g_match_pick_vrr;   // main thread: the IO mode ID this host last switched to (valid while g_match_orig != NULL) and whether it is variable-refresh
static void hdr_screen(NSScreen *screen);
static void hdr_menu_screen(void); static void hdr_menu_log(const char *why);
// The current mode's pixel size is the desktop backing store. On a 4K screen set to
// "looks like 2560x1440" it is 5120x2880. Only a mode marked native identifies the panel.
static CGSize screen_native_pixels(NSScreen *screen) {
    CGDirectDisplayID display = [screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
    if (!display) return CGSizeZero;
    CFArrayRef modes = CGDisplayCopyAllDisplayModes(display, (__bridge CFDictionaryRef)@{(__bridge NSString *)kCGDisplayShowDuplicateLowResolutionModes: @YES});
    if (!modes) return CGSizeZero;
    CGSize size = CGSizeZero;
    for (CFIndex i = 0; i < CFArrayGetCount(modes); i++) {
        CGDisplayModeRef mode = (CGDisplayModeRef)CFArrayGetValueAtIndex(modes, i);
        if (!(CGDisplayModeGetIOFlags(mode) & kDisplayModeNativeFlag)) continue;
        CGSize px = CGSizeMake(CGDisplayModeGetPixelWidth(mode), CGDisplayModeGetPixelHeight(mode));
        if (px.width * px.height > size.width * size.height) size = px;
    }
    CFRelease(modes);
    // Match the orientation AppKit uses for a rotated screen.
    if ((screen.frame.size.width < screen.frame.size.height) != (size.width < size.height))
        size = CGSizeMake(size.height, size.width);
    return size;
}

static void screen_refresh(NSScreen *screen) {   // main thread: refresh capabilities of the current screen and mode, including a mode change without moving the window
    if (!screen) return;
    g_screen_fps = (int)screen.maximumFramesPerSecond; const char *name = screen.localizedName.UTF8String;
    g_screen_id = [screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
    g_screen_builtin = g_screen_id == kCGNullDirectDisplay || CGDisplayIsBuiltin(g_screen_id) != 0;
    g_screen_variable_refresh = screen.minimumRefreshInterval > 0 && screen.maximumRefreshInterval > screen.minimumRefreshInterval;
    // A screen this host switched (screen_match_apply): NSScreen can lag and keep the old variable-refresh range or rate after the switch, which pushed the display link to
    // frame latency 2 on a fixed-rate mode (DELL S2725QC, Ocarina of Time). While the screen is in the mode this host picked, keep that mode's rate and VRR flag
    if (g_match_orig && g_screen_id == g_match_id) {
        CGDisplayModeRef cur = CGDisplayCopyDisplayMode(g_match_id);
        if (cur && CGDisplayModeGetIODisplayModeID(cur) == g_match_pick) {
            g_screen_variable_refresh = g_match_pick_vrr;
            double hz = CGDisplayModeGetRefreshRate(cur); if (hz > 0) g_screen_fps = (int)round(hz);
        }
        if (cur) CGDisplayModeRelease(cur);
    } else {
        g_screen_native_fps = g_screen_fps;
    }
    if (g_screen_builtin && g_screen_fps > 60 && NSProcessInfo.processInfo.lowPowerModeEnabled) g_screen_fps = 60;   // Low Power Mode holds a MacBook's own screen at 60, whatever its mode says
    dm_lat_screen(name, front_screen_max_fps(), -1);
    hdr_screen(screen);   // its EDR headroom (AppKit posts the screen parameters notification when the live headroom changes)
    hdr_menu_screen();    // the HDR menu's greyed-out items follow the screen
}
static _Atomic int g_fullscreen;   // the window is in fullscreen (set when it has entered and when it has left)
// Workaround for a macOS Direct-to-Display scanout artifact (GitHub issue #1821: a flickering purple/pink horizontal
// band across the top of the picture in native fullscreen on mirrored HDMI displays on M4 Pro / M5 Pro). Setting
// g_layer.opaque = NO opts the layer into WindowServer compositing while keeping native fullscreen. By default in
// fullscreen on a mirrored display and on an external one, where Direct-to-Display can hold the game in slow motion
// (front_mac_present.h); DM_MAC_COMPOSITED=1 / 0 overrides both. Main thread only
static void layer_opaque_sync(NSScreen *screen, int fullscreen) {
    if (!g_layer) return;
    static int mode = -2, applied = -1;
    if (mode == -2) {
        const char *e = getenv("DM_MAC_COMPOSITED");
        mode = front_mac_composited_mode(e);
        if (e && *e && mode == FRONT_MAC_COMP_AUTO && strcmp(e, "auto"))
            LOG("[RED] DM_MAC_COMPOSITED=%s: 1, 0 or auto; using auto", e);
    }
    CGDirectDisplayID id = screen ? [screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue] : (g_screen_id ? g_screen_id : CGMainDisplayID());
    int mirrored = id != kCGNullDirectDisplay && CGDisplayIsInMirrorSet(id) != 0;
    int builtin = id == kCGNullDirectDisplay || CGDisplayIsBuiltin(id) != 0;   // (an unknown screen counts as the built-in one, as in screen_refresh)
    int op = front_mac_layer_opaque(mode, fullscreen, mirrored, builtin);
    int first = applied < 0;
    if (op == applied) return;
    applied = op;
    if (op) g_layer.displaySyncEnabled = YES;   // (DM_PRESENT_NOSYNC: before the picture can go straight to the screen)
    g_layer.opaque = op ? YES : NO; dm_lat_screen(NULL, 0, !op);
    const char *why = front_mac_layer_opaque_why(mode, fullscreen, mirrored, builtin);
    if (!op) LOG("front end: Metal layer non-opaque (%s%s)", why, mode == FRONT_MAC_COMP_AUTO ? "; DM_MAC_COMPOSITED=0 keeps opaque" : "");
    else if (!first || mode == FRONT_MAC_COMP_OFF) LOG("front end: Metal layer opaque (%s)", why);
}
// DM_FULLSCREEN_ABOVE=1 (the game as an app of its own): in fullscreen the window stands above windows other apps keep over every Space (a window manager's invisible full-screen overlay sits at the
// status level, 25). With anything over it macOS copies each picture through WindowServer instead of showing it as it is: later by a refresh, and on the GPU's time. It steps back down while the
// menu bar is wanted (the pointer at the top edge, or a menu open) and whenever another app is active. Main thread only
static int g_menu_open;
static int g_question;   // a question of macOS's was open as the game started: looked at once a second until it is gone, and until then nothing of this window's stands over it
static int question_is_there(void) {   // on the screen, whoever it is about
    int there = 0; NSArray *all = CFBridgingRelease(CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID));
    for (NSRunningApplication *a in [NSRunningApplication runningApplicationsWithBundleIdentifier:@"com.apple.UserNotificationCenter"])
        for (NSDictionary *w in all) there |= [w[(id)kCGWindowOwnerPID] intValue] == a.processIdentifier;
    return there;
}
static double g_control_at;   // when Control was last held (mac_keys.h mk_spaces)
static void above_sync(NSWindow *win, int normal) {
    static int on = -1; if (on < 0) { const char *e = getenv("DM_FULLSCREEN_ABOVE"); on = e && atoi(e); }
    if (!on || !win) return;
    static int was = -1;
    static double looked; if (g_question && CACurrentMediaTime() - looked >= 1) { looked = CACurrentMediaTime(); g_question = question_is_there(); }
    // Control held: Mission Control or another Space may come next, and nothing of this window's may stand over it. Not when Control is a key of the game's (DM_KEYMAP)
    int spaces = mk_spaces(&g_control_at, CACurrentMediaTime(), (NSEvent.modifierFlags & NSEventModifierFlagControl) && g_keys.fn[59] < 0 && g_keys.fn[62] < 0) || !win.isOnActiveSpace;
    NSRect f = win.screen.frame; NSPoint p = NSEvent.mouseLocation;
    int bar = p.x >= NSMinX(f) && p.x <= NSMaxX(f) && p.y > NSMaxY(f) - (was ? 4 : 60) && p.y <= NSMaxY(f) + 1;
    int want = (win.styleMask & NSWindowStyleMaskFullScreen) && NSApp.isActive && !g_menu_open && !bar && !spaces && !win.attachedSheet && !NSApp.modalWindow && !dm_switch2_asking() && !g_question;
    if (want == was && win.level == (want ? NSStatusWindowLevel + 1 : normal)) return;
    was = want; win.level = want ? NSStatusWindowLevel + 1 : normal;
    LOG("front end: the window is %s", want ? "above other apps' overlays" : "at its ordinary level");
}
static int win_fullscreen(NSWindow *win) { return g_fullscreen || ((win.styleMask & NSWindowStyleMaskFullScreen) != 0); }
int front_fullscreen(void) { return g_fullscreen; }   // nvn_mtl.m link_latency: frame latency 2 in variable-refresh fullscreen
static _Atomic int g_window_covered;   // no part of the window is on screen (other windows over it, another Space): from its occlusion state, on the main thread
int front_window_covered(void) { return g_window_covered; }   // nvn_mtl.m link_sync: presents follow the host's clock while it is
// Whether the screen is still settling at start, so the display link waits before starting (nvn_mtl.m link_sync): fullscreen was asked for at launch (DM_FULLSCREEN) and has not been
// entered yet (at most 5 s), a fullscreen match request is still queued on the main thread, or this host switched a screen's mode under 1 s ago. Started before, the link ran into
// the mode switch fullscreen brings (silences up to 500 ms, a rescue, and a minute at 20-30 fps on a ROG XG27AQNGV). The present thread shows frames meanwhile
static _Atomic int g_fs_starting, g_match_pending; static _Atomic double g_fs_asked, g_mode_switched;
int front_screen_settling(void) {
    double now = CACurrentMediaTime();
    if (g_fs_starting && !g_fullscreen && now - g_fs_asked < 5.0) return 1;
    if (g_match_pending > 0 && g_fullscreen) return 1;
    return g_mode_switched > 0 && now - g_mode_switched < 1.0;
}
// The screen's refresh rate matched to the game's frame rate in fullscreen (front_screen_match, from PR #79; DM_SCREEN_MATCH=0 turns it off). 60 fps on a 144 Hz screen cannot be paced
// evenly: the display link counts a tick on the refresh nearest each 1/60 s slot (nvn_mtl.m link_range), so frames stay up 2 and 3 refreshes in turn (13.9 / 20.8 ms) and Apple's HUD shows
// the frame interval jumping between them. In fullscreen, a screen whose rate is not a multiple of the game's switches to the mode of the same size with the highest rate that is (144 → 120 Hz
// for 60 and 30 fps), for this app only: macOS switches it back when the host quits, crashes included, and leaving fullscreen or that screen switches it back at once. A window keeps the
// screen's rate, because the switch changes the whole screen for every app and most external screens go black for a second or more. A screen with no such mode keeps the virtual ticks.
// A variable-refresh screen (ProMotion) in fullscreen: the 60 Hz display link misses its targets there (40 fps on an M5 Pro at frame latency 2; 1 → 2 → 3 vsync steps at latency 1,
// issue #347), and the 120 Hz link shifts cadence after ~96-110 s on macOS 27.2.1 (issue #3816). A multiple-of-120 Hz VRR screen (nvn_mtl.m mtl_link_vrr_120_hz) whose best
// fixed-rate candidate is below 120 Hz (e.g. 120 Hz ProMotion → fixed 60 Hz) keeps its variable mode at 60 and 30 fps (front_mac_keep_vrr) while the host paces presents without
// CAMetalDisplayLink (mode 0, or the 120 Hz link for framegen/VRR), avoiding both the fixed-60 Hz link's extra refresh of latency and mid-gameplay mode switches; DM_SCREEN_MATCH=1
// switches to fixed 60 Hz for comparison runs. A variable-refresh screen with a fixed-rate mode at 120 Hz or higher (e.g. 240 → 120 Hz), one at another rate (e.g. 144 Hz), or one
// with DM_PRESENT_LINK=1 still switches to a fixed-rate mode (docs/reference/frame-rate.md)
// Every screen there is, for front_mac_present.h; the caller frees it. The place in the hardware is told by a function of macOS's own that no header names; without it every screen counts as real
static front_mac_screen_info *screens_info(NSArray<NSScreen *> *all) {
    static CFDictionaryRef (*about)(CGDirectDisplayID); static int looked; if (!looked) { looked = 1; about = (CFDictionaryRef (*)(CGDirectDisplayID))dlsym(RTLD_DEFAULT, "CoreDisplay_DisplayCreateInfoDictionary"); }
    front_mac_screen_info *info = all.count ? calloc(all.count, sizeof *info) : NULL;
    for (NSUInteger i = 0; info && i < all.count; i++) {
        CGDirectDisplayID id = [all[i].deviceDescription[@"NSScreenNumber"] unsignedIntValue]; CGSize mm = CGDisplayScreenSize(id), px = all[i].frame.size; double k = all[i].backingScaleFactor;
        CFDictionaryRef d = about ? about(id) : NULL;
        info[i] = (front_mac_screen_info){.display_id = id, .name = all[i].localizedName.UTF8String, .builtin = CGDisplayIsBuiltin(id) != 0, .standin = CGDisplayVendorNumber(id) == 0x756e6b6e /* unkn */, .placed = !about || (d && CFDictionaryContainsKey(d, CFSTR("IODisplayLocation"))),
                                          .mirrored = CGDisplayIsInMirrorSet(id) != 0, .mm_w = mm.width, .mm_h = mm.height, .px = px.width * px.height * k * k};
        if (d) CFRelease(d);
    }
    return info;
}
// The sound may come from the external screen the window is on (hle_audio.c dm_audio_screen). Told at the start, and once the window has stood on another screen for a moment
static void sound_screen(NSWindow *win) {
    NSArray<NSScreen *> *all = NSScreen.screens; front_mac_screen_info *info = screens_info(all); int here = -1, real = 0; unsigned at = [win.screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
    for (int i = 0; info && i < (int)all.count; i++) if (front_mac_screen_real(&info[i])) { real++; if (info[i].display_id == at) here = i; }
    dm_audio_screen(here >= 0 ? info[here].name : "", real == 1); free(info);
}
static NSWindow *g_win; static _Atomic int g_match_want;   // the game's window; the frame rate to match (0 = not known yet), written by the present thread only
// A switch reconfigures every screen, and with several screens (a DisplayLink one among them) that moved the fullscreen window off the switched screen and back: each move
// switched the screen back and then again, 18 times in a minute, until two of three screens lost their signal and the Dock and Finder stopped answering (LNPANDY/NX2Apple#1085).
// A switch is undone when the screens take it back, not the player or the game: the fullscreen window left the switched screen, or the screen is at its own mode again
// MATCH_SETTLE_S after the switch with no switch back from this host. A switch due less than MATCH_SETTLE_S after an undone one is a bounce, and at MATCH_BOUNCES bounces in
// a row the screen keeps its rate. Leaving fullscreen and a new frame rate start over: a switch back made for them is not an undone one. A switch that has not shown on the
// screen yet is not made again until MATCH_SETTLE_S elapses. Main thread
#define MATCH_SETTLE_S 5.0
#define MATCH_BOUNCES 2
static double g_match_switched, g_match_undone;   // when this host last switched a screen, when the screens last undid a switch (CACurrentMediaTime, 0 = never)
static int g_match_bounces, g_match_bounced;   // switches in a row due soon after an undone one; the rate is left alone until fullscreen is left or the frame rate changes
static int g_match_recheck;   // a delayed settle check is already scheduled on the main queue
// HDR output (front.h front_layer_hdr, front_edr_poll; nvn_mtl.m, HDR output). The layer the present asks for, applied on the main thread. Both layers are labelled with the
// colours their values are in, set here rather than left to Core Animation's default for the format (which gives BGRA8Unorm kCGColorSpaceSRGB on macOS 27.2.1, but none for a
// new layer): SDR is BGRA8Unorm in kCGColorSpaceSRGB, the game's 8-bit sRGB bytes, colour-matched to the screen; HDR is RGBA16Float with extended range content and no EDR
// metadata in kCGColorSpaceExtendedLinearSRGB, for both HDR routes: the present writes linear BT.709 values, which show as the SDR layer's bytes do, a PQ window's colours
// outside BT.709 as the negative values the extended space carries (on screen, Display P3 red written so shows as Display P3 red). Neither is ever NULL: a layer without a
// colour space is not colour-matched at all (CAMetalLayer.h), and its values would show in the panel's primaries, more saturated on a P3 screen. The
// screen's headroom goes to the present: maximumPotentialExtendedDynamicRangeColorComponentValue, what the screen can show, and maximumExtendedDynamicRangeColorComponentValue, what
// it shows now (above 1.0 only once a layer wants extended range content)
void mtl_present_edr(float potential, float live);   // nvn_mtl.h
static _Atomic int g_hdr_want;   // the mode the present asked for (front.h): 0 SDR, 1 HDR
static int g_hdr_mode;   // main thread: the mode the layer has
static void hdr_screen(NSScreen *screen) {   // main thread: the screen's headroom to the present
    if (!screen) return;
    mtl_present_edr((float)screen.maximumPotentialExtendedDynamicRangeColorComponentValue, (float)screen.maximumExtendedDynamicRangeColorComponentValue);
}
static void hdr_apply(void) {   // main thread
    int m = g_hdr_want;
    if (m == g_hdr_mode || !g_layer) return;
    g_hdr_mode = m;
    front_hdr_layer_apply(g_layer, m);
    char b[96];
    LOG("front end: %s, in %s", m ? "HDR layer (RGBA16Float, extended range, linear)" : "SDR layer (BGRA8Unorm)", front_hdr_space_name(g_layer.colorspace, b, sizeof b));
    hdr_screen(g_win.screen);   // the live headroom, which changes once the layer wants extended range content
    hdr_menu_log("layer");
}
void front_layer_hdr(int mode) { if (atomic_exchange(&g_hdr_want, mode) != mode) dispatch_async(dispatch_get_main_queue(), ^{ hdr_apply(); }); }
// The Window menu's HDR submenu: Off, BT.2446, Game's HDR (DM_HDR 0, 1, 2), the running mode ticked, and Next HDR Mode (⌃⌘H) cycling through those that can be chosen.
// A choice calls mtl_hdr_set_requested (atomic, no runtime setenv): the present and vi read it at use, so it takes effect on the next frame. Game's HDR is greyed out for a game
// that cannot render HDR (mtl_hdr_game_native: its modules do not import nn::vi::QueryDisplayHdrStatus), and Game's HDR asked for runs and shows as BT.2446 there. BT.2446 and
// Game's HDR are greyed out while the window's screen has no EDR headroom: the mode stays as chosen, the present shows SDR, and moving to an EDR screen resumes it. The state
// is worked out again when the menu opens, for a key equivalent and on every screen change (AppKit asks validateMenuItem: then). The choice is kept as the launcher's saved
// choice launcher.DM_HDR in the app's preferences domain (docs/frontends.md, Saved choices; Off, the tested default, removes it), so the next start begins in it
int mtl_hdr_requested(void); void mtl_hdr_set_requested(int mode); int mtl_hdr_game_native(void);   // nvn_mtl.h
int mtl_hdr_mode_shown(int requested, int game_native); int mtl_hdr_mode_allowed(int mode, int game_native, int screen_edr); int mtl_hdr_mode_next(int shown, int game_native, int screen_edr);
static NSString *const k_hdr_titles[3] = {@"Off", @"BT.2446", @"Game's HDR"};
static NSMenu *g_hdr_menu;
static int hdr_screen_edr(void) { NSScreen *s = g_win.screen; return s && s.maximumPotentialExtendedDynamicRangeColorComponentValue > 1.0; }   // main thread
static int env_key_listed(const char *list, const char *k) {   // k in a space-separated list of names (the launcher's DM_ENV_FILE_KEYS, DM_ENV_LAUNCH_KEYS)
    size_t n = strlen(k);
    for (const char *p = list; p && (p = strstr(p, k)); p += n) if ((p == list || p[-1] == ' ') && (p[n] == ' ' || !p[n])) return 1;
    return 0;
}
static int hdr_listed(const char *list) { return env_key_listed(list, "DM_HDR"); }
static NSURL *launcher_json_url(void) {
    return [NSBundle.mainBundle.resourceURL URLByAppendingPathComponent:@"dm/launcher.json"];
}
// Persist the Window › Mute Sound toggle as launcher.DM_AUDIO_MUTE (docs/frontends.md, Saved choices; 0, the tested default, removes it).
static void mute_save_choice(int muted) {
    const char *state = muted ? "muted" : "unmuted";
    CFBundleRef b = CFBundleGetMainBundle(); CFStringRef dom = b ? CFBundleGetIdentifier(b) : NULL;
    front_mac_save_result r = front_mac_save_choice(launcher_json_url(), dom, "DM_AUDIO_MUTE", nil, muted ? @"1" : nil);
    if (r == FRONT_MAC_SAVE_IGNORED) { LOG("front end: sound %s for this run (DM_SAVED_CHOICES=0)", state); return; }
    if (r != FRONT_MAC_SAVE_PERSISTED) { LOG("front end: sound %s for this run (the app's settings do not list it to keep)", state); return; }
    if (env_key_listed(getenv("DM_ENV_FILE_KEYS"), "DM_AUDIO_MUTE") || env_key_listed(getenv("DM_ENV_LAUNCH_KEYS"), "DM_AUDIO_MUTE"))
        LOG("front end: sound %s kept as the saved choice; the next start still takes DM_AUDIO_MUTE from the environment it is opened with", state);
    else LOG("front end: sound %s kept as the saved choice for the next start", state);
}
// Persist the Window › HDR choice as launcher.DM_HDR (docs/frontends.md, Saved choices; Off removes it), when dm/launcher.json offers this value of DM_HDR.
static void hdr_save_choice(int mode) {
    if (mode < 0 || mode > 2) return;
    const char *title = k_hdr_titles[mode].UTF8String;
    CFBundleRef b = CFBundleGetMainBundle(); CFStringRef dom = b ? CFBundleGetIdentifier(b) : NULL;
    NSString *v = [NSString stringWithFormat:@"%d", mode];
    front_mac_save_result r = front_mac_save_choice(launcher_json_url(), dom, "DM_HDR", v, mode ? v : nil);
    if (r == FRONT_MAC_SAVE_IGNORED) { LOG("front end: HDR %s for this run (DM_SAVED_CHOICES=0)", title); return; }
    if (r != FRONT_MAC_SAVE_PERSISTED) { LOG("front end: HDR %s for this run (the app's settings do not list it to keep)", title); return; }
    if (hdr_listed(getenv("DM_ENV_FILE_KEYS")) || hdr_listed(getenv("DM_ENV_LAUNCH_KEYS")))
        LOG("front end: HDR %s kept as the saved choice; the next start still takes DM_HDR from the environment it is opened with", title);
    else LOG("front end: HDR %s kept as the saved choice for the next start", title);
}
static void hdr_menu_log(const char *why) {   // the menu's state, logged when it changes while an HDR mode is chosen (DM_HDR=0 logs nothing new)
    if (!mtl_hdr_requested()) return;
    static int last = -1; int nat = mtl_hdr_game_native(), edr = hdr_screen_edr(), shown = mtl_hdr_mode_shown(mtl_hdr_requested(), nat);
    int key = shown | nat << 2 | edr << 3;
    if (key == last) return;
    last = key;
    LOG("front end: HDR menu (%s): %s ticked; Game's HDR %s, the HDR modes %s", why, k_hdr_titles[shown].UTF8String, nat ? "offered" : "greyed out (the game does not import nn::vi::QueryDisplayHdrStatus)",
        edr ? "offered (the screen has EDR headroom)" : "greyed out (the screen has no EDR headroom; the mode is kept)");
}
static void hdr_choose(int mode, const char *how) {
    mtl_hdr_set_requested(mode);
    LOG("front end: HDR %s (%s): DM_HDR=%d", k_hdr_titles[mode].UTF8String, how, mode);
    hdr_save_choice(mode); hdr_menu_log(how); [g_hdr_menu update];
}
@interface DmHdrMenu : NSObject <NSMenuDelegate, NSMenuItemValidation>
@end
@implementation DmHdrMenu
- (void)pick:(NSMenuItem *)item { int m = (int)item.tag; if (m != mtl_hdr_mode_shown(mtl_hdr_requested(), mtl_hdr_game_native()) || m != mtl_hdr_requested()) hdr_choose(m, "menu"); }
- (void)cycle:(id)sender {
    (void)sender; int nat = mtl_hdr_game_native(), edr = hdr_screen_edr(), shown = mtl_hdr_mode_shown(mtl_hdr_requested(), nat), next = mtl_hdr_mode_next(shown, nat, edr);
    if (edr && next != shown) hdr_choose(next, "⌃⌘H");   // not on a screen without EDR: the chosen mode is kept for the next EDR screen
}
- (BOOL)validateMenuItem:(NSMenuItem *)item {
    int nat = mtl_hdr_game_native(), edr = hdr_screen_edr(), shown = mtl_hdr_mode_shown(mtl_hdr_requested(), nat);
    if (item.action == @selector(cycle:)) return edr && mtl_hdr_mode_next(shown, nat, edr) != shown;
    item.state = item.tag == shown ? NSControlStateValueOn : NSControlStateValueOff;
    return mtl_hdr_mode_allowed((int)item.tag, nat, edr);
}
- (void)menuNeedsUpdate:(NSMenu *)menu { (void)menu; hdr_menu_log("opened"); }
@end
static void hdr_menu_screen(void) { if (!g_hdr_menu) return; [g_hdr_menu update]; hdr_menu_log("screen"); }   // main thread: a screen change
void front_edr_poll(void) {
    static _Atomic int pending; if (atomic_exchange(&pending, 1)) return;
    dispatch_async(dispatch_get_main_queue(), ^{ atomic_store(&pending, 0); hdr_screen(g_win.screen); });
}
static double mode_hz(CGDisplayModeRef m) { double hz = CGDisplayModeGetRefreshRate(m); return hz > 0 ? hz : 0; }   // 0 = not known (older built-in screens report none)
static int hz_multiple(double hz, int fps) { double k = round(hz / fps); return k >= 1 && fabs(hz / fps - k) < 0.01; }   // 59.94 Hz counts as 60
static CGError screen_set_mode(CGDirectDisplayID id, CGDisplayModeRef m) {   // for this app only (kCGConfigureForAppOnly)
    CGDisplayConfigRef cfg; CGError r = CGBeginDisplayConfiguration(&cfg);
    if (r != kCGErrorSuccess) return r;
    r = CGConfigureDisplayWithDisplayMode(cfg, id, m, NULL);
    if (r != kCGErrorSuccess) { CGCancelDisplayConfiguration(cfg); return r; }
    r = CGCompleteDisplayConfiguration(cfg, kCGConfigureForAppOnly);
    if (r == kCGErrorSuccess) g_mode_switched = CACurrentMediaTime();   // front_screen_settling
    return r;
}
static void screen_match_restore(int on_it, int undone) {   // main thread: the screen this host switched gets its own mode again; on_it: the window is on that screen; undone: the
    // fullscreen window left that screen (the screens took the switch back), not the player leaving fullscreen
    double hz = mode_hz(g_match_orig); CGError r = screen_set_mode(g_match_id, g_match_orig);
    LOG("front end: screen %s %.0f Hz", r == kCGErrorSuccess ? "back at" : "could not be switched back to", hz);
    if (r == kCGErrorSuccess && on_it) { if (hz > 0) g_screen_fps = g_screen_native_fps = (int)round(hz); g_screen_variable_refresh = g_match_orig_vrr; }   // the screen observer may not show the mode yet
    CGDisplayModeRelease(g_match_orig); g_match_orig = NULL; g_match_pick = 0; g_match_pick_vrr = 0;
    if (undone) g_match_undone = CACurrentMediaTime();
}
static void screen_match_apply(void);
static void screen_match_once(void) {   // screen_match_apply's work, never entered twice at once
    static int match = -1;
    if (match < 0) {
        match = front_mac_screen_match_mode(getenv("DM_SCREEN_MATCH"));
        if (match == FRONT_MAC_MATCH_OFF) LOG("front end: the screen keeps its refresh rate in fullscreen too (DM_SCREEN_MATCH=0)");
        if (match == FRONT_MAC_MATCH_FIXED) LOG("front end: a variable-refresh screen goes to a fixed-rate mode in fullscreen too (DM_SCREEN_MATCH=1)");
    }
    int off = match == FRONT_MAC_MATCH_OFF;
    NSScreen *scr = g_win.screen; int want = g_match_want, full = (g_win.styleMask & NSWindowStyleMaskFullScreen) != 0;
    CGDirectDisplayID id = scr ? [scr.deviceDescription[@"NSScreenNumber"] unsignedIntValue] : kCGNullDirectDisplay;
    if (g_match_orig && (!full || id != g_match_id)) screen_match_restore(id == g_match_id, full);
    static int last_want;
    static CGDirectDisplayID kept_id; static int kept_hz;
    if (!full) { kept_id = kCGNullDirectDisplay; kept_hz = 0; }
    if (!full || want != last_want) {   // left fullscreen, or a new frame rate: the switches before do not count
        if (g_match_bounced && full) LOG("front end: the screen's rate is matched again for %d fps", want);
        last_want = want; g_match_undone = 0; g_match_bounces = 0; g_match_bounced = 0;
    }
    if (off || g_match_bounced || !full || want <= 0 || !scr) return;
    CGDisplayModeRef cur = CGDisplayCopyDisplayMode(id);
    if (!cur) return;
    // Whether the screen is variable-refresh, read now when this host has not switched it: a player's own fixed mode (chosen in System Settings after leaving fullscreen)
    // must not be misread from a leftover variable-refresh flag
    if (!g_match_orig) screen_refresh(scr);
    int32_t cur_id = CGDisplayModeGetIODisplayModeID(cur);
    if (g_match_orig && cur_id == CGDisplayModeGetIODisplayModeID(g_match_orig) && cur_id != g_match_pick) {
        double since = CACurrentMediaTime() - g_match_switched;
        if (since < MATCH_SETTLE_S) {   // this host's switch has not shown yet: look again once it should have, in case no notification comes
            CGDisplayModeRelease(cur);
            if (!g_match_recheck) {
                g_match_recheck = 1;
                dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)((MATCH_SETTLE_S - since) * NSEC_PER_SEC) + 10000000LL), dispatch_get_main_queue(), ^{ g_match_recheck = 0; screen_match_apply(); });
            }
            return;
        }
        // the screen is at its own mode again with no switch back from this host (macOS or the screen took the switch back): its rate as that mode has it, and the switch is undone
        double own = mode_hz(cur);
        LOG("front end: screen at its own %.0f Hz again %.1f s after this host switched it", own, since);
        if (own > 0) g_screen_fps = g_screen_native_fps = (int)round(own);
        g_screen_variable_refresh = g_match_orig_vrr;
        CGDisplayModeRelease(g_match_orig); g_match_orig = NULL; g_match_pick = 0; g_match_pick_vrr = 0;
        g_match_undone = CACurrentMediaTime();
    }
    double hz = mode_hz(cur);
    // the current mode is variable-refresh: the screen's own mode as screen_refresh saw it; one this host switched to as it chose it (the screen observer may lag), so a
    // fixed mode is never left for the variable one at a rate it already matches
    int vrr = !g_match_orig ? g_screen_variable_refresh : cur_id == g_match_pick ? g_match_pick_vrr : cur_id == CGDisplayModeGetIODisplayModeID(g_match_orig) ? g_match_orig_vrr : 0;
    if (!vrr && (hz <= 0 || hz_multiple(hz, want))) {   // already a multiple, or not known
        if (g_match_orig) { if (hz > 0) g_screen_fps = (int)round(hz); g_screen_variable_refresh = 0; }   // the screen this host switched: keep its fixed-mode state even if the screen observer lags
        CGDisplayModeRelease(cur); return;
    }
    size_t w = CGDisplayModeGetWidth(cur), h = CGDisplayModeGetHeight(cur), pw = CGDisplayModeGetPixelWidth(cur), ph = CGDisplayModeGetPixelHeight(cur);
    CFArrayRef modes = CGDisplayCopyAllDisplayModes(id, (__bridge CFDictionaryRef)@{(__bridge NSString *)kCGDisplayShowDuplicateLowResolutionModes: @YES});
    CGDisplayModeRef pick = NULL; double pick_hz = 0;
    for (CFIndex i = 0; modes && i < CFArrayGetCount(modes); i++) {
        CGDisplayModeRef m = (CGDisplayModeRef)CFArrayGetValueAtIndex(modes, i); double r = mode_hz(m);
        if (CGDisplayModeGetWidth(m) != w || CGDisplayModeGetHeight(m) != h || CGDisplayModeGetPixelWidth(m) != pw || CGDisplayModeGetPixelHeight(m) != ph || !CGDisplayModeIsUsableForDesktopGUI(m)) continue;
        // on a variable-refresh screen only a fixed-rate mode: not the current one, nor one at its rate (the variable mode at the screen's top rate)
        if (vrr && (CGDisplayModeGetIODisplayModeID(m) == cur_id || (hz > 0 && fabs(r - hz) < 0.5))) continue;
        if (hz_multiple(r, want) && r > pick_hz) { pick = m; pick_hz = r; }
    }
    if (front_mac_keep_vrr(match, vrr, want, (int)round(pick_hz), mtl_link_vrr_120_hz(g_screen_fps))) {
        if (kept_id != id || kept_hz != g_screen_fps) {
            kept_id = id; kept_hz = g_screen_fps;
            LOG("front end: variable-refresh screen at %d Hz keeps its mode in fullscreen (DM_SCREEN_MATCH=1 switches it to a fixed-rate mode)", (int)g_screen_fps);
        }
    } else if (!pick && vrr && (hz <= 0 || hz_multiple(hz, want))) LOG("front end: variable-refresh screen at %.0f Hz has no fixed-rate mode of this size at a multiple of %d Hz: it keeps its rate", hz, want);
    else if (!pick) LOG("front end: screen at %.0f Hz has no mode of this size at a multiple of %d Hz: frames are paced on the nearest refreshes", hz, want);
    else if ((g_match_bounces = g_match_undone > 0 && CACurrentMediaTime() - g_match_undone < MATCH_SETTLE_S ? g_match_bounces + 1 : 0) >= MATCH_BOUNCES) {
        g_match_bounced = 1;
        LOG("front end: screen at %.0f Hz keeps its rate until fullscreen is left or the frame rate changes: the screens took the switch back %d times in a row, and switching it again moves the screens about (DM_SCREEN_MATCH=0 keeps it from the start)", hz, g_match_bounces);
    } else {
        CGError r = screen_set_mode(id, pick);
        LOG("front end: %sscreen at %.0f Hz %s %s%.0f Hz for %d fps in fullscreen (DM_SCREEN_MATCH=0 keeps it)", vrr ? "variable-refresh " : "", hz, r == kCGErrorSuccess ? "switched to" : "could not be switched to", vrr ? "fixed " : "", pick_hz, want);
        if (r == kCGErrorSuccess) {
            g_match_switched = CACurrentMediaTime();
            if (!g_match_orig) { g_match_orig = CGDisplayModeRetain(cur); g_match_id = id; g_match_orig_vrr = vrr; }
            g_match_pick = CGDisplayModeGetIODisplayModeID(pick);
            g_match_pick_vrr = g_match_pick == CGDisplayModeGetIODisplayModeID(g_match_orig) ? g_match_orig_vrr : 0;
            g_screen_fps = (int)round(pick_hz);   // the screen observer may not show the new mode yet: its rate, and whether it is variable (back to the screen's own mode: as that was)
            g_screen_variable_refresh = g_match_pick_vrr;
        }
    }
    if (modes) CFRelease(modes);
    CGDisplayModeRelease(cur);
}
// main thread: on a new frame rate, on entering and leaving fullscreen and on a move to another screen. CGCompleteDisplayConfiguration runs the main run loop until the screens
// are configured, and the window's screen notification can come inside it (before g_match_orig is saved or released): a switch or switch back made inside another ran twice
// (LNPANDY/NX2Apple#1085) or oscillated between modes (PR #3157). A call inside one runs once more after it, from the main queue
static void screen_match_apply(void) {
    static int busy, again;
    if (busy) { again = 1; return; }
    busy = 1; screen_match_once(); busy = 0;
    if (again) {
        again = 0; g_match_pending++;
        dispatch_async(dispatch_get_main_queue(), ^{ screen_match_apply(); g_match_pending--; });
    }
}
void front_screen_match(int fps) {
    if (!g_layer || g_match_want == fps) return;   // no window (a windowless run's main thread runs the guest), or the rate as before
    g_match_want = fps; g_match_pending++;
    dispatch_async(dispatch_get_main_queue(), ^{ screen_match_apply(); g_match_pending--; });
}
// The pointer hides on game input while it is over the picture of the active game window (issue #675): AppKit shows it again when the mouse moves, and when
// the window loses focus. The title bar, other windows and other apps keep theirs; the mouse is the touch screen (DmGameView), and moving it shows the pointer
// Asked once, not at every press: it stays hidden until the mouse moves, and the system's count of the mouse's movements says whether it has (front_mac_input.h)
static front_mac_cursor g_cursor;
static void cursor_shown(void) { front_mac_cursor_shown(&g_cursor); [NSCursor setHiddenUntilMouseMoves:NO]; }
static void cursor_hide_for_input(void) {
    uint32_t moves = 0; static const CGEventType kind[] = {kCGEventMouseMoved, kCGEventLeftMouseDragged, kCGEventRightMouseDragged, kCGEventOtherMouseDragged};
    for (int i = 0; i < 4; i++) moves += CGEventSourceCounterForEventType(kCGEventSourceStateCombinedSessionState, kind[i]);
    if (!front_mac_cursor_visible(&g_cursor, moves) || !g_win.isKeyWindow || !NSApp.isActive) return;
    NSView *v = g_win.contentView;
    if (!NSPointInRect([v convertPoint:g_win.mouseLocationOutsideOfEventStream fromView:nil], v.bounds)) return;
    [NSCursor setHiddenUntilMouseMoves:YES]; front_mac_cursor_hidden(&g_cursor, moves);
}
static int g_merge, g_kbd_own, g_kbd_sep, g_kbd_slot = -1;
static const char g_kbd_owner;
static int kbd_slot_join(const void *owner, const char *name);
static void push(void) {
    int32_t lx, ly, rx, ry;
    key_state_sticks(g_key_state.held, &lx, &ly, &rx, &ry);
    uint64_t btn = key_state_buttons(g_key_state.held);
    if (g_kbd_sep) {
        if (g_kbd_slot >= 0) dm_pad_set_player(g_kbd_slot, btn, lx, ly, rx, ry);
    } else {
        dm_input_set(btn, lx, ly, rx, ry);
    }
}
// fn held with a letter: the arrow and function keys carry the same modifier flag, so the key must be a letter for this to be a Globe shortcut
static int fn_shortcut(NSEvent *e) {
    NSString *s = e.charactersIgnoringModifiers;
    return (e.modifierFlags & NSEventModifierFlagFunction) && s.length == 1 && [[NSCharacterSet letterCharacterSet] characterIsMember:[s characterAtIndex:0]];
}
static ctrl_prompt g_cp; static int g_cp_confirm, g_cp_cancel;   // the controller applet's prompt (front_ctrl_support) and a key pressed in it since its last step
static int cp_poll(void);
static void on_key(NSEvent *e, int down) {
    if (!g_in.kbd_on || kbd_hid_active()) return;
    unsigned short c = e.keyCode;
    if (cp_blocks_input(g_cp.phase)) {   // the prompt has the keyboard: Return or J (A) is done, Escape or K (B) closes it, no key reaches the game
        if (down && g_cp.phase == CP_OPEN) {
            if (c == 53) g_cp_cancel = 1;
            else if (c == 36) g_cp_confirm = 1;
            else if (g_kbd_sep && g_kbd_slot < 0 && key_map_fn(&g_keys, c) >= 0) g_kbd_slot = kbd_slot_join(&g_kbd_owner, "keyboard");
            else if (c == 40) g_cp_cancel = 1;
            else if (c == 38) g_cp_confirm = 1;
            cp_poll();
        }
        return;
    }
    if (!key_state_event(&g_key_state, &g_keys, c, down, (e.modifierFlags & NSEventModifierFlagShift) != 0)) return;
    if (g_kbd_sep && g_kbd_slot < 0 && (!kbd_hid_should_join(down, g_key_state.held) || (g_kbd_slot = kbd_slot_join(&g_kbd_owner, "keyboard")) < 0)) return;
    if (down) cursor_hide_for_input();
    push();
}

// How a controller of GameController's is connected, for the log: GameController does not say, so the HID devices that can be it are looked up in the I/O Registry, on a queue of its own (a look takes a few
// milliseconds). Two of a kind on different links: both are named
static void pad_log_transport(GCController *c) {
    NSString *name = c.vendorName, *category = c.productCategory;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{ @autoreleasepool {
        NSMutableSet<NSString *> *named = [NSMutableSet new], *alike = [NSMutableSet new]; io_iterator_t it = 0; const pad_kind kind = pad_kind_of_category(category.UTF8String);
        if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching(kIOHIDDeviceKey), &it) != KERN_SUCCESS) return;
        for (io_service_t s; (s = IOIteratorNext(it)); IOObjectRelease(s)) {
            id (^prop)(CFStringRef) = ^id(CFStringRef k) { return CFBridgingRelease(IORegistryEntryCreateCFProperty(s, k, kCFAllocatorDefault, 0)); };
            NSString *way = prop(CFSTR(kIOHIDTransportKey)), *product = prop(CFSTR(kIOHIDProductKey)); NSNumber *vid = prop(CFSTR(kIOHIDVendorIDKey)), *pid = prop(CFSTR(kIOHIDProductIDKey)); int pad = 0;
            for (NSDictionary *u in (NSArray *)prop(CFSTR(kIOHIDDeviceUsagePairsKey))) { int use = [u[@kIOHIDDeviceUsageKey] intValue]; pad |= [u[@kIOHIDDeviceUsagePageKey] intValue] == kHIDPage_GenericDesktop && (use == kHIDUsage_GD_GamePad || use == kHIDUsage_GD_Joystick); }
            if (!pad || !way.length || [prop(CFSTR(kIOHIDGCSyntheticDeviceKey)) isEqual:@YES]) continue;
            if (name && [product isEqual:name]) [named addObject:way];
            const pad_kind dev = pad_dev_kind(vid.intValue, pid.intValue, product.UTF8String); if (dev != PAD_OTHER && pad_kind_make(dev) == pad_kind_make(kind)) [alike addObject:way];
        }
        IOObjectRelease(it); NSSet *found = named.count ? named : alike;
        if (found.count) LOG("controller '%s': connected by %s", name.UTF8String ?: "?", [[found.allObjects sortedArrayUsingSelector:@selector(compare:)] componentsJoinedByString:@" or "].UTF8String);
    } });
}
// Physical controllers (GameController) go to dm_pad_set_player, mapped as the iPhone's (DmGamepad.m read_pad, same layout); player 1's is ORed with the keyboard, a stick takes
// whichever is deflected more (hle_hid.c). DM_KEYS uses player 1's path, so player 1's controller touched during a script takes it over.
// Players: every controller with an extended gamepad profile holds a slot (pad_slots.h: player 1 first, a reconnected controller gets its player back), and hle_hid.c reports
// player n on its own npad while the slot is held (dm_pad_players). A one-player game that supports only No1 / Handheld still sees every controller as player 1 (hle_hid.c).
// With DM_PAD_MERGE=1 every controller is player 1, as before (a button is down while any of them holds it, a stick is the one pushed furthest; one that goes away takes only its own with it: pad_merge.h)
static pad_slots g_slots;
static GCController *g_held[DM_PLAYERS];   // the controller of each slot, kept alive while it holds it (the slot table keys on its pointer)
static pad_map g_padmap;   // DM_PAD_MAP (input_map.h): what each button sends, applied to every full-controller path in pad_set
static pad_merge g_merged;   // DM_PAD_MERGE: what each controller holds of player 1 (pad_merge.h)
static void merged_out(uint64_t m, uint64_t raw, const int32_t st[4]) {
    dm_latency_stick(LAT_PAD, 0, st[0], st[1], st[2], st[3]);   // before the state is stored (latency.h)
    dm_pad_set_player_raw(0, m, raw, st[0], st[1], st[2], st[3]);
}
static void merge_drop(const void *who) { pad_merge_drop(&g_merged, who, merged_out); }   // the controller is gone: only what it held is let go
// raw: as pressed; the controller guide goes by these (ui_read). Any thread: nothing here waits. 1 (DM_PAD_MERGE): something of this controller has just been pressed or pushed
static int pad_to_game(const void *who, int p, uint64_t raw, const int32_t st[4]) {
    const uint64_t m = pad_map_apply(&g_padmap, raw);
    if (g_merge) return pad_merge_put(&g_merged, who, m, raw, st, merged_out);
    dm_latency_stick(LAT_PAD, p, st[0], st[1], st[2], st[3]);   // before the state is stored (latency.h)
    dm_pad_set_player_raw(p, m, raw, st[0], st[1], st[2], st[3]);
    return 0;
}
static void gcpad_publish(const void *who, int p, uint64_t raw, const int32_t st[4]) { pad_to_game(who, p, raw, st); }   // GameController's, from their own queue (pad_gc_mac.h)
// A controller's state for player p (raw HID, USB GIP/XUSB, Switch 2, or HID Joy-Con merged path), on the main thread:
// a button newly pressed or a stick pushed past 15% hides the pointer (cursor_hide_for_input), a resting stick's drift does not. The game has the state first: the pointer is asked of AppKit, which takes its time
static void pad_set(const void *who, int p, uint64_t raw, int32_t lx, int32_t ly, int32_t rx, int32_t ry) {
    uint64_t m = pad_map_apply(&g_padmap, raw);
    const int32_t dead = DM_STICK_MAX * 15 / 100;
    static uint64_t was[DM_PLAYERS];
    int fresh = pad_to_game(who, p, raw, (int32_t[4]){lx, ly, rx, ry});
    if (g_merge) { if (fresh) cursor_hide_for_input(); return; }
    uint64_t now = m | (abs(lx) > dead || abs(ly) > dead || abs(rx) > dead || abs(ry) > dead ? 1ull << 63 : 0);
    if (p >= 0 && p < DM_PLAYERS) { if (now & ~was[p]) cursor_hide_for_input(); was[p] = now; }
}
static pad_last g_last;   // the controller used last (pad_glyph.h): what the boxes over the game call the buttons follows it. Every reader below says what is pressed, whether or not the game gets it
#define PAD_LAST_HOME (1ull << 60)
static void hq_poll(void);
static void shot_take(void);   // clean async screenshot of the next frame (Capture button, Window → Take Screenshot)
static int s2pad_blocked(void);
static home_quit g_hq;   // the Home button's hold and quit prompt (home_quit.h): while the prompt is open the controllers' input goes to it, not to the game
// Before a controller's state is read, on every report of it: the hold and the prompt have a step only when they are at something or this controller's Home is down (or was, on any), not a
// look at every controller there is hundreds of times a second. Another controller's Home comes with a report of its own
static void hq_poll_for(int home) { if (home || g_hq.home || g_hq.phase != HQ_IDLE) hq_poll(); }
static int g_press_to_join, g_press_to_join_env;   // DM_PAD_PRESS_TO_JOIN=1 or after Controls > Reassign Players, below gcpad_report
static int pad_join(const void *owner, const char *name);
static const char *pad_name(GCController *c);
static void pad_lights(GCController *c, int p);
static void pads_motion_changed(GCController *gone);
// GameController's controllers that the host reads from their HID reports instead, so they stay unread here: identical pads (pad_hid_mac.h) and original Joy-Cons (pad_jc1_mac.h)
static int pad_gc_unread(GCController *c) { return hidpad_gc_unread(c) || jc1_gc_unread(c); }
// Passive Switch Pro HID stick fallback (motion_pro_mac.h): check both mapped and unmapped GameController sticks so a system-remapped axis still counts as live
static GCController *g_pro_gc, *g_pro_gc_prev, *g_pro_gc_gone;
static int pro_gc_stick_nonzero(GCController *c, int right) {
    GCExtendedGamepad *g = c.extendedGamepad;
    GCControllerDirectionPad *d = right ? g.rightThumbstick : g.leftThumbstick;
    if (d.xAxis.value != 0.f || d.yAxis.value != 0.f) return 1;
    id<GCDirectionPadElement> u = c.input.unmappedInput.dpads[right ? GCInputRightThumbstick : GCInputLeftThumbstick];
    return u && (u.xAxis.value != 0.f || u.yAxis.value != 0.f);
}
// A and B as the game gets them on every controller, so the button that chooses in Smash chooses here too: the right one, and the bottom one goes back (pad_apple.h dm_pad_face)
static void pad_gc_ab(GCController *c, int *a, int *b) {
    GcPad *d = gcpad_of(c); uint64_t m = d ? gcpad_buttons(d) : dm_pad_face(c.extendedGamepad); *a |= !!(m & DM_BTN_A); *b |= !!(m & DM_BTN_B);
}
static int pad_gc_home(GCController *c) { GcPad *d = gcpad_of(c); return d ? (gcpad_buttons(d) & GCPAD_HOME) != 0 : c.extendedGamepad.buttonHome.isPressed; }
static int s2pad_blocked(void);
static void pads_gate(void) { gcpad_gate(!s2pad_blocked()); }   // whether GameController's controllers play: after anything it goes by has changed. (The others ask at every report, on the main thread)
// Sticks that GameController leaves at 0 and the pad's HID reports have (motion_pro_mac.h), handed to its queue
static void pad_pro_sticks(GcPad *d) {
    if (!g_pro_sticks || !d || !d->pro || pad_gc_unread(d->c)) return;
    int p = g_merge ? 0 : pad_slot_of(&g_slots, (__bridge const void *)d->c); if (p < 0) return;
    const int nz = atomic_load(&d->nz); int32_t st[4] = {0}; int mask = dm_pro_sticks(p, (int[2]){nz & 1, nz >> 1 & 1}, st);
    gcpad_override(d, mask, st);
}
static __weak GCController *g_merge_gc;   // DM_PAD_MERGE: the one of GameController's that has player 1's rumble, the one last used
// What a controller of GameController's means besides the game, which has its state already (pad_gc_mac.h): the main thread's side of a press
static void gcpad_report(GcPad *d, uint64_t state, int what) {
    GCController *c = d->c; const void *who = (__bridge const void *)c;
    if (what & GCPAD_EVENT) hidpad_gc_event(c);
    if (!g_in.pad_on) return;
    const uint64_t m = state & ~GCPAD_HOME; const int home = (state & GCPAD_HOME) != 0; int fresh = 0;
    if (!pad_gc_unread(c)) fresh = pad_last_press(&g_last, who, m | (home ? PAD_LAST_HOME : 0));
    hq_poll_for(home); if (d->gone || hq_blocks_input(g_hq.phase)) return;
    int p = g_merge ? 0 : pad_slot_of(&g_slots, who);
    if (p < 0 && (!g_press_to_join || pad_gc_unread(c))) return;   // a controller read from its HID reports: GameController's controller of it stays unread
    if (p < 0) {   // DM_PAD_PRESS_TO_JOIN=1: it joins at its first button, which the game gets as the pad is given its player (gcpad_join), let go again since or not
        if (!pad_slot_ready(&g_slots, who, m) || (p = pad_join(who, pad_name(c))) < 0) return;
        g_held[p] = c; dm_haptics_apple_controller(p, c); gcpad_join(d, p, m); pad_lights(c, p); dm_motion_attach(c, p); pads_motion_changed(nil);
    }
    if (cp_poll()) return;   // the controller applet's prompt has the controllers (front_ctrl_support)
    if (m) merge_rumble_to(NULL);   // DM_PAD_MERGE: a button on this controller takes player 1's rumble back from a Switch 2 pad or Joy-Cons read from HID
    if (!g_merge) dm_haptics_apple_controller(p, c); else if (m || what & GCPAD_MOVED) { g_merge_gc = c; dm_haptics_apple_controller(0, c); }
    pad_pro_sticks(d);
    if (fresh || what & GCPAD_MOVED) cursor_hide_for_input();
    pads_gate();
}
static int hidpad_can_compare(GCController *c) {
    return g_in.key && g_in.pad_on && gcpad_of(c) != nil;
}
// Home and Capture: without this macOS takes them as system gestures (Home opens the Games app). Capture takes a screenshot (shot_take), Home quits when it is held (hq_poll).
// macOS 27 respects the claim when the Home button setting for apps lets the app decide (hq_log_setting names it in the log)
static void pad_keep_system_buttons(GCController *c) {
    for (NSString *b in @[GCInputButtonHome, GCInputButtonShare]) c.physicalInputProfile.buttons[b].preferredSystemGestureState = GCSystemGestureStateDisabled;
    c.extendedGamepad.buttonHome.pressedChangedHandler = ^(GCControllerButtonInput *b, float v, BOOL down) { (void)b; (void)v; (void)down; if (g_in.pad_on) hq_poll(); };
    GCControllerButtonInput *share = c.physicalInputProfile.buttons[GCInputButtonShare];
    share.pressedChangedHandler = ^(GCControllerButtonInput *b, float v, BOOL down) {
        (void)b; (void)v;
        if (down) dispatch_async(dispatch_get_main_queue(), ^{ if (!s2pad_blocked()) shot_take(); });
    };
}
static const char *pad_name(GCController *c) { return c.vendorName.UTF8String ?: "?"; }
// Player lights of player p (pad_apple.h), and a log line when it has a player
static void pad_lights(GCController *c, int p) {
    if (dm_pad_lights(c, p)) LOG("controller '%s': player lights %d", pad_name(c), p + 1);
    else if (p >= 0) LOG("controller '%s': player lights off (players 5-8 have them on pads with a coloured light only)", pad_name(c));
}
static void npad_name(int p, char *out, size_t cap) { uint32_t id = dm_player_npad(p); if (id == 0x20) snprintf(out, cap, "handheld"); else snprintf(out, cap, "%u", id); }
// The players' raw HID motion and Pro stick fallback follow the controllers (gone: one just removed, still listed): each model in motion_pro_mac.h counted on its own
static int pro_gc_player(GCController *c) { return g_merge ? 0 : pad_slot_of(&g_slots, (__bridge const void *)c); }
static int pro_gc_sticks(int player, int nz[2]) {
    GCController *c = g_pro_gc;
    if (!c || !c.extendedGamepad || pad_gc_unread(c) || pro_gc_player(c) != player) return 0;
    nz[0] = pro_gc_stick_nonzero(c, 0); nz[1] = pro_gc_stick_nonzero(c, 1);
    return 1;
}
static void pro_stick_changed(int player) {
    GCController *c = g_pro_gc;
    if (!c || pro_gc_player(c) != player) c = g_pro_gc_prev;
    if (!c || c == g_pro_gc_gone || !c.extendedGamepad || pad_gc_unread(c) || pro_gc_player(c) != player) return;
    if (![GCController.controllers containsObject:c]) return;
    pad_pro_sticks(gcpad_of(c));
}
static void pads_motion_changed(GCController *gone) {
    int count[PRO_MODELS] = {0}, player[PRO_MODELS];
    for (int m = 0; m < PRO_MODELS; m++) player[m] = -1;
    GCController *pro = nil;
    for (GCController *c in GCController.controllers) {
        int m = c != gone && c.extendedGamepad && !pad_gc_unread(c) ? pro_model_of_controller(c.productCategory.UTF8String, c.vendorName.UTF8String) : -1;
        if (m >= 0) { count[m]++; player[m] = g_merge ? 0 : pad_slot_of(&g_slots, (__bridge const void *)c); if (m == PRO_MODEL_PRO) pro = c; }
    }
    g_pro_gc_prev = g_pro_gc; g_pro_gc = count[PRO_MODEL_PRO] == 1 ? pro : nil; g_pro_gc_gone = gone;
    dm_motion_pro_players(count, player);
    g_pro_gc_prev = nil; g_pro_gc_gone = nil;
}
static void pro_devices_changed(void) { pads_motion_changed(nil); }
// DM_PAD_PRESS_TO_JOIN=1: a controller is no player until one of its buttons is pressed, then it is the lowest player free, as a console's "press a button" screen.
// Whatever the port, the order of connection or the link (Bluetooth has no port), and for identical pads too: so the players pick their own order. Not with DM_PAD_MERGE
// A raw HID pad joins this way without the setting too (hidpad_first_press), and then takes its slot as a connecting controller does (pad_slot_take)
static int pad_join(const void *owner, const char *name) {
    int p = g_press_to_join ? pad_slot_take_lowest(&g_slots, owner, name) : pad_slot_take(&g_slots, owner, name); char nb[16];
    if (p < 0) { LOG("controller '%s': a button pressed, but all %d players are taken", name, DM_PLAYERS); return -1; }
    npad_name(p, nb, sizeof nb); LOG("controller '%s': a button pressed: player %d (npad %s)", name, p + 1, nb);
    dm_pad_players(pad_slot_mask(&g_slots));
    return p;
}
// Called at start and on every connect / disconnect (gone: the controller that was just removed, nil on a connect).
// One that went first gives up its player and lets go of its buttons, and only then are its lights, motion and rumble seen to: whatever those take, a dead controller holds nothing down
static void pads_match_sync(void);
static void pads_changed(GCController *gone) {
    pads_gate();
    if (g_merge) {
        GCController *some = nil;
        for (GcPad *d in [g_gcpads copy]) if (d->c == gone || pad_gc_unread(d->c)) {
            GCController *c = d->c; gcpad_close(d); merge_drop((__bridge const void *)c);   // nothing of it stays pressed, and what the others hold does
            if (!jc1_gc_unread(c)) pad_lights(c, -1);
            dm_motion_detach(c, 0);
        }
        for (GCController *c in GCController.controllers) if (c != gone && pad_gc_unread(c)) pad_keep_system_buttons(c);   // read from HID (pad_jc1_mac.h / pad_hid_mac.h), a lone Joy-Con's too (no extended gamepad profile)
        for (GCController *c in GCController.controllers) if (c.extendedGamepad && c != gone && !pad_gc_unread(c)) {
            int fresh = !gcpad_of(c);
            pad_keep_system_buttons(c);
            dm_motion_attach(c, 0);   // every controller is player 1: the last one moved drives its six-axis sensor
            gcpad_assign(gcpad_open(c), 0); some = c;
            if (fresh) { pad_lights(c, 0); g_merge_gc = c; dm_haptics_apple_controller(0, c); pad_log_transport(c); }
        }
        GCController *has = g_merge_gc;
        if (!some || !has || has == gone || pad_gc_unread(has)) { g_merge_gc = some; dm_haptics_apple_controller(0, some); }
        pads_motion_changed(gone); pads_match_sync();
        return;
    }
    hidpad_twins_eval(gone); hidpad_twins_release();   // identical pads (pad_hid_mac.h): those GameController lists them all of again go back to it first
    NSArray<GCController *> *now = GCController.controllers; char nb[16];
    for (GCController *c in now) if (c != gone && jc1_gc_unread(c)) pad_keep_system_buttons(c);   // read from HID (pad_jc1_mac.h), a lone Joy-Con's too (no extended gamepad profile)
    GCController *left[DM_PLAYERS] = {nil}; int any = 0;
    for (int p = 0; p < DM_PLAYERS; p++) if (g_held[p] && (g_held[p] == gone || ![now containsObject:g_held[p]] || pad_gc_unread(g_held[p]))) {
        left[p] = g_held[p]; any = 1;
        gcpad_close(gcpad_of(left[p])); pad_slot_free(&g_slots, (__bridge const void *)left[p]); g_held[p] = nil;
        dm_pad_set_player(p, 0, 0, 0, 0, 0);   // nothing stays pressed
    }
    if (any) dm_pad_players(pad_slot_mask(&g_slots));
    for (int p = 0; p < DM_PLAYERS; p++) if (left[p]) {
        npad_name(p, nb, sizeof nb); LOG("controller '%s' disconnected: player %d (npad %s) is free", pad_name(left[p]), p + 1, nb);
        if (!jc1_gc_unread(left[p])) pad_lights(left[p], -1);   // pad_jc1_mac.h drives an original Joy-Con's own lights over HID
        dm_motion_detach(left[p], p);
        dm_haptics_apple_controller(p, nil);
    }
    if (gone) { gcpad_close(gcpad_of(gone)); pad_slot_free(&g_slots, (__bridge const void *)gone); }   // one without a player, and any held-until-release entry of it
    for (GCController *c in now) if (c.extendedGamepad && c != gone && pad_slot_of(&g_slots, (__bridge const void *)c) < 0) {
        if (pad_gc_unread(c)) { gcpad_close(gcpad_of(c)); pad_slot_free(&g_slots, (__bridge const void *)c); pad_keep_system_buttons(c); continue; }   // read from IOKit; Home and Capture stay out of macOS's hands
        if (g_press_to_join) {   // a player at its first button (gcpad_report)
            pad_keep_system_buttons(c);
            if (!gcpad_of(c)) {
                if (c.playerIndex != GCControllerPlayerIndexUnset) pad_lights(c, -1);
                LOG("controller '%s' connected: press a button to play%s", pad_name(c), g_press_to_join_env ? " (DM_PAD_PRESS_TO_JOIN)" : ""); pad_log_transport(c);
            }
            gcpad_open(c);
            continue;
        }
        int p = pad_slot_take(&g_slots, (__bridge const void *)c, pad_name(c));
        if (p < 0) {
            if (c.playerIndex != GCControllerPlayerIndexUnset) pad_lights(c, -1);
            LOG("controller '%s' connected: all %d players are taken, not used", pad_name(c), DM_PLAYERS);
            continue;
        }
        g_held[p] = c; pad_keep_system_buttons(c); pad_lights(c, p);
        dm_motion_attach(c, p); dm_haptics_apple_controller(p, c);
        npad_name(p, nb, sizeof nb); LOG("controller '%s' connected: player %d (npad %s)%s", pad_name(c), p + 1, nb, c.motion.hasRotationRate ? ", with motion (gyro)" : ""); pad_log_transport(c);
        gcpad_assign(gcpad_open(c), p);
    }
    hidpad_twins_take(gone);   // the pads of a model GameController lists fewer of, a player each
    dm_pad_players(pad_slot_mask(&g_slots));
    pads_motion_changed(gone);
    cp_poll();   // a controller came or went while the controller applet's prompt is up
    pads_match_sync();
}
// Display sleep: macOS counts keyboard and mouse input as user activity, not a controller's, so in controller-only play the display dims and locks; the latency
// activity in front_run keeps the system awake, not the display. While the game window is key the display stays awake (NSActivityIdleDisplaySleepDisabled);
// losing focus or being minimized lets it sleep again. An explicit lock or sleep is not held off, and no input is synthesized
static id g_display_activity;
static void display_awake(int on) {
    if (on && !g_display_activity)
        g_display_activity = [NSProcessInfo.processInfo beginActivityWithOptions:NSActivityIdleDisplaySleepDisabled reason:@"NxNative active game window"];
    else if (!on && g_display_activity) { [NSProcessInfo.processInfo endActivity:g_display_activity]; g_display_activity = nil; }
}
// Focus: a window that is no longer key sees no key-up, mouse-up or (without DM_PAD_BACKGROUND=1) controller release, so whatever is held when it loses focus (another app, the
// text box, minimized) would stay pressed in the game. The front end releases only what it pressed itself: scripted buttons and sticks have their own path, and the touch is also
// DM_KEYS / DM_CTL's (hle_hid.c). With DM_PAD_BACKGROUND=1, keyboard and mouse still release on focus loss while controllers stay active and GameController delivers background
// button-up events; minimizing still releases controllers immediately; an in-app box holds the game's input instead. When paused controllers resume, each is read as it is now.
static int g_mouse_down;   // touch owner in DmGameView: 0 = none, 1 = left mouse (1 finger), 2 = right mouse (2 fingers), 3 = trackpad pinch (2 fingers)
// Nothing the controllers pressed stays pressed (focus lost, minimized, modal dialog, or the Home quit prompt open)
static void pads_release(void) {
    gcpad_gate(0);   // first: a report of GameController's that is on its way is not given to the game after this (pads_gate opens it again)
    if (g_merge) { pad_merge_clear(&g_merged, merged_out); return; }
    for (int p = 0; p < DM_PLAYERS; p++) if (g_held[p]) dm_pad_set_player(p, 0, 0, 0, 0, 0);
    for (hid_pad *d = g_hidpads; d; d = d->next) { int p = pad_slot_of(&g_slots, d); if (p >= 0) dm_pad_set_player(p, 0, 0, 0, 0, 0); }
    for (gip_pad *d = g_gippads; d; d = d->next) { int p = pad_slot_of(&g_slots, d); if (p >= 0) dm_pad_set_player(p, 0, 0, 0, 0, 0); }
    for (s2_pad *d = dm_switch2_pads(); d; d = d->next) { int p = s2pad_player(d); if (p >= 0) { dm_pad_set_player(p, 0, 0, 0, 0, 0); dm_joy_set(p, 0, 0, 0, 0); dm_joy_set(p, 1, 0, 0, 0); } }
    for (jc1_pad *d = g_jc1_pads; d; d = d->next) { int p = jc1pad_player(d); if (p >= 0) { dm_pad_set_player(p, 0, 0, 0, 0, 0); dm_joy_set(p, 0, 0, 0, 0); dm_joy_set(p, 1, 0, 0, 0); } }
}
static void hidpad_motion_clear(void) {   // the gyro of identical Pro Controllers read from IOKit (pad_hid_mac.h)
    for (hid_pad *d = g_hidpads; d; d = d->next) { int p = hidpad_full(d) ? pad_slot_of(&g_slots, d) : -1; if (p >= 0) dm_motion_clear_hid(p); }
}
// Each controller read as it is now (focus back, deminiaturized, or the Home quit prompt closed)
static void pads_reread(void) {
    pads_gate(); for (GcPad *d in [g_gcpads copy]) if (!pad_gc_unread(d->c)) gcpad_sync(d);
    for (hid_pad *d = g_hidpads; d; d = d->next) hidpad_read(d);
    for (gip_pad *d = g_gippads; d; d = d->next) gippad_read(d);
    for (s2_pad *d = dm_switch2_pads(); d; d = d->next) s2pad_read(d);
    for (jc1_pad *d = g_jc1_pads; d; d = d->next) jc1pad_read(d);
    kbd_hid_reread();
}
static void hq_close(void);
static void kbd_release(void) {
    key_state_clear(&g_key_state); push(); memset(g_ui_down, 0, sizeof g_ui_down);
    kbd_hid_release();
    if (g_mouse_down) { g_mouse_down = 0; dm_touch_set(NULL, 0); }
}
static int g_s2_cap_held;
static int s2_capture_down(void) {
    for (s2_pad *x = dm_switch2_pads(); x; x = x->next) if (s2_pad_capture(&x->st)) return 1;
    return 0;
}
static void ui_rest(void);
// While the window is left (another app, minimized) no hold counts: each ends here, and as the window is back a button has to be let go before it means anything again. Home (g_hq.home), the player prompt's A and B, the
// Capture button, the boxes' buttons and the guide's (ui_rest), the Joy-Cons' gestures (dm_switch2_active, dm_jc1_active), the page's (front_web_mask). Only the game reads what is held then, as ever
static void input_apply(front_mac_input_diff d) {
    if (d.pad_release) gcpad_gate(0);
    if (d.gc_bg_changed) GCController.shouldMonitorBackgroundEvents = g_in.gc_bg ? YES : NO;
    if (d.kbd_release) kbd_release();
    if (d.pad_release) {
        g_s2_cap_held = 1; g_hq.home = 1; g_cp.a_up = g_cp.b_up = 0;
        dm_motion_pro_active(0); hidpad_motion_clear();
        dm_switch2_active(0); dm_jc1_active(0);
        pads_release(); ui_rest();
    }
    if (d.pad_resume) {
        dm_motion_pro_active(1);
        dm_switch2_active(1); dm_jc1_active(1);
        pads_reread(); gcpad_wait(); gcpad_flush(); hq_poll(); cp_poll(); front_web_mask();   // what is up now is seen up, though its controller has nothing new to report
    }
}
static _Atomic int g_ui_leaving;   // the app is quitting and waits for the game to leave: nothing more is asked of the player
static _Atomic int g_ui_dead;   // the GPU is lost: the only box left is the one that says so. Set on the main thread, read on the game's too
static void input_sync(int key, int miniaturized) {
    if (g_ui_dead) { key = 1; miniaturized = 0; }   // its notice, in a window of its own, is worked with the controllers too
    input_apply(front_mac_input_sync(&g_in, key, miniaturized, 0));
}
static void (^g_sync_hold)(void);   // main thread: syncs minimize/focus-pause hold state across window and modal changes
// Raw HID gamepads (pad_hid_mac.h): a player slot each, as a GameController controller, named by the device's product name. Identical pads that GameController lists
// fewer of are read the same way, an identical Pro Controller from its report 0x30.
// A HID device that declares a GamePad or Joystick collection only claims to be a controller: a keyboard and mouse receiver can declare one and never send a report through it
// (a Keychron Link, 3434:d030, GitHub issue #1657), and nothing in its descriptor tells it from a pad at rest. So a raw HID pad is a player from its first button press, not
// from its connection, with or without DM_PAD_PRESS_TO_JOIN: a device that never presses takes no player from a real controller. An identical pad (twin) is a model
// GameController lists, so it is a player at its connection unless the setting is on
static int hidpad_first_press(const hid_pad *d) { return !g_merge && (g_press_to_join || (!d->twin && !d->virtual_hid)); }
// Whether it is a controller as far as anyone can tell: every count of the controllers there are goes by this (hands). At rest it may be such a receiver, and then nobody is there
static int hidpad_there(const hid_pad *d) { return d->twin || d->pressed || pad_slot_of(&g_slots, d) >= 0; }
static int hidpad_player(const hid_pad *d) { return g_merge ? 0 : pad_slot_of(&g_slots, d); }
// A pad of Nintendo's protocol (pad_hid_mac.h) shows its player on its lights, and its player's rumble goes to it once it answers
static void hidpad_show_player(hid_pad *d, int p, uint64_t m) {
    hidpad_lights(d, p);
    if (!hidpad_rumbles(d)) return;
    if (g_merge) { if (m) merge_rumble_to(dm_hidpad_rumble); return; }
    if (d->sink != p + 1) { d->sink = p + 1; dm_haptics_apple_set_sink(p, dm_hidpad_rumble); }   // its rumble goes over HID, not to a Core Haptics engine
}
static void hidpad_read(hid_pad *d) {
    if (!g_in.pad_on) return;
    if (pad_last_press(&g_last, d, (hidpad_full(d) ? d->pro_m : pad_hid_buttons(&d->st)) | (hidpad_home(d) ? PAD_LAST_HOME : 0))) { d->pressed = 1; dm_haptics_apple_hid_pressed(hidpad_entry(d->hid)); }   // this one is not the pad another player waits for
    hq_poll_for(hidpad_home(d));   // Home and the prompt's A and B come from these pads too
    if (hq_blocks_input(g_hq.phase)) return;
    int p = hidpad_player(d), full = hidpad_full(d);
    uint64_t m = full ? d->pro_m : pad_hid_buttons(&d->st);
    if (p < 0 && (!hidpad_first_press(d) || !pad_slot_ready(&g_slots, d, m) || (p = pad_join(d, d->name)) < 0)) return;   // joins at its first button
    hidpad_show_player(d, p, m);
    if (cp_poll()) return;   // the controller applet's prompt has the controllers
    if (full) { pad_set(d, p, m, d->pro_s[0], d->pro_s[1], d->pro_s[2], d->pro_s[3]); return; }
    int32_t s[4]; pad_hid_sticks(&d->st, s);
    pad_set(d, p, m, s[0], s[1], s[2], s[3]);
}
static void hidpad_attach(hid_pad *d) {
    if (hidpad_first_press(d)) { LOG("controller '%s' (HID, %s) connected: press a button to play%s", d->name, hidpad_transport(d), g_press_to_join_env ? " (DM_PAD_PRESS_TO_JOIN)" : ""); hidpad_read(d); return; }
    int p = g_merge ? 0 : pad_slot_take(&g_slots, d, d->name); char nb[16];
    if (p < 0) { LOG("controller '%s' (HID) connected: all %d players are taken, not used", d->name, DM_PLAYERS); return; }
    npad_name(p, nb, sizeof nb); LOG("controller '%s' (HID, %s) connected: player %d (npad %s)", d->name, hidpad_transport(d), p + 1, nb);
    if (!g_merge) dm_pad_players(pad_slot_mask(&g_slots));   // merged, every controller is player 1, as pads_changed has it
    hidpad_read(d);
}
static void hidpad_motion(hid_pad *d, const float acc[3], const float rot[3], uint64_t ns) {
    int p = g_in.pad_on && !g_merge ? pad_slot_of(&g_slots, d) : -1; if (p < 0) return;
    dm_motion_set_hid(p, acc, rot, ns);
}
static void hidpad_models_changed(void) { pads_changed(nil); }
static void hidpad_detach(hid_pad *d) {   // d is already off g_hidpads
    if (g_merge) {
        LOG("controller '%s' (HID) disconnected", d->name);
        int rumbles = 0; for (hid_pad *o = g_hidpads; o; o = o->next) rumbles |= hidpad_rumbles(o);
        if (!rumbles && g_merge_sink == dm_hidpad_rumble) merge_rumble_to(NULL);
        merge_drop(d);
        return;
    }
    int p = pad_slot_free(&g_slots, d); char nb[16]; if (p < 0) return;
    dm_pad_set_player(p, 0, 0, 0, 0, 0);   // first: nothing stays pressed
    dm_pad_players(pad_slot_mask(&g_slots));
    if (hidpad_full(d)) dm_motion_clear_hid(p);
    if (d->sink) { d->sink = 0; dm_haptics_apple_set_sink(p, NULL); }
    npad_name(p, nb, sizeof nb); LOG("controller '%s' (HID) disconnected: player %d (npad %s) is free", d->name, p + 1, nb);
    cp_poll();   // one controller fewer to wait for, or one player fewer
}
// Wired Xbox One (GIP) and Xbox 360 (XUSB) pads over USB that macOS has no driver for (pad_gip_mac.h): a player from its connection, as a GameController controller (a GIP/XUSB
// pad is a gamepad, unlike a raw HID device's GamePad collection), or at its first button press with DM_PAD_PRESS_TO_JOIN. A GIP pad's Xbox button is Home (hq_buttons)
static void gippad_rumble_to(gip_pad *d, int p) { if (!g_merge && dm_gip_rumbles(d)) dm_haptics_apple_set_sink(p, dm_gip_rumble); }   // its player's rumble goes over the cable, not to a Core Haptics engine
static void gippad_read(gip_pad *d) {
    if (!g_in.pad_on) return;
    pad_last_press(&g_last, d, d->st.buttons | (d->st.guide ? PAD_LAST_HOME : 0));
    hq_poll_for(d->st.guide);   // Home and the prompt's A and B come from these pads too
    if (hq_blocks_input(g_hq.phase)) return;
    int p = g_merge ? 0 : pad_slot_of(&g_slots, d);
    if (p < 0) {   // DM_PAD_PRESS_TO_JOIN=1: joins at its first button
        if (!g_press_to_join || !pad_slot_ready(&g_slots, d, d->st.buttons) || (p = pad_join(d, d->name)) < 0) { dm_gip_lights(d, -1); return; }
        gippad_rumble_to(d, p);
    }
    dm_gip_lights(d, p);
    if (cp_poll()) return;   // the controller applet's prompt has the controllers
    if (d->st.buttons && dm_gip_rumbles(d)) merge_rumble_to(dm_gip_rumble);
    pad_set(d, p, d->st.buttons, d->st.s[0], d->st.s[1], d->st.s[2], d->st.s[3]);
}
static void gippad_attach(gip_pad *d) {
    if (g_press_to_join && !g_merge) { dm_gip_lights(d, -1); LOG("controller '%s' (USB) connected: press a button to play%s", d->name, g_press_to_join_env ? " (DM_PAD_PRESS_TO_JOIN)" : ""); cp_poll(); return; }
    int p = g_merge ? 0 : pad_slot_take(&g_slots, d, d->name); char nb[16];
    dm_gip_lights(d, p);
    if (p < 0) { LOG("controller '%s' (USB) connected: all %d players are taken, not used", d->name, DM_PLAYERS); return; }
    npad_name(p, nb, sizeof nb); LOG("controller '%s' (USB) connected: player %d (npad %s)", d->name, p + 1, nb);
    if (!g_merge) dm_pad_players(pad_slot_mask(&g_slots));
    gippad_rumble_to(d, p);
    cp_poll();   // one controller fewer to wait for
}
static void gippad_detach(gip_pad *d) {   // d is already off g_gippads
    if (g_merge) {
        LOG("controller '%s' (USB) disconnected", d->name);
        int rumbles = 0; for (gip_pad *o = g_gippads; o; o = o->next) rumbles |= dm_gip_rumbles(o);
        if (!rumbles && g_merge_sink == dm_gip_rumble) merge_rumble_to(NULL);
        merge_drop(d);
        return;
    }
    int p = pad_slot_free(&g_slots, d); char nb[16]; if (p < 0) { cp_poll(); return; }   // one that had not joined: one fewer waiting
    dm_pad_set_player(p, 0, 0, 0, 0, 0);   // first: nothing stays pressed
    dm_pad_players(pad_slot_mask(&g_slots));
    dm_haptics_apple_set_sink(p, NULL);
    npad_name(p, nb, sizeof nb); LOG("controller '%s' (USB) disconnected: player %d (npad %s) is free", d->name, p + 1, nb);
    cp_poll();   // one player fewer
}
// Switch 2 controllers over Bluetooth LE (pad_switch2_apple.h): a pad is a player's controller, as a GameController one or a raw HID pad
static int s2pad_player(s2_pad *d) { return g_merge ? 0 : pad_slot_of(&g_slots, d); }
// DM_PAD_MERGE: player 1's rumble follows the controller last used, as gcpad_report hands it to a GameController one
static void merge_rumble_to(void (*sink)(const dm_haptic_state *)) {
    if (!g_merge || g_merge_sink == sink) return;
    g_merge_sink = sink; dm_haptics_apple_set_sink(0, sink);
}
// The app is ending: the controllers whose motors are driven from here are told to stop (dm_haptics_apple_set_last)
static void s2_rumble_last(void) { dm_switch2_rumble_last(g_rumble_last); }
static void pads_rumble_last(dispatch_group_t out) {
    static void (*const kinds[])(void) = {hidpad_rumble_tick, jc1_rumble_tick, s2_rumble_last, gip_rumble_exit};   // the last waits 25 ms for its cable if it had a buzz to end
    rumble_mail_finish(out, kinds, 4);
}
static int s2pad_blocked(void) { return !g_in.pad_on || hq_blocks_input(g_hq.phase) || cp_blocks_input(g_cp.phase); }   // no input to the game (pads paused, or the Home / controller prompt up): its Joy-Con states are not sent (pad_switch2_apple.m)
__attribute__((weak)) int dm_in_match(void) { return 0; }   // hle_smash.c
static const char *s2pad_way(const s2_pad *d) { return d->wired ? "USB" : "Bluetooth"; }
static void s2pad_read(s2_pad *d) {
    if (!g_in.pad_on) return;
    { uint64_t pressed; int32_t st[4]; if (s2_pad_input(&d->st, &pressed, st)) pad_last_press(&g_last, d, pressed | (s2_pad_home(&d->st) ? PAD_LAST_HOME : 0)); }
    hq_poll_for(s2_pad_home(&d->st));   // Home and the prompt's A and B come from these pads too
    if (hq_blocks_input(g_hq.phase)) return;
    int cap = s2_capture_down();
    if (cap && !g_s2_cap_held && !cp_blocks_input(g_cp.phase)) shot_take();
    g_s2_cap_held = cap;
    int p = s2pad_player(d);
    uint64_t m; int32_t s[4]; if (!s2_pad_input(&d->st, &m, s)) return;
    uint64_t eff = pad_map_apply(&g_padmap, m);   // unassigned GL / GR stay a no-op for press-to-join and DM_PAD_MERGE rumble
    if (p < 0) {   // DM_PAD_PRESS_TO_JOIN=1: joins at its first button
        if (!g_press_to_join || !pad_slot_ready(&g_slots, d, eff) || (p = pad_join(d, d->name)) < 0) return;
        dm_haptics_apple_set_sink(p, dm_switch2_rumble);   // its rumble goes to the controller itself, not to a Core Haptics engine
    }
    if (cp_poll()) return;   // the controller applet's prompt has the controllers
    if (eff) merge_rumble_to(dm_switch2_rumble);
    pad_set(d, p, m, s[0], s[1], s[2], s[3]);
}
static int s2pad_attach(s2_pad *d) {   // 1: kept (a player, or waiting for its first button press); 0: no free player (pad_switch2_apple.h)
    if (g_press_to_join && !g_merge) { LOG("controller '%s' (%s) connected: press a button to play%s", d->name, s2pad_way(d), g_press_to_join_env ? " (DM_PAD_PRESS_TO_JOIN)" : ""); cp_poll(); return 1; }
    int p = g_merge ? 0 : pad_slot_take(&g_slots, d, d->name); char nb[16];
    if (p < 0) { LOG("controller '%s' (%s) connected: all %d players are taken, not used", d->name, s2pad_way(d), DM_PLAYERS); return 0; }
    npad_name(p, nb, sizeof nb); LOG("controller '%s' (%s) connected: player %d (npad %s)", d->name, s2pad_way(d), p + 1, nb);
    if (!g_merge) { dm_pad_players(pad_slot_mask(&g_slots)); dm_haptics_apple_set_sink(p, dm_switch2_rumble); }   // its rumble goes to the controller itself, not to a Core Haptics engine
    cp_poll();   // one controller fewer to wait for
    return 1;
}
static void s2pad_detach(s2_pad *d) {   // d is already off g_s2pads
    g_s2_cap_held = s2_capture_down();
    if (g_merge) {
        LOG("controller '%s' (%s) disconnected", d->name, s2pad_way(d));
        if (!dm_switch2_pads() && g_merge_sink == dm_switch2_rumble) merge_rumble_to(NULL);
        merge_drop(d);
        return;
    }
    int p = pad_slot_free(&g_slots, d); char nb[16]; if (p < 0) { cp_poll(); return; }   // one that had not joined: one fewer waiting
    dm_pad_set_player(p, 0, 0, 0, 0, 0);   // first: nothing stays pressed
    dm_pad_players(pad_slot_mask(&g_slots));
    dm_haptics_apple_set_sink(p, NULL);
    npad_name(p, nb, sizeof nb); LOG("controller '%s' (%s) disconnected: player %d (npad %s) is free", d->name, s2pad_way(d), p + 1, nb);
    cp_poll();   // one player fewer
}
// Original Joy-Cons read from their HID reports (pad_jc1_mac.h): a pad is one Joy-Con or a left and a right one, a player from its first button press as a raw HID pad
// (hidpad_first_press: with or without DM_PAD_PRESS_TO_JOIN), whose rumble goes to the Joy-Cons themselves
static int jc1pad_player(jc1_pad *d) { return g_merge ? 0 : pad_slot_of(&g_slots, d); }
static int jc1pad_blocked(void) { return s2pad_blocked(); }
static void jc1pad_read(jc1_pad *d) {
    if (!g_in.pad_on) return;
    { uint64_t pressed; int32_t st[4]; if (jc1_pad_state(d, &pressed, st)) pad_last_press(&g_last, d, pressed | (jc1_pad_home(d) ? PAD_LAST_HOME : 0)); }
    hq_poll_for(jc1_pad_home(d));   // Home and the prompt's A and B come from these pads too
    if (hq_blocks_input(g_hq.phase)) return;
    int p = jc1pad_player(d);
    uint64_t m; int32_t s[4]; if (!jc1_pad_state(d, &m, s)) return;
    if (p < 0) {   // joins at its first button
        if (!pad_slot_ready(&g_slots, d, m) || (p = pad_join(d, d->name)) < 0) return;
        dm_haptics_apple_set_sink(p, dm_jc1_rumble);
    }
    if (cp_poll()) return;   // the controller applet's prompt has the controllers
    if (m) merge_rumble_to(dm_jc1_rumble);
    pad_set(d, p, m, s[0], s[1], s[2], s[3]);
}
static void jc1pad_attach(jc1_pad *d) {
    if (g_merge) LOG("controller '%s' (HID) connected: player 1 (DM_PAD_MERGE)", d->name);
    else { LOG("controller '%s' (HID) connected: press a button to play", d->name); cp_poll(); }   // one more controller waiting to join
    jc1pad_read(d);
}
static void jc1pad_detach(jc1_pad *d) {   // d is already off g_jc1_pads
    if (g_merge) {
        LOG("controller '%s' (HID) disconnected", d->name);
        if (!g_jc1_pads && g_merge_sink == dm_jc1_rumble) merge_rumble_to(NULL);
        merge_drop(d);
        return;
    }
    int p = pad_slot_free(&g_slots, d); char nb[16]; if (p < 0) { cp_poll(); return; }   // one that had not joined: one fewer waiting
    dm_pad_set_player(p, 0, 0, 0, 0, 0);   // first: nothing stays pressed
    dm_pad_players(pad_slot_mask(&g_slots));
    dm_haptics_apple_set_sink(p, NULL);
    npad_name(p, nb, sizeof nb); LOG("controller '%s' (HID) disconnected: player %d (npad %s) is free", d->name, p + 1, nb);
    cp_poll();   // one player fewer
}
static void jc1pad_named(jc1_pad *d) { pad_slot_rename(&g_slots, d, d->name); }
static void jc1_models_changed(void) { pads_changed(nil); }
// Quit with the Home button (home_quit.h, LNPANDY/NX2Apple#336): held for 2 s it opens the prompt (home_quit_mac.h) over the game's view, A of the same controller quits through the same path as ⌘Q
// (NSApp terminate, so the save writer and the other exit handlers run as there), B or Home of any closes it. While the prompt is open the game is told it lost the focus, as the
// Switch's HOME menu does, and gets no controller input or touch; the keyboard and ⌘Q work as always. DM_HOME_QUIT=0 turns it off
static int g_hq_on;
static NSTimer *g_hq_timer;   // while Home is held: the time runs on without a button change
static NSView *g_hq_hold, *g_hq_prompt; static CAShapeLayer *g_hq_ring;
static char g_hq_text[HQ_TEXTS][256];
static void hq_start(void) {
    g_hq_on = hq_enabled(getenv("DM_HOME_QUIT"));
    char title[256]; snprintf(title, sizeof title, "Quit %s?", DM_GAME_NAME);
    const char *def[HQ_TEXTS] = {"Keep holding to quit", title, "Unsaved progress will be lost.", "Quit", "Cancel"};
    const char *text = getenv("DM_HOME_QUIT_TEXT");   // a front end's, in the player's language: one line per text, in home_quit.h's order
    for (int i = 0; i < HQ_TEXTS; i++) hq_text_line(text, i, def[i], g_hq_text[i], sizeof g_hq_text[i]);
    LOG("front end: hold the Home button to quit %s", g_hq_on ? "is on" : "is off (DM_HOME_QUIT=0)");
}
// The Home button setting for apps (macOS 27), once, when the first controller is there (GameController reads it only while one is connected): "system" in the log
// explains a hold that does nothing, since the system keeps Home whatever the host asks. A front end reads the setting itself (GCControllerHomeButtonSettingsManager)
static void hq_log_setting(void) {
#if defined(__MAC_27_0)
    if (@available(macOS 27.0, *)) {
        static int done; if (done) return;
        int any = 0; for (GCController *c in GCController.controllers) if (c.extendedGamepad) any = 1;
        if (!any) return;
        done = 1;
        GCControllerHomeButtonSettingCustomizationStatus by = GCControllerHomeButtonSettingCustomizationDefault; NSError *err = nil;
        GCControllerHomeButtonSettingInAppAction v = [[GCControllerHomeButtonSettingsManager new] readControllerHomeButtonInAppAction:&by withError:&err];
        LOG("front end: Home button in apps: %s (%s)%s%s", hq_in_app_name((long)v), by == GCControllerHomeButtonSettingCustomizationUser ? "set by the player" : "the system's default",
            err ? ", " : "", err ? err.localizedDescription.UTF8String : "");
    }
#endif
}
static const char g_key_who;       // the keyboard, in g_last
static int g_hq_waits;             // the quit prompt says that a save waits
static int g_hq_third;             // and offers the controller guide
static int hq_top(const void *owner);   // whether the controller that may answer holds its top button (any, without one), below
static int guide_room(void), guide_open(int paused); static void pads_reassign(void);
static const void *g_hq_owner;     // who asked to quit: the controller that held Home, or the keyboard (quit_asks). Only compared, never looked into
// Home, A and B of every controller together. *owner: the one that holds Home; once the prompt is open only its A counts, since the others may still be playing and hit A all the time. When it is
// gone (its battery, switched off) every A counts again, pressed anew. B and Home count from every controller
static void hq_buttons(int *home, int *a, int *b, const void **owner) {
    __block int any_home = 0, any_a = 0, any_b = 0, own_a = 0, holds = 0, there = *owner == &g_key_who; __block const void *holder = NULL; const void *was = *owner;
    void (^one)(const void *, int, int, int) = ^(const void *who, int h, int pa, int pb) {   // who NULL: a controller that comes again below, by the way it is read
        any_home |= h; any_a |= pa; any_b |= pb;
        if (who && who == was) { there = 1; holds = h; own_a = pa; }
        if (who && h && !holder) holder = who;
    };
    for (GCController *c in GCController.controllers) {
        if (!c.extendedGamepad) continue;
        int pa = 0, pb = 0; if (!jc1_gc_unread(c)) pad_gc_ab(c, &pa, &pb);   // Joy-Cons read from HID, below: two that play one each are still a pair here, whose A is the right one's B
        one(pad_gc_unread(c) ? NULL : (__bridge const void *)c, pad_gc_home(c), pa, pb);
    }
    for (s2_pad *d = dm_switch2_pads(); d; d = d->next) { int pa = 0, pb = 0; s2_pad_ab(&d->st, &pa, &pb); one(d, s2_pad_home(&d->st), pa, pb); }   // Switch 2 controllers
    for (jc1_pad *d = g_jc1_pads; d; d = d->next) { int pa = 0, pb = 0; jc1_pad_ab(d, &pa, &pb); one(d, jc1_pad_home(d), pa, pb); }   // original Joy-Cons read from HID (pad_jc1_mac.h)
    for (hid_pad *d = g_hidpads; d; d = d->next) { uint64_t m = hidpad_full(d) ? d->pro_m : pad_hid_buttons(&d->st); one(d, hidpad_home(d), !!(m & DM_BTN_A), !!(m & DM_BTN_B)); }   // raw HID pads (pad_hid_mac.h)
    for (gip_pad *d = g_gippads; d; d = d->next) one(d, d->st.guide != 0, !!(d->st.buttons & DM_BTN_A), !!(d->st.buttons & DM_BTN_B));   // Xbox One pads over USB (pad_gip_mac.h)
    *home = g_hq.phase == HQ_HOLDING && was && !holds ? 0 : any_home; *a = any_a; *b = any_b;   // two who press Home in turns hold nothing: when the one who began lets go, the other begins anew (hq_poll)
    if (g_hq.phase != HQ_PROMPT) { if (!holds) *owner = holder; }
    else if (there) *a = own_a;
    else if (*owner) { *owner = NULL; g_hq.a_up = g_hq.x_up = 0; if (g_hq_waits) *b = g_hq.b_up = 1; }   // while a save waits an A would lose it, and it may be meant for the game: the question closes instead
}
static void hq_fade(NSView *v, int in) {
    if (!v) return;
    if (NSWorkspace.sharedWorkspace.accessibilityDisplayShouldReduceMotion) { if (!in) [v removeFromSuperview]; return; }
    if (in) v.alphaValue = 0;
    [NSAnimationContext runAnimationGroup:^(NSAnimationContext *ctx) { ctx.duration = 0.18; v.animator.alphaValue = in ? 1 : 0; }
                        completionHandler:^{ if (!in) [v removeFromSuperview]; }];
}
static void hq_hide_hold(void) { [g_hq_timer invalidate]; g_hq_timer = nil; [g_hq_hold removeFromSuperview]; g_hq_hold = nil; g_hq_ring = nil; }
static void hq_hide_prompt(void) { hq_fade(g_hq_prompt, 0); g_hq_prompt = nil; }
static void request_app_terminate(void);
static int g_mapped;         // the player changed the game's own controller buttons: ctrl_guide.h custom
static int g_guide_paused;   // the controller guide was opened over a running game, which waits out of focus meanwhile, as behind the quit prompt
static int box_look_changed(const void *owner, const void **who, pad_kind *kind);   // the controller in hand, or owner while it is there, below
static NSString *box_look_symbol(const void *owner, int b);
static const void *g_hq_who; static pad_kind g_hq_kind;   // whose buttons the prompt shows
static int hq_look_changed(void) {
    const int was = g_hq_waits, third = g_hq_third; g_hq_waits = dm_fs_save_waiting(); g_hq_third = g_hq_owner != &g_key_who && guide_room();
    return box_look_changed(g_hq_owner, &g_hq_who, &g_hq_kind) | (was != g_hq_waits) | (third != g_hq_third);
}
static void hq_show_prompt(void) {   // with the buttons of whoever may answer; built again when those change, or a save begins or ends to wait
    NSView *cv = g_win.contentView, *was = g_hq_prompt; const int waits = g_hq_waits, keys = g_hq_owner == &g_key_who;
    NSString *note = waits ? @"Quitting now loses everything you played since your last save. Smash has not finished saving yet. Your earlier save is safe." : @(g_hq_text[HQ_TEXT_NOTE]);
    g_hq_prompt = hq_prompt_view(cv.bounds, waits ? @"Quit Smash without saving?" : @(g_hq_text[HQ_TEXT_TITLE]), note, waits ? @"Quit anyway" : @(g_hq_text[HQ_TEXT_QUIT]), @(g_hq_text[HQ_TEXT_CANCEL]),
                                 keys ? @"return" : box_look_symbol(g_hq_owner, PG_A), keys ? @"escape" : box_look_symbol(g_hq_owner, PG_B), waits);
    if (g_hq_third) hq_prompt_third(g_hq_prompt, @"Controllers", box_look_symbol(g_hq_owner, PG_X));
    [cv addSubview:g_hq_prompt]; if (was) [was removeFromSuperview]; else hq_fade(g_hq_prompt, 1);
}
static void hq_show_closing(void) {   // the answer was Quit. The game may have up to 15 s to leave (applicationShouldTerminate), and a question that no button answers looks like a hang
    NSView *cv = g_win.contentView, *was = g_hq_prompt;
    g_hq_prompt = hq_closing_view(cv.bounds, @"Smash is closing", g_hq_waits ? @"Smash is trying to finish saving. This takes up to 15 seconds." : @"This takes a few seconds.");
    [cv addSubview:g_hq_prompt]; [was removeFromSuperview];
}
static void hq_changed(hq_phase was, hq_phase now) {
    if (was == HQ_HOLDING) hq_hide_hold();
    switch (now) {
    case HQ_HOLDING:
        g_hq_timer = [NSTimer scheduledTimerWithTimeInterval:1.0 / 60 repeats:YES block:^(NSTimer *t) { (void)t; hq_poll(); }];
        break;
    case HQ_PROMPT: {
        pads_release();   // nothing the game held stays pressed while the prompt has the controllers
        if (g_mouse_down) { g_mouse_down = 0; dm_touch_set(NULL, 0); }
        dm_focus_set(2);
        hq_look_changed(); hq_show_prompt();
        LOG("front end: quit prompt open%s", g_hq_waits ? ", a save waits" : "");
        break;
    }
    case HQ_SETTLE:
        hq_hide_prompt(); if ((g_win.isKeyWindow || g_focus_keep) && !g_guide_paused && !g_hq.third) dm_focus_set(1);
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)((HQ_SETTLE_S + 0.05) * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{ hq_poll(); });   // a stuck button sends nothing that would end the wait
        LOG("front end: quit prompt closed, %s", g_hq.third ? "the controller guide comes" : "the game goes on");
        break;
    case HQ_IDLE:
        if (was == HQ_SETTLE) pads_reread();   // the game reads the controllers again, as they are now
        if (g_hq.third) { g_hq.third = 0; if (!guide_open(1) && (g_win.isKeyWindow || g_focus_keep)) dm_focus_set(1); }   // (something else is up since: the game goes on behind it)
        break;
    case HQ_QUIT:
        LOG("front end: quit from the Home button prompt"); hq_show_closing();
        request_app_terminate();   // as ⌘Q, outside any main-queue callback
        break;
    }
    pads_gate(); pads_match_sync();
}
static void hq_poll(void) {
    static int busy; if (!g_hq_on || !g_win || busy || !g_in.pad_on) return;   // (the window is left: also for one asked for before that)
    busy = 1;
    int home, a, b; hq_buttons(&home, &a, &b, &g_hq_owner);
    double now = CACurrentMediaTime();
    g_hq.x = g_hq.phase == HQ_PROMPT || g_hq.third ? hq_top(g_hq_owner) : 0;
    hq_phase was = g_hq.phase, ph = hq_step(&g_hq, now, home, a, b); if (was == HQ_PROMPT && g_hq_third) ph = hq_third(&g_hq, now);
    if (ph != was) hq_changed(was, ph);
    if (was == HQ_HOLDING && ph == HQ_IDLE && g_hq_owner) dispatch_async(dispatch_get_main_queue(), ^{ hq_poll(); });   // somebody else still holds it: from now on
    if (g_hq_prompt && ph == HQ_PROMPT && hq_look_changed()) hq_show_prompt();
    double fill = hq_ring(&g_hq, now);
    if (fill >= 0) {
        if (!g_hq_hold) { NSView *cv = g_win.contentView; CAShapeLayer *ring = nil; g_hq_hold = hq_hold_view(cv.bounds, @(g_hq_text[HQ_TEXT_HOLD]), &ring); g_hq_ring = ring; [cv addSubview:g_hq_hold]; hq_fade(g_hq_hold, 1); }
        hq_hold_set(g_hq_ring, fill);
    }
    busy = 0;
}
// Return or Escape on the keyboard while the prompt is open
static void hq_key(int quit) { hq_phase was = g_hq.phase, ph = hq_answer(&g_hq, CACurrentMediaTime(), quit); if (ph != was) hq_changed(was, ph); }
static void hq_close(void) {
    if (g_hq.phase == HQ_IDLE || g_hq.phase == HQ_QUIT) return;
    if (g_hq.phase == HQ_PROMPT) LOG("front end: quit prompt closed, the window lost the focus");
    hq_cancel(&g_hq); hq_hide_hold(); hq_hide_prompt(); pads_gate();
}
// The window is left (another app, minimized). The controllers stop first: while they still play, closing the prompt opens the gate for a moment, and a button held then reaches the game
static void window_left(int key, int miniaturized) { input_sync(key, miniaturized); hq_close(); }
// The controller applet's prompt (front.h front_ctrl_support, ctrl_prompt.h; GitHub issue #1640): the game asked for more players than it sees, and the game's thread waits while
// the prompt is up over the game, as the Switch's player screen. A controller that joins meanwhile is a player at once (its first button with DM_PAD_PRESS_TO_JOIN, its
// connection without), and the count on the card follows. A and B are the right and the bottom button, as in the Home prompt (a raw HID pad's A and B,
// pad_hid_mac.h); the press that makes a controller join does not count. Return or J is done, Escape or K closes it. The game gets no controller, keyboard or mouse input
// while it is up, nor until the A or B that closed it is let go. A front end passes the texts in the player's language as DM_CTRL_PROMPT_TEXT (cp_text)
static NSView *g_cp_view; static dispatch_semaphore_t g_cp_done; static int g_cp_ok, g_cp_shown_joined = -1, g_cp_shown_on = -1;
static void cp_buttons(int *a, int *b) {
    *a = *b = 0;
    for (GCController *c in GCController.controllers) if (c.extendedGamepad && !jc1_gc_unread(c)) pad_gc_ab(c, a, b);
    for (hid_pad *d = g_hidpads; d; d = d->next) { uint64_t m = hidpad_full(d) ? d->pro_m : pad_hid_buttons(&d->st); *a |= !!(m & DM_BTN_A); *b |= !!(m & DM_BTN_B); }
    for (s2_pad *d = dm_switch2_pads(); d; d = d->next) s2_pad_ab(&d->st, a, b);   // Switch 2 controllers (pad_switch2_apple.h)
    for (jc1_pad *d = g_jc1_pads; d; d = d->next) jc1_pad_ab(d, a, b);             // original Joy-Cons read from HID (pad_jc1_mac.h)
    for (gip_pad *d = g_gippads; d; d = d->next) { *a |= !!(d->st.buttons & DM_BTN_A); *b |= !!(d->st.buttons & DM_BTN_B); }   // Xbox One pads over USB (pad_gip_mac.h)
    kbd_hid_ab(a, b);
}
static int cp_waiting(void) {   // connected controllers that are no player yet: who may still join, so a HID device that has never pressed counts too (hidpad_first_press). The card then waits for an A instead of closing by itself
    if (g_merge) return 0;
    int n = 0;
    for (GCController *c in GCController.controllers) if (c.extendedGamepad && !pad_gc_unread(c) && pad_slot_of(&g_slots, (__bridge const void *)c) < 0) n++;
    for (jc1_pad *d = g_jc1_pads; d; d = d->next) if (pad_slot_of(&g_slots, d) < 0) n++;
    for (hid_pad *d = g_hidpads; d; d = d->next) if (pad_slot_of(&g_slots, d) < 0) n++;
    for (gip_pad *d = g_gippads; d; d = d->next) if (pad_slot_of(&g_slots, d) < 0) n++;
    for (s2_pad *d = dm_switch2_pads(); d; d = d->next) if (pad_slot_of(&g_slots, d) < 0) n++;
    n += kbd_hid_waiting();
    if (g_kbd_sep && g_kbd_slot < 0) n++;
    return n;
}
static const void *g_cp_who; static pad_kind g_cp_kind;
static void cp_show(void) {   // the card, built again when its count or its done action changes, or another controller is picked up
    int on = cp_can_confirm(&g_cp), other = box_look_changed(NULL, &g_cp_who, &g_cp_kind);
    if (g_cp_view && !other && g_cp_shown_joined == g_cp.joined && g_cp_shown_on == on) return;
    const char *env = getenv("DM_CTRL_PROMPT_TEXT"); char t[CP_TEXTS][256];
    for (int i = 0; i < CP_TEXTS; i++) cp_text(env, i, &g_cp, t[i], sizeof t[i]);
    NSView *cv = g_win.contentView, *v = hq_card_view(cv.bounds, @(t[CP_TEXT_TITLE]), [NSString stringWithFormat:@"%s\n%s", t[CP_TEXT_HINT], t[CP_TEXT_COUNT]], @(t[CP_TEXT_DONE]),
                                                   @(t[CP_TEXT_CANCEL]), box_look_symbol(NULL, PG_A), box_look_symbol(NULL, PG_B), on);
    if (g_cp_view) [g_cp_view removeFromSuperview];
    [cv addSubview:v]; if (!g_cp_view) hq_fade(v, 1);
    g_cp_view = v; g_cp_shown_joined = g_cp.joined; g_cp_shown_on = on;
}
// One step of the prompt (a button, a key, a controller joining, coming or going); returns whether it keeps the game's input
static int cp_poll(void) {
    if (g_cp.phase == CP_IDLE) return 0;
    int a, b, joined = dm_players_reported(); cp_buttons(&a, &b);
    if (!g_in.pad_on && g_cp.phase == CP_OPEN) a = b = 1;   // the window is left: both count as held from before (input_apply)
    int confirm = g_cp_confirm, cancel = g_cp_cancel; g_cp_confirm = g_cp_cancel = 0;
    cp_phase was = g_cp.phase, ph = cp_step(&g_cp, (double)now_ns() / 1e9, joined, cp_waiting(), a, b, confirm, cancel);
    if (was == CP_OPEN && ph == CP_OPEN) cp_show();
    if (was == CP_OPEN && ph != CP_OPEN) {
        hq_fade(g_cp_view, 0); g_cp_view = nil;
        LOG("front end: controller prompt closed: %d players (%s)", joined, g_cp.ok ? "done" : "canceled");
        g_cp_ok = g_cp.ok; dispatch_semaphore_signal(g_cp_done);
        ph = cp_step(&g_cp, (double)now_ns() / 1e9, joined, 0, a, b, 0, 0);   // nothing held: the game has its input at once
        if (ph != CP_IDLE) dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)((CP_SETTLE_S + 0.05) * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{ cp_poll(); });   // a stuck button sends nothing that would end the wait
    }
    if (ph == CP_IDLE) { pads_reread(); pads_match_sync(); return 0; }   // each controller read as it is now
    return 1;
}
// The game's thread goes on without its players: the app is quitting, or the GPU is lost
static void cp_dismiss(void) { if (g_cp.phase == CP_OPEN) { g_cp_cancel = 1; cp_poll(); } }
static int g_box_only, g_end_code = 70;   // this run is only a box that says why the game cannot start (front_start_box); the exit code of a box that ends the app
static pthread_mutex_t g_ui_turn = PTHREAD_MUTEX_INITIALIZER;   // one box or prompt over the game at a time
static void after_guide(void (^go)(void));   // at once, or when the controller guide has closed: what the game asks for waits behind it
int front_ctrl_support(int min, int max) {
    if (!g_layer || g_ui_dead) return -1;   // the GPU is lost: the controllers are its notice's, whatever the game still asks for
    pthread_mutex_lock(&g_ui_turn);   // not over another box
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    dispatch_async(dispatch_get_main_queue(), ^{ after_guide(^{
        if (g_ui_dead || g_ui_leaving) { g_cp_ok = -1; dispatch_semaphore_signal(done); return; }   // lost since, or quitting
        key_state_clear(&g_key_state); push();   // nothing the game held stays pressed while the prompt has the input
        kbd_hid_release();
        if (g_mouse_down) { g_mouse_down = 0; dm_touch_set(NULL, 0); }
        pads_release(); gcpad_flush();
        int a, b; cp_buttons(&a, &b);
        g_cp_done = done; cp_open(&g_cp, min, max, dm_players_reported(), a, b);
        LOG("front end: controller prompt open: %d to %d players wanted, %d in, %d controllers waiting to join", min, max, g_cp.joined, cp_waiting());
        cp_show(); cp_poll(); pads_match_sync();
    }); });
    dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
    int ok = g_cp_ok; pthread_mutex_unlock(&g_ui_turn);
    return ok;
}
// The host's own boxes over the game, worked with a controller alone: the on-screen keyboard (front_text_input; swkbd_osk.h, osk_view_mac.h) and the dialogs (front_message,
// front_user_select, front_gpu_lost; host_dialog.h, host_dialog_mac.h). As the prompt above: the game's thread waits, the main thread never does, so the controllers, whose reports
// and events all come on the main thread, stay live. The box reads what the game would (dm_input_peek: every controller, by the Switch's buttons, DM_KEYS and DM_CTL too) 60 times
// a second, while the game reads nothing (dm_input_hold_by), until the answer is given and every button and stick is let go. The keyboard's keys go to the box (ui_key).
// The quit prompt (Home) and the controller applet's prompt stop it; it goes on after them, and what is held then does not count
// The controller guide (ctrl_guide.h) is the third box: the player's, not the game's, so no thread waits for it
enum { UI_NONE, UI_KEYBOARD, UI_DIALOG, UI_GUIDE };
static int g_ui, g_ui_stopped, g_ui_pads;   // the box; stopped by a prompt at the last step; controllers were on then (they are off while the window is not in front)
static swkbd_osk g_osk; static host_dialog g_dlg; static ctrl_guide g_guide;
static void guide_radio(int on);
static void guide_click(int item);
static void (^g_ui_answer)(void);           // hands the answer over and wakes the game's thread: called once
static void ui_show(void);                  // draws the box as it is now
static void ui_look(int first);             // whose buttons it names
static void ui_hide(int over);              // takes it away; over: its input is over too
static int ui_open(void) { return g_ui == UI_KEYBOARD ? g_osk.phase == OSK_OPEN : g_ui == UI_GUIDE ? g_guide.phase == CG_OPEN : g_ui == UI_DIALOG && g_dlg.phase == HD_OPEN; }
static int ui_there(void) { return g_ui != UI_NONE; }
static int ui_stopped(void) { return hq_blocks_input(g_hq.phase) || cp_blocks_input(g_cp.phase); }
// Whether a match is being played, and who is looking for a controller. In a match the rumble's engines stay on (haptics_apple.h), and the search for more Switch 2 controllers rests, which leaves the air to those
// that play (pad_switch2_apple.h); it goes on while a box about controllers or quitting is up. After each change, and four times a second for the match itself (pads_start): the same values again cost nothing
static int pads_there(void);   // how many controllers there are, below
static void pads_match_sync(void) {
    const int match = dm_in_match(), prompt = cp_blocks_input(g_cp.phase); dm_haptics_set_in_match(match);
    dm_switch2_set_scan_hint(match && !ui_there() && !prompt && g_hq.phase == HQ_IDLE && g_in.pad_on, g_ui == UI_GUIDE || prompt, pads_there());
}
// What a box reads. The controller guide goes by the controllers' own buttons, before DM_PAD_MAP: it names those, and with L mapped to Left or A the L + R that joins two Joy-Con would else turn its page or
// close it. Once it is closed the game waits for both to be let go
static void ui_read(int kind, uint64_t *b, int32_t a[4]) {
    dm_input_peek(b, a); if (kind != UI_GUIDE) return;
    uint64_t raw = dm_input_peek_raw(); *b = g_guide.phase == CG_SETTLE ? *b | raw : raw;
}
// Takes the input for a box; the caller opens it on b and a, the buttons and sticks as they are now
static void ui_take(int kind, uint64_t *b, int32_t a[4]) {
    key_state_clear(&g_key_state); push();   // no key-up comes for a key held now: it goes to the box
    kbd_hid_release();
    if (g_mouse_down) { g_mouse_down = 0; dm_touch_set(NULL, 0); }
    dm_input_hold_by(DM_HOLD_FRONT, 1);
    g_ui = kind; g_ui_stopped = ui_stopped(); g_ui_pads = g_in.pad_on; pads_match_sync();
    ui_read(kind, b, a);
}
static NSMutableArray<void (^)(void)> *g_after_guide;
static void after_guide(void (^go)(void)) {
    if (g_ui != UI_GUIDE) { go(); return; }
    if (!g_after_guide) g_after_guide = [NSMutableArray new];
    [g_after_guide addObject:[go copy]];
}
static void guide_gone(void) { NSArray<void (^)(void)> *w = g_after_guide; g_after_guide = nil; for (void (^go)(void) in w) go(); }
// After anything that may have changed the box: a step, a key, a click, a quit
static void ui_after(void) {
    if (!g_ui) return;
    if (g_ui == UI_GUIDE) guide_radio(ui_open() && !g_guide.sweep);
    if (ui_open()) { ui_show(); return; }
    int over = g_ui == UI_KEYBOARD ? g_osk.phase == OSK_IDLE : g_ui == UI_GUIDE ? g_guide.phase == CG_IDLE : g_dlg.phase == HD_IDLE;
    void (^answer)(void) = g_ui_answer; g_ui_answer = nil;
    if (over) { if (g_ui == UI_GUIDE) dm_pad_wait_release(); g_ui = UI_NONE; dm_input_hold_by(DM_HOLD_FRONT, 0); pads_match_sync(); }
    if (answer || over) ui_hide(over);
    if (answer) answer();
    if (over) guide_gone();
}
static void ui_mask(uint64_t b, const int32_t a[4]) { if (!ui_open()) return; if (g_ui == UI_KEYBOARD) osk_mask(&g_osk, b, a); else if (g_ui == UI_GUIDE) cg_mask(&g_guide, b, a); else hd_mask(&g_dlg, b, a); }
static void ui_rest(void) { uint64_t b; int32_t a[4]; g_ui_pads = 0; if (g_ui) { ui_read(g_ui, &b, a); ui_mask(b, a); } }   // the controllers are off: a hold ends, and an L let go so is no tap. The first step after it masks what is held then
// The box that says why the game cannot start is there before the controllers are: for a second after each new one nothing counts, and what it holds by then has to be let go first. The press that wakes one is no answer
static int pads_new(double now) {
    static uintptr_t was; static double until; uintptr_t is = 1;
    for (GcPad *d in g_gcpads) is = is * 31 + (uintptr_t)(__bridge const void *)d->c;
    for (hid_pad *d = g_hidpads; d; d = d->next) is = is * 31 + (uintptr_t)d;
    for (gip_pad *d = g_gippads; d; d = d->next) is = is * 31 + (uintptr_t)d;
    for (s2_pad *d = dm_switch2_pads(); d; d = d->next) is = is * 31 + (uintptr_t)d;
    for (jc1_pad *d = g_jc1_pads; d; d = d->next) is = is * 31 + (uintptr_t)d;
    if (is != was) { was = is; until = now + 1; }
    return now < until;
}
static void ui_step(double now, uint64_t b, const int32_t a[4]) {   // b, a: ui_read's
    if (!g_ui) return;
    if (g_box_only && pads_new(now)) { ui_mask(b, a); return; }
    int stopped = ui_stopped(), again = (g_ui_stopped && !stopped) || (g_in.pad_on && !g_ui_pads);
    g_ui_stopped = stopped; g_ui_pads = g_in.pad_on;
    if (stopped) return;
    // A Bluetooth window can take key focus even with background pads on.
    // Keep discovery alive and mask all held buttons until the next release.
    if (g_ui==UI_GUIDE && ui_open() && !g_win.isKeyWindow) {
        ui_mask(b,a); ui_after(); return;
    }
    if (again && ui_open()) { ui_mask(b, a); return; }
    if (g_ui == UI_KEYBOARD) osk_step(&g_osk, now, b, a);
    else if (g_ui == UI_GUIDE) {
        cg_step(&g_guide, now, b, a);
    } else hd_step(&g_dlg, now, b, a);
    ui_after();
}
// The app is quitting: the box closes as if canceled, so the game's thread can go on and leave
static void ui_cancel(void) {
    if (!ui_open()) return;
    if (g_ui == UI_KEYBOARD) osk_close(&g_osk, 0); else if (g_ui == UI_GUIDE) cg_close(&g_guide); else hd_back(&g_dlg);
    ui_after();
}
// A key pressed on a real keyboard while a box is up. Return is Done or the choice in focus, Escape cancels; typed text goes in at the caret. chars: what the key types
enum { UI_KEY_RETURN = 36, UI_KEY_TAB = 48, UI_KEY_SPACE = 49, UI_KEY_DELETE = 51, UI_KEY_ESCAPE = 53, UI_KEY_ENTER = 76, UI_KEY_HOME = 115, UI_KEY_FORWARD = 117, UI_KEY_END = 119, UI_KEY_LEFT = 123, UI_KEY_RIGHT = 124, UI_KEY_DOWN = 125, UI_KEY_UP = 126 };
static void ui_typed(unsigned key, const uint16_t *chars, int n, int again) {
    if (!ui_open() || g_ui_stopped || ui_stopped()) return;
    int enter = key == UI_KEY_RETURN || key == UI_KEY_ENTER;
    if (again && (enter || key == UI_KEY_ESCAPE || (g_ui != UI_KEYBOARD && key == UI_KEY_SPACE))) return;   // closing takes a press of its own
    if (g_ui == UI_GUIDE) {
        if (key == UI_KEY_ESCAPE && (g_guide.mode || g_guide.page)) cg_back(&g_guide);
        else if (enter || key == UI_KEY_SPACE || key == UI_KEY_ESCAPE) cg_close(&g_guide);
        else if (key == UI_KEY_LEFT || (key == UI_KEY_TAB && n && chars[0] == 0x19)) cg_turn(&g_guide, -1);   // 0x19: Tab with Shift
        else if (key == UI_KEY_RIGHT || key == UI_KEY_TAB) cg_turn(&g_guide, 1);
    } else if (g_ui == UI_DIALOG) {
        if (enter || key == UI_KEY_SPACE) hd_choose(&g_dlg, g_dlg.focus);
        else if (key == UI_KEY_ESCAPE) hd_back(&g_dlg);
        else if (key == UI_KEY_LEFT || key == UI_KEY_UP) hd_move(&g_dlg, -1);
        else if (key == UI_KEY_RIGHT || key == UI_KEY_DOWN) hd_move(&g_dlg, 1);
    } else if (enter) osk_ok(&g_osk);
    else if (key == UI_KEY_ESCAPE) osk_close(&g_osk, 0);
    else if (key == UI_KEY_DELETE) osk_erase(&g_osk, -1);
    else if (key == UI_KEY_FORWARD) osk_erase(&g_osk, 1);
    else if (key == UI_KEY_LEFT) osk_caret(&g_osk, -1);
    else if (key == UI_KEY_RIGHT) osk_caret(&g_osk, 1);
    else if (key == UI_KEY_HOME || key == UI_KEY_UP) osk_caret(&g_osk, -OSK_TEXT_MAX);
    else if (key == UI_KEY_END || key == UI_KEY_DOWN) osk_caret(&g_osk, OSK_TEXT_MAX);
    else for (int i = 0; i < n; i++) {
        uint32_t c = chars[i];
        if (osk_high(chars[i]) && i + 1 < n && osk_low(chars[i + 1])) c = 0x10000 + ((c - 0xD800) << 10) + (chars[++i] - 0xDC00u);
        if (c < 0xF700 || c > 0xF8FF) osk_insert(&g_osk, c);   // AppKit's own numbers for F1 and the like are no text
    }
    ui_after();
}
// ---- The boxes on the screen
static BoxScrim *g_ui_view; static NSPanel *g_ui_panel; static NSTimer *g_ui_timer; static uint32_t g_ui_drawn;   // g_ui_panel: the window of its own, once the GPU is lost
static CADisplayLink *g_guide_link;
static double g_guide_tick;
static uint32_t ui_rev(void) { return g_ui == UI_KEYBOARD ? g_osk.rev : g_ui == UI_GUIDE ? g_guide.rev : g_dlg.rev; }
static void ui_show(void) { if (g_ui_drawn != ui_rev()) { g_ui_drawn = ui_rev(); [g_ui_view.card changed]; } }
static void ui_hide(int over) {
    if (g_ui_view) { hq_fade(g_ui_view, 0); g_ui_view = nil; }
    if (over) { [g_guide_link invalidate]; g_guide_link=nil; [g_ui_timer invalidate]; g_ui_timer = nil; }
}
// ---- The controllers connected to this Mac now, by their I/O Registry entries: macOS has these at once, while GameController names a controller only a moment after the app opens. Only looked up: nothing is
// opened. The USB devices are there for the pads read from USB (pad_gip_mac.h), as PAD_KINDS: what they are is not asked
static int pad_devs(pad_dev *out, int max) {
    int n = 0;
    for (int usb = 0; usb < 2; usb++) {
        CFMutableDictionaryRef match = IOServiceMatching(usb ? "IOUSBHostDevice" : kIOHIDDeviceKey); io_iterator_t it = 0;
        if (!match || IOServiceGetMatchingServices(kIOMainPortDefault, match, &it) != KERN_SUCCESS) continue;   // takes match
        for (io_service_t s; (s = IOIteratorNext(it)); IOObjectRelease(s)) {
            pad_dev d = {.kind = PAD_KINDS}; if (n == max || IORegistryEntryGetRegistryEntryID(s, &d.id) != KERN_SUCCESS) continue;
            if (!usb) {
                id (^prop)(const char *) = ^id(const char *k) { return CFBridgingRelease(IORegistryEntryCreateCFProperty(s, (__bridge CFStringRef)@(k), kCFAllocatorDefault, 0)); };
                NSNumber *vid = prop(kIOHIDVendorIDKey), *pid = prop(kIOHIDProductIDKey); NSString *name = prop(kIOHIDProductKey); NSArray<NSDictionary *> *uses = prop(kIOHIDDeviceUsagePairsKey); int pad = vid.intValue == 0x057e;
                for (NSDictionary *u in uses) { int use = [u[@kIOHIDDeviceUsageKey] intValue]; pad |= [u[@kIOHIDDeviceUsagePageKey] intValue] == kHIDPage_GenericDesktop && (use == kHIDUsage_GD_GamePad || use == kHIDUsage_GD_Joystick || use == kHIDUsage_GD_MultiAxisController); }
                if (!pad || [CFBridgingRelease(IORegistryEntryCreateCFProperty(s, CFSTR(kIOHIDGCSyntheticDeviceKey), kCFAllocatorDefault, 0)) isEqual:@YES]) continue;   // GameController's own device
                d.kind = pad_dev_kind(vid.intValue, pid.intValue, name.UTF8String);
            }
            out[n++] = d;
        }
        IOObjectRelease(it);
    }
    return n;
}
// ---- The controller in hand: the one used last (pad_glyph.h), whichever way it is read. Before any press, or once it is gone, player 1's, then the next player's, then one that waits to join;
// with none the keyboard. A raw HID device that has never been pressed may be no controller at all (hidpad_first_press) and is not named
typedef struct { pad_kind kind; const void *who; GCController *gc; int player; uint32_t there; } pad_hand;   // player: 1 on, 0 none yet; there: its bit for the guide (cg_there)
// A pair whose one half has dropped off is still a pair to the player and the game: its buttons keep their names
static pad_kind hand_of_s2(const s2_pad *d) { return d->st.pro.have ? PAD_PRO2 : s2_pad_paired(&d->st) ? PAD_JOYCONS2 : d->st.right.have ? PAD_JOYCON2_R : PAD_JOYCON2_L; }
static pad_kind hand_of_jc1(const jc1_pad *d) { return jc1_pad_shown(d) == 3 ? PAD_JOYCONS : d->side[1] ? PAD_JOYCON_R : PAD_JOYCON_L; }
static pad_kind hand_of_hid(const hid_pad *d) { return d->ds3 ? PAD_PS3 : d->steam ? PAD_GENERIC : pad_kind_of_usb(d->vid, d->name, d->proto || d->st.layout == PAD_HID_NINTENDO || d->st.layout == PAD_HID_SWITCH_WIRED); }
static void hands(void (^each)(pad_hand h, int waiting)) {   // every controller there is, whoever asks; waiting: it is no player yet
    void (^give)(pad_kind, const void *, GCController *) = ^(pad_kind k, const void *who, GCController *c) { int p = g_merge ? 0 : pad_slot_of(&g_slots, who); each((pad_hand){k, who, c, p + 1, cg_there(k)}, p < 0); };
    for (GCController *c in GCController.controllers) if (c.extendedGamepad && !pad_gc_unread(c)) give(pad_kind_of_category(c.productCategory.UTF8String), (__bridge const void *)c, c);
    for (gip_pad *d = g_gippads; d; d = d->next) give(d->xusb ? PAD_X360 : PAD_XBOX, d, nil);
    for (s2_pad *d = dm_switch2_pads(); d; d = d->next) give(hand_of_s2(d), d, nil);
    for (jc1_pad *d = g_jc1_pads; d; d = d->next) give(hand_of_jc1(d), d, nil);
    for (hid_pad *d = g_hidpads; d; d = d->next) if (hidpad_there(d)) give(hand_of_hid(d), d, nil);
}
static int pads_there(void) { __block int n = 0; hands(^(pad_hand h, int waiting) { (void)waiting; n += h.kind == PAD_JOYCONS || h.kind == PAD_JOYCONS2 ? 2 : 1; }); return n; }   // a pair of Joy-Con is two
// Whether a controller that is named only now was connected as the guide opened. GameController does not say which device a controller of its is, so one of its counts as there before when a device it can be
// was, and none it can be has come since: one that has just been connected always has a device that is new. Of two that cannot be told apart both are taken for new, which costs a press and starts no game
static pad_dev g_at_open[128]; static int g_at_open_n;
static int dev_at_open(uint64_t id) { for (int i = 0; id && i < g_at_open_n; i++) if (g_at_open[i].id == id) return 1; return 0; }
static int pad_was_there(pad_hand h) {
    for (gip_pad *d = g_gippads; d; d = d->next) if (d == h.who) return dev_at_open(d->entry);
    for (hid_pad *d = g_hidpads; d; d = d->next) if (d == h.who) return !hidpad_first_press(d) && dev_at_open(hidpad_entry(d->hid));   // one that joins at its first press: that press is for joining
    if (!h.gc) return 0;   // Switch 2 controllers connect to this app itself; original Joy-Cons identify themselves by reports
    static pad_dev now[128]; int n = pad_devs(now, 128), old = 0;
    for (int i = 0; i < n; i++) if (pad_dev_may_be(now[i].kind, h.kind)) { if (!dev_at_open(now[i].id)) return 0; old = 1; }
    return old;
}
// Before a step of the guide: the controllers there are and what each holds, to mask what was already down on arrival (cg_meet)
static void guide_meet(double now) {
    if (g_ui != UI_GUIDE) return;
    // One original Joy-Con or a pair owns one slot once a real report has
    // arrived. The second half updates that slot in jc1_enter/jc1_pad_sync.
    if(g_guide.phase==CG_OPEN && !g_guide.sweep && !g_merge && !g_press_to_join && g_in.pad_on) {
        // A decoded controller report distinguishes these from an idle
        // keyboard receiver that merely advertises a gamepad collection.
        for(hid_pad *d=g_hidpads;d;d=d->next) {
            if(hidpad_player(d)>=0 || !(d->full || d->talks || d->ds3_on || d->sc_live))continue;
            if(pad_slot_take(&g_slots,d,d->name)<0)continue;
            dm_pad_players(pad_slot_mask(&g_slots)); hidpad_read(d);
        }
        for(jc1_pad *d=g_jc1_pads;d;d=d->next) {
            uint64_t mask; int32_t axes[4];
            if(jc1pad_player(d)>=0 || !jc1_pad_state(d,&mask,axes))continue;
            int slot=pad_slot_take(&g_slots,d,d->name); if(slot<0)continue;
            dm_pad_players(pad_slot_mask(&g_slots)); dm_haptics_apple_set_sink(slot,dm_jc1_rumble);
            jc1_pad_sync(d); jc1pad_read(d);
        }
    }
    static cg_pad pad[CG_MET]; static int n; n = 0;
    hands(^(pad_hand h, int waiting) {
        if(n>=CG_MET)return;
        cg_pad *p=&pad[n++]; *p=(cg_pad){.who=h.who,.waiting=waiting,.kind=h.kind,.player=h.player};
        pad_last_count(&g_last,h.who,&p->held);
        p->taps=pad_last_edges(&g_last,h.who);
        if(!g_guide.looked)p->taps=0;
        if(pad_kind_by_letters(h.kind,dm_pad_letters())) { p->held=dm_face_by_letter(p->held); p->taps=dm_face_by_letter(p->taps); }
        p->letters=pad_kind_by_letters(h.kind,dm_pad_letters());
        p->before=g_guide.looked && !cg_knows(&g_guide,h.who) && pad_was_there(h);
        dm_pad_peek_axes(h.player-1,p->axes);
        p->lt=h.gc.extendedGamepad.leftTrigger.value; p->rt=h.gc.extendedGamepad.rightTrigger.value;
        if(!h.gc) { p->lt=!!(p->held&DM_BTN_ZL); p->rt=!!(p->held&DM_BTN_ZR); }
    });
    // Known protocol but no response yet. Keep unverified generic
    // collections out of the roster and out of the game's device count.
    for(hid_pad *d=g_hidpads;d && n<CG_MET;d=d->next)
        if(!hidpad_there(d) && (d->proto || d->steam || d->ds3 || d->st.layout!=PAD_HID_DEFAULT))
            pad[n++]=(cg_pad){.who=d,.waiting=1,.kind=hand_of_hid(d)};
    g_guide.lost &= ~pad_slot_mask(&g_slots);
    cg_meet(&g_guide, now, pad, n); if (!g_in.pad_on) cg_reset_keys(&g_guide);   // what they held as the window was left is not held any more, as far as anyone knows
}
// The guide opens: what is connected and what is held
static void guide_begin(double now, uint64_t b, const int32_t a[4]) { g_at_open_n = pad_devs(g_at_open, 128); cg_open(&g_guide, b, a); guide_meet(now); }
// The box's clock, display-synchronized for the guide. What is held is read first, and only then is the main thread told of the presses (gcpad_flush): GameController's controllers put theirs in the mailbox before the game has
// them, so whatever press the box is about to act on, the guide knows by now whose it is, and a wake press closes nothing. The other way round a press between the two
// would. Read in any case: presses made for a prompt are not the box's
static void ui_turn(double now) {
    const int kind = g_ui; uint64_t b = 0; int32_t a[4] = {0}; if (kind) ui_read(kind, &b, a);
    gcpad_flush(); ui_look(0); guide_meet(now);
    if (g_ui == kind) ui_step(now, b, a);
}
static pad_hand hand_now(uint32_t *connected) {   // connected: a bit for each page of the guide whose controller is there
    __block pad_hand best = {PAD_KEYBOARD, &g_key_who, nil, 1}; __block int rank = 1000; __block uint32_t there = 0;
    hands(^(pad_hand h, int waiting) {
        there |= h.there;
        int r = h.who == g_last.last ? 0 : g_last.last == &g_key_who ? 1000 : waiting ? 100 : h.player;
        if (r < rank) { rank = r; best = h; }
    });
    if (connected) *connected = there;
    return best;
}
// Everyone there is, for the guide's first page: every controller by itself, two of one kind too. used: the one in hand, or the keyboard (g_key_who)
static void guide_seats(const void *used) {
    __block struct { cg_seat s[CG_SEATS]; int n; } all = {.n = 0};
    hands(^(pad_hand h, int waiting) { if (all.n < CG_SEATS) all.s[all.n++] = (cg_seat){h.who, h.kind, waiting ? 0 : h.player, h.there}; });
    cg_roster(&g_guide, all.s, all.n, used, g_merge);
}
// What is printed on its buttons (pad_glyph.h, by the place Smash reads them at). GameController knows its own pads' pictures, a button changed in System Settings among them
static NSArray<NSString *> *hand_symbols(pad_hand h) {
    NSMutableArray<NSString *> *a = [NSMutableArray new];
    for (int i = 0; i < PG_N; i++) [a addObject:@(pad_glyph(h.kind, dm_pad_letters(), i))];
    GCExtendedGamepad *g = h.gc.extendedGamepad; if (!g) return a;
    int place = !dm_pad_labelled(h.gc) && !dm_pad_letters();
    NSArray<GCControllerButtonInput *> *own = place ? @[g.buttonB, g.buttonA, g.buttonY, g.buttonX] : @[g.buttonA, g.buttonB, g.buttonX, g.buttonY];
    for (NSUInteger i = 0; i < own.count; i++) if (own[i].sfSymbolsName.length && [NSImage imageWithSystemSymbolName:own[i].sfSymbolsName accessibilityDescription:nil]) a[i] = own[i].sfSymbolsName;
    return a;
}
static int hq_top(const void *owner) {
    __block int x = 0; hands(^(pad_hand h, int waiting) { (void)waiting; uint64_t held; if (owner && h.who != owner) return; pad_last_count(&g_last, h.who, &held); x |= (held & DM_BTN_X) != 0; }); return x;
}
static pad_hand hand_for(const void *owner) {   // owner's own, while it is there
    __block pad_hand best = hand_now(NULL); if (owner) hands(^(pad_hand h, int waiting) { (void)waiting; if (h.who == owner) best = h; });
    return best;
}
static int box_look_changed(const void *owner, const void **who, pad_kind *kind) { pad_hand h = hand_for(owner); if (h.who == *who && h.kind == *kind) return 0; *who = h.who; *kind = h.kind; return 1; }
static NSString *box_look_symbol(const void *owner, int b) { return hand_symbols(hand_for(owner))[(NSUInteger)b]; }
static NSArray *ui_symbols(void) { return hand_symbols(hand_now(NULL)); }
static const void *g_ui_who; static pad_kind g_ui_kind;
static void ui_look(int first) {   // the box names the buttons of the controller in hand; checked on each turn, so the first press of another one changes them
    if (!g_ui_view) return;
    uint32_t there; pad_hand h = hand_now(&there);
    if (g_ui == UI_GUIDE) { cg_hands(&g_guide, h.kind, h.player, there, h.there); guide_seats(h.who); }
    if (!first && h.who == g_ui_who && h.kind == g_ui_kind) return;
    g_ui_who = h.who; g_ui_kind = h.kind; g_ui_view.card.hand = h.kind; g_ui_view.card.symbols = hand_symbols(h); g_ui_view.card.needsDisplay = YES;
}
@interface GuideClock : NSObject
@end
@implementation GuideClock
- (void)tick:(CADisplayLink *)link {
    if(link!=g_guide_link)return;
    g_guide_tick=CACurrentMediaTime();
    ui_turn(g_guide_tick);
}
@end
static void ui_put(BoxScrim *v) {   // the box's view over the game, under a quit prompt that is already up, and its clock
    [g_ui_view removeFromSuperview]; memset(g_ui_down, 0, sizeof g_ui_down);
    g_ui_view = v; g_ui_drawn = ui_rev(); ui_look(1);
    NSView *over = g_hq_prompt ?: g_hq_hold;
    if (g_ui_panel) g_ui_panel.contentView = v;
    else if (over) [g_win.contentView addSubview:v positioned:NSWindowBelow relativeTo:over];
    else [g_win.contentView addSubview:v];
    hq_fade(v, 1);
    if (g_ui_timer) return;
    if(g_ui==UI_GUIDE) {
        g_guide_tick=CACurrentMediaTime();
        g_guide_link=[g_win displayLinkWithTarget:[GuideClock new] selector:@selector(tick:)];
        g_guide_link.preferredFrameRateRange=CAFrameRateRangeMake(60,120,120);
        [g_guide_link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
    }
    // A hidden window stops its display link. Keep release and focus handling
    // alive there, including the settle interval after the card disappears.
    g_ui_timer = [NSTimer timerWithTimeInterval:g_guide_link ? .05 : 1.0/60 repeats:YES block:^(NSTimer *t) {
        (void)t; double now=CACurrentMediaTime();
        if(!g_guide_link || now-g_guide_tick>=.05)ui_turn(now);
    }];
    [NSRunLoop.mainRunLoop addTimer:g_ui_timer forMode:NSRunLoopCommonModes];
}
static NSRect ui_bounds(void) { return g_ui_panel ? g_ui_panel.contentView.bounds : g_win.contentView.bounds; }
static void ui_dialog_put(NSString *title, NSString *note, NSArray<NSString *> *choices, BOOL list, NSString *back) {
    ui_put(host_dialog_view(ui_bounds(), &g_dlg, title, note, choices, list, back, ui_symbols(), ^(int i) { if (!ui_stopped()) { hd_choose(&g_dlg, i); ui_after(); } }));
}
#include "ctrl_actions_mac.h"
// The game's thread: one box at a time (a second thread's waits its turn), opened on the main thread by open, and answer called there once with the box's state final. Nothing
// is shown while the app is quitting or once the GPU is lost: answer is not called then
static int ui_quitting(void);
static void ui_ask(void (^open)(void), void (^answer)(void)) {
    pthread_mutex_lock(&g_ui_turn);
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    dispatch_async(dispatch_get_main_queue(), ^{ after_guide(^{
        if (g_ui_dead || g_ui_leaving || ui_quitting()) { dispatch_semaphore_signal(done); return; }
        g_ui_answer = ^{ answer(); dispatch_semaphore_signal(done); };
        open();
    }); });
    dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
    pthread_mutex_unlock(&g_ui_turn);
}
static unsigned key_mods(NSEvent *e) {
    NSEventModifierFlags f = e.modifierFlags;
    return (f & NSEventModifierFlagShift ? MK_SHIFT : 0) | (f & NSEventModifierFlagControl ? MK_CONTROL : 0) | (f & NSEventModifierFlagOption ? MK_OPTION : 0) | (f & NSEventModifierFlagCommand ? MK_COMMAND : 0);
}
// The controller guide over the game. paused: a game is running, so it is told it lost the focus, as while the quit prompt is up. The game's own boxes come first, and the prompts
static int g_web_up;   // the game's offline page is over it (front_web_attach), with a keyboard and controller handling of its own
static void game_comes_back(void); static int game_in_front(void), front_app(void);   // below, with the menu's targets
static int guide_room(void) { return g_layer && !g_ui && !g_web_up && !g_ui_dead && !g_ui_leaving && !ui_quitting() && !cp_blocks_input(g_cp.phase); }
static int guide_can_open(void) { return guide_room() && !hq_blocks_input(g_hq.phase); }
static int guide_open(int paused) {   // whether it is open now
    if (!guide_can_open()) return 0;
    uint64_t b; int32_t a[4]; ui_take(UI_GUIDE, &b, a);
    guide_begin(CACurrentMediaTime(), b, a); g_guide.custom = g_mapped;
    if (paused) g_at_open_n = 0;   // Already running: mask what a newly arriving controller holds.
    g_guide_paused = paused; if (paused) dm_focus_set(2);
    g_ui_answer = ^{
        LOG("front end: controller guide closed");
        if (g_guide_paused) { g_guide_paused = 0; if ((g_win.isKeyWindow || g_focus_keep) && !hq_blocks_input(g_hq.phase)) dm_focus_set(1); }
    };
    // Startup opens this view before [NSApp run]. Drain its temporary
    // references here, or the launch pool keeps the entire stage until quit.
    @autoreleasepool {
        ui_put(players_view(ui_bounds(), &g_guide, ui_symbols(), dm_pad_letters(), ^(int i) {
            if (ui_stopped()) return;
            guide_click(i);
            ui_after(); }));
        guide_radio(1);
        [(GuideCard *)g_ui_view.card opened];
    }
    LOG("front end: controller guide open");
    return 1;
}
// A controller is gone (pad_gone.h). Not while the window is left, where nobody plays: then as it comes back
static pad_watch g_watch; static int g_watch_on;   // g_watch_on: somebody is there to be told (cg_wanted)
static void pad_line(NSString *s) {
    static NSView *up; NSView *cv = g_win.contentView, *over = g_ui_view.superview == cv ? g_ui_view : g_hq_prompt ?: g_hq_hold, *v = hq_line_view(cv.bounds, s);
    [up removeFromSuperview]; up = v; if (over) [cv addSubview:v positioned:NSWindowBelow relativeTo:over]; else [cv addSubview:v];
    hq_fade(v, 1); dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 5 * (int64_t)NSEC_PER_SEC), dispatch_get_main_queue(), ^{ if (up == v) { hq_fade(v, 0); up = nil; } });
}
static void pads_gone_look(void) {
    if (!g_watch_on || !g_in.pad_on || g_ui_dead || g_ui_leaving || ui_quitting()) return;
    const int n = pads_there();
    uint32_t gone; char s[96]; const int open = pw_look(&g_watch, CACurrentMediaTime(), pad_slot_mask(&g_slots), n, g_last.last == &g_key_who, g_ui == UI_GUIDE && ui_open(), guide_can_open(), &gone);   // (while it closes nobody is told any more)
    static pad_kind known[DM_PLAYERS];
    hands(^(pad_hand h, int waiting){ if(!waiting && h.player>0 && h.player<=DM_PLAYERS)known[h.player-1]=h.kind; });
    // When the last pad leaves, pw_look requests the guide instead of a
    // notification. Its pending bits still identify the missing panels.
    if(open)gone|=g_watch.due;
    if (gone && guide_can_open() && guide_open(1)) {
        g_guide.lost=gone; memcpy(g_guide.missing,known,sizeof known); g_guide.rev++; return;
    }
    if (gone) { pad_line(@(pw_words(gone, s, sizeof s))); LOG("front end: %s", s); }
    if (open) { LOG("front end: no controller is left: the game waits behind the guide"); guide_open(1); }
}
// The window is left (another app, minimized): Home alone is looked at, and held it brings the game back. What the controllers do besides is read by nobody, and read again from the start as the game is back
static void home_back_look(void) {
    static front_mac_home h; static const void *who; int home = 0, a, b; const int away = g_in.home_back && !g_in.pad_on && !g_ui_dead && !g_ui_leaving && !ui_quitting();
    if (away) hq_buttons(&home, &a, &b, &who); else who = NULL;
    if (!front_mac_home_step(&h, CACurrentMediaTime(), away, home, who, away ? front_app() : 0)) return;
    if (game_in_front()) { LOG("front end: Home held, but something else is in front that is a game or does not say that it is none"); return; }
    LOG("front end: Home held while the window is left: back to the game");
    g_hq.home = 1;   // this hold does not go on to the quit question
    game_comes_back();
}
@interface DmGuideTarget : NSObject <NSMenuItemValidation> @end
@implementation DmGuideTarget
- (void)toggleGuide:(id)sender { (void)sender; if (NSApp.currentEvent.type == NSEventTypeKeyDown && NSApp.currentEvent.isARepeat) return; if (g_ui == UI_GUIDE) ui_cancel(); else guide_open(1); }
- (BOOL)validateMenuItem:(NSMenuItem *)it { (void)it; return g_ui == UI_GUIDE ? ui_open() : guide_can_open(); }
@end
static int app_may_be_game(NSRunningApplication *app) {
    if (!app.bundleURL) return 1;   // a bare program (Java, and with it Minecraft), or nobody knows
    id kind = [NSBundle bundleWithURL:app.bundleURL].infoDictionary[@"LSApplicationCategoryType"]; return !front_mac_home_may([kind isKindOfClass:NSString.class] ? [kind UTF8String] : NULL, app.bundleIdentifier.UTF8String);
}
static int game_in_front(void) { NSRunningApplication *app = NSWorkspace.sharedWorkspace.frontmostApplication; return app.processIdentifier != getpid() && app_may_be_game(app); }
static int front_app(void) { return NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier; }
static void back_full(int tries) {   // full screen again, once the window has arrived. Not while the start still sees to that itself
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 6 * (int64_t)NSEC_PER_SEC / 5), dispatch_get_main_queue(), ^{
        if (win_fullscreen(g_win) || g_fs_starting || ui_quitting()) return;
        if (g_win.isKeyWindow && !g_win.miniaturized && g_win.isOnActiveSpace) [g_win toggleFullScreen:nil]; else if (tries > 1) back_full(tries - 1);
    });
}
static int who_is_front(void) {   // FRONT_*
    NSRunningApplication *app = NSWorkspace.sharedWorkspace.frontmostApplication; if (!app) return NSApp.isActive ? FRONT_GAME : FRONT_NOBODY;
    return app.processIdentifier == getpid() ? FRONT_GAME : [app.bundleIdentifier isEqual:@"com.apple.UserNotificationCenter"] ? FRONT_QUESTION : FRONT_OTHER;
}
static void game_to_front(void) {   // macOS refuses an app in the background that activates itself; it lets one be opened again, itself included (tried on macOS 27, 27 Dec 2026)
    if (!NSBundle.mainBundle.bundleIdentifier) return;
    NSWorkspaceOpenConfiguration *c = [NSWorkspaceOpenConfiguration configuration]; c.activates = YES;
    [NSWorkspace.sharedWorkspace openApplicationAtURL:NSBundle.mainBundle.bundleURL configuration:c completionHandler:^(NSRunningApplication *app, NSError *e) { (void)app; if (e) LOG("front end: macOS did not bring the game to the front: %s", e.localizedDescription.UTF8String ?: "?"); }];
}
static void game_comes_back(void) {
    if (NSApp.hidden) [NSApp unhideWithoutActivation];
    if (g_win.miniaturized) [g_win deminiaturize:nil];
    [g_win makeKeyAndOrderFront:nil];
    game_to_front();
    back_full(3);
}
// A keyboard event while a box is up (the local monitor, before the game's keys): nil when the box took it. ⌘ and fn shortcuts and the modifiers themselves go on as always
static NSEvent *ui_key(NSEvent *e) {
    uint8_t *down = g_ui_down;
    if (e.type == NSEventTypeFlagsChanged) return e;
    unsigned k = e.keyCode & 0xff;
    if (e.type == NSEventTypeKeyUp) { down[k] = 0; return nil; }
    if (mk_key_down(e.keyCode, key_mods(e), e.isARepeat, 0, 1) == MK_SYSTEM || fn_shortcut(e)) return e;
    if (e.isARepeat && !down[k]) return nil;
    down[k] = 1;
    NSString *s = e.modifierFlags & NSEventModifierFlagControl ? @"" : e.characters; uint16_t c[32]; NSUInteger n = MIN(s.length, 32u);
    [s getCharacters:c range:NSMakeRange(0, n)];
    ui_typed(k, c, (int)n, e.isARepeat);
    return nil;
}
static int kbd_slot_of(const void *owner) { return g_merge ? 0 : pad_slot_of(&g_slots, owner); }
static int kbd_slot_join(const void *owner, const char *name) {
    int p = pad_slot_take_lowest(&g_slots, owner, name); char nb[16];
    if (p < 0) { LOG("keyboard '%s': a key pressed, but all %d players are taken", name, DM_PLAYERS); return -1; }
    npad_name(p, nb, sizeof nb); LOG("keyboard '%s': a key pressed: player %d (npad %s)", name, p + 1, nb);
    dm_pad_players(pad_slot_mask(&g_slots));
    return p;
}
static void kbd_slot_leave(const void *owner, int p) {
    if (p < 0) return;
    pad_slot_free(&g_slots, owner); dm_pad_players(pad_slot_mask(&g_slots));
    dm_pad_set_player(p, 0, 0, 0, 0, 0);
}
static int kbd_can_input(void) { return g_in.kbd_on && !ui_open(); }   // a box over the game has the keys, as AppKit's events (ui_key)
static cp_phase kbd_prompt_phase(void) { return g_cp.phase; }
static void kbd_prompt_key(int confirm, int cancel) { if (cancel) g_cp_cancel = 1; else if (confirm) g_cp_confirm = 1; cp_poll(); }
static void kbd_publish(int p, uint64_t btn, int32_t lx, int32_t ly, int32_t rx, int32_t ry) { dm_pad_set_player(p, btn, lx, ly, rx, ry); }
static void pads_reassign(void) {
    if (g_merge) return;
    gcpad_flush();   // presses from before this belong to the players of before
    key_state_clear(&g_key_state); push();
    kbd_hid_release_keys(0);   // keep live Command/Shift state so ⌘⇧P (or a follow-up shortcut) cannot leak or rejoin
    g_kbd_slot = -1;
    for (GcPad *d in g_gcpads) gcpad_assign(d, -1);   // first, then what each held is let go, then the rest
    for (int p = 0; p < DM_PLAYERS; p++) dm_pad_set_player(p, 0, 0, 0, 0, 0);
    for (int p = 0; p < DM_PLAYERS; p++) {
        if (g_held[p]) {
            if (!jc1_gc_unread(g_held[p])) pad_lights(g_held[p], -1);
            dm_motion_detach(g_held[p], p);
            g_held[p] = nil;
        }
        dm_haptics_apple_controller(p, nil);
        dm_haptics_apple_set_sink(p, NULL);
        dm_motion_clear_hid(p);
        dm_motion_clear_joy(p, 0); dm_motion_clear_joy(p, 1);
        dm_joy_set(p, 0, 0, 0, 0); dm_joy_set(p, 1, 0, 0, 0);
        dm_joy_attach(p, 0);
    }
    jc1_rumble_clear_all(); hidpad_rumble_clear_all(); dm_gip_rumble_clear_all();
    for (gip_pad *d = g_gippads; d; d = d->next) dm_gip_lights(d, -1);
    for (hid_pad *d = g_hidpads; d; d = d->next) { d->sink = 0; hidpad_lights(d, -1); }
    pad_slots_reset(&g_slots);
    for (GcPad *d in g_gcpads) if (!pad_gc_unread(d->c) && gcpad_held(d) & ~GCPAD_HOME) pad_slot_hold_until_release(&g_slots, (__bridge const void *)d->c);
    for (hid_pad *d = g_hidpads; d; d = d->next)
        if (hidpad_full(d) ? d->pro_m : pad_hid_buttons(&d->st)) pad_slot_hold_until_release(&g_slots, d);
    for (gip_pad *d = g_gippads; d; d = d->next)
        if (d->st.buttons) pad_slot_hold_until_release(&g_slots, d);
    for (s2_pad *d = dm_switch2_pads(); d; d = d->next) { uint64_t m; int32_t s[4]; if (s2_pad_input(&d->st, &m, s) && pad_map_apply(&g_padmap, m)) pad_slot_hold_until_release(&g_slots, d); }
    for (jc1_pad *d = g_jc1_pads; d; d = d->next) { uint64_t m; int32_t s[4]; if (jc1_pad_state(d, &m, s) && m) pad_slot_hold_until_release(&g_slots, d); }
    if (g_kbd_own) pad_slot_take(&g_slots, &g_kbd_owner, "keyboard");
    g_press_to_join = 1;
    for (jc1_pad *d = g_jc1_pads; d; d = d->next) jc1_pad_sync(d);
    pads_changed(nil);
    LOG("front end: player slots cleared; press a button on each controller to reassign");
}
static void pads_gone_look(void);
static void pads_start(void) {
    key_map_default(&g_keys); key_state_clear(&g_key_state); pad_map_default(&g_padmap); pad_map buttons = g_padmap;
    const char *km = getenv("DM_KEYMAP"), *pm = getenv("DM_PAD_MAP");
    if (km && *km) { int bad = key_map_parse(&g_keys, km); LOG("front end: keyboard map from DM_KEYMAP (%s)%s", km, bad ? ", malformed entries left out" : ""); }
    if (pm && *pm) { int bad = pad_map_parse(&g_padmap, pm); LOG("front end: controller buttons from DM_PAD_MAP (%s)%s", pm, bad ? ", malformed entries left out" : ""); }
    g_mapped = memcmp(buttons.to, g_padmap.to, IM_BUTTONS) != 0;   // the guide calls its controls the default ones then
    const char *e = getenv("DM_PAD_MERGE"); g_merge = e && atoi(e);
    e = getenv("DM_KBD_PLAYER");
    g_kbd_own = !g_merge && e && !strcmp(e, "own");
    int kbd_sep = !g_merge && e && !strcmp(e, "separate");
    int kbd_each = !g_merge && e && !strcmp(e, "each");
    e = getenv("DM_PAD_PRESS_TO_JOIN"); g_press_to_join = g_press_to_join_env = !g_merge && e && atoi(e);
    front_mac_input_init(&g_in, front_mac_pad_background(getenv("DM_PAD_BACKGROUND")), g_win ? g_win.isKeyWindow : 1, g_win ? g_win.miniaturized : 0);
    if (g_in.gc_bg) GCController.shouldMonitorBackgroundEvents = YES;
    int indep_kbd = 0;
    if (kbd_each) {
        static const kbd_hid_front kf = {kbd_slot_of, kbd_slot_join, kbd_slot_leave, kbd_can_input, kbd_prompt_phase, cp_poll, kbd_prompt_key, cursor_hide_for_input, kbd_publish, &g_keys};
        indep_kbd = kbd_hid_start(&kf);
    }
    g_kbd_sep = kbd_sep || (kbd_each && !indep_kbd);
    if (g_kbd_own) pad_slot_take(&g_slots, &g_kbd_owner, "keyboard");   // holds player 1 for good
    LOG("front end: %s", g_merge ? "every controller is player 1 (DM_PAD_MERGE)" : indep_kbd ? "each keyboard and each controller a player of its own (DM_KBD_PLAYER=each)"
                                                                           : g_kbd_sep ? "all keyboards share one separate player, joining on first mapped key press (DM_KBD_PLAYER=separate)"
                                                                           : g_kbd_own ? "the keyboard is player 1, each controller a player of its own from player 2 on (DM_KBD_PLAYER=own)"
                                                                           : "each controller is a player of its own, the keyboard plays with player 1");
    if (g_press_to_join) LOG("front end: a controller becomes a player at its first button press, the lowest player free (DM_PAD_PRESS_TO_JOIN)");
    if (dm_pad_letters()) LOG("front end: non-Nintendo face buttons mapped by Xbox letters (DM_PAD_LETTERS)");
    if (g_in.pad_bg) LOG("front end: controllers stay active out of focus (DM_PAD_BACKGROUND); minimizing still releases them");
    { int dzl = stick_deadzone_env(0), dzr = stick_deadzone_env(1);
      if (dzl >= 0 || dzr >= 0) LOG("front end: controller stick deadzone override: L=%d%% R=%d%% (-1 keeps backend default)", dzl, dzr); }
    hq_start();
    pads_changed(nil);
    hq_log_setting();
    dm_motion_pro_start(pro_devices_changed, pro_gc_sticks, pro_stick_changed);
    dm_jc1_start(g_merge);
    hidpad_start();
    gippad_start();
    static const dm_switch2_front s2front = {s2pad_attach, s2pad_detach, s2pad_read, s2pad_player, s2pad_blocked, &g_padmap, NULL};   // (the scan rests as pads_match_sync says)
    dm_switch2_start(&s2front);
    s2usb_start();   // whatever that returned: a cable works with the Bluetooth setting off
    padpress_start();
    pads_match_sync();
    NSTimer *watch = [NSTimer timerWithTimeInterval:0.25 repeats:YES block:^(NSTimer *t) { (void)t; pads_gate(); pads_match_sync(); padpress_sync(); if (g_hq_prompt) hq_poll(); pads_gone_look(); home_back_look(); }]; watch.tolerance = 0.05;
    [NSRunLoop.mainRunLoop addTimer:watch forMode:NSRunLoopCommonModes];
    if (!g_in.pad_on) { dm_motion_pro_active(0); dm_switch2_active(0); dm_jc1_active(0); }
}
static void pads_listen(void) {   // GameController's come and go
    for (NSNotificationName nm in @[GCControllerDidConnectNotification, GCControllerDidDisconnectNotification])
        [NSNotificationCenter.defaultCenter addObserverForName:nm object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n) {
            GCController *c = n.object; int conn = n.name == GCControllerDidConnectNotification;
            if (!c.extendedGamepad || g_merge) LOG("controller %s: %s%s", conn ? "connected" : "disconnected", pad_name(c), c.extendedGamepad ? "" : " (no extended gamepad profile: not used)");
            if (conn) hidpad_gc_connected(c);   // a HID pad of its name that only waited for it (pad_hid_mac.h)
            else hidpad_gc_disconnected(c);
            pads_changed(conn ? nil : c);
            if (conn) hq_log_setting(); }];
}

// Left drag is one finger. Right drag mirrors a second finger across the picture centre for pinches, and a trackpad pinch spreads two fingers around the pointer.
// The first button or pinch active owns the touches until it lifts. The content view takes the clicks,
// not a window-wide event monitor, so clicks on the title bar, the window buttons and the resize edges still reach AppKit.
// The picture's width / height (front.h front_picture_shape; 16:9 until the first present), which the present fits into the view
static _Atomic double g_picture_aspect = 16.0 / 9.0;
void front_picture_shape(int w, int h) { if (w > 0 && h > 0) g_picture_aspect = (double)w / h; }
@interface DmGameView : NSView
@property(nonatomic) BOOL pauseOnFocusLoss;
@property(nonatomic) BOOL keepOnTop;
@property(nonatomic, copy) void (^syncWindowHold)(BOOL, BOOL, BOOL);
@property(nonatomic, copy) void (^syncKeepOnTop)(BOOL);
@end
@implementation DmGameView
- (void)togglePauseOnFocusLoss:(NSMenuItem *)sender {
    self.pauseOnFocusLoss = !self.pauseOnFocusLoss;
    sender.state = self.pauseOnFocusLoss ? NSControlStateValueOn : NSControlStateValueOff;
    if (self.syncWindowHold) self.syncWindowHold(self.pauseOnFocusLoss, self.window.isKeyWindow, self.window.miniaturized);
}
- (void)toggleKeepOnTop:(NSMenuItem *)sender {
    self.keepOnTop = !self.keepOnTop;
    sender.state = self.keepOnTop ? NSControlStateValueOn : NSControlStateValueOff;
    if (self.syncKeepOnTop) self.syncKeepOnTop(self.keepOnTop);
}
- (void)toggleMuteSound:(NSMenuItem *)sender {
    int muted = !dm_audio_muted();
    dm_audio_mute_set(muted);
    sender.state = muted ? NSControlStateValueOn : NSControlStateValueOff;
    mute_save_choice(muted);
}
- (void)toggleStickMotion:(NSMenuItem *)sender {
    int enabled = !dm_stick_motion_enabled();
    dm_stick_motion_set(enabled);
    sender.state = enabled ? NSControlStateValueOn : NSControlStateValueOff;
}
- (void)reassignPlayers:(NSMenuItem *)sender {
    (void)sender;
    pads_reassign();
}
- (BOOL)validateMenuItem:(NSMenuItem *)item {
    if (item.action == @selector(toggleKeepOnTop:)) item.state = self.keepOnTop ? NSControlStateValueOn : NSControlStateValueOff;
    if (item.action == @selector(toggleMuteSound:)) item.state = dm_audio_muted() ? NSControlStateValueOn : NSControlStateValueOff;
    if (item.action == @selector(toggleStickMotion:)) item.state = dm_stick_motion_enabled() ? NSControlStateValueOn : NSControlStateValueOff;
    if (item.action == @selector(reassignPlayers:)) return !g_merge;
    return YES;
}
// The event's position on the touchscreen, 0..0.999 from the top left of the centered picture
- (BOOL)touchPoint:(NSEvent *)e into:(dm_touch *)t {
    NSPoint p = [self convertPoint:e.locationInWindow fromView:nil]; NSSize b = self.bounds.size;
    double w = b.width, h = b.height;
    if (w <= 0 || h <= 0) return NO;
    double a = g_picture_aspect;   // the centered picture the present fits into the view (16:9, or a sized vi::CreateLayer's shape)
    if (w / h > a) w = h * a; else h = w / a;
    double x0 = (b.width - w) / 2, y0 = (b.height - h) / 2;
    *t = (dm_touch){0, (float)fmin(fmax((p.x - x0) / w, 0), 0.999), (float)fmin(fmax(1 - (p.y - y0) / h, 0), 0.999)};   // The AppKit view origin is at bottom left, the touchscreen origin is at top left
    return YES;
}
- (void)touchMouse:(NSEvent *)e fingers:(int)n {
    if (!g_in.kbd_on || (g_mouse_down && g_mouse_down != n)) return;
    dm_touch t;
    if (![self touchPoint:e into:&t]) return;
    dm_touch touches[] = {t, {1, fminf(1 - t.x, 0.999f), fminf(1 - t.y, 0.999f)}};
    dm_touch_set(touches, n); g_mouse_down = n;
}
// A trackpad pinch holds two fingers side by side around the pointer and spreads or closes them with the gesture.
// It owns the touches as g_mouse_down == 3 until the gesture ends.
static dm_touch g_pinch_centre;
static double g_pinch_scale;
- (void)magnifyWithEvent:(NSEvent *)e {
    if (!g_in.kbd_on) return;
    if (e.phase == NSEventPhaseBegan) {
        if (g_mouse_down || ![self touchPoint:e into:&g_pinch_centre]) return;
        g_pinch_scale = 1; g_mouse_down = 3;
    }
    if (g_mouse_down != 3) return;
    if (e.phase == NSEventPhaseEnded || e.phase == NSEventPhaseCancelled) { g_mouse_down = 0; dm_touch_set(NULL, 0); return; }
    g_pinch_scale = fmin(fmax(g_pinch_scale * (1 + e.magnification), 0.2), 4);
    float d = (float)(0.08 * g_pinch_scale);   // half the finger spread, in picture widths
    dm_touch touches[] = {{0, fmaxf(g_pinch_centre.x - d, 0), g_pinch_centre.y}, {1, fminf(g_pinch_centre.x + d, 0.999f), g_pinch_centre.y}};
    dm_touch_set(touches, 2);
}
- (void)mouseDown:(NSEvent *)e { [self touchMouse:e fingers:1]; }
- (void)mouseDragged:(NSEvent *)e { if (g_mouse_down == 1) [self touchMouse:e fingers:1]; }
- (void)mouseUp:(NSEvent *)e { if (g_mouse_down == 1) { g_mouse_down = 0; dm_touch_set(NULL, 0); } }
- (void)rightMouseDown:(NSEvent *)e { [self touchMouse:e fingers:2]; }
- (void)rightMouseDragged:(NSEvent *)e { if (g_mouse_down == 2) [self touchMouse:e fingers:2]; }
- (void)rightMouseUp:(NSEvent *)e { if (g_mouse_down == 2) { g_mouse_down = 0; dm_touch_set(NULL, 0); } }
// The drawable follows the view in pixels: a layer assigned to a layer-backed view kept the drawable at the first window's 1280x720 in fullscreen too, so the game picture was
// scaled down to it and up again by the compositor
- (void)fitDrawable {
    CAMetalLayer *l = (CAMetalLayer *)self.layer; if (![l isKindOfClass:CAMetalLayer.class] || !self.window) return;
    CGFloat backing = self.window.backingScaleFactor;
    l.contentsScale = backing;
    NSSize px = [self convertSizeToBacking:self.bounds.size]; if (px.width < 1 || px.height < 1) return;
    int full = win_fullscreen(self.window), hidpi = backing > 1.0;
    CGSize native = full && hidpi ? screen_native_pixels(self.window.screen) : CGSizeZero;
    double scale = front_mac_drawable_scale(full, hidpi, px.width, px.height, native.width, native.height);
    if (scale < 1) px = CGSizeMake(fmax(1.0, round(px.width * scale)), fmax(1.0, round(px.height * scale)));
    if (CGSizeEqualToSize(l.drawableSize, px)) return;
    l.drawableSize = px; dm_fstep_settle(); LOG("front end: drawable %.0fx%.0f", px.width, px.height);
}
- (void)setFrameSize:(NSSize)s { [super setFrameSize:s]; [self fitDrawable]; }
- (void)viewDidChangeBackingProperties { [super viewDidChangeBackingProperties]; [self fitDrawable]; }
@end

// AppKit reports a refused fullscreen request only to the window delegate (there is no notification for it).
// The close button quits through the same path as ⌘Q, so a game holding the exit lock gets message 4 first (DmAppDelegate).
static void (^g_fs_failed)(void);
static void request_app_terminate(void) {
    CFRunLoopRef rl = CFRunLoopGetMain();
    CFRunLoopPerformBlock(rl, kCFRunLoopCommonModes, ^{ [NSApp terminate:nil]; });
    CFRunLoopWakeUp(rl);
}
@interface DmWinDelegate : NSObject <NSWindowDelegate> @end
@implementation DmWinDelegate
- (void)windowDidFailToEnterFullScreen:(NSWindow *)w { (void)w; if (g_fs_failed) g_fs_failed(); }
- (BOOL)windowShouldClose:(NSWindow *)w { (void)w; request_app_terminate(); return NO; }
@end

// Quitting (⌘Q, the Home button prompt, the window's close button, Dock Quit, logout/restart): a game inside the exit request
// handling section (Horizon's LockExit) gets message 4 (Exit) and the quit waits for it to leave the section, at most 15 s as
// Horizon waits before ending the process (hle_oe.c dm_oe_request_exit). A game outside it quits at once, as before.
// Replies run via CFRunLoopPerformBlock on the main run loop (not dispatch_get_main_queue): -[NSApplication terminate:] runs a
// nested run loop while waiting for replyToApplicationShouldTerminate:, which would deadlock the serial main dispatch queue if
// terminate: were ever invoked from a main-queue block.
static _Atomic int g_quit_waiting;   // 1 while NSTerminateLater is waiting for LeaveExitRequestHandlingSection
static _Atomic int g_quit_replied;
static int ui_quitting(void) { return atomic_load(&g_quit_waiting); }
static void quit_reply(void) {
    if (atomic_exchange(&g_quit_replied, 1)) return;
    CFRunLoopRef rl = CFRunLoopGetMain();
    CFRunLoopPerformBlock(rl, kCFRunLoopCommonModes, ^{ [NSApp replyToApplicationShouldTerminate:YES]; });
    CFRunLoopWakeUp(rl);
}
// The final UnlockExit after message 4 ends the guest. Only AppKit's main thread can finish the pending quit.
// Returning to the game here lets it start a second teardown while AppKit is still closing the window.
static _Noreturn void quit_after_unlock(void) {
    quit_reply();
    for (;;) pause();   // the main thread owns termination, including when the timeout already queued the reply
}
// ⌘Q, the menu's Quit and the window's close button while a save waits: the quit prompt asks first, and Return or Escape answers, as no controller has asked. What comes as an Apple event (the Mac shuts
// down, restarts or logs out, the Dock's Quit) ends the app as ever, and so does a window that is not in front, where nobody could answer
static int quit_asks(void) {
    if (!dm_fs_save_waiting() || !g_hq_on || g_hq.phase == HQ_QUIT || !g_win.isKeyWindow || NSAppleEventManager.sharedAppleEventManager.currentAppleEvent) return 0;
    if (g_hq.phase == HQ_PROMPT) return 1;
    int home, a, b; hq_buttons(&home, &a, &b, &g_hq_owner); const hq_phase was = g_hq.phase;
    g_hq_owner = &g_key_who; g_hq = (home_quit){.phase = HQ_PROMPT, .home = home, .b_up = !b}; hq_changed(was, HQ_PROMPT);
    return 1;
}
@interface DmAppDelegate : NSObject <NSApplicationDelegate> @end
@implementation DmAppDelegate
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)a {
    (void)a;
    if (g_ui_dead) exit(g_end_code);   // the GPU is lost: ⌘Q ends the run as its notice does
    if (quit_asks()) return NSTerminateCancel;
    g_ui_leaving = 1;   // before the guide goes: what waits behind it is then refused, not opened
    ui_cancel();   // the game's thread may be waiting for a name, an answer or more players: it has to go on to leave
    if (g_guide.phase != CG_IDLE) { g_guide.phase = CG_IDLE; ui_after(); }   // the guide would wait for every button to be let go, which nothing looks at under the quit prompt (ui_step)
    cp_dismiss();
    if (atomic_load(&g_quit_replied) || !dm_oe_request_exit(quit_after_unlock)) return NSTerminateNow;
    if (!atomic_exchange(&g_quit_waiting, 1)) {
        if (g_sync_hold) g_sync_hold();   // release focus-pause / minimize hold so the guest can handle message 4
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 15 * (int64_t)NSEC_PER_SEC),
                       dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            if (atomic_load(&g_quit_replied)) return;
            LOG("[RED] oe: the game did not leave the exit request handling section within 15 s of message 4: quitting anyway, as Horizon ends it");
            quit_reply();
        });
    }
    return NSTerminateLater;
}
@end

typedef struct { void (*fn)(void); } guest_arg;
static void *guest_tramp(void *p) {
    static char alt[65536];                       // The signal alternate stack is per thread; crash printing must also work on the guest thread
    stack_t ss = {.ss_sp = alt, .ss_size = sizeof alt}; sigaltstack(&ss, 0);
    ((guest_arg *)p)->fn(); LOG("guest thread finished"); exit(0);
}

// Metal reads MTL_HUD_ENABLED when the process makes its first device, which can be before the window: set from DM_METAL_HUD before main (set in front_run, the HUD did not show)
__attribute__((constructor)) static void hud_env(void) { front_hud_env(); }

// Screenshots: Window → Take Screenshot (⌘⇧S) or a controller's Capture / Share button saves the next presented frame asynchronously at the game's cropped presented
// resolution (before window scaling; SDR skips the inverse tone map, PQ HDR decodes to SDR) as a PNG in DM_ALBUM_DIR (default ~/Pictures/nxnative/<title ID>/).
@interface DmShotOverlay : NSView @end
@implementation DmShotOverlay
- (NSView *)hitTest:(NSPoint)p { (void)p; return nil; }   // flash and toast never intercept mouse/pointer clicks
@end
static NSView *g_shot_toast;
static uint64_t g_shot_seq;
static NSString *shot_dir(void) {
    const char *env = getenv("DM_ALBUM_DIR");
    if (env && *env) return @(env);
    return [NSHomeDirectory() stringByAppendingFormat:@"/Pictures/nxnative/%016llX", (unsigned long long)DM_GAME_PROGRAM_ID];
}
static void shot_toast(NSString *text, int flash) {
    NSView *cv = g_win.contentView; if (!cv) return;
    if (flash) {
        NSView *f = [[DmShotOverlay alloc] initWithFrame:cv.bounds]; f.wantsLayer = YES; f.layer.backgroundColor = NSColor.whiteColor.CGColor; f.alphaValue = 0.55;
        f.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable; [cv addSubview:f];
        [NSAnimationContext runAnimationGroup:^(NSAnimationContext *c) { c.duration = 0.35; f.animator.alphaValue = 0; } completionHandler:^{ [f removeFromSuperview]; }];
    }
    [g_shot_toast removeFromSuperview];
    CGFloat k = hq_scale(cv.bounds.size);
    NSTextField *t = hq_label(text, 20 * k, NSFontWeightSemibold, NSColor.whiteColor, 0);
    NSImageView *icon = hq_glyph(@"camera.fill", @"camera", 20 * k, NSColor.whiteColor);
    NSStackView *row = [NSStackView stackViewWithViews:@[icon, t]]; row.spacing = 8 * k; row.translatesAutoresizingMaskIntoConstraints = NO;
    NSView *pill = [DmShotOverlay new]; pill.wantsLayer = YES; pill.layer.cornerRadius = 24 * k; pill.layer.backgroundColor = [NSColor colorWithWhite:0 alpha:0.7].CGColor;
    pill.translatesAutoresizingMaskIntoConstraints = NO; [pill addSubview:row]; [cv addSubview:pill];
    [NSLayoutConstraint activateConstraints:@[[row.leadingAnchor constraintEqualToAnchor:pill.leadingAnchor constant:16 * k], [row.trailingAnchor constraintEqualToAnchor:pill.trailingAnchor constant:-16 * k],
        [row.centerYAnchor constraintEqualToAnchor:pill.centerYAnchor], [pill.heightAnchor constraintEqualToConstant:48 * k],
        [pill.leadingAnchor constraintEqualToAnchor:cv.leadingAnchor constant:64 * k], [pill.bottomAnchor constraintEqualToAnchor:cv.bottomAnchor constant:-40 * k]]];
    g_shot_toast = pill; hq_fade(pill, 1);
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(2.2 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{ if (g_shot_toast == pill) { hq_fade(pill, 0); g_shot_toast = nil; } });
}
static void shot_toast_main(NSString *text, int flash) {
    if ([NSThread isMainThread]) { shot_toast(text, flash); return; }
    dispatch_async(dispatch_get_main_queue(), ^{ shot_toast(text, flash); });
}
static void shot_save_image(CGImageRef img) {
    size_t w = CGImageGetWidth(img), h = CGImageGetHeight(img);
    NSString *dir = shot_dir();
    NSFileManager *fm = [NSFileManager new];
    if (!dir.length || ![fm createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil]) {
        LOG("[RED] front end: screenshot failed: cannot create folder %s", dir.fileSystemRepresentation ?: "(empty)");
        shot_toast_main(@"Screenshot not saved", 0);
        return;
    }
    NSString *tmp = [dir stringByAppendingPathComponent:[NSString stringWithFormat:@".dm-shot-%@.tmp.png", NSUUID.UUID.UUIDString]];
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)tmp.fileSystemRepresentation, (CFIndex)strlen(tmp.fileSystemRepresentation), false);
    CGImageDestinationRef dst = url ? CGImageDestinationCreateWithURL(url, (__bridge CFStringRef)UTTypePNG.identifier, 1, NULL) : NULL;
    if (dst) CGImageDestinationAddImage(dst, img, NULL);
    BOOL wrote = dst && CGImageDestinationFinalize(dst);
    if (dst) CFRelease(dst); if (url) CFRelease(url);
    if (!wrote) {
        unlink(tmp.fileSystemRepresentation);
        LOG("[RED] front end: screenshot PNG encode failed (%zux%zu)", w, h);
        shot_toast_main(@"Screenshot not saved", 0);
        return;
    }
    NSDateFormatter *df = [NSDateFormatter new];
    df.dateFormat = @"yyyy-MM-dd 'at' HH.mm.ss";
    df.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
    NSString *stamp = [df stringFromDate:NSDate.date];
    const char *src = tmp.fileSystemRepresentation;
    NSString *saved = nil;
    for (int n = 1; n <= 999; n++) {
        NSString *name = n == 1 ? [NSString stringWithFormat:@"%@.png", stamp] : [NSString stringWithFormat:@"%@-%d.png", stamp, n];
        NSString *path = [dir stringByAppendingPathComponent:name];
        if (link(src, path.fileSystemRepresentation) == 0) { saved = path; break; }
        if (errno == EEXIST) continue;
        break;
    }
    unlink(src);
    if (saved) LOG("front end: screenshot (%zux%zu) → %s", w, h, saved.fileSystemRepresentation);
    else LOG("[RED] front end: screenshot failed to publish in %s", dir.fileSystemRepresentation);
    shot_toast_main(saved ? @"Screenshot saved" : @"Screenshot not saved", 0);
}
static dispatch_group_t g_shots;   // the screenshots asked for and not saved or refused yet: quitting waits for them
static void shots_finish(void) { if (dispatch_group_wait(g_shots, dispatch_time(DISPATCH_TIME_NOW, 2 * (int64_t)NSEC_PER_SEC))) LOG("[RED] front end: the last screenshot was not finished within 2 s of quitting"); }
static void shot_capture_cb(void *cgimage, void *ctx) {
    uint64_t seq = (uint64_t)(uintptr_t)ctx;
    if (!cgimage) {
        dispatch_group_leave(g_shots);
        dispatch_async(dispatch_get_main_queue(), ^{
            if (seq == g_shot_seq) shot_toast(@"Screenshot not saved", 0);
        });
        return;
    }
    CGImageRef img = CGImageRetain((CGImageRef)cgimage);
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        shot_save_image(img);
        CGImageRelease(img); dispatch_group_leave(g_shots);
    });
}
static void shot_take(void) {
    if (![NSThread isMainThread]) { dispatch_async(dispatch_get_main_queue(), ^{ shot_take(); }); return; }
    if (!g_win) return;
    uint64_t seq = ++g_shot_seq;
    shot_toast(@"Saving screenshot…", 1);
    static dispatch_once_t once; dispatch_once(&once, ^{ g_shots = dispatch_group_create(); atexit(shots_finish); });
    dispatch_group_enter(g_shots);
    uint64_t cap = dm_gfx_capture_next(shot_capture_cb, (void *)(uintptr_t)seq);
    if (cap) dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(3.0 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        dm_gfx_capture_cancel(cap);
    });
}
@interface DmShotTarget : NSObject @end
@implementation DmShotTarget
- (void)takeScreenshot:(NSMenuItem *)it { (void)it; shot_take(); }
- (void)showScreenshots:(NSMenuItem *)it {
    (void)it; NSString *dir = shot_dir(); [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
    [NSWorkspace.sharedWorkspace openURL:[NSURL fileURLWithPath:dir]];
}
@end
static DmShotTarget *g_shot_target;

static void mac_power_observe(void) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        uint64_t t0 = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
        NSProcessInfo *pi = NSProcessInfo.processInfo;
        LOG("front end: thermal state %d, Low Power Mode %s", (int)pi.thermalState, pi.lowPowerModeEnabled ? "on" : "off");
        [NSNotificationCenter.defaultCenter addObserverForName:NSProcessInfoThermalStateDidChangeNotification object:nil queue:nil usingBlock:^(NSNotification *n) {
            (void)n; LOG("front end: thermal state → %d (%.0f s after launch)", (int)NSProcessInfo.processInfo.thermalState, (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - t0) / 1e9);
        }];
        [NSNotificationCenter.defaultCenter addObserverForName:NSProcessInfoPowerStateDidChangeNotification object:nil queue:nil usingBlock:^(NSNotification *n) {
            (void)n; dispatch_async(dispatch_get_main_queue(), ^{ screen_refresh(g_win.screen); });
            LOG("front end: Low Power Mode → %s (%.0f s after launch)", NSProcessInfo.processInfo.lowPowerModeEnabled ? "on" : "off", (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - t0) / 1e9);
        }];
    });
}

void front_run(void (*guest)(void)) {
    mac_power_observe();
    // Keep the latency-critical activity token alive for the host process, including windowless play.
    static id<NSObject> game_activity;
    if (!game_activity)
        game_activity = [NSProcessInfo.processInfo beginActivityWithOptions:NSActivityUserInitiated | NSActivityLatencyCritical reason:@"game"];
    if (!getenv("DM_WINDOW")) {
        kern_return_t kr;
        int role_status = front_windowless_role(getenv("DM_WINDOWLESS_ROLE"), &kr);
        if (role_status > 0) LOG("front end: applied the default application task role for windowless play");
        else if (role_status < 0) LOG("front end: could not apply the default application task role (Mach error %d)", kr);
        else LOG("front end: kept the existing task role (DM_WINDOWLESS_ROLE=0)");
        guest();
        return;
    }
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        static DmAppDelegate *app_delegate; app_delegate = [DmAppDelegate new]; NSApp.delegate = app_delegate;   // quits ask a game holding the exit lock first
        NSRect r = NSMakeRect(0, 0, 1280, 720);
        NSWindow *win = [[NSWindow alloc] initWithContentRect:r
                                                    styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable   // (without Miniaturizable the menu's Minimize does nothing)
                                                      backing:NSBackingStoreBuffered defer:NO];
        static DmWinDelegate *wd; wd = [DmWinDelegate new]; win.delegate = wd;   // windowShouldClose: routes the close button through terminate:; fullscreen failures report here too
        win.title = @(DM_GAME_NAME);   // the game profile's name (game name label)
        win.backgroundColor = NSColor.blackColor;   // black backing behind the Metal layer (matches iOS; prevents window-background bleed when non-opaque)
        // DM_WINDOW_TOP=1: floats the window above other apps' windows on its own Space while keeping FullScreenPrimary, so startup DM_FULLSCREEN,
        // the green button, and ⌃⌘F still work (toggled live via Window › Keep on Top). DM_WINDOW_TOP=spaces (scripts/regress.py): a host another process
        // starts is not activated (its focus state stays 2), so its window opened behind other apps' windows where macOS throttles the display link (Breath
        // of the Wild stepped up to 3 vsyncs at boot and stayed at 20 fps), and a floating window pinned to one Space is throttled the same way when the user
        // switches Spaces; joining every Space needs FullScreenAuxiliary instead of FullScreenPrimary (AppKit forbids combining CanJoinAllSpaces and
        // FullScreenPrimary), so startup DM_FULLSCREEN is ignored while DM_WINDOW_TOP=spaces is set.
        int want_top = front_mac_window_top(getenv("DM_WINDOW_TOP"));
        const char *fs = getenv("DM_FULLSCREEN");   // 1 (or any value but 0): start in fullscreen; 0, the settings window's Window, or unset: a window
        int asked_fs = front_mac_want_fullscreen(fs, 0);
        int want_fs = front_mac_want_fullscreen(fs, want_top);
        if (want_top == FRONT_MAC_TOP_SPACES) {
            win.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenAuxiliary;
        } else {
            // Fullscreen: without FullScreenPrimary the green button only zooms the window. The present path already scales
            // the game picture to fit the drawable with black bars around it, so fullscreen keeps the game's aspect ratio.
            win.collectionBehavior = NSWindowCollectionBehaviorFullScreenPrimary;
        }
        if (want_top) win.level = NSFloatingWindowLevel;
        // Scripted controller input and DM_PAD_BACKGROUND=1 reach the game independently of the Mac key window. Keep the guest in focus by default so a desktop
        // focus change cannot pause or freeze its world while a script or background controller plays it. DM_FOCUS_KEEP=0 opts back into desktop focus changes.
        g_focus_keep = front_mac_keep_focus(getenv("DM_FOCUS_KEEP"), getenv("DM_KEYS"), getenv("DM_CTL"),
                                            front_mac_pad_background(getenv("DM_PAD_BACKGROUND")));
        if (g_focus_keep) LOG("front end: keeping guest focus while the game window is up");
        DmGameView *v = [[DmGameView alloc] initWithFrame:r];
        win.contentView = v;
        v.pauseOnFocusLoss = front_mac_pause_on_focus_loss(getenv("DM_PAUSE_ON_FOCUS_LOSS"), g_focus_keep) != 0;
        v.keepOnTop = want_top != FRONT_MAC_TOP_OFF;
        v.syncKeepOnTop = ^(BOOL on) {
            win.level = on ? NSFloatingWindowLevel : NSNormalWindowLevel;
            LOG("front end: keep window on top: %s", on ? "on" : "off");
        };
        __block int hold = FRONT_MAC_WINDOW_RUNNING;
        void (^sync_hold)(BOOL, BOOL, BOOL) = ^(BOOL pause_on_focus_loss, BOOL key, BOOL minimized) {
            int next = front_mac_window_hold(pause_on_focus_loss, key, minimized, 0, atomic_load(&g_quit_waiting));
            if (next == hold) return;
            int old = hold;
            hold = next;
            // A minimized window stays suspended when the focus pause is toggled off.
            if (next == FRONT_MAC_WINDOW_MINIMIZED) dm_audio_suspend(1);
            if (old == FRONT_MAC_WINDOW_RUNNING) dm_gfx_suspend(1);
            if (next == FRONT_MAC_WINDOW_PAUSED) {
                dm_audio_pause(1);
                guest_clock_freeze_for(DM_CLOCK_MAC_FOCUS, 1);
                if (game_activity) { [NSProcessInfo.processInfo endActivity:game_activity]; game_activity = nil; }
                LOG("front end: Mac focus pause: paused");
            } else if (old == FRONT_MAC_WINDOW_PAUSED) {
                if (!game_activity)
                    game_activity = [NSProcessInfo.processInfo beginActivityWithOptions:NSActivityUserInitiated | NSActivityLatencyCritical reason:@"game"];
                if (next == FRONT_MAC_WINDOW_RUNNING) dm_gfx_suspend(0);
                guest_clock_freeze_for(DM_CLOCK_MAC_FOCUS, 0);
                dm_audio_pause(0);
                LOG("front end: Mac focus pause: resumed");
            } else if (next == FRONT_MAC_WINDOW_RUNNING) {
                dm_gfx_suspend(0);
            }
            if (old == FRONT_MAC_WINDOW_MINIMIZED) dm_audio_suspend(0);
        };
        v.syncWindowHold = sync_hold;
        g_sync_hold = ^{ sync_hold(v.pauseOnFocusLoss, win.isKeyWindow, win.miniaturized); };
        v.wantsLayer = YES;
        g_layer = [CAMetalLayer layer];
        g_layer.device = MTLCreateSystemDefaultDevice();
        front_hdr_layer_apply(g_layer, 0);   // the game's sRGB bytes, labelled as such rather than by the format's default
        g_layer.contentsScale = win.backingScaleFactor;
        layer_opaque_sync(win.screen ?: NSScreen.mainScreen, want_fs);
        // Apple's HUD over the game (frame rate, frame and GPU time, memory): front_hud_env turns it on before the first device. The layer's developerHUDProperties
        // stay unset: mode=default forces this layer's HUD on, so the Metal HUD menu's Hide HUD left it on screen
        if (getenv("DM_METAL_HUD") && atoi(getenv("DM_METAL_HUD"))) LOG("front end: Metal performance HUD on (DM_METAL_HUD)");
        v.layer = g_layer; [(DmGameView *)v fitDrawable];
        [win center];
        // DM_SCREEN: the screen the window opens on (and goes fullscreen on), by CGDirectDisplayID (NSScreenNumber), #<n> for its 0-based index in
        // NSScreen.screens, or a case-insensitive part of its localizedName (front_mac_present.h). Unset, a game that starts in full screen goes to the external screen (front_mac_best_screen); otherwise macOS places it, which for a process another one
        // starts (scripts/bench.py, regress.py) is the screen the user is working on, not the one asked for. After the move, fitDrawable syncs the layer's
        // backing scale and drawable size in pixels so a window moved between Retina and non-Retina screens does not keep the first screen's scale until resize.
        const char *screen_env = getenv("DM_SCREEN");
        void (^place_on)(NSScreen *) = ^(NSScreen *pick) {
            NSRect vf = pick.visibleFrame, wf = win.frame;
            [win setFrameOrigin:NSMakePoint(floor(NSMidX(vf) - wf.size.width / 2), floor(NSMidY(vf) - wf.size.height / 2))];
            [(DmGameView *)v fitDrawable];
        };
        // The external screen a game that starts in full screen belongs on; nil: none, or DM_SCREEN decides
        NSScreen *(^best_screen)(void) = ^NSScreen *{
            if (!want_fs || (screen_env && *screen_env)) return nil;
            NSArray<NSScreen *> *all = NSScreen.screens; front_mac_screen_info *info = screens_info(all);
            int i = front_mac_best_screen(info, (int)all.count); free(info); return i >= 0 ? all[i] : nil;
        };
        NSScreen *best = best_screen();
        if (best) { place_on(best); LOG("front end: window on the external screen '%s'", best.localizedName.UTF8String ?: ""); }
        if (screen_env && *screen_env) {
            NSArray<NSScreen *> *all = NSScreen.screens;
            int n = (int)all.count;
            front_mac_screen_info *info = screens_info(all);
            int idx = info ? front_mac_pick_screen(screen_env, info, n) : -1;
            if (info && idx >= 0) {
                place_on(all[idx]);
                LOG("front end: window on screen '%s' (id %u, #%d) at scale %.2g (DM_SCREEN)",
                    info[idx].name ?: "", info[idx].display_id, idx, win.backingScaleFactor);
            } else {
                NSMutableString *avail = [NSMutableString new];
                for (int i = 0; info && i < n; i++)
                    [avail appendFormat:@"%s#%d '%s' (id %u)", i ? ", " : "", i, info[i].name ?: "", info[i].display_id];
                LOG("front end: DM_SCREEN=%s names no screen (available: %s); macOS places the window",
                    screen_env, avail.length ? avail.UTF8String : "none");
            }
            free(info);
        }
        [win makeKeyAndOrderFront:nil];
        if (want_fs) {
            sound_screen(win); static int moves;
            [NSNotificationCenter.defaultCenter addObserverForName:NSWindowDidChangeScreenNotification object:win queue:nil usingBlock:^(NSNotification *n) {
                (void)n; int mine = ++moves; dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 3 * NSEC_PER_SEC / 2), dispatch_get_main_queue(), ^{ if (mine == moves) sound_screen(win); }); }];
        }
        screen_refresh(win.screen ?: NSScreen.mainScreen);
        layer_opaque_sync(win.screen ?: NSScreen.mainScreen, want_fs);
        g_win = win;
        [NSApp activateIgnoringOtherApps:YES];
        // DM_WINDOW_TOP orders the floating window in front without activation; the log still records every visibility change either way
        if (want_top) {
            [win orderFrontRegardless];
            if (want_top == FRONT_MAC_TOP_SPACES) {
                LOG("front end: window kept in front, on every Space (DM_WINDOW_TOP=spaces)");
                if (asked_fs) LOG("front end: ignoring DM_FULLSCREEN while DM_WINDOW_TOP=spaces");
            } else {
                LOG("front end: window kept in front, fullscreen still allowed (DM_WINDOW_TOP=1)");
            }
        }
        // Covered, the display link would pace the game at that rate (Star Fox: 333 ms frames while the player typed in another app), so the present thread paces presents by the
        // host's clock until the window is visible again (nvn_mtl.m link_sync). The state is read once more a second after opening: a window that opens behind another and stays
        // there may send no change (a second, not at once, to leave the window server time to place it)
        void (^occl)(void) = ^{ static int vis = -1; int v = (win.occlusionState & NSWindowOcclusionStateVisible) != 0; if (v == vis) return; vis = v; g_window_covered = !v;
            if (v) { dm_fstep_settle(); LOG("front end: window visible"); } else LOG("front end: window covered (its display link fires about once a second: presents follow the host's clock until it is visible)"); };
        [[NSNotificationCenter defaultCenter] addObserverForName:NSWindowDidChangeOcclusionStateNotification object:win queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n) { (void)n; occl(); }];
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), dispatch_get_main_queue(), occl);
        // Main menu: AppKit runs ⌘ shortcuts only through menu items, so ⌘Q quits and ⌃⌘F toggles fullscreen from here (AppKit shows the item as Globe-F and keeps ⌃⌘F as a hidden twin)
        NSMenu *bar = [NSMenu new], *app = [NSMenu new], *wm = [[NSMenu alloc] initWithTitle:@"Window"];
        [[bar addItemWithTitle:@"" action:nil keyEquivalent:@""] setSubmenu:app];
        int plain = getenv("DM_PLAIN_APP") != NULL;   // the game as an app of its own: the menus of any Mac app, and only what works in it (no HDR pipelines)
        if (plain) {
            NSString *nm = [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleName"] ?: @(DM_GAME_NAME);
            [app addItemWithTitle:[@"About " stringByAppendingString:nm] action:@selector(orderFrontStandardAboutPanel:) keyEquivalent:@""]; [app addItem:NSMenuItem.separatorItem];
            [app addItemWithTitle:[@"Hide " stringByAppendingString:nm] action:@selector(hide:) keyEquivalent:@"h"];
            [app addItemWithTitle:@"Hide Others" action:@selector(hideOtherApplications:) keyEquivalent:@"h"].keyEquivalentModifierMask = NSEventModifierFlagOption | NSEventModifierFlagCommand;
            [app addItemWithTitle:@"Show All" action:@selector(unhideAllApplications:) keyEquivalent:@""]; [app addItem:NSMenuItem.separatorItem];
            [app addItemWithTitle:[@"Quit " stringByAppendingString:nm] action:@selector(terminate:) keyEquivalent:@"q"];
        } else
        [app addItemWithTitle:[@"Quit " stringByAppendingString:@(DM_GAME_NAME)] action:@selector(terminate:) keyEquivalent:@"q"];
        [[bar addItemWithTitle:@"Window" action:nil keyEquivalent:@""] setSubmenu:wm];
        if (plain) { [wm addItemWithTitle:@"Minimize" action:@selector(performMiniaturize:) keyEquivalent:@"m"]; [wm addItemWithTitle:@"Zoom" action:@selector(performZoom:) keyEquivalent:@""]; }
        [wm addItemWithTitle:@"Enter Full Screen" action:@selector(toggleFullScreen:) keyEquivalent:@"f"].keyEquivalentModifierMask = NSEventModifierFlagControl | NSEventModifierFlagCommand;
        NSMenuItem *top_item = [wm addItemWithTitle:@"Keep on Top"
                                             action:want_top == FRONT_MAC_TOP_SPACES ? nil : @selector(toggleKeepOnTop:) keyEquivalent:@""];
        top_item.target = v;
        top_item.state = v.keepOnTop ? NSControlStateValueOn : NSControlStateValueOff;
        NSMenuItem *pause_item = [wm addItemWithTitle:@"Pause When Unfocused"
                                               action:g_focus_keep ? nil : @selector(togglePauseOnFocusLoss:) keyEquivalent:@""];
        pause_item.target = v;
        pause_item.state = v.pauseOnFocusLoss ? NSControlStateValueOn : NSControlStateValueOff;
        NSMenuItem *mute_item = [wm addItemWithTitle:@"Mute Sound" action:@selector(toggleMuteSound:) keyEquivalent:@"m"];
        mute_item.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagShift;
        mute_item.target = v;
        mute_item.state = dm_audio_muted() ? NSControlStateValueOn : NSControlStateValueOff;
        if (!plain) {   // HDR (DmHdrMenu above): ⌃⌘H is free (⌘H hides the app, ⌥⌘H the others, ⌃⌘F is full screen)
            static DmHdrMenu *hdrm; hdrm = [DmHdrMenu new];
            NSMenu *hm = [[NSMenu alloc] initWithTitle:@"HDR"]; hm.delegate = hdrm;
            for (int i = 0; i < 3; i++) { NSMenuItem *it = [hm addItemWithTitle:k_hdr_titles[i] action:@selector(pick:) keyEquivalent:@""]; it.tag = i; it.target = hdrm; }
            [hm addItem:[NSMenuItem separatorItem]];
            NSMenuItem *cy = [hm addItemWithTitle:@"Next HDR Mode" action:@selector(cycle:) keyEquivalent:@"h"];
            cy.keyEquivalentModifierMask = NSEventModifierFlagControl | NSEventModifierFlagCommand; cy.target = hdrm;
            [wm addItem:[NSMenuItem separatorItem]];
            [[wm addItemWithTitle:@"HDR" action:nil keyEquivalent:@""] setSubmenu:hm];
            g_hdr_menu = hm;
        }
        NSMenu *controls = [[NSMenu alloc] initWithTitle:@"Controls"];
        NSMenuItem *stickMotion = [plain ? nil : controls addItemWithTitle:@"Right Stick Motion" action:@selector(toggleStickMotion:) keyEquivalent:@"g"];
        stickMotion.target = v;
        stickMotion.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagShift;
        stickMotion.state = dm_stick_motion_enabled() ? NSControlStateValueOn : NSControlStateValueOff;
        NSMenuItem *reassign = [controls addItemWithTitle:@"Reassign Players" action:@selector(reassignPlayers:) keyEquivalent:@"p"];
        reassign.target = v;
        reassign.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagShift;
        [[bar insertItemWithTitle:@"Controls" action:nil keyEquivalent:@"" atIndex:bar.numberOfItems - 1] setSubmenu:controls];
        g_shot_target = [DmShotTarget new];
        static DmGuideTarget *guide; guide = [DmGuideTarget new];
        [wm addItem:NSMenuItem.separatorItem];
        [wm addItemWithTitle:@"Controller Guide" action:@selector(toggleGuide:) keyEquivalent:@"g"].target = guide;
        NSMenu *help = [[NSMenu alloc] initWithTitle:@"Help"];
        [help addItemWithTitle:@"Controller Guide" action:@selector(toggleGuide:) keyEquivalent:@"?"].target = guide;
        [[bar addItemWithTitle:@"Help" action:nil keyEquivalent:@""] setSubmenu:help]; NSApp.helpMenu = help;
        [wm addItem:NSMenuItem.separatorItem];
        NSMenuItem *ts = [wm addItemWithTitle:@"Take Screenshot" action:@selector(takeScreenshot:) keyEquivalent:@"s"];
        ts.keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagShift; ts.target = g_shot_target;
        [wm addItemWithTitle:@"Show Screenshots" action:@selector(showScreenshots:) keyEquivalent:@""].target = g_shot_target;
        NSApp.mainMenu = bar;
        if (want_fs) {
            g_fs_asked = CACurrentMediaTime(); g_fs_starting = 1;   // front_screen_settling: the display link waits for fullscreen
            // A game opened from a fullscreen app starts while macOS leaves that Space: it waits for activation and for the window to reach the active Space. On the first start macOS's Bluetooth
            // question comes first (it can be stuck behind another app's: full screen without it after 5 s, the question stays on top). What to do and when to stop: front_mac_start_step
            static front_mac_start fss; fss = (front_mac_start){.begun = CACurrentMediaTime()}; g_question = question_is_there();
            __block NSScreen *to = best; __block double looked = 0, screens_at = 0; __block NSPoint mine = win.frame.origin; __block int shown = 1, placing = 0;   // mine: where the start itself has left the window
            NSString *(^screens_now)(void) = ^{ NSMutableString *t = [NSMutableString new]; for (NSScreen *c in NSScreen.screens) [t appendFormat:@"%@ %@;", c.deviceDescription[@"NSScreenNumber"], NSStringFromRect(c.frame)]; return t; };
            int (^there)(uint32_t) = ^(uint32_t id) { for (NSScreen *c in NSScreen.screens) if ([c.deviceDescription[@"NSScreenNumber"] unsignedIntValue] == id) return 1; return 0; };
            __block NSString *known = screens_now();
            void (^window_only)(void) = ^{ if (!g_fs_starting) return; g_fs_starting = 0; if (!win_fullscreen(win)) layer_opaque_sync(win.screen, 0); };   // the picture does not wait for full screen any longer
            void (^step)(void) = ^{
                if (fss.over) return;
                double now = CACurrentMediaTime(); const int front = who_is_front(); if (front == FRONT_QUESTION) g_question = 1;
                if (front_mac_start_fetch(&fss, now, front, win_fullscreen(win))) { LOG("front end: a question of macOS's keeps the game from the front: brought there, the question stays open"); [win makeKeyAndOrderFront:nil]; game_to_front(); }
                NSString *is = screens_now(); if (![known isEqual:is]) { known = is; screens_at = now; looked = 0; }   // (also before macOS tells of it)
                if (now - looked >= 1) { looked = now; to = best_screen(); }   // (a screen's place in the hardware can come later than the screen)
                for (;;) {
                    unsigned at = [win.screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue], want = [to.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
                    front_mac_start_seen n = {.now = now, .fullscreen = win_fullscreen(win), .ready = NSApp.isActive && win.isOnActiveSpace, .bluetooth = dm_switch2_asking() != 0, .on_it = !to || at == want, .screens_at = screens_at, .at = at, .there = there(fss.full_on)};
                    if (n.bluetooth && shown && now - fss.begun > 2) { shown = 0; LOG("front end: macOS is asking about Bluetooth, fullscreen waits up to 5 s for the answer"); }
                    int todo = front_mac_start_step(&fss, &n);
                    if (todo == FRONT_START_MOVE) { placing = 1; place_on(to); placing = 0; mine = win.frame.origin; LOG("front end: window moved to the external screen '%s', reported late", to.localizedName.UTF8String ?: ""); continue; }
                    if (todo == FRONT_START_LEAVE) LOG("front end: an external screen was reported late: out of fullscreen, over to it and in again");
                    if (todo != FRONT_START_WAIT) [win toggleFullScreen:nil];
                    break;
                }
                if (fss.over) window_only(); };
            void (^told)(int) = ^(int what) { front_mac_start_told(&fss, what, CACurrentMediaTime()); if (fss.over) window_only(); };
            g_fs_failed = ^{
                if (!fss.asked) return;
                LOG("front end: fullscreen was refused (app active %d, window on the active Space %d), try %d", NSApp.isActive, win.isOnActiveSpace, fss.tries);
                if (fss.tries > 1) window_only();
                told(FRONT_START_REFUSED); dispatch_async(dispatch_get_main_queue(), step); };
            NSNotificationCenter *sc = NSNotificationCenter.defaultCenter;
            [sc addObserverForName:NSApplicationDidBecomeActiveNotification object:nil queue:nil usingBlock:^(NSNotification *n) { (void)n; step(); }];
            [NSWorkspace.sharedWorkspace.notificationCenter addObserverForName:NSWorkspaceDidActivateApplicationNotification object:nil queue:nil usingBlock:^(NSNotification *n) { (void)n; step(); }];   // (also one that is in front for a moment only)
            [NSWorkspace.sharedWorkspace.notificationCenter addObserverForName:NSWorkspaceActiveSpaceDidChangeNotification object:nil queue:nil usingBlock:^(NSNotification *n) { (void)n; step(); }];
            [sc addObserverForName:NSApplicationDidChangeScreenParametersNotification object:nil queue:nil usingBlock:^(NSNotification *n) { (void)n; if (fss.over) return; looked = 0; if (!there(fss.full_on)) fss.full_on = 0; dispatch_async(dispatch_get_main_queue(), step); }];   // (also for brightness and refresh rate: whether the screens are others the step sees itself)
            struct { NSNotificationName __unsafe_unretained name; int what; } const tells[] = {{NSWindowWillEnterFullScreenNotification, FRONT_START_WILL_ENTER}, {NSWindowWillExitFullScreenNotification, FRONT_START_WILL_EXIT},
                {NSWindowDidEnterFullScreenNotification, FRONT_START_ENTERED}, {NSWindowDidExitFullScreenNotification, FRONT_START_EXITED},
                {NSWindowWillMoveNotification, FRONT_START_TOUCHED}, {NSWindowWillStartLiveResizeNotification, FRONT_START_TOUCHED}, {NSWindowWillMiniaturizeNotification, FRONT_START_TOUCHED}};
            for (size_t i = 0; i < sizeof tells / sizeof *tells; i++) { int what = tells[i].what; [sc addObserverForName:tells[i].name object:win queue:nil usingBlock:^(NSNotification *n) { (void)n; if (what == FRONT_START_EXITED) mine = win.frame.origin; told(what); }]; }
            // Moved by another app (Hotbar's keys): not by this one, not by full screen, and not by macOS because the screens changed
            [sc addObserverForName:NSWindowDidMoveNotification object:win queue:nil usingBlock:^(NSNotification *n) {
                (void)n; if (fss.over || placing || fss.asked || win_fullscreen(win) || NSEqualPoints(win.frame.origin, mine)) return;
                if (CACurrentMediaTime() - screens_at < 3 || ![known isEqual:screens_now()]) { mine = win.frame.origin; return; }
                told(FRONT_START_TOUCHED); }];
            dispatch_async(dispatch_get_main_queue(), step);
            [NSTimer scheduledTimerWithTimeInterval:0.25 repeats:YES block:^(NSTimer *tm) { if (fss.over) [tm invalidate]; else step(); }];
        }
        pads_listen();
        dm_haptics_apple_init(); dm_haptics_apple_set_last(pads_rumble_last);
        pads_start();
        [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown | NSEventMaskKeyUp | NSEventMaskFlagsChanged handler:^NSEvent *(NSEvent *e) {
            if (e.type == NSEventTypeKeyDown && !e.isARepeat && !(e.modifierFlags & NSEventModifierFlagCommand) && (e.window == win || e.window == g_ui_panel)) {   // the keyboard was used last
                pad_last_press(&g_last, &g_key_who, 1); pad_last_press(&g_last, &g_key_who, 0);
                if (g_hq.phase == HQ_PROMPT && e.window == win && (e.keyCode == UI_KEY_ESCAPE || e.keyCode == UI_KEY_RETURN || e.keyCode == UI_KEY_ENTER)) { hq_key(e.keyCode != UI_KEY_ESCAPE); return nil; }
            }
            if (ui_open() && (g_ui_panel ? e.window == g_ui_panel : e.window == win)) return ui_key(e);   // before the game's keys: a j typed into a name is not A
            if (e.window != win) return e;   // Only swallow keys for the game window; other windows receive typing as usual
            if (e.type == NSEventTypeFlagsChanged) {   // Shift, Control and Option come only as flagsChanged: as keys of DM_KEYMAP (input_map.h), not pressed with ⌘ held (⌘⇧K)
                int down = key_modifier_down(e.keyCode, e.modifierFlags);
                if (key_code_modifier(e.keyCode) && key_code_bindable(e.keyCode) && !(down && (e.modifierFlags & NSEventModifierFlagCommand))) on_key(e, down);
                if (e.modifierFlags & NSEventModifierFlagControl) above_sync(win, v.keepOnTop ? NSFloatingWindowLevel : NSNormalWindowLevel);   // at once: Mission Control or another Space may be next
                return e;   // the window and the menus still see the modifiers
            }
            if (e.type == NSEventTypeKeyDown) switch (mk_key_down(e.keyCode, key_mods(e), e.isARepeat, win_fullscreen(win), g_ui || g_web_up || ui_stopped())) {
            case MK_SYSTEM: return e;   // ⌘ shortcuts go to the menu, Control with an arrow to macOS; a key released while ⌘ is held still reaches the game, or it would stay pressed
            case MK_LEAVE_FULL: [win toggleFullScreen:nil]; return nil;
            case MK_GAME: break;
            }
            if (e.type == NSEventTypeKeyDown && fn_shortcut(e)) return e;   // fn (Globe) + a letter is the system's (fn+F full screen, GitHub issue #873), not the game's F
            if (!e.isARepeat) on_key(e, e.type == NSEventTypeKeyDown);
            return nil;   // Swallow it to avoid the system beep
        }];
        {
            const char *above = getenv("DM_FULLSCREEN_ABOVE");
            if (above && atoi(above)) {
                [NSNotificationCenter.defaultCenter addObserverForName:NSMenuDidBeginTrackingNotification object:nil queue:nil usingBlock:^(NSNotification *n) { (void)n; g_menu_open = 1; above_sync(win, v.keepOnTop ? NSFloatingWindowLevel : NSNormalWindowLevel); }];
                [NSNotificationCenter.defaultCenter addObserverForName:NSMenuDidEndTrackingNotification object:nil queue:nil usingBlock:^(NSNotification *n) { (void)n; g_menu_open = 0; }];
                NSTimer *t = [NSTimer timerWithTimeInterval:0.2 repeats:YES block:^(NSTimer *tm) { (void)tm; above_sync(win, v.keepOnTop ? NSFloatingWindowLevel : NSNormalWindowLevel); }];
                t.tolerance = 0.05; [NSRunLoop.mainRunLoop addTimer:t forMode:NSRunLoopCommonModes];
            }
        }
        [[NSNotificationCenter defaultCenter] addObserverForName:NSWindowWillCloseNotification object:win queue:nil
                                                      usingBlock:^(NSNotification *n) { (void)n; exit(0); }];
        // Lifecycle (hle.h / dm.h): focus lost → 2, focus regained → 1; minimized → 3 + audio paused + GPU suspended, restored → resume (followed by focus regained → 1).
        // Input is released when the window stops being key (and when it is minimized) and taken up again when it is key again
        NSNotificationCenter *nc = NSNotificationCenter.defaultCenter;
        [nc addObserverForName:NSWindowDidChangeScreenNotification object:win queue:nil usingBlock:^(NSNotification *n) { (void)n; screen_refresh(win.screen); if (win.screen) [v fitDrawable]; layer_opaque_sync(win.screen, win_fullscreen(win) || g_fs_starting); screen_match_apply(); dm_fstep_settle(); }];
        [nc addObserverForName:NSApplicationDidChangeScreenParametersNotification object:nil queue:nil usingBlock:^(NSNotification *n) { (void)n; screen_refresh(win.screen); if (win.screen) [v fitDrawable]; layer_opaque_sync(win.screen, win_fullscreen(win) || g_fs_starting); }];
        // Refit even if AppKit kept the view size and backing scale across a fullscreen or screen change.
        [nc addObserverForName:NSWindowWillEnterFullScreenNotification object:win queue:nil usingBlock:^(NSNotification *n) { (void)n; layer_opaque_sync(win.screen, 1); dm_fstep_settle(); }];
        [nc addObserverForName:NSWindowWillExitFullScreenNotification object:win queue:nil usingBlock:^(NSNotification *n) { (void)n; dm_fstep_settle(); }];
        [nc addObserverForName:NSWindowDidEnterFullScreenNotification object:win queue:nil usingBlock:^(NSNotification *n) { (void)n; screen_refresh(win.screen); [v fitDrawable]; layer_opaque_sync(win.screen, 1); screen_match_apply(); g_fullscreen = 1; g_fs_starting = 0; dm_fstep_settle(); }];   // the switch first: front_screen_settling holds the link until it settles
        [nc addObserverForName:NSWindowDidExitFullScreenNotification object:win queue:nil usingBlock:^(NSNotification *n) { (void)n; g_fullscreen = 0; screen_refresh(win.screen); [v fitDrawable]; layer_opaque_sync(win.screen, 0); screen_match_apply(); win.level = v.keepOnTop ? NSFloatingWindowLevel : NSNormalWindowLevel; dm_fstep_settle(); }];
        [nc addObserverForName:NSWindowDidResignKeyNotification object:win queue:nil usingBlock:^(NSNotification *n) {
            (void)n;
            cursor_shown(); display_awake(0);
            if(g_ui==UI_GUIDE)ui_rest();
            window_left(0, win.miniaturized);
            if (!win.miniaturized && !g_focus_keep) dm_focus_set(2);
            sync_hold(v.pauseOnFocusLoss, NO, win.miniaturized);
        }];
        [nc addObserverForName:NSWindowDidBecomeKeyNotification object:win queue:nil usingBlock:^(NSNotification *n) {
            (void)n;
            display_awake(1);
            input_sync(1, win.miniaturized);
            sync_hold(v.pauseOnFocusLoss, YES, win.miniaturized);
            if (!win.miniaturized && !g_guide_paused) dm_focus_set(1);
        }];
        [nc addObserverForName:NSWindowDidMiniaturizeNotification object:win queue:nil usingBlock:^(NSNotification *n) {
            (void)n;
            cursor_shown(); display_awake(0);
            window_left(win.isKeyWindow, 1);
            dm_focus_set(3);
            sync_hold(v.pauseOnFocusLoss, win.isKeyWindow, YES);
        }];
        [nc addObserverForName:NSWindowDidDeminiaturizeNotification object:win queue:nil usingBlock:^(NSNotification *n) {
            (void)n;
            sync_hold(v.pauseOnFocusLoss, win.isKeyWindow, NO);
            dm_focus_set((g_focus_keep || win.isKeyWindow) && !g_guide_paused ? 1 : 2);
            input_sync(win.isKeyWindow, 0);
        }];
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), dispatch_get_main_queue(), ^{
            if (v.pauseOnFocusLoss && !win.isKeyWindow && !g_focus_keep) dm_focus_set(win.miniaturized ? 3 : 2);
            sync_hold(v.pauseOnFocusLoss, win.isKeyWindow, win.miniaturized);
        });
        display_awake(win.isKeyWindow);   // the window may have become key (makeKeyAndOrderFront above) before these observers were installed
        input_sync(win.isKeyWindow, win.miniaturized);
        // The controller guide opens with the app; the game starts and loads behind it, without the controllers until it is closed
        if (cg_wanted(getenv("DM_NO_GUIDE"), getenv("DM_KEYS"), getenv("DM_CTL"), getenv("DM_FIGHT"))) { g_watch_on = 1; g_in.home_back = g_hq_on; input_sync(win.isKeyWindow, win.miniaturized); guide_open(0); }
        // Guest thread: 64 MiB stack (the Switch main thread stack is specified by npdm; the host gives plenty)
        static guest_arg ga; ga.fn = guest;
        pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 64u << 20);
        pthread_t th; if (pthread_create(&th, &a, guest_tramp, &ga)) die("pthread_create guest");
        [NSApp run];
    }
}

// Progress screen of the prepare step (front.h front_progress): a dark view over the game's, the title, a bar and a count, centered; AppKit views, so it draws while the game's thread waits
static NSView *g_prog; static NSTextField *g_prog_title, *g_prog_count; static NSProgressIndicator *g_prog_bar;
static NSTextField *prog_label(NSRect r, CGFloat size, NSFontWeight w, NSColor *c) {
    NSTextField *t = [NSTextField labelWithString:@""]; t.frame = r; t.alignment = NSTextAlignmentCenter; t.textColor = c;
    t.font = [NSFont monospacedDigitSystemFontOfSize:size weight:w]; return t;
}
void (*front_progress_hook)(const char *title, long done, long total);
void front_progress(const char *title, long done, long total) {
    if (!g_layer) return;
    NSString *tt = title ? @(title) : nil;
    void (*hook)(const char *, long, long) = front_progress_hook;
    if (hook) { dispatch_async(dispatch_get_main_queue(), ^{ hook(tt.UTF8String, done, total); }); return; }   // the host app draws it (front.h)
    dispatch_async(dispatch_get_main_queue(), ^{
        if (!tt) { [g_prog removeFromSuperview]; g_prog = nil; return; }
        if (!g_prog) {
            NSView *cv = g_win.contentView;
            g_prog = [[NSView alloc] initWithFrame:cv.bounds]; g_prog.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
            g_prog.wantsLayer = YES; g_prog.layer.backgroundColor = [NSColor colorWithWhite:0.06 alpha:0.94].CGColor;
            NSView *box = [[NSView alloc] initWithFrame:NSMakeRect(floor((cv.bounds.size.width - 400) / 2), floor((cv.bounds.size.height - 96) / 2), 400, 96)];
            box.autoresizingMask = NSViewMinXMargin | NSViewMaxXMargin | NSViewMinYMargin | NSViewMaxYMargin;
            g_prog_title = prog_label(NSMakeRect(0, 62, 400, 30), 20, NSFontWeightSemibold, NSColor.whiteColor);
            g_prog_bar = [[NSProgressIndicator alloc] initWithFrame:NSMakeRect(20, 36, 360, 20)];
            g_prog_bar.style = NSProgressIndicatorStyleBar; g_prog_bar.indeterminate = NO; g_prog_bar.minValue = 0;
            g_prog_count = prog_label(NSMakeRect(0, 4, 400, 22), 13, NSFontWeightRegular, [NSColor colorWithWhite:0.72 alpha:1]);
            [box addSubview:g_prog_title]; [box addSubview:g_prog_bar]; [box addSubview:g_prog_count]; [g_prog addSubview:box];
            if (g_ui_view && g_ui_view.superview == cv) [cv addSubview:g_prog positioned:NSWindowBelow relativeTo:g_ui_view]; else [cv addSubview:g_prog];
        }
        g_prog_title.stringValue = tt; g_prog_bar.maxValue = total > 0 ? (double)total : 1; g_prog_bar.doubleValue = (double)done;
        g_prog_count.stringValue = [NSString stringWithFormat:@"%@ of %@", [NSNumberFormatter localizedStringFromNumber:@(done) numberStyle:NSNumberFormatterDecimalStyle],
                                    [NSNumberFormatter localizedStringFromNumber:@(total) numberStyle:NSNumberFormatterDecimalStyle]];
    });
}

// Offline HTML pages (web_apple.m): the page's view covers the game view and resizes with it; it is the first responder while shown (front_web_show), and the game view again after
void front_web_attach(NSView *box) {   // under a box or a quit prompt that is already up
    NSView *v = g_win.contentView, *over = g_ui_view.superview == v ? g_ui_view : g_hq_prompt ?: g_hq_hold; box.frame = v.bounds;
    if (over) [v addSubview:box positioned:NSWindowBelow relativeTo:over]; else [v addSubview:box];
    g_web_up = 1;
}
void front_web_detach(NSView *box) { g_web_up = 0; if (box.window && box.window.firstResponder != box.window.contentView) [box.window makeFirstResponder:box.window.contentView]; }

// The software keyboard, the user choice and the error applet's dialog (front.h) as boxes over the game (ui_ask): the game's thread waits, a controller alone is enough. With no
// window nothing is shown (-1, which the callers treat as canceled)
extern int g_swkbd_min_chars;   // hle_swkbd.c: this input's minimum length from ShowKeyboardArg; Done waits for it, as the applet's does
int front_text_input(const char *title, const char *sub, const char *guide, const char *initial, int max_chars, char *out, int out_cap) {
    if (!g_layer || out_cap < 1) return -1;
    int min = g_swkbd_min_chars, room = (out_cap - 1) / 3;   // a UTF-16 unit is at most three bytes
    __block int ok = 0;
    @autoreleasepool {
        NSString *first = box_string(initial), *more = [@[box_string(sub), box_string(guide)] componentsJoinedByString:sub && *sub && guide && *guide ? @"\n" : @""];
        ui_ask(^{
            uint16_t u[OSK_TEXT_MAX]; NSUInteger n = MIN(first.length, (NSUInteger)OSK_TEXT_MAX); [first getCharacters:u range:NSMakeRange(0, n)];
            uint64_t b; int32_t a[4]; ui_take(UI_KEYBOARD, &b, a);
            osk_open(&g_osk, u, (int)n, max_chars > 0 && max_chars < room ? max_chars : room, min, b, a);
            ui_put(osk_view(ui_bounds(), &g_osk, box_string(title), more, box_string(guide), ui_symbols(), ^(int i) { if (!ui_stopped()) { osk_press(&g_osk, i); ui_after(); } }));
            LOG("front end: on-screen keyboard open (%d to %d characters)", g_osk.min, g_osk.max);
        }, ^{
            ok = g_osk.ok;
            if (ok) snprintf(out, (size_t)out_cap, "%s", [NSString stringWithCharacters:g_osk.text length:(NSUInteger)g_osk.len].UTF8String ?: "");
            LOG("front end: on-screen keyboard closed (%s)", ok ? "done" : "canceled");
        });
    }
    return ok;
}
int front_user_select(const front_user *users, int count, int allow_create, int allow_skip) {
    if (!g_layer || !hd_user_choices(count, allow_create, allow_skip)) return FRONT_USER_CANCEL;
    __block int result = FRONT_USER_CANCEL;
    ui_ask(^{
        uint64_t b; int32_t a[4]; ui_take(UI_DIALOG, &b, a);
        hd_open_users(&g_dlg, users, count, allow_create, allow_skip, b, a);
        ui_dialog_put(count ? @"Choose a user" : @"Add a user", @"Choose who will play. Each user keeps separate progress.", host_dialog_users(users, count, allow_create, allow_skip), YES, @"Cancel");
    }, ^{ result = hd_user_answer(users, count, allow_create, allow_skip, g_dlg.choice); });
    return result;
}
static void notice_panel(NSString *title, NSString *text, NSString *button) {   // in a window of its own, with the one choice that ends the app
    GCController.shouldMonitorBackgroundEvents = YES;
    g_ui_panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, 720, 400) styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
    g_ui_panel.title = @(DM_GAME_NAME); g_ui_panel.releasedWhenClosed = NO; g_ui_panel.hidesOnDeactivate = NO;
    // An app opened in the background would leave the notice behind other apps' windows, and DM_WINDOW_TOP's floating game window or one still in full screen would cover it
    g_ui_panel.level = MAX(MAX(g_win.level, NSStatusWindowLevel + 1) + 1, NSModalPanelWindowLevel);
    g_ui_panel.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenAuxiliary;
    uint64_t b; int32_t ax[4]; ui_take(UI_DIALOG, &b, ax);
    hd_open_notice(&g_dlg, b, ax);
    g_ui_answer = ^{ exit(g_end_code); };
    ui_dialog_put(title, text, @[button], NO, nil);
    [g_ui_panel center]; [NSApp activateIgnoringOtherApps:YES]; [g_ui_panel makeKeyAndOrderFront:nil];
}
// OK gives control back to the game. quit: with a second choice that ends it
static int message_box(const char *title, const char *text, int quit) {
    if (!g_layer) return -1;
    __block int r = -1;
    ui_ask(^{
        uint64_t b; int32_t a[4]; ui_take(UI_DIALOG, &b, a);
        if (quit) hd_open_error(&g_dlg, b, a); else hd_open_notice(&g_dlg, b, a);
        ui_dialog_put(box_string(title), box_string(text), quit ? @[@"OK", @"Quit"] : @[@"OK"], NO, quit ? @"OK" : nil);
    }, ^{
        r = 1;
        if (g_dlg.choice == HD_ERROR_QUIT) { LOG("front end: quit from the error dialog"); g_hq.phase = HQ_QUIT; request_app_terminate(); }   // HQ_QUIT: the player has said so, quit_asks does not ask again
    });
    return r;
}
// Quit ends the game as ⌘Q does, like the console's HOME button over an error, so an error that comes back cannot trap the player
int front_message(const char *title, const char *text) { return message_box(title, text, 1); }

// Progress that cannot be written (front.h, hle_fs.c): on the game's thread, which goes on trying; the box waits on a thread of its own. One at a time; how often is hle_fs.c's (save_again).
// Runs that nobody watches only log it, as the error applet does (hle_err.c). No Quit in it: a press that was meant for the game would lose what the save still holds
void front_save_failed(int err, int waits) {
    static _Atomic int up; const char *keys = getenv("DM_KEYS"), *ctl = getenv("DM_CTL");
    LOG("[RED] front end: progress could not be saved (errno %d: %s), %s", err, strerror(err), waits ? "it is tried again until it can" : "it is not tried again");
    if ((keys && *keys) || (ctl && *ctl) || atomic_exchange(&up, 1)) return;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        const int full = err == ENOSPC || err == EDQUOT;
        const char *title = !waits ? "Smash could not save" : full ? "Not enough space to save" : "Smash cannot save yet";
        const char *text = !waits ? "Smash could not keep the progress it just tried to save. Your earlier save is safe.\n\nQuit Smash and open it again."
            : full ? "This Mac is out of space, so Smash cannot save yet. Quitting now loses everything played since your last save.\n\nFree up space before you play on: until then the screen can stay black. After that Smash saves on its own. Your earlier save is safe."
            : "macOS is not letting Smash save yet. Quitting now loses everything played since your last save.\n\nYou can keep playing, and Smash will keep trying to save on its own. Your earlier save is safe. If this keeps happening, check your drive.";
        if (message_box(title, text, 0) < 0) LOG("front end: the player could not be told");
        up = 0;
    });
}

// GPU lost (front.h): macOS runs none of the game's GPU work any more and nothing is drawn again. In full screen the frozen game held the whole screen (#1326: WindowServer froze for 40 s
// and its watchdog killed it), so the window leaves full screen first and the notice comes once it has, or after 3 s if it has not. Then the app quits with exit status 70
// (EX_SOFTWARE), so a launcher or script that runs it sees a failed run: exit() runs the same atexit handlers as ⌘Q's terminate (the one will-terminate
// observer, haptics_apple.m's, is an atexit handler too), whose exit status is 0. The notice is a window of its own, since the game's shows nothing any more, and is worked with
// a controller, the keyboard or the mouse as the boxes over the game
static void front_end_told(NSString *title, NSString *text) {
    dispatch_async(dispatch_get_main_queue(), ^{
        __block int told = 0; NSWindow *win = g_win;
        void (^tell)(void) = ^{
            if (told++) return;
            // Whatever was up in the game's window ends: the game's thread goes on, and the controllers are this notice's
            ui_cancel(); hq_close(); g_hq_on = 0; cp_dismiss();
            if (g_ui == UI_GUIDE) { guide_radio(0); }
            ui_hide(1); g_ui_dead = 1; g_ui = UI_NONE; guide_gone();   // what waited behind the controller guide goes on without an answer
            input_sync(1, 0);
            notice_panel(title, text, @"Quit");
        };
        if (!(win.styleMask & NSWindowStyleMaskFullScreen)) { tell(); return; }
        [NSNotificationCenter.defaultCenter addObserverForName:NSWindowDidExitFullScreenNotification object:win queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n) { (void)n; tell(); }];
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 3 * NSEC_PER_SEC), dispatch_get_main_queue(), tell);
        [win toggleFullScreen:nil];
    });
}
void front_gpu_lost(void) {
    if (!g_layer) die("GPU access revoked: macOS runs none of this process's GPU work any more");
    LOG("front end: the GPU no longer runs the game's work; telling the player and quitting");
    front_end_told([@"The GPU stopped running " stringByAppendingString:@(DM_GAME_NAME)],   // @(): the name is UTF-8, which %s would not read as such
                   [NSString stringWithFormat:@"After a GPU error, macOS stopped running the game's GPU work, so nothing more can be drawn and the game quits. You can open it again. "
                                              "The details are in \u201clast run.log\u201d in %@. Opening Smash again moves it to \u201clast crash.log\u201d instead of erasing it.", [NSFileManager.defaultManager.currentDirectoryPath stringByAbbreviatingWithTildeInPath]]);   // the log and the folder: native_app.m
}
// The game cannot start (native_app.m, before anything of it is loaded): the same notice, with every kind of controller, the keyboard and the mouse. 0: it cannot be shown here
int front_start_box(const char *title, const char *text, const char *button, int code) {
    if (!pthread_main_np()) return 0;
    NSString *head = @(title), *say = @(text), *close = @(button);
    @autoreleasepool {
        g_box_only = g_ui_dead = 1; g_end_code = code; setenv("DM_SW2", "1", 0);
        [NSApplication sharedApplication]; [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        static DmAppDelegate *app; app = [DmAppDelegate new]; NSApp.delegate = app;
        pads_listen(); dm_haptics_apple_init(); dm_haptics_apple_set_last(pads_rumble_last); pads_start(); g_hq_on = 0;
        [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown | NSEventMaskKeyUp handler:^NSEvent *(NSEvent *e) { return ui_key(e); }];
        dispatch_async(dispatch_get_main_queue(), ^{ notice_panel(head, say, close); });
        [NSApp run];
    }
    exit(code);
}
// The game's finished graphics are refused, or are not there (front.h)
void front_graphics_refused(int found) {
    LOG("front end: the finished graphics cannot be used (%s); %s", found ? "macOS refuses them" : "none for this GPU in the app", g_layer ? "telling the player and quitting" : "no window: exit status 70");
    if (!g_layer) exit(70);
    if (found) front_end_told(@"Smash needs an update for this version of macOS", @"The game's graphics were made for an earlier macOS, and this one does not accept them. Your saves are safe. Smash has to be rebuilt for this macOS before it can start.");
    else front_end_told(@"This copy of Smash cannot start on this Mac", @"The app holds no finished graphics for this kind of Mac, or they were not copied with it. Your saves are safe. Copy the whole app again, or have Smash rebuilt for this Mac.");
}
