// Check the Mac presentation policies (../front_mac_present.h): the layer's opacity (GitHub issue #1821) and the screen's mode in fullscreen.
#include "../front_mac_present.h"
#include <stdio.h>
#include <string.h>

static int checks, fails;
#define CHECK(c, msg) do { checks++; if (!(c)) { fails++; fprintf(stderr, "FAIL: %s (line %d)\n", msg, __LINE__); } } while (0)

// The start of the game in full screen, played through with made-up screens and a macOS that answers as told: the start's own rules decide, this only does what they say
typedef struct {
    front_mac_start s; double now; int screen, full, pending; double answers_at;   // pending: 1 into full screen, 2 out of it
    front_mac_screen_info list[4]; int n;
    int refuse, silent;             // macOS refuses the next so many requests; or does not answer them
    int active, behind, bluetooth; double screens_at; int enters, leaves, moves; double entered_at;
} world;
static void world_step(world *w) {
    for (;;) {
        int best = front_mac_best_screen(w->list, w->n);
        front_mac_start_seen n = {.now = w->now, .fullscreen = w->full, .ready = w->active, .bluetooth = w->bluetooth, .on_it = best < 0 || (int)w->list[best].display_id == w->screen, .screens_at = w->screens_at, .at = (uint32_t)w->screen, .there = 0};
        for (int i = 0; i < w->n; i++) n.there |= w->list[i].display_id == w->s.full_on;
        int todo = front_mac_start_step(&w->s, &n);
        if (todo == FRONT_START_MOVE) { w->moves++; w->screen = (int)w->list[best].display_id; continue; }
        if (todo == FRONT_START_WAIT) return;
        if (todo == FRONT_START_ENTER) w->enters++; else w->leaves++;
        if (w->silent > 0) { w->silent--; return; }
        if (todo == FRONT_START_ENTER && w->refuse > 0) { w->refuse--; front_mac_start_told(&w->s, FRONT_START_REFUSED, w->now); return; }
        front_mac_start_told(&w->s, todo == FRONT_START_ENTER ? FRONT_START_WILL_ENTER : FRONT_START_WILL_EXIT, w->now);
        w->pending = todo == FRONT_START_ENTER ? 1 : 2; w->answers_at = w->now + 0.7; return;
    }
}
static void world_run(world *w, double until) {
    for (; w->now < until; w->now += 0.25) {
        if (w->pending && w->now >= w->answers_at) {
            w->full = w->pending == 1; w->pending = 0; if (w->full) w->entered_at = w->now;
            front_mac_start_told(&w->s, w->full ? FRONT_START_ENTERED : FRONT_START_EXITED, w->now);
        }
        world_step(w);
    }
}
#define MAC {.display_id = 1, .name = "Built-in Retina Display", .builtin = 1, .placed = 1, .mm_w = 344, .mm_h = 222, .px = 3456.0 * 2234}
#define DELL {.display_id = 4, .name = "DELL S2725QS", .placed = 1, .mm_w = 598, .mm_h = 341, .px = 3840.0 * 2160}
#define TV {.display_id = 7, .name = "Q70A", .placed = 1, .mm_w = 1439, .mm_h = 809, .px = 3840.0 * 2160}
static void test_best_screen(void) {
    #define BEST(...) ({ front_mac_screen_info l[] = {__VA_ARGS__}; front_mac_best_screen(l, (int)(sizeof l / sizeof *l)); })
    front_mac_screen_info mac = MAC, dell = DELL, tv = TV;
    CHECK(BEST(mac) == -1, "the Mac alone: as macOS places it");
    CHECK(BEST(mac, tv) == 1 && BEST(tv, mac) == 0 && BEST(dell) == 0, "the external screen, wherever it stands in the list");
    CHECK(BEST(mac, dell, tv) == 2 && BEST(mac, tv, dell) == 1, "of two external screens with the same pixels the larger one");
    front_mac_screen_info made_up = tv; made_up.placed = 0;
    CHECK(BEST(mac, made_up) == -1 && BEST(mac, made_up, dell) == 2, "AirPlay and made-up screens do not count");
    made_up = tv; made_up.standin = 1; CHECK(BEST(made_up) == -1, "nor the stand-in macOS makes when no screen is left");
    front_mac_screen_info copy = tv; copy.mirrored = 1; CHECK(BEST(copy) == -1 && BEST(copy, dell) == 1, "nor a mirror");
    front_mac_screen_info silent = tv; silent.mm_w = silent.mm_h = 0; silent.px = 1920.0 * 1080; CHECK(BEST(silent, dell) == 1 && BEST(dell, silent) == 0, "one that does not say its size: by its pixels");
    CHECK(front_mac_best_screen(NULL, 0) == -1, "no screen at all");
}
static void test_start(void) {
    world w;
    #define WORLD(...) do { w = (world){__VA_ARGS__}; w.s.begun = w.now = 100; w.active = !w.behind; if (!w.screen) w.screen = 1; } while (0)
    WORLD(.list = {MAC}, .n = 1); world_run(&w, 140);
    CHECK(w.full && w.screen == 1 && w.enters == 1 && !w.moves && !w.leaves && w.s.over, "the Mac alone: full screen at once, as before");
    WORLD(.list = {MAC, TV}, .n = 2, .screen = 7); world_run(&w, 140);
    CHECK(w.full && w.screen == 7 && w.enters == 1 && !w.moves && !w.leaves, "the TV there from the start: straight into full screen on it");
    // The TV is reported late: before full screen, in the middle of going there, and seconds after
    static const double late[] = {0.1, 0.5, 6, 19};
    for (int i = 0; i < 4; i++) {
        WORLD(.list = {MAC}, .n = 1, .behind = !i); world_run(&w, 100 + late[i]); w.list[1] = (front_mac_screen_info)TV; w.n = 2; w.active = 1; world_run(&w, 140);
        CHECK(w.full && w.screen == 7 && w.moves == 1 && w.leaves == (i > 0), "a screen reported late in the first seconds: over to it, full screen again");
    }
    WORLD(.list = {MAC}, .n = 1); world_run(&w, 121); w.list[1] = (front_mac_screen_info)TV; w.n = 2; world_run(&w, 160);
    CHECK(w.full && w.screen == 1 && !w.leaves && !w.moves, "a screen that comes after the first seconds: the game stays where it is");
    // He moves it to the Mac himself, or out of full screen, or drags it: never again anything
    WORLD(.list = {MAC, TV}, .n = 2, .screen = 7); world_run(&w, 103);
    front_mac_start_told(&w.s, FRONT_START_WILL_EXIT, w.now); w.full = 0; front_mac_start_told(&w.s, FRONT_START_EXITED, w.now); w.screen = 1; world_run(&w, 160);
    CHECK(!w.full && w.screen == 1 && w.enters == 1 && !w.moves, "taken out of full screen or to the Mac by the player: never pulled back");
    WORLD(.list = {MAC, TV}, .n = 2, .screen = 7, .refuse = 1000); world_run(&w, 100.3); front_mac_start_told(&w.s, FRONT_START_TOUCHED, w.now); int tries = w.enters; w.refuse = 0; w.screen = 1; world_run(&w, 160);
    CHECK(!w.full && w.screen == 1 && w.enters == tries && !w.moves, "a window he has moved stays there, and stays a window");
    // The TV goes: macOS puts the window on the screen that is left, and it stays there
    WORLD(.list = {MAC, TV}, .n = 2, .screen = 7); world_run(&w, 130); w.n = 1; w.screen = 1; world_run(&w, 140); w.n = 2; world_run(&w, 160);
    CHECK(w.screen == 1 && !w.moves && !w.leaves && w.enters == 1, "a screen switched off later, and on again: nothing is asked");
    // Not before macOS is ready, and Bluetooth's question first, for 5 s at most
    WORLD(.list = {MAC}, .n = 1, .behind = 1); world_run(&w, 108); CHECK(!w.enters, "not while another app is in front"); w.active = 1; world_run(&w, 110); CHECK(w.full, "and as soon as it is not");
    WORLD(.list = {MAC}, .n = 1, .bluetooth = 1); world_run(&w, 104.9); CHECK(!w.enters, "macOS's Bluetooth question first"); world_run(&w, 107); CHECK(w.full, "full screen without an answer after 5 s");
    WORLD(.list = {MAC}, .n = 1, .refuse = 1); world_run(&w, 101.5); CHECK(w.full && w.enters == 2, "refused once: asked again at once");
    // Refused more often, or not answered at all
    WORLD(.list = {MAC, TV}, .n = 2, .screen = 7, .refuse = 5); world_run(&w, 119); CHECK(w.full && w.screen == 7 && w.enters == 6, "refused five times: full screen all the same");
    WORLD(.list = {MAC}, .n = 1, .silent = 3); world_run(&w, 119); CHECK(w.full && w.enters == 4, "three requests macOS never answered: full screen all the same");
    WORLD(.list = {MAC}, .n = 1, .refuse = 1000); world_run(&w, 200); tries = w.enters; CHECK(!w.full && tries >= 5 && tries <= 10, "always refused: a few tries, not hundreds"); w.refuse = 0; world_run(&w, 300); CHECK(w.enters == tries, "and none after the first 20 seconds");
    // Not in front for longer than the first seconds (macOS's Bluetooth question): they count from when it is
    for (int i = 0; i < 3; i++) {
        WORLD(.list = {MAC, TV}, .n = 2, .screen = 7, .behind = i < 2, .bluetooth = i == 0, .refuse = i == 2); if (i == 2) { world_run(&w, 100.1); w.active = 0; } world_run(&w, 190); CHECK(!w.full, "not while something else is in front"); w.active = 1; w.bluetooth = 0; world_run(&w, 195);
        CHECK(w.full && w.screen == 7, "in front after 90 s, by a click on the question, or refused before: full screen all the same"); tries = w.enters; world_run(&w, 260); CHECK(w.s.over && w.enters == tries, "and 20 s after that it is over");
    }
    // A question about another program is in front as the game opens: the game brings itself there at most once, and only while nothing else has been in front
    #define FRONT(until, who) ({ int f_ = 0; w.active = (who) == FRONT_GAME; for (; w.now < (until); w.now += 0.25) { if (w.pending && w.now >= w.answers_at) world_run(&w, w.now + 0.1); if (front_mac_start_fetch(&w.s, w.now, who, w.full)) f_++; world_step(&w); } f_; })
    #define OPENS() WORLD(.list = {TV}, .n = 1, .screen = 7, .behind = 1)
    OPENS(); CHECK(FRONT(104.9, FRONT_QUESTION) == 0 && FRONT(105.3, FRONT_QUESTION) == 1 && !w.full, "the question stays: after five seconds the game is brought to the front"); CHECK(FRONT(108, FRONT_GAME) == 0 && w.full && w.enters == 1, "and is full screen"); CHECK(!FRONT(200, FRONT_QUESTION) && !FRONT(210, FRONT_NOBODY), "once");
    OPENS(); CHECK(!FRONT(103, FRONT_QUESTION) && !FRONT(103.9, FRONT_NOBODY) && FRONT(105, FRONT_NOBODY) == 1 && !FRONT(108, FRONT_GAME) && w.full, "the question is answered and nobody has the front: brought there, full screen");
    OPENS(); CHECK(!FRONT(103, FRONT_QUESTION) && !FRONT(106, FRONT_GAME) && w.full && w.enters == 1, "answered, and macOS gives the game the front itself: full screen"); CHECK(!FRONT(120, FRONT_QUESTION) && !FRONT(400, FRONT_NOBODY), "after full screen it never brings itself to the front");
    OPENS(); CHECK(!FRONT(103, FRONT_QUESTION) && !FRONT(403, FRONT_OTHER) && !FRONT(500, FRONT_NOBODY) && !FRONT(600, FRONT_QUESTION), "answered, then five minutes in another game, then something else: never"); CHECK(!FRONT(603, FRONT_GAME) && w.full, "he goes to Smash himself: full screen, as ever");
    OPENS(); CHECK(!FRONT(100.25, FRONT_OTHER) && !FRONT(200, FRONT_QUESTION), "another program in front before the question: never");
    OPENS(); CHECK(!FRONT(102, FRONT_QUESTION), "(open)"); w.now += 0.25; CHECK(!FRONT(102.4, FRONT_GAME), "(in front for a moment)"); w.active = 0; front_mac_start_fetch(&w.s, 105.5, FRONT_GAME, 0); CHECK(!front_mac_start_fetch(&w.s, 106, FRONT_NOBODY, 0) && !front_mac_start_fetch(&w.s, 120, FRONT_QUESTION, 0), "three seconds after the question has gone the chance is over");
    OPENS(); front_mac_start_told(&w.s, FRONT_START_TOUCHED, w.now); CHECK(!FRONT(300, FRONT_QUESTION), "nor once he has moved the window himself");
    WORLD(.list = {MAC}, .n = 1, .behind = 1); world_run(&w, 150); front_mac_start_told(&w.s, FRONT_START_TOUCHED, w.now); w.active = 1; world_run(&w, 190); CHECK(!w.full && !w.enters, "a window he touches while it waits stays a window");
    #define SCREENS(count) (w.n = (count), w.screens_at = w.now)
    // The TV comes while he is in another app: full screen is not left behind his back
    WORLD(.list = {MAC, TV}, .n = 1); world_run(&w, 105); w.active = 0; SCREENS(2); world_run(&w, 112); CHECK(w.full && !w.leaves, "in another app: Smash stays in full screen"); w.active = 1; world_run(&w, 119); CHECK(w.full && w.screen == 7 && w.leaves == 1, "back in it: over to the TV");
    // The TV drops out once more while it connects
    WORLD(.list = {MAC, TV}, .n = 1); world_run(&w, 105); SCREENS(2); world_run(&w, 105.5); SCREENS(1); world_run(&w, 107); SCREENS(2); world_run(&w, 119); CHECK(w.full && w.screen == 7 && w.leaves == 1, "a TV that flickers: over to it once it stands");
    WORLD(.list = {MAC, TV}, .n = 1); world_run(&w, 119.5); SCREENS(2); world_run(&w, 140); CHECK(w.full && w.screen == 7 && w.leaves == 1, "one that comes at the very end is still taken");
    // Full screen, and he drags it to the Mac in Mission Control
    WORLD(.list = {MAC, TV}, .n = 2, .screen = 7); world_run(&w, 105); w.screen = 1; world_run(&w, 160); CHECK(w.full && w.screen == 1 && !w.leaves, "in full screen taken to the Mac by the player: never pulled back");
    // The Mac's own screen comes on, or goes off and on, while the TV is there all the time; he takes Smash to the Mac soon after
    for (int i = 0; i < 8; i++) {
        static const double after[] = {0.25, 0.75, 1.5, 2, 2.75, 3.5, 6, 9}; WORLD(.list = {TV, MAC}, .n = 1, .screen = 7); world_run(&w, 105); SCREENS(2); world_run(&w, 105 + after[i]); w.screen = 1; world_run(&w, 160);
        CHECK(w.full && w.screen == 1 && !w.leaves && w.enters == 1, "taken to the Mac soon after its screen came on: never pulled back");
    }
    // The same move by macOS, as the TV goes: told before or after the screens
    WORLD(.list = {MAC, TV}, .n = 2, .screen = 7); world_run(&w, 105); w.screen = 1; world_run(&w, 105.5); SCREENS(1); world_run(&w, 109); CHECK(!w.s.over && !w.leaves, "the window is moved half a second before the TV is gone: that was macOS"); SCREENS(2); world_run(&w, 119); CHECK(w.full && w.screen == 7 && w.leaves == 1, "and back on it when it comes again");
    for (int late_word = 0; late_word < 2; late_word++) {
        WORLD(.list = {MAC, TV}, .n = 2, .screen = 7); world_run(&w, 105); SCREENS(1); if (late_word) world_run(&w, 106); w.screen = 1; world_run(&w, 109); CHECK(!w.s.over && !w.leaves, "the TV goes: that was macOS"); SCREENS(2); world_run(&w, 119); CHECK(w.full && w.screen == 7 && w.leaves == 1, "and back on it when it comes again");
    }
    WORLD(.list = {MAC}, .n = 1, .refuse = 3); world_run(&w, 100.6); front_mac_start_told(&w.s, FRONT_START_TOUCHED, w.now); tries = w.enters; world_run(&w, 160); CHECK(!w.full && w.enters == tries, "none after he has touched the window");
}

int main(void) {
    CHECK(front_mac_drawable_scale(1, 1, 5120, 2880, 3840, 2160) == 0.75, "scaled 4K desktop -> 4K fullscreen");
    CHECK(front_mac_drawable_scale(0, 1, 5120, 2880, 3840, 2160) == 1, "window keeps its backing size");
    CHECK(front_mac_drawable_scale(1, 0, 3840, 2160, 1920, 1080) == 1, "1x non-HiDPI mode keeps its backing size");
    CHECK(front_mac_drawable_scale(1, 1, 5120, 2880, 5120, 2880) == 1, "native 5K stays 5K");
    CHECK(front_mac_drawable_scale(1, 1, 2560, 1440, 3840, 2160) == 1, "smaller backing stays smaller");
    CHECK(front_mac_drawable_scale(1, 1, 5120, 2880, 0, 0) == 1, "unknown native size keeps backing");
    CHECK(front_mac_drawable_scale(1, 1, 5120, 2800, 3840, 2160) == 0.75, "shorter view fits by width");
    CHECK(front_mac_drawable_scale(1, 1, 2800, 5120, 2160, 3840) == 0.75, "portrait view fits by height");

    // Environment variable parsing
    CHECK(front_mac_composited_mode(NULL) == FRONT_MAC_COMP_AUTO, "NULL -> auto");
    CHECK(front_mac_composited_mode("") == FRONT_MAC_COMP_AUTO, "empty -> auto");
    CHECK(front_mac_composited_mode("auto") == FRONT_MAC_COMP_AUTO, "auto -> auto");
    CHECK(front_mac_composited_mode("0") == FRONT_MAC_COMP_OFF, "0 -> forced opaque");
    CHECK(front_mac_composited_mode("1") == FRONT_MAC_COMP_ON, "1 -> forced non-opaque");
    CHECK(front_mac_composited_mode("2") == FRONT_MAC_COMP_ON, "nonzero -> forced non-opaque");
    CHECK(front_mac_composited_mode("bogus") == FRONT_MAC_COMP_AUTO, "invalid -> auto");

    // Auto mode: non-opaque only in native fullscreen on a mirrored or an external display
    for (int mir = 0; mir <= 1; mir++)
        for (int bi = 0; bi <= 1; bi++)
            CHECK(front_mac_layer_opaque(FRONT_MAC_COMP_AUTO, 0, mir, bi) == 1, "auto window -> opaque on every display");
    CHECK(front_mac_layer_opaque(FRONT_MAC_COMP_AUTO, 1, 0, 1) == 1, "auto fullscreen built-in -> opaque");
    CHECK(front_mac_layer_opaque(FRONT_MAC_COMP_AUTO, 1, 0, 0) == 0, "auto fullscreen external -> non-opaque");
    CHECK(front_mac_layer_opaque(FRONT_MAC_COMP_AUTO, 1, 1, 1) == 0, "auto fullscreen mirrored built-in -> non-opaque");
    CHECK(front_mac_layer_opaque(FRONT_MAC_COMP_AUTO, 1, 1, 0) == 0, "auto fullscreen mirrored external -> non-opaque");

    // Forced overrides apply in every display and window state
    for (int fs = 0; fs <= 1; fs++) {
        for (int mir = 0; mir <= 1; mir++) {
            for (int bi = 0; bi <= 1; bi++) {
                CHECK(front_mac_layer_opaque(FRONT_MAC_COMP_ON, fs, mir, bi) == 0, "DM_MAC_COMPOSITED=1 -> always non-opaque");
                CHECK(front_mac_layer_opaque(FRONT_MAC_COMP_OFF, fs, mir, bi) == 1, "DM_MAC_COMPOSITED=0 -> always opaque");
            }
        }
    }

    // Reason strings
    CHECK(!strcmp(front_mac_layer_opaque_why(FRONT_MAC_COMP_ON, 0, 0, 1), "DM_MAC_COMPOSITED=1"), "why ON");
    CHECK(!strcmp(front_mac_layer_opaque_why(FRONT_MAC_COMP_OFF, 1, 1, 0), "DM_MAC_COMPOSITED=0"), "why OFF");
    CHECK(!strcmp(front_mac_layer_opaque_why(FRONT_MAC_COMP_AUTO, 0, 1, 0), "window"), "why window");
    CHECK(!strcmp(front_mac_layer_opaque_why(FRONT_MAC_COMP_AUTO, 1, 0, 1), "fullscreen on the built-in display"), "why fullscreen built-in");
    CHECK(!strcmp(front_mac_layer_opaque_why(FRONT_MAC_COMP_AUTO, 1, 0, 0), "fullscreen on an external display"), "why fullscreen external");
    CHECK(!strcmp(front_mac_layer_opaque_why(FRONT_MAC_COMP_AUTO, 1, 1, 0), "fullscreen on a mirrored display"), "why fullscreen mirrored external");
    CHECK(!strcmp(front_mac_layer_opaque_why(FRONT_MAC_COMP_AUTO, 1, 1, 1), "fullscreen on a mirrored display"), "why fullscreen mirrored built-in");

    // DM_SCREEN_MATCH parsing
    CHECK(front_mac_screen_match_mode(NULL) == FRONT_MAC_MATCH_AUTO, "unset -> auto");
    CHECK(front_mac_screen_match_mode("0") == FRONT_MAC_MATCH_OFF, "0 -> keeps every mode");
    CHECK(front_mac_screen_match_mode("1") == FRONT_MAC_MATCH_FIXED, "1 -> fixed-rate mode for variable-refresh screens too");
    CHECK(front_mac_screen_match_mode("") == FRONT_MAC_MATCH_AUTO, "empty -> auto");
    CHECK(front_mac_screen_match_mode("2") == FRONT_MAC_MATCH_AUTO, "other -> auto");

    // A variable-refresh mode is kept only by default, for 30/60 Hz requests, where the 120 Hz link paces it and no fixed >=120 Hz candidate exists
    CHECK(front_mac_keep_vrr(FRONT_MAC_MATCH_AUTO, 1, 60, 60, 1) == 1, "auto, VRR, 60 Hz req, fixed 60 candidate, 120 Hz link -> kept");
    CHECK(front_mac_keep_vrr(FRONT_MAC_MATCH_AUTO, 1, 30, 60, 1) == 1, "auto, VRR, 30 Hz req, fixed 60 candidate, 120 Hz link -> kept");
    CHECK(front_mac_keep_vrr(FRONT_MAC_MATCH_AUTO, 1, 60, 0, 1) == 1, "auto, VRR, 60 Hz req, no fixed candidate, 120 Hz link -> kept");
    CHECK(front_mac_keep_vrr(FRONT_MAC_MATCH_AUTO, 1, 60, 120, 1) == 0, "240 Hz VRR with fixed 120 Hz candidate -> switches to fixed 120 Hz");
    CHECK(front_mac_keep_vrr(FRONT_MAC_MATCH_AUTO, 1, 30, 120, 1) == 0, "240 Hz VRR at 30 Hz req with fixed 120 Hz candidate -> switches to fixed 120 Hz");
    CHECK(front_mac_keep_vrr(FRONT_MAC_MATCH_AUTO, 1, 120, 60, 1) == 0, "120 Hz req -> handled by fixed/VRR mode search");
    CHECK(front_mac_keep_vrr(FRONT_MAC_MATCH_FIXED, 1, 60, 60, 1) == 0, "DM_SCREEN_MATCH=1 -> switches to fixed-rate mode");
    CHECK(front_mac_keep_vrr(FRONT_MAC_MATCH_FIXED, 1, 30, 60, 1) == 0, "DM_SCREEN_MATCH=1 at 30 Hz req -> switches to fixed-rate mode");
    CHECK(front_mac_keep_vrr(FRONT_MAC_MATCH_AUTO, 0, 60, 60, 1) == 0, "fixed-rate mode -> not kept as VRR");
    CHECK(front_mac_keep_vrr(FRONT_MAC_MATCH_AUTO, 1, 60, 60, 0) == 0, "no 120 Hz link (144 Hz or DM_PRESENT_LINK set) -> switches to fixed-rate mode");
    CHECK(front_mac_keep_vrr(FRONT_MAC_MATCH_AUTO, 1, 0, 60, 1) == 0, "zero request -> not kept");

    // DM_WINDOW_TOP parsing and startup DM_FULLSCREEN suppression
    CHECK(front_mac_window_top(NULL) == FRONT_MAC_TOP_OFF, "DM_WINDOW_TOP unset -> off");
    CHECK(front_mac_window_top("") == FRONT_MAC_TOP_OFF, "DM_WINDOW_TOP empty -> off");
    CHECK(front_mac_window_top("0") == FRONT_MAC_TOP_OFF, "DM_WINDOW_TOP=0 -> off");
    CHECK(front_mac_window_top("bogus") == FRONT_MAC_TOP_OFF, "DM_WINDOW_TOP non-numeric -> off");
    CHECK(front_mac_window_top("spaces1") == FRONT_MAC_TOP_OFF, "DM_WINDOW_TOP prefix of spaces -> off");
    CHECK(front_mac_window_top("1") == FRONT_MAC_TOP_FLOAT, "DM_WINDOW_TOP=1 -> floating level only");
    CHECK(front_mac_window_top("2") == FRONT_MAC_TOP_FLOAT, "DM_WINDOW_TOP nonzero -> floating level only");
    CHECK(front_mac_window_top("spaces") == FRONT_MAC_TOP_SPACES, "DM_WINDOW_TOP=spaces -> on every Space");

    CHECK(front_mac_want_fullscreen(NULL, FRONT_MAC_TOP_OFF) == 0, "DM_FULLSCREEN unset -> window");
    CHECK(front_mac_want_fullscreen("0", FRONT_MAC_TOP_OFF) == 0, "DM_FULLSCREEN=0 -> window");
    CHECK(front_mac_want_fullscreen("1", FRONT_MAC_TOP_OFF) == 1, "DM_FULLSCREEN=1 without top -> fullscreen");
    CHECK(front_mac_want_fullscreen("yes", FRONT_MAC_TOP_OFF) == 1, "DM_FULLSCREEN non-zero string without top -> fullscreen");
    CHECK(front_mac_want_fullscreen("1", FRONT_MAC_TOP_FLOAT) == 1, "DM_WINDOW_TOP=1 keeps startup DM_FULLSCREEN=1");
    CHECK(front_mac_want_fullscreen("0", FRONT_MAC_TOP_FLOAT) == 0, "DM_WINDOW_TOP=1 with DM_FULLSCREEN=0 -> window");
    CHECK(front_mac_want_fullscreen("1", FRONT_MAC_TOP_SPACES) == 0, "DM_WINDOW_TOP=spaces suppresses startup DM_FULLSCREEN=1");
    CHECK(front_mac_want_fullscreen("yes", FRONT_MAC_TOP_SPACES) == 0, "DM_WINDOW_TOP=spaces suppresses any startup DM_FULLSCREEN");

    // DM_SCREEN selection: all-ASCII digits = CGDirectDisplayID (NSScreenNumber), #<n> = 0-based index, else case-insensitive substring
    const front_mac_screen_info screens[] = {
        {1u, "Built-in Retina Display"},
        {3u, "DELL S2725QC"},
        {69734662u, "Studio Display #3"},
        {0u, NULL},
    };
    const int nscreens = (int)(sizeof screens / sizeof screens[0]);
    CHECK(front_mac_pick_screen(NULL, screens, nscreens) == -1, "DM_SCREEN unset -> none");
    CHECK(front_mac_pick_screen("", screens, nscreens) == -1, "DM_SCREEN empty -> none");
    CHECK(front_mac_pick_screen("1", screens, 0) == -1, "empty screen list -> none");
    CHECK(front_mac_pick_screen("1", NULL, nscreens) == -1, "NULL screen list -> none");

    // Display ID matching (NX2Apple compatibility: 1 picks display_id 1 at index 0, not index 1)
    CHECK(front_mac_pick_screen("1", screens, nscreens) == 0, "DM_SCREEN=1 -> display_id 1 (index 0)");
    CHECK(front_mac_pick_screen("3", screens, nscreens) == 1, "DM_SCREEN=3 -> display_id 3 (index 1)");
    CHECK(front_mac_pick_screen("69734662", screens, nscreens) == 2, "DM_SCREEN=69734662 -> large display_id (index 2)");
    CHECK(front_mac_pick_screen("0", screens, nscreens) == -1, "DM_SCREEN=0 (kCGNullDirectDisplay) -> none");
    CHECK(front_mac_pick_screen("2", screens, nscreens) == -1, "unmatched display ID does not fall through to S2725QC");
    CHECK(front_mac_pick_screen("27", screens, nscreens) == -1, "all-digit string does not fall through to substring match");
    CHECK(front_mac_pick_screen("4294967297", screens, nscreens) == -1, "uint32 overflow does not wrap to display_id 1");
    CHECK(front_mac_pick_screen("99999999999999999999999999", screens, nscreens) == -1, "huge digit string -> none");

    // Positional index (#<n>)
    CHECK(front_mac_pick_screen("#0", screens, nscreens) == 0, "DM_SCREEN=#0 -> index 0");
    CHECK(front_mac_pick_screen("#1", screens, nscreens) == 1, "DM_SCREEN=#1 -> index 1");
    CHECK(front_mac_pick_screen("#3", screens, nscreens) == 3, "DM_SCREEN=#3 -> index 3 (even with NULL name)");
    CHECK(front_mac_pick_screen("#4", screens, nscreens) == -1, "DM_SCREEN=#4 out of range -> none");
    CHECK(front_mac_pick_screen("#3", screens, 3) == -1, "out-of-range #<n> does not fall through to 'Studio Display #3'");
    CHECK(front_mac_pick_screen("#4294967296", screens, nscreens) == -1, "overflowed #<n> -> none");

    // Name substring matching (ASCII case-insensitive) and edge cases
    CHECK(front_mac_pick_screen("dell", screens, nscreens) == 1, "DM_SCREEN=dell -> DELL S2725QC");
    CHECK(front_mac_pick_screen("BUILT-IN", screens, nscreens) == 0, "DM_SCREEN=BUILT-IN -> Built-in Retina Display");
    CHECK(front_mac_pick_screen("s2725qc", screens, nscreens) == 1, "DM_SCREEN=s2725qc -> DELL S2725QC");
    CHECK(front_mac_pick_screen("display", screens, nscreens) == 0, "first matching screen wins");
    CHECK(front_mac_pick_screen("Studio", screens, nscreens) == 2, "DM_SCREEN=Studio -> Studio Display #3");
    CHECK(front_mac_pick_screen("nonexistent", screens, nscreens) == -1, "unmatched name -> none");
    CHECK(front_mac_pick_screen("#", screens, nscreens) == 2, "bare '#' treated as name substring");
    CHECK(front_mac_pick_screen("#foo", screens, nscreens) == -1, "non-digit '#foo' treated as name substring");
    CHECK(front_mac_pick_screen("\xff\xfe", screens, nscreens) == -1, "invalid UTF-8 -> none without crash");
    CHECK(front_mac_pick_screen("\xd9\xa1", screens, nscreens) == -1, "non-ASCII Unicode digit is not treated as index 0");

    // DM_PRESENT_QUEUE parsing and auto policy (#2362)
    CHECK(front_mac_present_queue_mode(NULL, 1) == FRONT_MAC_PQ_AUTO, "DM_PRESENT_QUEUE unset on Mac -> auto");
    CHECK(front_mac_present_queue_mode("", 1) == FRONT_MAC_PQ_AUTO, "DM_PRESENT_QUEUE empty on Mac -> auto");
    CHECK(front_mac_present_queue_mode(NULL, 0) == FRONT_MAC_PQ_OFF, "DM_PRESENT_QUEUE unset on iOS -> off");
    CHECK(front_mac_present_queue_mode("auto", 1) == FRONT_MAC_PQ_AUTO, "DM_PRESENT_QUEUE=auto on Mac -> auto");
    CHECK(front_mac_present_queue_mode("auto", 0) == FRONT_MAC_PQ_AUTO, "DM_PRESENT_QUEUE=auto on iOS -> auto");
    CHECK(front_mac_present_queue_mode("0", 1) == FRONT_MAC_PQ_OFF, "DM_PRESENT_QUEUE=0 -> off");
    CHECK(front_mac_present_queue_mode("1", 1) == FRONT_MAC_PQ_ON, "DM_PRESENT_QUEUE=1 -> on");
    CHECK(front_mac_present_queue_mode("1", 0) == FRONT_MAC_PQ_ON, "DM_PRESENT_QUEUE=1 on iOS -> on");
    CHECK(front_mac_present_queue_mode("2", 1) == FRONT_MAC_PQ_ON, "DM_PRESENT_QUEUE=2 -> on");
    CHECK(front_mac_present_queue_mode("ab", 1) == FRONT_MAC_PQ_AB, "DM_PRESENT_QUEUE=ab -> ab");
    CHECK(front_mac_present_queue_mode("ab:1/2", 0) == FRONT_MAC_PQ_AB, "DM_PRESENT_QUEUE=ab:1/2 -> ab");
    CHECK(front_mac_present_queue_mode("bogus", 1) == FRONT_MAC_PQ_AUTO, "DM_PRESENT_QUEUE invalid on Mac -> auto");
    CHECK(front_mac_present_queue_mode("bogus", 0) == FRONT_MAC_PQ_OFF, "DM_PRESENT_QUEUE invalid on iOS -> off");

    // Auto mode enables g_pq4 only for Mac NVN opaque fullscreen on an external display
    CHECK(front_mac_present_queue_want(FRONT_MAC_PQ_AUTO, 1, 1, 0, 1, 0, 0) == 1, "auto: Mac external opaque fullscreen NVN -> on");
    CHECK(front_mac_present_queue_want(FRONT_MAC_PQ_AUTO, 1, 0, 0, 1, 0, 0) == 0, "auto: Mac external window -> off");
    CHECK(front_mac_present_queue_want(FRONT_MAC_PQ_AUTO, 1, 1, 1, 1, 0, 0) == 0, "auto: Mac built-in opaque fullscreen -> off");
    CHECK(front_mac_present_queue_want(FRONT_MAC_PQ_AUTO, 1, 1, 0, 0, 0, 0) == 0, "auto: Mac external composited fullscreen -> off");
    CHECK(front_mac_present_queue_want(FRONT_MAC_PQ_AUTO, 1, 1, 0, 1, 1, 0) == 0, "auto: Mac external opaque fullscreen Vulkan/GL -> off");
    CHECK(front_mac_present_queue_want(FRONT_MAC_PQ_AUTO, 0, 1, 0, 1, 0, 0) == 0, "auto: iOS -> off");
    // Explicit overrides (0/1/ab), with external Vulkan/GL producers always staying on g_q4
    CHECK(front_mac_present_queue_want(FRONT_MAC_PQ_OFF, 1, 1, 0, 1, 0, 1) == 0, "DM_PRESENT_QUEUE=0 -> always off");
    CHECK(front_mac_present_queue_want(FRONT_MAC_PQ_ON, 1, 0, 1, 0, 0, 0) == 1, "DM_PRESENT_QUEUE=1 -> on for NVN in any window/screen");
    CHECK(front_mac_present_queue_want(FRONT_MAC_PQ_ON, 0, 0, 1, 1, 0, 0) == 1, "DM_PRESENT_QUEUE=1 on iOS -> on for NVN");
    CHECK(front_mac_present_queue_want(FRONT_MAC_PQ_ON, 1, 1, 0, 1, 1, 0) == 0, "DM_PRESENT_QUEUE=1 -> off for Vulkan/GL external producer");
    CHECK(front_mac_present_queue_want(FRONT_MAC_PQ_AB, 1, 0, 1, 1, 0, 0) == 0, "DM_PRESENT_QUEUE=ab phase off -> off");
    CHECK(front_mac_present_queue_want(FRONT_MAC_PQ_AB, 1, 0, 1, 1, 0, 1) == 1, "DM_PRESENT_QUEUE=ab phase on -> on");
    CHECK(front_mac_present_queue_want(FRONT_MAC_PQ_AB, 1, 1, 0, 1, 1, 1) == 0, "DM_PRESENT_QUEUE=ab phase on, Vulkan/GL -> off");

    test_best_screen(); test_start();
    printf("front present policy: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
