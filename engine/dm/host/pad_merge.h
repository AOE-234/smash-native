// DM_PAD_MERGE: every controller is player 1. What each of them holds is kept by itself, and player 1 has all of it together: a button is down while any of them holds it, and each stick is the one pushed
// furthest, whole (never the x of one controller with the y of another). So a controller that goes away takes what it held with it and nothing of the others', which may not send another report while
// nothing changes on them. GameController's controllers report on a queue of their own and all others on the main thread: each change and the state made of it go out under one lock, so what the game
// gets is always all of one moment, and the last word is the newest. Pure but for the lock, so tests/t_pad_gc_mac.m runs it with both threads at once. front_mac.m uses it.
#pragma once
#include <os/lock.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "dm_input.h"

enum { PAD_MERGE_MAX = 64 };
typedef struct { const void *who; uint64_t buttons, raw; int32_t st[4]; } pad_merge_src;   // who: any pointer that is the controller's own while it is connected; buttons, raw: mapped, and as pressed
typedef void (*pad_merge_out)(uint64_t buttons, uint64_t raw, const int32_t st[4]);         // player 1's state, under the lock: it must not wait, nor come back here
typedef struct { os_unfair_lock lock; pad_merge_src src[PAD_MERGE_MAX]; } pad_merge;        // zeros: nobody (OS_UNFAIR_LOCK_INIT is zero)

static inline void pad_merge_tell(const pad_merge *m, pad_merge_out out) {   // under the lock
    uint64_t b = 0, raw = 0; int32_t st[4] = {0}; int64_t far[2] = {0};
    for (int i = 0; i < PAD_MERGE_MAX; i++) if (m->src[i].who) {
        const pad_merge_src *s = &m->src[i]; b |= s->buttons; raw |= s->raw;
        for (int k = 0; k < 2; k++) {
            const int64_t x = s->st[2 * k], y = s->st[2 * k + 1], d = x * x + y * y;
            if (d > far[k]) { far[k] = d; st[2 * k] = s->st[2 * k]; st[2 * k + 1] = s->st[2 * k + 1]; }
        }
    }
    out(b, raw, st);
}
static inline uint64_t pad_merge_active(const pad_merge_src *s) {   // its buttons, and bit 63 for a stick out of its rest
    const int32_t rest = DM_STICK_MAX * 15 / 100; int far = 0; for (int i = 0; i < 4; i++) far |= abs(s->st[i]) > rest;
    return s->buttons | (far ? 1ull << 63 : 0);
}
// What a controller holds now. 1: a button of it has just gone down, or a stick has left its rest
static inline int pad_merge_put(pad_merge *m, const void *who, uint64_t buttons, uint64_t raw, const int32_t st[4], pad_merge_out out) {
    if (!who) return 0;
    pad_merge_src now = {who, buttons, raw, {st[0], st[1], st[2], st[3]}}; int at = -1, fresh = 0;
    os_unfair_lock_lock(&m->lock);
    for (int i = 0; i < PAD_MERGE_MAX; i++) { if (m->src[i].who == who) { at = i; break; } if (at < 0 && !m->src[i].who) at = i; }
    if (at >= 0) { fresh = (pad_merge_active(&now) & ~(m->src[at].who ? pad_merge_active(&m->src[at]) : 0)) != 0; m->src[at] = now; pad_merge_tell(m, out); }
    os_unfair_lock_unlock(&m->lock);
    return fresh;
}
// It is gone, or read another way from now on: only what it held is let go. Whoever reads it must have stopped (gcpad_close)
static inline void pad_merge_drop(pad_merge *m, const void *who, pad_merge_out out) {
    os_unfair_lock_lock(&m->lock);
    for (int i = 0; i < PAD_MERGE_MAX; i++) if (who && m->src[i].who == who) { memset(&m->src[i], 0, sizeof m->src[i]); pad_merge_tell(m, out); break; }
    os_unfair_lock_unlock(&m->lock);
}
// Nothing any of them holds stays pressed; each is back with its next report, or when it is read again
static inline void pad_merge_clear(pad_merge *m, pad_merge_out out) {
    os_unfair_lock_lock(&m->lock); memset(m->src, 0, sizeof m->src); pad_merge_tell(m, out); os_unfair_lock_unlock(&m->lock);
}
