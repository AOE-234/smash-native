// How a controller works the host's own boxes over the game: the on-screen keyboard (swkbd_osk.h) and the dialogs (host_dialog.h). They read what dm_input_peek gives, every
// controller together, 60 times a second; this turns it into presses, directions and repeats.
// What is held when a box opens (or when it goes on after the quit prompt) does nothing until it is let go, the stick too: the A that opened the keyboard types no letter.
// Once a box has its answer the game waits until all is let go (hn_settled), but no longer than HN_SETTLE_S: a stuck button or a broken stick on any controller, one lying aside
// too, would else keep the input from every player for good.
// A direction, from the d-pad or the left stick, moves once at once, again after 0.35 s and then every 0.075 s; so does a button the box lets repeat. Pure: tests/t_swkbd_osk.c
#pragma once
#include <stdint.h>
#include <string.h>
#include "dm_input.h"

#define HN_DELAY_S 0.350
#define HN_REPEAT_S 0.075
#define HN_SETTLE_S 2.0
enum { HN_STICK_ON = DM_STICK_MAX / 2, HN_STICK_OFF = DM_STICK_MAX * 3 / 10 };   // a direction starts past half of the way and lasts until the stick is back within 30 %
typedef enum { HN_NONE, HN_LEFT, HN_UP, HN_RIGHT, HN_DOWN } hn_dir;

typedef struct {
    uint64_t masked, was;        // held since before the box had the input; the others held at the last step
    int stick_masked;            // the left stick was out then and has not come back yet
    hn_dir stick, dir;           // the stick's direction, and the one in force (the d-pad's first)
    double dir_at;               // when it repeats
    uint64_t rep; double rep_at; // the button that repeats, and when
    int settling; double settle_at;   // the box has its answer: since when
} host_nav;
typedef struct { uint64_t pressed, repeated; hn_dir dir; } hn_event;

static inline int hn_abs(int v) { return v < 0 ? -v : v; }
static inline int hn_stick_neutral(const int32_t a[4], int right) { return hn_abs(a[2 * right]) < HN_STICK_OFF && hn_abs(a[2 * right + 1]) < HN_STICK_OFF; }
// Nothing held and both sticks back: the game can have its input again
static inline int hn_neutral(uint64_t b, const int32_t a[4]) { return !b && hn_stick_neutral(a, 0) && hn_stick_neutral(a, 1); }
// One step after the answer: whether the game can have its input again. The time counts from the first of these steps
static inline int hn_settled(host_nav *n, double now, uint64_t b, const int32_t a[4]) {
    if (hn_neutral(b, a)) return 1;
    if (!n->settling) { n->settling = 1; n->settle_at = now; }
    return now - n->settle_at >= HN_SETTLE_S;
}
// The box takes the input: whatever is held now does not count
static inline void hn_mask(host_nav *n, uint64_t b, const int32_t a[4]) { *n = (host_nav){.masked = b, .stick_masked = !hn_stick_neutral(a, 0)}; }

static inline hn_dir hn_stick_dir(hn_dir cur, int x, int y) {   // y up. A diagonal keeps the direction it came from until the other axis is clearly further out
    int along = cur == HN_LEFT ? -x : cur == HN_RIGHT ? x : cur == HN_UP ? y : cur == HN_DOWN ? -y : 0, across = cur == HN_LEFT || cur == HN_RIGHT ? hn_abs(y) : hn_abs(x);
    if (cur && along >= HN_STICK_OFF && across * 4 <= along * 5) return cur;
    if (hn_abs(x) < HN_STICK_ON && hn_abs(y) < HN_STICK_ON) return HN_NONE;
    return hn_abs(x) >= hn_abs(y) ? (x < 0 ? HN_LEFT : HN_RIGHT) : (y > 0 ? HN_UP : HN_DOWN);
}
static inline hn_dir hn_pad_dir(hn_dir cur, uint64_t held, uint64_t pressed) {   // the d-pad's newest direction, else the one in force while it is held
    static const uint64_t bit[5] = {0, DM_BTN_LEFT, DM_BTN_UP, DM_BTN_RIGHT, DM_BTN_DOWN};
    for (int d = HN_LEFT; d <= HN_DOWN; d++) if (pressed & bit[d]) return (hn_dir)d;
    if (held & bit[cur]) return cur;
    for (int d = HN_LEFT; d <= HN_DOWN; d++) if (held & bit[d]) return (hn_dir)d;
    return HN_NONE;
}
// The next time something due at `at` repeats: a late step does not make up for the repeats it missed
static inline double hn_next(double at, double now) { at += HN_REPEAT_S; return at > now ? at : now + HN_REPEAT_S; }

// One step: the buttons and sticks as they are now; can_repeat: the buttons that repeat while held (the last one pressed does)
static inline hn_event hn_step(host_nav *n, double now, uint64_t b, const int32_t a[4], uint64_t can_repeat) {
    hn_event e = {0};
    n->masked &= b;
    uint64_t held = b & ~n->masked;
    e.pressed = held & ~n->was; n->was = held;
    if (n->stick_masked && hn_stick_neutral(a, 0)) n->stick_masked = 0;
    n->stick = n->stick_masked ? HN_NONE : hn_stick_dir(n->stick, a[0], a[1]);
    hn_dir d = hn_pad_dir(n->dir, held, e.pressed);
    if (!d) d = n->stick;
    if (d != n->dir) { n->dir = d; e.dir = d; n->dir_at = now + HN_DELAY_S; }
    else if (d && now >= n->dir_at) { e.dir = d; n->dir_at = hn_next(n->dir_at, now); }
    if (!(held & n->rep)) n->rep = 0;
    uint64_t fresh = e.pressed & can_repeat;
    if (fresh) { n->rep = fresh & -fresh; n->rep_at = now + HN_DELAY_S; }
    else if (n->rep && now >= n->rep_at) { e.repeated = n->rep; n->rep_at = hn_next(n->rep_at, now); }
    return e;
}
