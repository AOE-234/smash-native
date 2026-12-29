// The on-screen keyboard (swkbd_osk.h, host_nav.h) without a controller or a window: every key reached with the stick and typed with A, the d-pad's left and right moving the caret and no key, the rows
// going round, Shift, Caps and Symbols, the stick pressed in while it is tipped over, X and B deleting, X and Y by what is printed, UTF-16 lengths and pairs, the shortest and longest text, what repeats and when, several buttons at once, buttons and sticks held as it
// opens and closes, a controller that drops in mid-word
#include "../swkbd_osk.h"
#include <stdio.h>
static int checks, fails;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; fprintf(stderr, "FAIL (line %d): ", __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

static swkbd_osk q; static double now; static const int32_t still[4];
enum { F = DM_STICK_MAX, TICK_MS = 16 };
static osk_phase at(uint64_t b, const int32_t a[4]) { now += TICK_MS / 1000.0; return osk_step(&q, now, b, a); }
static osk_phase tap(uint64_t b) { at(b, still); return at(0, still); }
static osk_phase push(int d) { static const int32_t to[4][4] = {{-F}, {0, F}, {F}, {0, -F}}; at(0, to[d]); return at(0, still); }   // the stick: left, up, right, down
static osk_phase hold(uint64_t b, const int32_t a[4], int ms) { osk_phase p = q.phase; for (int t = 0; t < ms; t += TICK_MS) p = at(b, a); return p; }
static void open_at(const uint16_t *init, int n, int max, int min, uint64_t b, const int32_t a[4]) { osk_open(&q, init, n, max, min, b, a); }
static void fresh(void) { open_at(NULL, 0, 0, 0, 0, still); at(0, still); }
static int is(const char *s) { int n = (int)strlen(s); if (q.len != n || q.text[n]) return 0; for (int i = 0; i < n; i++) if (q.text[i] != (uint8_t)s[i]) return 0; return 1; }
static int kind(int k) { for (int i = 0; i < OSK_KEYS; i++) if (osk_key_at(i).kind == k) return i; return -1; }
static int key_of(uint32_t c) { for (int i = 0; i < OSK_CHARS; i++) if (osk_char(&q, i) == c) return i; return -1; }

// The shortest way from the key in focus to key `to`, a push of the stick for each step; the pushes it took, -1 when there is none
static int go(int to) {
    static swkbd_osk seen[OSK_KEYS * 2 * OSK_UNITS]; static int from[OSK_KEYS * 2 * OSK_UNITS], by[OSK_KEYS * 2 * OSK_UNITS]; int n = 1, i = 0;
    seen[0] = q; from[0] = -1;
    for (; i < n && seen[i].focus != to; i++) for (int d = 0; d < 4; d++) {
        swkbd_osk k = seen[i]; osk_move(&k, (hn_dir)(HN_LEFT + d)); int known = 0;
        for (int j = 0; j < n; j++) known |= seen[j].focus == k.focus && seen[j].fx == k.fx;
        if (!known) { seen[n] = k; from[n] = i; by[n++] = d; }
    }
    if (i == n) return -1;
    int path[64], len = 0; for (int j = i; from[j] >= 0; j = from[j]) path[len++] = by[j];
    for (int j = len; j--;) push(path[j]);
    return q.focus == to ? len : -1;
}

static void t_grid(void) {
    for (int r = 0; r < OSK_ROWS; r++) for (int h = 0; h < 2 * OSK_UNITS; h++) {
        int n = 0; for (int i = 0; i < OSK_KEYS; i++) { osk_key k = osk_key_at(i); n += k.row == r && h >= 2 * k.x && h < 2 * (k.x + k.w); }
        CHECK(n == 1, "row %d, half unit %d is under %d keys", r, h, n);
    }
    int worst = 0;
    for (int a = 0; a < OSK_KEYS; a++) for (int b = 0; b < OSK_KEYS; b++) {   // from every key to every other
        fresh(); q.focus = a; q.fx = 2 * osk_key_at(a).x + osk_key_at(a).w; int n = go(b); CHECK(n >= 0, "key %d is not reached from key %d", b, a); if (n > worst) worst = n;
    }
    CHECK(worst <= 11, "the longest way is %d presses", worst);
    for (int page = 0; page < 3; page++) for (int i = 0; i < OSK_CHARS; i++) {   // and every character types itself
        fresh(); q.shift = page == 1 ? 2 : 0; q.symbols = page == 2; uint32_t c = osk_char(&q, i); go(i); tap(DM_BTN_A);
        CHECK(q.len == 1 && q.text[0] == c, "page %d key %d types U+%04X", page, i, q.text[0]);
    }
    for (int c = 0x21; c < 0x7F; c++) { int any = 0; for (int p = 0; p < 3; p++) { fresh(); q.shift = p == 1; q.symbols = p == 2; any |= key_of((uint32_t)c) >= 0; } CHECK(any, "no key types '%c'", c); }
    fresh(); q.symbols = 1; for (int i = 0; i < OSK_CHARS; i++) CHECK(key_of(osk_char(&q, i)) == i, "symbol %d is there twice", i);
    // Round the row, and down through a wide key back up to the same column
    fresh(); q.focus = 0; q.fx = 1; push(0); CHECK(osk_key_at(q.focus).kind == OSK_DELETE, "left of 1 is Delete"); push(2); CHECK(q.focus == 0, "and right of Delete is 1");
    tap(DM_BTN_UP); CHECK(q.focus == 0, "up from the top row stays");
    fresh(); go(key_of('m')); int m = q.focus; tap(DM_BTN_DOWN); CHECK(osk_key_at(q.focus).kind == OSK_SPACE, "under M is Space"); tap(DM_BTN_DOWN); tap(DM_BTN_UP); CHECK(q.focus == m, "and back up to M");
    // The special keys do as their buttons
    fresh(); tap(DM_BTN_A); tap(DM_BTN_A); go(kind(OSK_SPACE)); tap(DM_BTN_A); CHECK(is("gg "), "Space"); go(kind(OSK_DELETE)); tap(DM_BTN_A); CHECK(is("gg"), "Delete");
    go(kind(OSK_LEFT)); tap(DM_BTN_A); CHECK(q.caret == 1, "caret left"); go(kind(OSK_RIGHT)); tap(DM_BTN_A); CHECK(q.caret == 2, "caret right");
    go(kind(OSK_SYMBOLS)); tap(DM_BTN_A); CHECK(q.symbols, "Symbols"); tap(DM_BTN_A); CHECK(!q.symbols, "and back");
    go(kind(OSK_DONE)); CHECK(tap(DM_BTN_A) == OSK_IDLE && q.ok && is("gg"), "Done"); fresh(); tap(DM_BTN_A); go(kind(OSK_CANCEL)); CHECK(tap(DM_BTN_A) == OSK_IDLE && !q.ok, "Cancel");
    fresh(); osk_press(&q, 0); CHECK(is("1") && q.focus == 0, "a click takes the key and the focus"); osk_press(&q, -1); osk_press(&q, OSK_KEYS); CHECK(is("1"), "no such key");
}
static void t_shift(void) {
    fresh(); tap(DM_BTN_LS); tap(DM_BTN_A); tap(DM_BTN_A); CHECK(is("Gg") && !q.shift, "Shift is for one letter");
    tap(DM_BTN_LS); tap(DM_BTN_LS); tap(DM_BTN_A); tap(DM_BTN_A); CHECK(is("GgGG") && q.shift == 2, "the stick pressed twice: Caps stays"); tap(DM_BTN_LS); tap(DM_BTN_A); CHECK(is("GgGGg"), "a third time: off");
    fresh(); go(kind(OSK_SHIFT)); tap(DM_BTN_A); CHECK(q.shift == 1, "the Shift key"); tap(DM_BTN_Y); CHECK(q.shift == 1 && is(" "), "a space does not use it up");
    fresh(); hold(DM_BTN_LS, still, 2000); CHECK(q.shift == 1, "a held stick changes it once"); at(0, still); tap(DM_BTN_RS); CHECK(q.shift == 2, "the right stick as well");
    fresh(); CHECK(!strcmp(osk_shift_name(&q), "abc"), "the badge"); tap(DM_BTN_LS); CHECK(!strcmp(osk_shift_name(&q), "Abc"), "Shift"); tap(DM_BTN_LS); CHECK(!strcmp(osk_shift_name(&q), "ABC"), "Caps"); tap(DM_BTN_LS); CHECK(!strcmp(osk_shift_name(&q), "abc"), "off");
}
// The stick pressed in while it is tipped over, whichever comes first: Shift changes, the key in focus does not
static void t_click(void) {
    static const int32_t tilt[4][4] = {{F}, {-F}, {0, F}, {F * 8 / 10, -F * 7 / 10}};
    for (int i = 0; i < 4; i++) {
        fresh(); int f0 = q.focus, x0 = q.fx; at(DM_BTN_LS, tilt[i]); CHECK(q.shift == 1 && q.focus == f0, "tilt %d with the press", i); hold(DM_BTN_LS, tilt[i], 1500); CHECK(q.shift == 1 && q.focus == f0, "held in and out for long");
        hold(0, tilt[i], 1500); CHECK(q.focus == f0, "still out after the press: nothing until it is back"); at(0, still); hold(0, still, 200); at(0, tilt[i]); CHECK(q.focus != f0, "then it moves again");
        fresh(); at(0, tilt[i]); CHECK(q.focus != f0, "out first"); at(0, tilt[i]); at(DM_BTN_LS, tilt[i]); CHECK(q.shift == 1 && q.focus == f0 && q.fx == x0, "tilt %d just before the press is taken back", i); hold(0, tilt[i], 500); CHECK(q.focus == f0, "and stays so");
        fresh(); at(0, tilt[i]); int f1 = q.focus; at(0, still); hold(0, still, 300); tap(DM_BTN_LS); CHECK(q.shift == 1 && q.focus == f1, "a move of its own before is kept");
        fresh(); at(DM_BTN_LS, still); at(0, still); at(0, tilt[i]); CHECK(q.focus == f0, "springing out just after the press"); hold(0, still, 200); at(0, tilt[i]); CHECK(q.focus != f0, "a push later counts");
        fresh(); tap(DM_BTN_LS); for (int n = 0; n < 5; n++) { at(DM_BTN_LS, tilt[i]); at(0, tilt[i]); } CHECK(q.shift == 0 && q.focus == f0, "six presses in a row");
    }
    fresh(); int f0 = q.focus; at(DM_BTN_LS, still); at(DM_BTN_LS | DM_BTN_DOWN, still); CHECK(q.focus == f0 + OSK_COLS, "the d-pad goes on");
    open_at(NULL, 0, 0, 0, DM_BTN_LS, still); at(DM_BTN_LS, still); at(DM_BTN_LS, tilt[0]); CHECK(!q.shift && q.focus == 2 * OSK_COLS + 5, "a stick button stuck since before does not take the stick away");
}
// X and B delete, by what is printed: an Xbox pad's X is where Smash reads Y
static void t_delete(void) {
    for (int swap = 0; swap < 2; swap++) {
        const uint64_t x = swap ? DM_BTN_Y : DM_BTN_X, y = swap ? DM_BTN_X : DM_BTN_Y;
        fresh(); osk_labels(&q, swap); for (int i = 0; i < 6; i++) osk_insert(&q, 'a'); tap(x); CHECK(is("aaaaa"), "X deletes (swap %d)", swap); tap(DM_BTN_B); CHECK(is("aaaa"), "and B"); tap(y); CHECK(is("aaaa "), "Y types a space"); tap(x | DM_BTN_B); CHECK(is("aaaa"), "both at once delete one");
        hold(x, still, 3000); CHECK(q.phase == OSK_OPEN && !q.len, "a held X empties it and stops"); at(0, still); tap(x); tap(x); CHECK(q.phase == OSK_OPEN, "X never cancels");
        osk_insert(&q, 'a'); hold(DM_BTN_B, still, 3000); CHECK(q.phase == OSK_OPEN && !q.len, "a held B empties it and stops"); at(0, still); CHECK(tap(DM_BTN_B) == OSK_IDLE && !q.ok, "a new B on nothing cancels"); osk_labels(&q, 0);
    }
    // The other controller picked up while X is held: deleting does not turn into typing spaces
    fresh(); for (int i = 0; i < 9; i++) osk_insert(&q, 'a'); at(DM_BTN_X, still); osk_labels(&q, 1); hold(DM_BTN_X, still, 1000); CHECK(is("aaaaaaaa"), "held across the change it does nothing more"); at(0, still); tap(DM_BTN_X); CHECK(is("aaaaaaaa "), "a new press is by the new letters"); osk_labels(&q, 0);
    // Faster after a second: delete and the caret, not the keys
    fresh(); for (int i = 0; i < 200; i++) osk_insert(&q, 'a'); at(DM_BTN_X, still); hold(DM_BTN_X, still, 984); int n = q.len; hold(DM_BTN_X, still, 960); CHECK(n - q.len >= 18 && n - q.len <= 22, "%d in the second after the first", n - q.len); CHECK(200 - n <= 11, "%d in the first", 200 - n);
    at(0, still); at(DM_BTN_L, still); hold(DM_BTN_L, still, 984); n = q.caret; hold(DM_BTN_L, still, 960); CHECK(n - q.caret >= 18, "the caret too"); at(0, still); fresh(); at(DM_BTN_A, still); hold(DM_BTN_A, still, 984); n = q.len; hold(DM_BTN_A, still, 960); CHECK(q.len - n <= 14, "letters keep their pace");
}
// The d-pad's left and right go through the letters typed: the key in focus stays, up and down and the stick go on over the keys
static void t_dpad(void) {
    const int32_t right[4] = {F};
    fresh(); for (int i = 0; i < 5; i++) osk_insert(&q, (uint32_t)('a' + i)); int f0 = q.focus, x0 = q.fx;
    tap(DM_BTN_LEFT); CHECK(q.caret == 4, "left: a letter back"); tap(DM_BTN_LEFT); tap(DM_BTN_LEFT); CHECK(q.caret == 2, "and on"); tap(DM_BTN_RIGHT); CHECK(q.caret == 3, "right: a letter forth"); CHECK(q.focus == f0 && q.fx == x0 && is("abcde"), "no key and no letter changes");
    tap(DM_BTN_A); CHECK(is("abcgde") && q.caret == 4 && q.focus == f0, "A types there the key that was in focus all along"); tap(DM_BTN_X); CHECK(is("abcde") && q.caret == 3, "and X deletes there");
    for (int i = 0; i < 9; i++) tap(DM_BTN_LEFT); CHECK(q.caret == 0 && q.phase == OSK_OPEN, "it stops before the first letter"); for (int i = 0; i < 9; i++) tap(DM_BTN_RIGHT); CHECK(q.caret == 5, "and after the last one"); fresh(); tap(DM_BTN_LEFT); tap(DM_BTN_RIGHT); CHECK(q.phase == OSK_OPEN && !q.caret && !q.len, "nothing typed: nothing");
    fresh(); osk_insert(&q, 0x1F600); osk_insert(&q, 'a'); tap(DM_BTN_LEFT); tap(DM_BTN_LEFT); CHECK(q.caret == 0, "a character of two units in one"); tap(DM_BTN_RIGHT); CHECK(q.caret == 2, "both ways");
    // Held: again after 0.35 s, then every 0.075 s, faster after a second, exactly as L and R
    for (int pass = 0; pass < 2; pass++) {
        static const uint64_t with[2][2] = {{DM_BTN_LEFT, DM_BTN_RIGHT}, {DM_BTN_L, DM_BTN_R}}; static int seen[2][400]; double t0;
        fresh(); for (int i = 0; i < 200; i++) osk_insert(&q, 'a'); f0 = q.focus; at(with[pass][0], still); CHECK(q.caret == 199, "at once"); t0 = now;
        for (int i = 0; i < 200; i++) { at(with[pass][0], still); seen[pass][i] = q.caret; if (now - t0 < HN_DELAY_S - 0.001) CHECK(q.caret == 199, "not again before 0.35 s"); }
        CHECK(q.caret < 160 && q.focus == f0, "3.2 s went %d letters", 200 - q.caret); at(0, still); int c = q.caret; hold(0, still, 500); CHECK(q.caret == c, "let go it stops");
        at(with[pass][1], still); CHECK(q.caret == c + 1, "and back"); for (int i = 200; i < 400; i++) { at(with[pass][1], still); seen[pass][i] = q.caret; } CHECK(q.caret == 200 && q.focus == f0, "to the end");
        if (pass) { int far = 0; for (int i = 0; i < 400; i++) { int by = hn_abs(seen[0][i] - seen[1][i]); if (by > far) far = by; } CHECK(far <= 1, "the d-pad keeps the pace of L and R (%d letters apart)", far); }
    }
    // Up and down still pick a key, and a thumb that rolls over the d-pad does not do both
    fresh(); f0 = q.focus; osk_insert(&q, 'a'); osk_insert(&q, 'b'); tap(DM_BTN_UP); CHECK(q.focus == f0 - OSK_COLS && q.caret == 2, "up"); tap(DM_BTN_DOWN); tap(DM_BTN_DOWN); CHECK(q.focus == f0 + OSK_COLS && q.caret == 2, "down"); tap(DM_BTN_UP); hold(DM_BTN_UP, still, 480); CHECK(osk_key_at(q.focus).row == 0, "held it repeats"); at(0, still);
    fresh(); osk_insert(&q, 'a'); osk_insert(&q, 'b'); at(DM_BTN_LEFT, still); hold(DM_BTN_LEFT | DM_BTN_DOWN, still, 200); hold(DM_BTN_DOWN, still, 800); CHECK(q.caret == 1 && q.focus == f0, "left, rolled onto down: the key stays"); at(0, still); tap(DM_BTN_DOWN); CHECK(q.focus == f0 + OSK_COLS, "let go and pressed, down counts");
    fresh(); osk_insert(&q, 'a'); at(DM_BTN_DOWN, still); hold(DM_BTN_DOWN | DM_BTN_LEFT, still, 100); hold(DM_BTN_LEFT, still, 800); CHECK(q.caret == 1 && q.focus == f0 + OSK_COLS, "down, rolled onto left: the caret stays"); at(0, still); tap(DM_BTN_LEFT); CHECK(!q.caret, "let go and pressed, left counts");
    fresh(); osk_insert(&q, 'a'); at(DM_BTN_LEFT | DM_BTN_UP, still); CHECK(!q.caret && q.focus == f0, "both at once: the caret"); at(0, still); tap(DM_BTN_LEFT | DM_BTN_RIGHT); CHECK(q.focus == f0, "left and right at once: no key");
    // The stick picks keys whatever the d-pad does; a held A does not go on typing while the caret moves
    fresh(); osk_insert(&q, 'a'); at(DM_BTN_LEFT, right); CHECK(!q.caret && q.focus == f0 + 1, "the stick right, the d-pad left: each its own"); at(0, still); fresh(); at(DM_BTN_A, still); at(DM_BTN_A | DM_BTN_LEFT, still); hold(DM_BTN_A | DM_BTN_LEFT, still, 1000); CHECK(is("g") && !q.caret, "A held, then left");
    at(0, still); q.len = q.caret = 0; osk_insert(&q, 'x'); tap(DM_BTN_LEFT | DM_BTN_B); CHECK(is(""), "left and B at once: B alone");
    // Held as it opens, and across the quit prompt
    for (int i = 0; i < 2; i++) { const uint64_t d = i ? DM_BTN_RIGHT | DM_BTN_DOWN : DM_BTN_LEFT; open_at((uint16_t[]){'a', 'b'}, 2, 0, 0, d, still); osk_caret(&q, -1); hold(d, still, 2000); CHECK(q.caret == 1 && q.focus == f0, "held as it opens: nothing"); tap(DM_BTN_L); CHECK(!q.caret, "the rest works"); osk_caret(&q, 1); at(0, still); tap(DM_BTN_LEFT); CHECK(!q.caret, "a new press counts"); tap(DM_BTN_DOWN); CHECK(q.focus == f0 + OSK_COLS, "down too"); }
    fresh(); osk_insert(&q, 'a'); osk_insert(&q, 'b'); at(DM_BTN_LEFT, still); osk_mask(&q, DM_BTN_LEFT, still); hold(DM_BTN_LEFT, still, 1000); CHECK(q.caret == 1, "held across the quit prompt"); open_at(NULL, 0, 0, 0, DM_BTN_LEFT, still); hold(DM_BTN_LEFT, still, 100); tap(DM_BTN_DOWN | DM_BTN_LEFT); CHECK(q.focus == f0 + OSK_COLS, "a d-pad button stuck since before leaves up and down their use");
    fresh(); at(DM_BTN_PLUS | DM_BTN_LEFT, still); CHECK(at(DM_BTN_LEFT, still) == OSK_SETTLE && at(0, still) == OSK_IDLE, "closed with left held: the game waits for it");
}
static void t_text(void) {
    // Two units a character past U+FFFF, never one
    fresh(); CHECK(osk_insert(&q, 0x1F600) && q.len == 2 && q.text[0] == 0xD83D && q.text[1] == 0xDE00 && q.caret == 2, "a pair is two units");
    osk_insert(&q, 'a'); osk_caret(&q, -1); osk_caret(&q, -1); CHECK(q.caret == 0, "the caret passes a pair in one"); osk_caret(&q, 1); CHECK(q.caret == 2, "and back"); tap(DM_BTN_B); CHECK(is("a") && !q.caret, "delete takes the whole pair");
    osk_insert(&q, 0x10FFFF); osk_caret(&q, -9); osk_erase(&q, 1); CHECK(is("a"), "forward delete too"); osk_erase(&q, -1); CHECK(is("a"), "nothing before the caret"); osk_caret(&q, 9); osk_erase(&q, 1); CHECK(is("a"), "nothing after it");
    CHECK(!osk_insert(&q, 0xD83D) && !osk_insert(&q, 0xDE00) && !osk_insert(&q, '\n') && !osk_insert(&q, 0x7F) && !osk_insert(&q, 0) && !osk_insert(&q, 0x110000) && is("a"), "half a pair, control characters and what is no character");
    open_at(NULL, 0, 3, 0, 0, still); osk_insert(&q, 'a'); osk_insert(&q, 'b'); CHECK(!osk_insert(&q, 0x1F600) && is("ab") && q.note == OSK_NOTE_FULL, "a pair does not fit in one unit"); CHECK(osk_insert(&q, 'c') && !q.note && !osk_insert(&q, 'd') && is("abc"), "a letter does, and then it is full");
    // The text it opens over
    uint16_t in[] = {'M', 0xD83D, 0xDE00, 0xDE00, 'i', 0xD83D, 0, 'x'};
    open_at(in, 8, 0, 0, 0, still); CHECK(q.len == 4 && q.text[1] == 0xD83D && q.text[2] == 0xDE00 && q.text[3] == 'i' && q.caret == 4, "initial text: whole pairs only, up to its end");
    open_at(in, 8, 2, 0, 0, still); CHECK(is("M") && !q.note, "cut before a pair that would be split"); open_at(in, 1, 0, 0, 0, still); CHECK(is("M"), "no more than its length");
    static uint16_t big[3000]; for (int i = 0; i < 3000; i++) big[i] = 'a'; open_at(big, 3000, 5000, 0, 0, still); CHECK(q.len == OSK_TEXT_MAX && !q.text[OSK_TEXT_MAX] && !osk_insert(&q, 'b'), "the most there is room for");
    // Typed in the middle
    fresh(); osk_insert(&q, 'a'); osk_insert(&q, 'c'); tap(DM_BTN_L); osk_insert(&q, 'b'); CHECK(is("abc") && q.caret == 2, "L, then a letter in between"); tap(DM_BTN_R); tap(DM_BTN_R); CHECK(q.caret == 3, "R stops at the end"); tap(DM_BTN_Y); CHECK(is("abc "), "Y is a space");
    // B at the start of a text: nothing to delete, and it is no cancel
    osk_caret(&q, -9); CHECK(tap(DM_BTN_B) == OSK_OPEN && is("abc "), "B before the first letter does nothing");
    // The shortest text
    open_at(NULL, 0, 10, 2, 0, still); CHECK(tap(DM_BTN_PLUS) == OSK_OPEN && q.note == OSK_NOTE_SHORT, "too short for Done"); tap(DM_BTN_A); CHECK(!q.note && !osk_can_ok(&q), "typing takes the note away"); osk_press(&q, kind(OSK_DONE)); CHECK(q.phase == OSK_OPEN, "the key neither");
    osk_insert(&q, 'x'); CHECK(tap(DM_BTN_PLUS) == OSK_IDLE && q.ok && is("gx"), "long enough"); open_at(NULL, 0, 10, 2, 0, still); osk_insert(&q, 0x1F600); CHECK(osk_can_ok(&q), "the minimum counts units, as the game does");
    open_at(NULL, 0, 3, 9, 0, still); CHECK(q.min == 3, "a minimum past the maximum can still be met"); open_at(NULL, 0, 3, -1, 0, still); CHECK(!q.min && tap(DM_BTN_PLUS) == OSK_IDLE && q.ok && is(""), "no minimum: an empty text is an answer");
}
static void t_repeat(void) {
    const int32_t right[4] = {F, 0, 0, 0}; int f0;
    fresh(); f0 = q.focus; at(0, right); CHECK(q.focus == f0 + 1, "the stick moves at once"); double t0 = now; while (q.focus == f0 + 1 && now - t0 < 2) at(0, right);
    CHECK(now - t0 >= HN_DELAY_S - 1e-9 && now - t0 < HN_DELAY_S + 0.017, "again after 0.35 s (%.3f)", now - t0);
    t0 = now; f0 = 0; uint32_t rev = q.rev; while (now - t0 < 0.75 - 1e-9) { at(0, right); if (q.rev != rev) { f0++; rev = q.rev; } } CHECK(f0 >= 9 && f0 <= 11, "then every 0.075 s (%d times in 0.75 s)", f0);
    fresh(); at(0, right); f0 = q.focus; now += 5; at(0, right); CHECK(q.focus == f0 + 1, "a late step repeats once, not for all the time it missed"); f0 = q.focus; at(0, right); CHECK(q.focus == f0, "nor right after");
    // The stick: from half way on, until back within 30 %, and a diagonal keeps its direction
    fresh(); f0 = q.focus; at(0, (int32_t[]){F * 4 / 10, 0, 0, 0}); CHECK(q.focus == f0, "40 %% is not a push"); at(0, (int32_t[]){F * 6 / 10, 0, 0, 0}); at(0, (int32_t[]){F * 4 / 10, 0, 0, 0}); at(0, (int32_t[]){F * 6 / 10, 0, 0, 0}); CHECK(q.focus == f0 + 1, "wavering about half way moves once");
    at(0, still); at(0, (int32_t[]){F * 6 / 10, 0, 0, 0}); CHECK(q.focus == f0 + 2, "let go and pushed: again"); at(0, (int32_t[]){F * 6 / 10, F * 7 / 10, 0, 0}); CHECK(q.focus == f0 + 2, "a diagonal keeps to right"); at(0, (int32_t[]){F * 3 / 10, F * 9 / 10, 0, 0}); CHECK(osk_key_at(q.focus).row == 1, "clearly up: up");
    fresh(); f0 = q.focus; at(0, (int32_t[]){0, 0, F, F}); CHECK(q.focus == f0, "the right stick does nothing");
    for (int d = 0; d < 4; d++) { static const int32_t s[4][4] = {{-F}, {0, F}, {F}, {0, -F}}; static const int to[4] = {-1, -OSK_COLS, 1, OSK_COLS}; fresh(); f0 = q.focus; at(0, s[d]); CHECK(q.focus == f0 + to[d], "stick direction %d", d); fresh(); at((uint64_t)DM_BTN_LEFT << d, still); CHECK(q.focus == (d % 2 ? f0 + to[d] : f0), "d-pad direction %d", d); }
    // Buttons
    fresh(); hold(DM_BTN_A, still, 1000); CHECK(q.len >= 9 && q.len <= 10, "a held A repeats the letter (%d in 1 s)", q.len);
    at(0, still); int n = q.len; at(DM_BTN_A, still); at(DM_BTN_A, right); hold(DM_BTN_A, right, 1000); CHECK(q.len == n + 1, "but does not run over the keys with the direction held");
    hold(0, still, 50); hold(DM_BTN_B, still, 3000); CHECK(q.phase == OSK_OPEN && !q.len, "a held B empties the text and stops there"); at(0, still); CHECK(tap(DM_BTN_B) == OSK_IDLE && !q.ok, "a new B on the empty text cancels");
    fresh(); go(kind(OSK_SHIFT)); hold(DM_BTN_A, still, 1000); CHECK(q.shift == 1, "a held A does not repeat Shift"); fresh(); go(kind(OSK_SYMBOLS)); hold(DM_BTN_A, still, 1000); CHECK(q.symbols == 1, "nor Symbols");
    open_at(NULL, 0, 5, 3, 0, still); at(0, still); at(DM_BTN_PLUS, still); osk_insert(&q, 'a'); osk_insert(&q, 'b'); osk_insert(&q, 'c'); hold(DM_BTN_PLUS, still, 2000); CHECK(q.phase == OSK_OPEN, "+ never repeats: held from too short a text it does not finish a longer one"); at(0, still); CHECK(tap(DM_BTN_PLUS) == OSK_IDLE && q.ok, "a new + does");
    open_at(NULL, 0, 5, 3, 0, still); at(0, still); osk_insert(&q, 'a'); go(kind(OSK_DONE)); at(DM_BTN_A, still); osk_insert(&q, 'b'); osk_insert(&q, 'c'); hold(DM_BTN_A, still, 2000); CHECK(q.phase == OSK_OPEN, "nor A on Done");
}
static void t_together(void) {
    fresh(); osk_insert(&q, 'x'); tap(DM_BTN_A | DM_BTN_B); CHECK(is(""), "A and B: only B"); CHECK(tap(DM_BTN_A | DM_BTN_B) == OSK_IDLE && !q.ok, "on an empty text that is cancel");
    fresh(); osk_insert(&q, 'x'); CHECK(tap(DM_BTN_PLUS | DM_BTN_MINUS) == OSK_IDLE && !q.ok, "+ and -: cancel"); fresh(); osk_insert(&q, 'x'); CHECK(tap(DM_BTN_PLUS | DM_BTN_B) == OSK_OPEN && is(""), "+ and B: B");
    fresh(); at(DM_BTN_A, (int32_t[4]){F}); at(0, still); CHECK(is("h"), "a direction and A: the key it moves to"); at(DM_BTN_A, still); at(DM_BTN_A | DM_BTN_B, still); CHECK(is("h") && q.nav.rep == DM_BTN_B, "B while A is held deletes that letter");
    fresh(); osk_insert(&q, 'x'); CHECK(tap(DM_BTN_MINUS) == OSK_IDLE && !q.ok, "- cancels, text or not");
}
static void t_held(void) {
    const int32_t left[4] = {-F, 0, 0, 0}, rs[4] = {0, 0, 0, F};
    open_at(NULL, 0, 0, 0, DM_BTN_A | DM_BTN_PLUS | DM_BTN_LEFT, left); int f0 = q.focus; hold(DM_BTN_A | DM_BTN_PLUS | DM_BTN_LEFT, left, 3000); CHECK(q.phase == OSK_OPEN && !q.len && q.focus == f0, "everything held as it opens does nothing, however long");
    at(DM_BTN_PLUS, left); at(DM_BTN_A | DM_BTN_PLUS, left); CHECK(is("g"), "A let go and pressed counts, with + still held"); hold(DM_BTN_PLUS, still, 50); at(0, left); CHECK(q.focus == f0 - 1, "the stick after it was back");
    at(0, still); CHECK(tap(DM_BTN_PLUS) == OSK_IDLE && q.ok, "and + too");
    // Closing: the game waits for every button and both sticks
    fresh(); at(DM_BTN_PLUS, still); CHECK(q.phase == OSK_SETTLE && q.ok, "answered with the press"); CHECK(hold(DM_BTN_PLUS, still, 500) == OSK_SETTLE, "+ still down"); CHECK(at(DM_BTN_ZR, still) == OSK_SETTLE && at(0, rs) == OSK_SETTLE && at(0, left) == OSK_SETTLE, "another button, either stick"); CHECK(at(0, still) == OSK_IDLE, "all back: over");
    CHECK(at(DM_BTN_A, still) == OSK_IDLE, "and nothing opens it"); fresh(); at(DM_BTN_MINUS, still); osk_press(&q, 0); osk_insert(&q, 'x'); osk_close(&q, 1); osk_ok(&q); CHECK(q.phase == OSK_SETTLE && !q.ok && !q.len, "once answered nothing changes the answer");
    open_at(NULL, 0, 0, 0, DM_BTN_MINUS, still); CHECK(at(DM_BTN_MINUS, still) == OSK_OPEN, "opened again at once: the button of before is not its");
    // After the quit prompt what is held then does not count (front_mac.m ui_step)
    fresh(); osk_insert(&q, 'x'); osk_mask(&q, DM_BTN_B, left); hold(DM_BTN_B, left, 1000); CHECK(is("x"), "held across the quit prompt"); at(0, still); tap(DM_BTN_B); CHECK(is(""), "a new press counts");
    // The controller drops in mid-press, another one or the same goes on
    fresh(); at(DM_BTN_A, left); int n = q.len; f0 = q.focus; hold(0, still, 3000); CHECK(q.len == n && q.focus == f0 && q.phase == OSK_OPEN, "a controller that drops leaves text and keyboard as they are, nothing repeats"); tap(DM_BTN_A); CHECK(q.len == n + 1, "and the next one types on");
}
// A button that stays down or a stick that stays out on any controller keeps the game from its input for HN_SETTLE_S, not for good; let go before that, it is over at once
static void t_stuck(void) {
    static const struct { uint64_t b; int32_t a[4]; } stuck[] = {{DM_BTN_PLUS, {0}}, {DM_BTN_ZL, {0}}, {0, {F}}, {0, {0, 0, 0, -F}}, {0, {F * 4 / 10}}, {DM_BTN_A | DM_BTN_X, {-F, F, F, -F}}};
    for (int i = 0; i < 6; i++) {
        fresh(); osk_close(&q, 1); double t0 = now + TICK_MS / 1000.0; int early = 1; while (now - t0 < HN_SETTLE_S - 0.02) early &= at(stuck[i].b, stuck[i].a) == OSK_SETTLE;
        CHECK(early, "stuck %d: not before 2 s", i); hold(stuck[i].b, stuck[i].a, 48); CHECK(q.phase == OSK_IDLE && q.ok, "stuck %d: over after 2 s, the answer kept", i);
        open_at(NULL, 0, 0, 0, stuck[i].b, stuck[i].a); hold(stuck[i].b, stuck[i].a, 3000); CHECK(q.phase == OSK_OPEN && !q.len, "stuck %d: opened again it does nothing", i);
        osk_close(&q, 0); CHECK(hold(stuck[i].b, stuck[i].a, 1900) == OSK_SETTLE, "stuck %d: the second time has 2 s of its own", i); CHECK(hold(stuck[i].b, stuck[i].a, 200) == OSK_IDLE && !q.ok, "stuck %d: and ends too", i);
    }
    fresh(); at(DM_BTN_PLUS, still); CHECK(at(0, still) == OSK_IDLE, "let go at the next step: over at once"); fresh(); at(DM_BTN_PLUS, still); hold(DM_BTN_PLUS, still, 1500); CHECK(q.phase == OSK_SETTLE && at(0, still) == OSK_IDLE, "let go after 1.5 s: at once too");
}
int main(void) {
    t_stuck(); t_grid(); t_shift(); t_click(); t_delete(); t_dpad(); t_text(); t_repeat(); t_together(); t_held();
    printf("t_swkbd_osk: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
