// The next rumble report of one controller on its way to the queue that writes to controllers (pad_jc1_mac.h, pad_hid_mac.h, pad_switch2_usb_mac.h). A write over Bluetooth takes as long as the radio wants; a report is made every
// 15 ms. Were each one queued, a slow moment would leave a row of old ones to play after it, and the lights and answers behind them. So one waits at most, and it is the newest: one made while it
// waits takes its place. Both sides may be on any thread
#pragma once
#include <dispatch/dispatch.h>
#include <os/lock.h>
#include <stdint.h>
#include <string.h>
enum { RUMBLE_MAIL_MAX = 64 };
typedef struct { os_unfair_lock lock; int waiting; size_t n; uint8_t b[RUMBLE_MAIL_MAX]; } rumble_mail;   // zeros: empty
// 1: queue a block that calls rumble_mail_take; 0: one is queued already and will take this
static inline int rumble_mail_put(rumble_mail *m, const uint8_t *p, size_t n) {
    if (n > RUMBLE_MAIL_MAX) n = RUMBLE_MAIL_MAX;
    os_unfair_lock_lock(&m->lock); int first = !m->waiting; m->waiting = 1; m->n = n; memcpy(m->b, p, n); os_unfair_lock_unlock(&m->lock);
    return first;
}
static inline size_t rumble_mail_take(rumble_mail *m, uint8_t out[RUMBLE_MAIL_MAX]) {
    os_unfair_lock_lock(&m->lock); size_t n = m->waiting ? m->n : 0; m->waiting = 0; memcpy(out, m->b, n); os_unfair_lock_unlock(&m->lock);
    return n;
}
// The app is ending: every kind of controller that runs its own motors writes its silence, once, whatever its player's rumble still says, and out hears when each is written. Main thread, which has the
// controllers (haptics_apple.m, dm_haptics_apple_set_last, waits for out, and not for long). kinds: each kind's rumble tick
static __attribute__((unused)) int g_rumble_over;   // from now on a tick finds no rumble
static __attribute__((unused)) dispatch_group_t g_rumble_last;
static inline void rumble_mail_sent(dispatch_queue_t q) { if (g_rumble_last) dispatch_group_async(g_rumble_last, q, ^{}); }   // a report is on its way in q
static inline void rumble_mail_finish(dispatch_group_t out, void (*const kinds[])(void), int n) {
    g_rumble_over = 1; g_rumble_last = out;
    for (int i = 0; i < n; i++) kinds[i]();
    g_rumble_last = NULL;
}
