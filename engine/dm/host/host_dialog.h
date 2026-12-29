// A choice the host asks for over the game, worked with a controller alone: the error applet's dialog (OK, Quit), the user choice (the users, Add user, Skip) and the notice that
// the GPU is lost (Quit). D-pad or left stick move, A takes the choice in focus, B the one that does no harm (with A and B at once it wins). Pure, so tests/t_host_dialog.c
// checks it; host_dialog_mac.h draws it and front_mac.m feeds it, as the on-screen keyboard (swkbd_osk.h).
#pragma once
#include <stdint.h>
#include "front.h"
#include "host_nav.h"

typedef enum { HD_IDLE, HD_OPEN, HD_SETTLE } hd_phase;   // as osk_phase
enum { HD_CANCELED = -1 };
typedef struct {
    hd_phase phase; host_nav nav;
    int n, focus, back, wrap;   // n choices; back: the one B takes (HD_CANCELED: none of them); wrap: past the last comes the first
    int choice;                 // the answer once settled: 0..n-1, or HD_CANCELED
    uint32_t rev;               // changes with everything that is drawn
    int notice; double from, ready;   // a notice (hd_waits): when it was first looked at, and from when on an answer counts
} host_dialog;

static inline void hd_mask(host_dialog *d, uint64_t b, const int32_t a[4]) { hn_mask(&d->nav, b, a); }
static inline void hd_open(host_dialog *d, int n, int focus, int back, int wrap, uint64_t b, const int32_t a[4]) {
    *d = (host_dialog){.phase = HD_OPEN, .n = n, .focus = focus >= 0 && focus < n ? focus : 0, .back = back, .wrap = wrap, .choice = HD_CANCELED, .rev = d->rev + 1};
    hd_mask(d, b, a);
}
static inline void hd_choose(host_dialog *d, int i) { if (d->phase == HD_OPEN && i < d->n) { d->phase = HD_SETTLE; d->choice = i; d->rev++; } }
static inline void hd_back(host_dialog *d) { hd_choose(d, d->back); }
static inline void hd_move(host_dialog *d, int by) {
    int f = d->focus + by;
    if (d->n > 0 && d->wrap) f = (f + d->n) % d->n;
    if (f >= 0 && f < d->n && f != d->focus) { d->focus = f; d->rev++; }
}
// A notice comes while people play, and to them its A is an attack: it stands for a second, and then until nobody has pressed anything for a moment, before a controller's answer counts. A button
// that never pauses, on rapid fire, cannot hold it up for longer than HD_LONGEST_S. A key or a click means the notice and counts at once (hd_choose)
#define HD_STAND_S 1.0
#define HD_PAUSE_S 0.7
#define HD_LONGEST_S 5.0
static inline int hd_waits(host_dialog *d, double now, uint64_t b, const int32_t a[4]) {
    if (!d->notice) return 0;
    if (!d->from) { d->from = now; d->ready = now + HD_STAND_S; }
    if (now >= d->ready) return 0;
    const uint64_t fresh = b & ~d->nav.masked; hd_mask(d, b, a);
    if (fresh) {
        const double paused = now + HD_PAUSE_S, longest = d->from + HD_LONGEST_S, at = paused < longest ? paused : longest;
        if (at > d->ready) d->ready = at;
    }
    return 1;
}
static inline hd_phase hd_step(host_dialog *d, double now, uint64_t b, const int32_t a[4]) {
    if (d->phase == HD_SETTLE && hn_settled(&d->nav, now, b, a)) d->phase = HD_IDLE;
    if (d->phase != HD_OPEN || hd_waits(d, now, b, a)) return d->phase;
    hn_event e = hn_step(&d->nav, now, b, a, 0);
    if (e.pressed & DM_BTN_B) { hd_back(d); return d->phase; }
    if (e.pressed & DM_BTN_A) { hd_choose(d, d->focus); return d->phase; }   // before the stick: what was in focus when it was pressed
    if (e.dir) hd_move(d, e.dir == HN_LEFT || e.dir == HN_UP ? -1 : 1);
    return d->phase;
}

// A notice with the one choice that closes it, A's and B's
static inline void hd_open_notice(host_dialog *d, uint64_t b, const int32_t a[4]) { hd_open(d, 1, 0, 0, 0, b, a); d->notice = 1; }
// The error dialog's choices: OK is in focus and B's, so ending the game takes going to Quit and then an A. Every controller works the box, so the two can be two players'
enum { HD_ERROR_OK, HD_ERROR_QUIT, HD_ERROR_N };
static inline void hd_open_error(host_dialog *d, uint64_t b, const int32_t a[4]) { hd_open(d, HD_ERROR_N, HD_ERROR_OK, HD_ERROR_OK, 0, b, a); d->notice = 1; }
// The user choice: the listed users, then Add user and Skip where the game allows them. hd_user_answer: what front_user_select returns for choice i
static inline int hd_user_choices(int count, int create, int skip) { return count + !!create + !!skip; }
static inline int hd_user_answer(const front_user *u, int count, int create, int skip, int i) {
    if (i >= 0 && i < count) return u[i].slot;
    if (create && i == count) return FRONT_USER_CREATE;
    return skip && i == count + !!create ? FRONT_USER_SKIP : FRONT_USER_CANCEL;
}
static inline void hd_open_users(host_dialog *d, const front_user *u, int count, int create, int skip, uint64_t b, const int32_t a[4]) {
    hd_open(d, hd_user_choices(count, create, skip), front_user_default_index(u, count, create), HD_CANCELED, 1, b, a);
}
