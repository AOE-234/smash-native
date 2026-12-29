// A controller that is gone while Smash plays: its battery is empty, it was switched off, its cable is out. Nobody left who was there: the controller guide opens and the game waits. One of several: a short
// line says whose. Both only after PW_WAIT_S, so that a short gap in the radio interrupts nobody. Pure, so tests/t_ctrl_guide.c checks it; front_mac.m pads_gone_look looks four times a second.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include "dm_input.h"
#define PW_WAIT_S 3.0
typedef struct { int had, out; double out_at; uint32_t mask, due; int n; struct { double at; int n; } gone[DM_PLAYERS]; } pad_watch;   // had: a controller has been there; out: none is; due: players whose controller has just gone
// mask: the players who have a controller. n: how many controllers there are, a pair of Joy-Con for two: a player whose place is free although no fewer are there has joined another's pair, or everyone takes a
// new place (Reassign Players), and nobody is gone. keys: the keyboard was used last, so somebody plays with that. told: the guide is open, which shows all of it by itself. can: the guide can open now.
// 1: open the guide. *line: the players to name in the short line, a bit each
static inline int pw_look(pad_watch *w, double now, uint32_t mask, int n, int keys, int told, int can, uint32_t *line) {
    *line = 0;
    for (int p = 0; p < DM_PLAYERS; p++) {
        const uint32_t bit = 1u << p;
        if (mask & bit || told) w->due &= ~bit; else if (w->mask & bit) { w->due |= bit; w->gone[p].at = now; w->gone[p].n = w->n; }
        if (n > 0 && w->due & bit && now - w->gone[p].at >= PW_WAIT_S) { w->due &= ~bit; if (n < w->gone[p].n) *line |= bit; }
    }
    w->mask = mask; w->n = n;
    if (n > 0) { w->had = 1; w->out = 0; return 0; }
    if (!w->had) return 0;
    if (!w->out) { w->out = 1; w->out_at = now; }
    if (keys || told) { w->had = 0; return 0; }
    if (now - w->out_at < PW_WAIT_S || !can) return 0;
    w->had = 0; return 1;
}
static inline const char *pw_words(uint32_t players, char *to, size_t size) {   // "Player 3's controller is gone"
    int n = 0, left = __builtin_popcount(players), at = 0;
    if (left == 1) { snprintf(to, size, "Player %d's controller is gone", __builtin_ctz(players) + 1); return to; }
    at = snprintf(to, size, "Players ");
    for (int p = 0; p < DM_PLAYERS; p++) if (players >> p & 1 && at < (int)size) { at += snprintf(to + at, size - (size_t)at, "%s%d", !n ? "" : left == 1 ? " and " : ", ", p + 1); n++; left--; }
    if (at < (int)size) snprintf(to + at, size - (size_t)at, " lost their controllers");
    return to;
}
