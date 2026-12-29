// Mac input focus routing policy (front_mac.m, GitHub issue #3206).
// Keyboard and mouse input reach the game only while the game window is key, not minimized, and not behind an in-app modal dialog.
// Controllers follow the same rule by default (GitHub issue #128: release everything on focus loss so nothing stays pressed).
// With DM_PAD_BACKGROUND=1, controllers stay active, GameController monitors background events when the window loses key focus
// (so button-up events continue to arrive while another app is active), and guest focus stays InFocus by default unless DM_FOCUS_KEEP=0,
// while minimizing still releases controllers immediately and stops background GameController monitoring (the app's own boxes hold the game's input instead: front_mac.m).
// While the window is left the Home button alone is still looked at (home_back): held for a second it brings the game back (front_mac_home_step). GameController tells nothing in the background unless asked to.
#pragma once
#include <stdlib.h>
#include <string.h>

typedef struct {
    int pad_bg;        // DM_PAD_BACKGROUND=1: keep controllers active out of focus
    int key;           // game window is key
    int miniaturized;  // game window is minimized
    int modal;         // in-app modal dialog (user select / text input) is open
    int home_back;     // Home, held, brings the game back while its window is left
    int kbd_on;        // derived: keyboard and mouse reach the game
    int pad_on;        // derived: controllers reach the game
    int gc_bg;         // derived: GCController.shouldMonitorBackgroundEvents
} front_mac_input;

typedef struct {
    int kbd_release;   // release held keyboard keys and mouse touch
    int pad_release;   // release held controller buttons/sticks and pause HID/BLE motion
    int pad_resume;    // resume HID/BLE motion and reread current controller state
    int gc_bg_changed; // GCController.shouldMonitorBackgroundEvents changed (new value in state->gc_bg)
} front_mac_input_diff;

static inline int front_mac_pad_background(const char *env) {
    return env && atoi(env) != 0;
}

static inline int front_mac_keep_focus(const char *setting, const char *keys, const char *ctl, int pad_bg) {
    if (setting) return atoi(setting) != 0;
    return (keys && *keys) || (ctl && *ctl) || pad_bg != 0;
}

static inline int front_mac_hears_background(const front_mac_input *s) { return s->pad_on ? s->pad_bg : s->home_back; }

static inline void front_mac_input_init(front_mac_input *s, int pad_bg, int key, int miniaturized) {
    s->pad_bg = pad_bg ? 1 : 0;
    s->key = key ? 1 : 0;
    s->miniaturized = miniaturized ? 1 : 0;
    s->modal = 0;
    s->kbd_on = s->key && !s->miniaturized;
    s->pad_on = !s->miniaturized && (s->key || s->pad_bg);
    s->gc_bg = front_mac_hears_background(s);
}

static inline front_mac_input_diff front_mac_input_sync(front_mac_input *s, int key, int miniaturized, int modal) {
    int old_kbd = s->kbd_on, old_pad = s->pad_on, old_gc_bg = s->gc_bg;
    s->key = key ? 1 : 0;
    s->miniaturized = miniaturized ? 1 : 0;
    s->modal = modal ? 1 : 0;
    s->kbd_on = s->key && !s->miniaturized && !s->modal;
    s->pad_on = !s->miniaturized && !s->modal && (s->key || s->pad_bg);
    s->gc_bg = front_mac_hears_background(s);
    front_mac_input_diff d = {
        .kbd_release = old_kbd && !s->kbd_on,
        .pad_release = old_pad && !s->pad_on,
        .pad_resume = !old_pad && s->pad_on,
        .gc_bg_changed = old_gc_bg != s->gc_bg,
    };
    return d;
}

// Home while the window is left (away), looked at a few times a second: 1 once per hold, after a second. A Home that is down as the window is left must come up first
// who: the controller that holds it; another one that goes on begins anew. app: the one in front. It has to be the same from the last look before the press to the end: a hold begun in another game is that game's
#define FRONT_MAC_HOME_S 1.0
typedef struct { int armed; double since; const void *who; int app; } front_mac_home;
static inline int front_mac_home_step(front_mac_home *h, double now, int away, int home, const void *who, int app) {
    if (!away) { *h = (front_mac_home){0}; return 0; }
    if (!home) { h->armed = 1; h->since = 0; h->app = app; return 0; }
    if (app != h->app) h->armed = 0;
    if (!h->armed) return 0;
    if (!h->since || who != h->who) { h->since = now; h->who = who; return 0; }
    if (now - h->since < FRONT_MAC_HOME_S) return 0;
    h->armed = 0; return 1;
}
// Whether it may come over the app in front, by that app's category and identifier: only over one that is known not to be a game, which has Home for itself (Minecraft, Steam and others do not say what they are).
// macOS's own apps are none, but for its Chess, which says so; its launcher Games files itself under games and is none. Its questions stay in front
static inline int front_mac_home_may(const char *category, const char *bundle) {
    if (category && strstr(category, "games") && !(bundle && !strcmp(bundle, "com.apple.games"))) return 0;
    if (bundle && !strncmp(bundle, "com.apple.", 10)) return strcmp(bundle, "com.apple.UserNotificationCenter") != 0;
    return category && *category;
}

// The mouse pointer is hidden at a press "until the mouse moves". moves: the system's count of mouse movements so far, so a press asks again only once the pointer can be seen
typedef struct { int hidden; uint32_t at; } front_mac_cursor;
static inline int front_mac_cursor_visible(const front_mac_cursor *c, uint32_t moves) { return !c->hidden || moves != c->at; }
static inline void front_mac_cursor_hidden(front_mac_cursor *c, uint32_t moves) { c->hidden = 1; c->at = moves; }
static inline void front_mac_cursor_shown(front_mac_cursor *c) { c->hidden = 0; }

static inline int front_mac_pause_on_focus_loss(const char *env, int focus_keep) {
    return !focus_keep && env && atoi(env) != 0;
}

// Minimizing alone keeps the silent audio sink running. The optional focus pause stops it too.
// While waiting for the game to leave an exit-request handling section (dm_oe_request_exit), neither hold may park it.
enum { FRONT_MAC_WINDOW_RUNNING, FRONT_MAC_WINDOW_MINIMIZED, FRONT_MAC_WINDOW_PAUSED };
static inline int front_mac_window_hold(int pause_unfocused, int key, int minimized, int modal, int exiting) {
    if (exiting) return FRONT_MAC_WINDOW_RUNNING;
    if (pause_unfocused && (minimized || (!key && !modal))) return FRONT_MAC_WINDOW_PAUSED;
    return minimized ? FRONT_MAC_WINDOW_MINIMIZED : FRONT_MAC_WINDOW_RUNNING;
}
