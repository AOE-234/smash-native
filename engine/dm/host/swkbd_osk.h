// The on-screen keyboard of nn::swkbd (front.h front_text_input), worked with a controller alone: its keys, its text and what each button does. Pure, so tests/t_swkbd_osk.c
// checks it without a controller or a window; osk_view_mac.h draws it and front_mac.m feeds it (dm_input_peek 60 times a second, and what is typed on a real keyboard).
//   left stick  another key (left and right go round)      A  the key            B  delete, or cancel when the text is empty
//   d-pad up / down  another key      d-pad left / right, L / R  the caret, letter by letter
//   X  delete      Y  space      a stick pressed in  Shift, Caps, off      +  done      -  cancel
// The key in focus stays where it is while the d-pad moves the caret: a thumb that rolls from left or right onto up or down moves nothing until the d-pad is let go (osk_pad).
// X and Y are the buttons printed so: on an Xbox pad the printed X is where Smash reads Y (osk_labels). Of several at once the safe one wins: - before B before + before the rest.
// A held B empties the text and stops there; canceling takes a new press. X never cancels. Pressing the left stick in moves nothing, however far it tips over with the press.
// The text is UTF-16, as the game counts it: a character past U+FFFF is two units, never half of one. Done waits for the game's minimum length, as the Switch's own keyboard does.
#pragma once
#include <stdint.h>
#include <string.h>
#include "host_nav.h"

typedef enum {
    OSK_IDLE,     // nothing shown, the game has its input
    OSK_OPEN,     // the keyboard is up: the game's thread waits, the game reads no input
    OSK_SETTLE,   // it has its answer and is gone: the game gets its input again once every button and both sticks are let go (or after HN_SETTLE_S, should one be stuck), so the press that closed it never reaches the game
} osk_phase;
enum { OSK_CHAR, OSK_DELETE, OSK_LEFT, OSK_RIGHT, OSK_CANCEL, OSK_DONE, OSK_SHIFT, OSK_SYMBOLS, OSK_SPACE };   // what a key does
enum { OSK_COLS = 11, OSK_ROWS = 5, OSK_UNITS = 13, OSK_CHARS = 44, OSK_KEYS = OSK_CHARS + 8, OSK_TEXT_MAX = 1000 };
typedef struct { uint8_t kind, row, x, w; } osk_key;   // x, w: its place and width in its row, in units (OSK_UNITS to a row, no gaps)
#define OSK_CLICK_S 0.120   // the left stick moves nothing for so long after it was pressed in, and a move it made so shortly before is taken back: it was the thumb's way to the press
#define OSK_FAST_AFTER_S 1.0   // delete and the caret repeat faster once held for so long
#define OSK_FAST_S 0.045
#define OSK_BACK (1ull << 62)      // d-pad left and right as osk_step takes them: buttons that move the caret and repeat, not directions (host_nav.h)
#define OSK_FORTH (1ull << 63)
enum { OSK_NOTE_NONE, OSK_NOTE_FULL, OSK_NOTE_SHORT };   // why the last press did nothing: no room, or too short for Done

typedef struct {
    osk_phase phase; int ok;           // ok: the answer once settled: 1 done, 0 canceled
    host_nav nav; int pad;             // pad: what the d-pad is used for until it is let go (osk_pad): 1 the caret, 2 the keys
    int focus, fx;                     // the key in focus, and the half unit it was entered at: up and down keep to it past a wide key
    int shift, symbols;                // shift: 0 off, 1 for the next character, 2 Caps
    int swap;                          // the printed X is where Smash reads Y (osk_labels)
    double still, held;                // until when the stick is left alone; when the repeating button went down
    double slid; int slid_focus, slid_fx;   // when the stick last set off, and the key it left
    int len, caret, max, min, note;    // in UTF-16 units
    uint16_t text[OSK_TEXT_MAX + 1];
    uint32_t rev;                      // changes with everything that is drawn
} swkbd_osk;

static inline osk_key osk_key_at(int i) {
    static const osk_key rest[OSK_KEYS - OSK_CHARS] = {
        {OSK_DELETE, 0, 11, 2}, {OSK_LEFT, 1, 11, 1}, {OSK_RIGHT, 1, 12, 1}, {OSK_CANCEL, 2, 11, 2}, {OSK_DONE, 3, 11, 2},
        {OSK_SHIFT, 4, 0, 2}, {OSK_SYMBOLS, 4, 2, 2}, {OSK_SPACE, 4, 4, 9},
    };
    if (i >= OSK_CHARS) return rest[i - OSK_CHARS];
    return (osk_key){OSK_CHAR, (uint8_t)(i / OSK_COLS), (uint8_t)(i % OSK_COLS), 1};
}
// The character on key i (< OSK_CHARS) with Shift and Symbols as they are
static inline uint32_t osk_char(const swkbd_osk *q, int i) {
    static const char letters[OSK_CHARS + 1] = "1234567890-" "qwertyuiop/" "asdfghjkl:'" "zxcvbnm,.?!";
    static const uint16_t symbols[OSK_CHARS] = {
        '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_',
        '+', '=', '[', ']', '{', '}', '\\', '|', '~', '`', '/',
        ';', ':', '\'', '"', '<', '>', ',', '.', '?', '-', 0x2026,
        0xA1, 0xBF, 0x20AC, 0xA3, 0xA5, 0xA2, 0xB0, 0xD7, 0xF7, 0xAB, 0xBB,
    };
    if (q->symbols) return symbols[i];
    char c = letters[i];
    return (uint32_t)(q->shift && c >= 'a' && c <= 'z' ? c - 32 : c);
}
static inline int osk_key_on(int row, int half) {   // the key of a row over a half unit: the rows have no gaps
    for (int i = 0; i < OSK_KEYS; i++) { osk_key k = osk_key_at(i); if (k.row == row && half >= 2 * k.x && half < 2 * (k.x + k.w)) return i; }
    return 0;
}

// ---- The text ----
static inline int osk_high(uint16_t u) { return u >= 0xD800 && u < 0xDC00; }
static inline int osk_low(uint16_t u) { return u >= 0xDC00 && u < 0xE000; }
static inline int osk_can_ok(const swkbd_osk *q) { return q->len >= q->min; }
static inline int osk_insert(swkbd_osk *q, uint32_t c) {   // at the caret; 0: no room, or not a character
    if (c < 0x20 || c == 0x7F || (c >= 0xD800 && c < 0xE000) || c > 0x10FFFF || q->phase != OSK_OPEN) return 0;
    int n = c > 0xFFFF ? 2 : 1;
    q->rev++;
    if (q->len + n > q->max) { q->note = OSK_NOTE_FULL; return 0; }
    memmove(q->text + q->caret + n, q->text + q->caret, (size_t)(q->len - q->caret) * 2);
    if (n == 2) { q->text[q->caret] = (uint16_t)(0xD800 | (c - 0x10000) >> 10); q->text[q->caret + 1] = (uint16_t)(0xDC00 | (c & 0x3FF)); }
    else q->text[q->caret] = (uint16_t)c;
    q->len += n; q->caret += n; q->text[q->len] = 0; q->note = 0;
    return 1;
}
static inline void osk_caret(swkbd_osk *q, int by) {   // by whole characters
    for (; by < 0 && q->caret > 0; by++) q->caret -= q->caret > 1 && osk_low(q->text[q->caret - 1]) && osk_high(q->text[q->caret - 2]) ? 2 : 1;
    for (; by > 0 && q->caret < q->len; by--) q->caret += q->caret + 1 < q->len && osk_high(q->text[q->caret]) && osk_low(q->text[q->caret + 1]) ? 2 : 1;
    q->rev++;
}
static inline void osk_erase(swkbd_osk *q, int by) {   // the character before the caret (-1) or after it (1)
    int at = q->caret; osk_caret(q, by);
    int from = at < q->caret ? at : q->caret, to = at < q->caret ? q->caret : at;
    memmove(q->text + from, q->text + to, (size_t)(q->len - to) * 2);
    q->len -= to - from; q->text[q->len] = 0; q->caret = from; q->note = 0;
}

// ---- Opening and closing ----
static inline uint64_t osk_bits(uint64_t b) { return (b & ~(uint64_t)(DM_BTN_LEFT | DM_BTN_RIGHT)) | (b & DM_BTN_LEFT ? OSK_BACK : 0) | (b & DM_BTN_RIGHT ? OSK_FORTH : 0); }
// The d-pad has one use at a time, the one it started with, until it is let go; both at once: the caret. b as osk_bits gives it; what is masked is left to host_nav.h
static inline uint64_t osk_pad(swkbd_osk *q, uint64_t b) {
    const uint64_t keys = (DM_BTN_UP | DM_BTN_DOWN) & ~q->nav.masked, caret = (OSK_BACK | OSK_FORTH) & ~q->nav.masked;
    if (!(b & (keys | caret))) q->pad = 0; else if (!q->pad) q->pad = b & caret ? 1 : 2;
    return b & ~(q->pad == 1 ? keys : q->pad == 2 ? caret : 0);
}
static inline void osk_mask(swkbd_osk *q, uint64_t b, const int32_t a[4]) { hn_mask(&q->nav, osk_bits(b), a); q->pad = 0; }
// Opens it over init (n units) with the buttons and sticks as they are now. max: at most so many units (0 or less: the most there is room for)
static inline void osk_open(swkbd_osk *q, const uint16_t *init, int n, int max, int min, uint64_t b, const int32_t a[4]) {
    uint32_t rev = q->rev; int swap = q->swap;
    memset(q, 0, sizeof *q);
    q->rev = rev + 1; q->swap = swap; q->slid = -1; q->phase = OSK_OPEN;
    q->max = max > 0 && max < OSK_TEXT_MAX ? max : OSK_TEXT_MAX;
    q->min = min < 0 ? 0 : min > q->max ? q->max : min;
    for (int i = 0; init && i < n && init[i]; i++) {   // half a pair is no character
        uint32_t c = init[i];
        if (osk_high(init[i]) && i + 1 < n && osk_low(init[i + 1])) c = 0x10000 + ((c - 0xD800) << 10) + (init[++i] - 0xDC00u);
        if (!osk_insert(q, c) && q->note) break;   // full
    }
    q->note = 0;
    q->focus = 2 * OSK_COLS + 4;   // G, in the middle of the letters
    osk_key k = osk_key_at(q->focus); q->fx = 2 * k.x + k.w;
    osk_mask(q, b, a);
}
static inline void osk_close(swkbd_osk *q, int ok) { if (q->phase == OSK_OPEN) { q->phase = OSK_SETTLE; q->ok = ok; q->rev++; } }
static inline void osk_ok(swkbd_osk *q) { if (osk_can_ok(q)) osk_close(q, 1); else { q->note = OSK_NOTE_SHORT; q->rev++; } }

// ---- The keys ----
static inline void osk_shift(swkbd_osk *q) { q->shift = (q->shift + 1) % 3; q->rev++; }
static inline void osk_press(swkbd_osk *q, int i) {   // A on the key in focus, or a click on any
    if (q->phase != OSK_OPEN || i < 0 || i >= OSK_KEYS) return;
    osk_key k = osk_key_at(i);
    if (i != q->focus) { q->focus = i; q->fx = 2 * k.x + k.w; }
    q->rev++;
    switch (k.kind) {
    case OSK_CHAR: if (osk_insert(q, osk_char(q, i)) && q->shift == 1) q->shift = 0; break;
    case OSK_SPACE: osk_insert(q, ' '); break;
    case OSK_DELETE: osk_erase(q, -1); break;
    case OSK_LEFT: osk_caret(q, -1); break;
    case OSK_RIGHT: osk_caret(q, 1); break;
    case OSK_SHIFT: osk_shift(q); break;
    case OSK_SYMBOLS: q->symbols = !q->symbols; break;
    case OSK_DONE: osk_ok(q); break;
    case OSK_CANCEL: osk_close(q, 0); break;
    }
}
static inline void osk_move(swkbd_osk *q, hn_dir d) {
    osk_key k = osk_key_at(q->focus);
    if (d == HN_LEFT || d == HN_RIGHT) {
        int half = d == HN_LEFT ? 2 * k.x - 1 : 2 * (k.x + k.w);
        q->focus = osk_key_on(k.row, (half + 2 * OSK_UNITS) % (2 * OSK_UNITS));
        k = osk_key_at(q->focus); q->fx = 2 * k.x + k.w;
    } else if (d) {
        int row = k.row + (d == HN_DOWN ? 1 : -1);
        if (row < 0 || row >= OSK_ROWS) return;
        q->focus = osk_key_on(row, q->fx);
    }
    q->rev++;
}
static inline int osk_key_repeats(int i) { int k = osk_key_at(i).kind; return k == OSK_CHAR || k == OSK_SPACE || k == OSK_DELETE || k == OSK_LEFT || k == OSK_RIGHT; }

// The controller used last has its printed X where Smash reads Y (pad_glyph.h pad_swaps_xy). What is held from before does not turn from deleting to typing spaces
static inline void osk_labels(swkbd_osk *q, int swap) {
    if (q->swap == !!swap) return;
    q->swap = !!swap; q->rev++;
    if (q->nav.rep & (DM_BTN_X | DM_BTN_Y)) q->nav.rep = 0;
}
// The badge that says what a letter key types now
static inline const char *osk_shift_name(const swkbd_osk *q) { return q->shift == 2 ? "ABC" : q->shift ? "Abc" : "abc"; }

// One step with the buttons and sticks as they are now (every controller together)
static inline osk_phase osk_step(swkbd_osk *q, double now, uint64_t b, const int32_t a[4]) {
    if (q->phase == OSK_SETTLE && hn_settled(&q->nav, now, b, a)) q->phase = OSK_IDLE;
    if (q->phase != OSK_OPEN) return q->phase;
    const uint64_t del = q->swap ? DM_BTN_Y : DM_BTN_X, space = q->swap ? DM_BTN_X : DM_BTN_Y, back = DM_BTN_L | OSK_BACK, forth = DM_BTN_R | OSK_FORTH;
    b = osk_pad(q, osk_bits(b));
    if (b & ~q->nav.masked & DM_BTN_LS) {
        if (!(q->nav.was & DM_BTN_LS) && q->slid >= 0 && now - q->slid < OSK_CLICK_S) { q->focus = q->slid_focus; q->fx = q->slid_fx; q->rev++; }
        q->still = now + OSK_CLICK_S; q->slid = -1;
    }
    if (now < q->still) q->nav.stick_masked = 1;   // until it is back in the middle
    hn_dir was = q->nav.dir;
    hn_event e = hn_step(&q->nav, now, b, a, DM_BTN_A | DM_BTN_B | DM_BTN_X | DM_BTN_Y | back | forth);
    if (e.pressed & q->nav.rep) q->held = now;
    if ((e.repeated & (DM_BTN_B | del | back | forth)) && now - q->held >= OSK_FAST_AFTER_S) q->nav.rep_at = now + OSK_FAST_S;
    if (e.dir && e.dir != was && e.dir == q->nav.stick) { q->slid = now; q->slid_focus = q->focus; q->slid_fx = q->fx; }
    if (e.pressed & DM_BTN_MINUS) { osk_close(q, 0); return q->phase; }
    if (e.pressed & DM_BTN_B) { if (q->len) osk_erase(q, -1); else osk_close(q, 0); return q->phase; }
    if (e.repeated & DM_BTN_B) { if (q->len) osk_erase(q, -1); }   // held down it empties the text and stops there: canceling takes a new press
    if (e.pressed & DM_BTN_PLUS) { osk_ok(q); return q->phase; }
    if (e.dir) { osk_move(q, e.dir); if (q->nav.rep == DM_BTN_A) { q->nav.rep = 0; e.repeated = 0; } }   // a held A does not run over the keys
    if (e.pressed & DM_BTN_A || (e.repeated & DM_BTN_A && osk_key_repeats(q->focus))) osk_press(q, q->focus);
    if (e.pressed & (DM_BTN_LS | DM_BTN_RS)) osk_shift(q);
    if (((e.pressed | e.repeated) & del) && q->len) osk_erase(q, -1);
    if ((e.pressed | e.repeated) & space) osk_insert(q, ' ');
    if ((e.pressed | e.repeated) & back) osk_caret(q, -1);
    if ((e.pressed | e.repeated) & forth) osk_caret(q, 1);
    return q->phase;
}
