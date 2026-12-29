// Mac presentation and window policies (front_mac.m): layer opacity (GitHub issue #1821), fullscreen refresh matching, DM_WINDOW_TOP/DM_FULLSCREEN interaction, and DM_SCREEN selection.
// On M4 Pro / M5 Pro Macs, macOS Direct-to-Display scanout of an opaque fullscreen CAMetalLayer on a mirrored HDMI
// display flickers a purple/pink horizontal band across the top of the picture. Setting CAMetalLayer.opaque = NO opts
// the layer out of Direct-to-Display into WindowServer compositing while keeping native fullscreen.
// On an external display Direct-to-Display can also fall into a state, for minutes, in which macOS shows pictures one
// refresh later than it said: all drawables are then taken and the game runs in slow motion (Smash on a Dell S2725QS at
// 120 Hz: 45 of 60 steps a second; composited: 60; docs/reference/frame-rate.md).
// Auto mode is therefore non-opaque in native fullscreen on a mirrored or an external display, and opaque on the
// built-in one and in a window; DM_MAC_COMPOSITED=1 forces non-opaque everywhere and =0 forces opaque.
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// Scaled HiDPI modes can back a fullscreen view with more pixels than the display has.
// Fit the view uniformly, including when the menu bar or a notch takes part of the screen.
// Unscaled 1x modes keep their backing size so a display whose EDID marks a smaller native mode is not downgraded.
static inline double front_mac_drawable_scale(int fullscreen, int hidpi, double w, double h, double native_w, double native_h) {
    if (!fullscreen || !hidpi || w <= 0 || h <= 0 || native_w <= 0 || native_h <= 0) return 1;
    double sx = native_w / w, sy = native_h / h;
    double scale = sx < sy ? sx : sy;
    return scale < 1 ? scale : 1;
}

enum {
    FRONT_MAC_COMP_AUTO = 0,
    FRONT_MAC_COMP_OFF = -1,
    FRONT_MAC_COMP_ON = 1,
};

static inline int front_mac_composited_mode(const char *env) {
    if (!env || !*env || !strcmp(env, "auto")) return FRONT_MAC_COMP_AUTO;
    if (!strcmp(env, "0")) return FRONT_MAC_COMP_OFF;
    if (!strcmp(env, "1") || atoi(env) != 0) return FRONT_MAC_COMP_ON;
    return FRONT_MAC_COMP_AUTO;
}

static inline int front_mac_layer_opaque(int mode, int fullscreen, int mirrored, int builtin) {
    if (mode == FRONT_MAC_COMP_ON) return 0;
    if (mode == FRONT_MAC_COMP_OFF) return 1;
    return !(fullscreen && (mirrored || !builtin));
}

static inline const char *front_mac_layer_opaque_why(int mode, int fullscreen, int mirrored, int builtin) {
    if (mode == FRONT_MAC_COMP_ON) return "DM_MAC_COMPOSITED=1";
    if (mode == FRONT_MAC_COMP_OFF) return "DM_MAC_COMPOSITED=0";
    if (!fullscreen) return "window";
    if (mirrored) return "fullscreen on a mirrored display";
    return builtin ? "fullscreen on the built-in display" : "fullscreen on an external display";
}

// The screen's mode in fullscreen (front_mac.m screen_match_once, DM_SCREEN_MATCH): 0 keeps every screen's mode; 1 switches a variable-refresh screen to a fixed-rate mode
// at a multiple of the game's rate wherever it has one; unset (or any other value) the same, except that a multiple-of-120 Hz variable-refresh screen (mtl_link_vrr_120_hz)
// keeps its mode when switching would drop it below 120 Hz (e.g. 120 Hz ProMotion -> fixed 60 Hz; a 240 Hz VRR screen with a fixed 120 Hz mode still switches to fixed 120 Hz).
// Keeping the variable mode avoids both the fixed-60 Hz link's extra refresh of latency and mid-gameplay mode switches across 60/30 fps changes (docs/reference/frame-rate.md)
enum {
    FRONT_MAC_MATCH_OFF = 0,
    FRONT_MAC_MATCH_FIXED = 1,
    FRONT_MAC_MATCH_AUTO = 2,
};

static inline int front_mac_screen_match_mode(const char *env) {
    if (env && !strcmp(env, "0")) return FRONT_MAC_MATCH_OFF;
    if (env && !strcmp(env, "1")) return FRONT_MAC_MATCH_FIXED;
    return FRONT_MAC_MATCH_AUTO;
}

// Whether fullscreen keeps the screen's current variable-refresh mode instead of switching to a fixed-rate candidate pick_hz:
// vrr: current mode is variable-refresh; want: link rate requested by link_sync (30, 60, or 120); pick_hz: highest fixed-rate candidate in Hz (0 = none);
// link: the display link automatically runs its 120 Hz VRR path at this screen's rate (nvn_mtl.m mtl_link_vrr_120_hz)
static inline int front_mac_keep_vrr(int mode, int vrr, int want, int pick_hz, int link) {
    return mode == FRONT_MAC_MATCH_AUTO && vrr && want > 0 && want <= 60 && pick_hz < 120 && link;
}

// Floating top-window modes (DM_WINDOW_TOP, front_mac.m):
// - Any nonzero number (1): keeps the Mac game window above other apps' windows (NSFloatingWindowLevel) on its own Space,
//   keeping FullScreenPrimary so startup DM_FULLSCREEN, the green button, and ⌃⌘F still work (toggled live via Window › Keep on Top).
// - "spaces" (scripts/regress.py): also joins every Space (CanJoinAllSpaces | FullScreenAuxiliary) so macOS keeps a
//   background-launched or off-Space window's display link running at full rate. AppKit forbids combining CanJoinAllSpaces
//   with FullScreenPrimary, so this mode suppresses startup DM_FULLSCREEN and cannot enter fullscreen.
enum { FRONT_MAC_TOP_OFF = 0, FRONT_MAC_TOP_FLOAT = 1, FRONT_MAC_TOP_SPACES = 2 };

static inline int front_mac_window_top(const char *env) {
    if (!env || !*env) return FRONT_MAC_TOP_OFF;
    if (!strcmp(env, "spaces")) return FRONT_MAC_TOP_SPACES;
    return atoi(env) != 0 ? FRONT_MAC_TOP_FLOAT : FRONT_MAC_TOP_OFF;
}

static inline int front_mac_want_fullscreen(const char *fs_env, int window_top) {
    return window_top != FRONT_MAC_TOP_SPACES && fs_env && strcmp(fs_env, "0") != 0;
}

// Dedicated Metal 4 present queue policy (nvn_mtl.m DM_PRESENT_QUEUE, GitHub issue #2362):
// - macOS default ("auto"): isolate waitForDrawable: onto g_pq4 only for NVN opaque (Direct-to-Display)
//   fullscreen on an external display, avoiding g_pring[3] memory/copy cost in windowed mode, composited
//   fullscreen, built-in Mac displays, and Vulkan/GL (external producers already render off g_q4).
// - iOS default ("0"): off until lower-bandwidth / 8 GB devices are validated.
// - Explicit "0", "1", "ab" (or "auto") override on any platform; external producers (serial >= EXT_SERIAL)
//   always stay on g_q4 because their rendering is already on their own Metal queue.
enum {
    FRONT_MAC_PQ_UNSET = -2,
    FRONT_MAC_PQ_AUTO = -1,
    FRONT_MAC_PQ_OFF = 0,
    FRONT_MAC_PQ_ON = 1,
    FRONT_MAC_PQ_AB = 2,
};

static inline int front_mac_present_queue_mode(const char *env, int is_osx) {
    if (!env || !*env) return is_osx ? FRONT_MAC_PQ_AUTO : FRONT_MAC_PQ_OFF;
    if (!strcmp(env, "auto")) return FRONT_MAC_PQ_AUTO;
    if (!strncmp(env, "ab", 2)) return FRONT_MAC_PQ_AB;
    if (!strcmp(env, "0")) return FRONT_MAC_PQ_OFF;
    if (!strcmp(env, "1") || atoi(env) != 0) return FRONT_MAC_PQ_ON;
    return is_osx ? FRONT_MAC_PQ_AUTO : FRONT_MAC_PQ_OFF;
}

static inline int front_mac_present_queue_want(int mode, int is_osx, int fullscreen, int builtin, int opaque, int ext_producer, int ab_on) {
    if (ext_producer) return 0;
    if (mode == FRONT_MAC_PQ_OFF) return 0;
    if (mode == FRONT_MAC_PQ_ON) return 1;
    if (mode == FRONT_MAC_PQ_AUTO) return is_osx && fullscreen && !builtin && opaque;
    return ab_on != 0;
}

// Startup screen selection (DM_SCREEN, front_mac.m):
// - All-ASCII digits: CGDirectDisplayID (NSScreenNumber, compatible with external front ends such as NX2Apple); no fallback to name matching.
// - "#<digits>": 0-based index into NSScreen.screens; no fallback to name matching.
// - Anything else (non-empty): first screen whose localizedName contains the string (ASCII case-insensitive substring match).
// Returns the matched index in screens[0..count-1], or -1 when unset, malformed, or unmatched.
typedef struct {
    uint32_t display_id;
    const char *name;
    // for front_mac_best_screen alone
    int builtin, standin, placed, mirrored;   // standin: the screen macOS makes up when none is left; placed: it has a place in the hardware (AirPlay and made-up screens have none)
    double mm_w, mm_h, px;                    // its size as it says itself (0: unknown), and how many pixels
} front_mac_screen_info;

// Returns 1 on a valid ASCII uint32_t, -1 on all-ASCII-digits overflow, 0 otherwise.
static inline int front_mac_parse_u32_ascii(const char *s, uint32_t *out) {
    if (!s || !*s) return 0;
    uint64_t v = 0;
    int overflow = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p < '0' || *p > '9') return 0;
        if (!overflow) {
            v = v * 10 + (uint64_t)(*p - '0');
            if (v > UINT32_MAX) overflow = 1;
        }
    }
    if (overflow) return -1;
    *out = (uint32_t)v;
    return 1;
}

static inline int front_mac_ascii_contains_ci(const char *hay, const char *needle) {
    if (!hay || !needle || !*needle) return 0;
    size_t nlen = strlen(needle);
    for (const unsigned char *h = (const unsigned char *)hay; *h; h++) {
        size_t j = 0;
        while (j < nlen && h[j]) {
            unsigned char a = h[j], b = (unsigned char)needle[j];
            if (a >= 'A' && a <= 'Z') a = (unsigned char)(a + ('a' - 'A'));
            if (b >= 'A' && b <= 'Z') b = (unsigned char)(b + ('a' - 'A'));
            if (a != b) break;
            j++;
        }
        if (j == nlen) return 1;
    }
    return 0;
}

static inline int front_mac_pick_screen(const char *env, const front_mac_screen_info *screens, int count) {
    if (!env || !*env || !screens || count <= 0) return -1;
    uint32_t val = 0;
    int num = front_mac_parse_u32_ascii(env, &val);
    if (num != 0) {
        if (num < 0 || val == 0) return -1;   // overflow or kCGNullDirectDisplay
        for (int i = 0; i < count; i++)
            if (screens[i].display_id == val) return i;
        return -1;
    }
    if (env[0] == '#') {
        int idx_num = front_mac_parse_u32_ascii(env + 1, &val);
        if (idx_num != 0) return idx_num > 0 && val < (uint32_t)count ? (int)val : -1;
    }
    for (int i = 0; i < count; i++)
        if (front_mac_ascii_contains_ci(screens[i].name, env)) return i;
    return -1;
}

// The screen the game starts on when DM_SCREEN is not set: the external one, of several the larger (in millimeters: a TV and a monitor can have the same pixels). -1: none, macOS places the window
static inline int front_mac_screen_real(const front_mac_screen_info *s) { return s->display_id && !s->builtin && !s->standin && s->placed; }
static inline int front_mac_best_screen(const front_mac_screen_info *s, int count) {
    int best = -1;
    for (int i = 0; s && i < count; i++) {
        if (!front_mac_screen_real(&s[i]) || s[i].mirrored) continue;
        if (best < 0) { best = i; continue; }
        double a = s[i].mm_w * s[i].mm_h, b = s[best].mm_w * s[best].mm_h;
        if (a > 0 && b > 0 && a != b ? a > b : s[i].px > s[best].px) best = i;
    }
    return best;
}

// The first seconds of a game that opens in full screen (front_mac.m asks four times a second and at each change): onto the best screen, also one reported late, and into full screen.
// Its seconds count only while the game is in front (macOS's Bluetooth question, another app): before that it could not become full screen, and nobody sees it leave full screen.
// It ends for good after FRONT_START_S, or as soon as the player moves, sizes, minimizes or toggles the window himself: nothing may pull it back after that
enum { FRONT_START_S = 20, FRONT_START_BLUETOOTH_S = 5, FRONT_START_SCREENS_S = 3, FRONT_START_TAKEN_S = 1 };   // SCREENS: so long after a change of the screens a window is still taken to the new one. TAKEN: so long off its screen, which is still there: by the player
enum { FRONT_START_WAIT, FRONT_START_MOVE, FRONT_START_ENTER, FRONT_START_LEAVE };   // what the window has to do now
enum { FRONT_START_WILL_ENTER, FRONT_START_WILL_EXIT, FRONT_START_ENTERED, FRONT_START_EXITED, FRONT_START_REFUSED, FRONT_START_TOUCHED };
typedef struct {
    double begun, asked, hold;   // asked: when full screen, or the way out of it, was asked for and nothing has answered yet (0: nothing is open); hold: no new request before
    int tries, leaving, left, changing, moves, over;
    uint32_t full_on;            // the screen its full screen was last seen on (0: none)
    double off_at;               // since when it is on another one although that is there (0: it is not)
    double asks_at, gone_at; int fetch_over;   // front_mac_start_fetch: since when macOS's question has been in front, since when it no longer is; the one chance is used or gone
} front_mac_start;
typedef struct { double now; int fullscreen, ready, bluetooth, on_it; double screens_at; uint32_t at; int there; } front_mac_start_seen;   // there: the screen full_on is still among the screens; screens_at: when the screens last changed; at: the one the window is on; ready: the app is active and its window on the Space in front; on_it: the best screen, or there is none

// A question of macOS's, about any program, can be in front as the game opens and stay there until somebody has the mouse, and macOS makes no app full screen that is not in front. So the game may bring itself
// there (1): at most once, after the time its Bluetooth question gets too, or a second after the question has gone and nobody has the front. The question itself is left alone.
// The chance is gone for good with the first of these: full screen; any other program in front; the window moved by the player (over); three seconds after the question has gone
enum { FRONT_NOBODY, FRONT_GAME, FRONT_QUESTION, FRONT_OTHER };   // who is in front
static inline int front_mac_start_fetch(front_mac_start *s, double now, int front, int fullscreen) {
    if (s->over || fullscreen || front == FRONT_OTHER) s->fetch_over = 1;
    if (s->fetch_over) return 0;
    if (front == FRONT_QUESTION) { if (!s->asks_at) s->asks_at = now; s->gone_at = 0; if (now - s->asks_at < FRONT_START_BLUETOOTH_S) return 0; }
    else {
        if (!s->asks_at) return 0;
        if (!s->gone_at) s->gone_at = now;
        if (now - s->gone_at >= 3) s->fetch_over = 1;
        if (s->fetch_over || front == FRONT_GAME || now - s->gone_at < 1) return 0;
    }
    return s->fetch_over = 1;
}
static inline void front_mac_start_told(front_mac_start *s, int what, double now) {
    if (s->over) return;
    switch (what) {
    case FRONT_START_WILL_ENTER: case FRONT_START_WILL_EXIT:
        if (!s->asked || s->leaving != (what == FRONT_START_WILL_EXIT)) s->over = 1;   // not the start's own
        else s->changing = 1;
        break;
    case FRONT_START_ENTERED: s->fetch_over = 1; s->asked = 0; s->changing = 0; s->tries = 0; break;
    case FRONT_START_EXITED: s->full_on = 0; s->asked = 0; s->changing = s->leaving = 0; s->hold = now + 0.5; break;
    case FRONT_START_REFUSED:
        if (!s->asked) break;
        s->asked = 0; s->changing = 0;
        if (s->leaving) s->over = 1;
        s->hold = now + (s->tries < 2 ? 0 : s->tries < 4 ? 1 : 3);   // refused: the second try at once, then after 1, 1 and every 3 s
        break;
    default: s->over = 1;
    }
}
static inline int front_mac_start_step(front_mac_start *s, const front_mac_start_seen *n) {
    if (!n->there) s->full_on = 0;   // that screen went away: wherever the window is now, macOS put it there
    if (s->asked && !s->changing && n->now - s->asked >= 3) front_mac_start_told(s, FRONT_START_REFUSED, n->now);   // macOS did not even answer
    if (!n->ready && !n->fullscreen) s->begun = n->now;
    const double still = n->now - n->screens_at; const int just_in_time = !n->on_it && !s->left && n->screens_at - s->begun <= FRONT_START_S && still < FRONT_START_SCREENS_S;   // a screen that came at the very end
    if (!just_in_time && n->now - s->begun > FRONT_START_S + (s->leaving || (s->left && !n->fullscreen) ? 5 : 0)) s->over = 1;   // (once out of full screen for the late screen, back into it)
    if (s->over || s->changing || s->asked) return FRONT_START_WAIT;
    // Full screen on another screen than before, and that one was there all the time: the player has taken it away (Mission Control), whatever else comes or goes. By where it is, not by the order in which
    // macOS tells of moves and screens, which Apple promises nowhere: so a second goes by, in which the screen can still turn out to be gone, before the start is over
    if (!n->fullscreen) s->full_on = 0;
    else if (n->at && s->full_on && s->full_on != n->at) { if (!s->off_at) s->off_at = n->now; if (n->now - s->off_at >= FRONT_START_TAKEN_S) s->over = 1; return FRONT_START_WAIT; }
    else if (n->at) s->full_on = n->at;
    s->off_at = 0;
    if (!n->on_it && n->fullscreen) {
        if (s->left || !n->ready || still < 1.5) return FRONT_START_WAIT;
        s->left = s->leaving = 1; s->asked = n->now; return FRONT_START_LEAVE;
    }
    if (n->fullscreen) return FRONT_START_WAIT;
    if (!n->on_it && s->moves < 3) { s->moves++; return FRONT_START_MOVE; }
    if (!n->ready || (n->bluetooth && n->now - s->begun < FRONT_START_BLUETOOTH_S) || n->now < s->hold) return FRONT_START_WAIT;
    s->tries++; s->asked = n->now; return FRONT_START_ENTER;
}
