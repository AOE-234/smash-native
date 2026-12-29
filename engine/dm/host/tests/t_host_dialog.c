// The host's dialogs (host_dialog.h) without a controller or a window: the error's OK and Quit, the users with Add user and Skip, the notice of a lost GPU; what each button
// takes, A and B at once, buttons and sticks held as one opens and closes
#include "../host_dialog.h"
#include <stdio.h>
static int checks, fails;
#define CHECK(c, msg) do { checks++; if (!(c)) { fails++; fprintf(stderr, "FAIL: %s (line %d)\n", msg, __LINE__); } } while (0)
static host_dialog d; static double now; static const int32_t still[4];
enum { F = DM_STICK_MAX };
static hd_phase at(uint64_t b, const int32_t a[4]) { now += 0.016; return hd_step(&d, now, b, a); }
static hd_phase tap(uint64_t b) { at(b, still); return at(0, still); }
static hd_phase hold(uint64_t b, const int32_t a[4], int n) { hd_phase p = d.phase; while (n--) p = at(b, a); return p; }

static void error(uint64_t b, const int32_t a[4]) { hd_open_error(&d, b, a); hold(b, a, 66); }   // and it has stood for the second in which no answer counts (t_notice)
static void t_error(void) {
    const int32_t right[4] = {F}, left[4] = {-F}, up[4] = {0, F}, down[4] = {0, -F};
    error(0, still); CHECK(d.focus == HD_ERROR_OK, "OK is in focus"); CHECK(tap(DM_BTN_A) == HD_IDLE && d.choice == HD_ERROR_OK, "A: OK");
    error(0, still); CHECK(tap(DM_BTN_B) == HD_IDLE && d.choice == HD_ERROR_OK, "B: OK");
    error(0, still); tap(DM_BTN_RIGHT); CHECK(d.focus == HD_ERROR_QUIT, "right: Quit"); tap(DM_BTN_B); CHECK(d.choice == HD_ERROR_OK, "B never quits, wherever the focus is");
    error(0, still); tap(DM_BTN_RIGHT); tap(DM_BTN_A | DM_BTN_B); CHECK(d.choice == HD_ERROR_OK, "nor A and B at once"); error(0, still); tap(DM_BTN_RIGHT); CHECK(tap(DM_BTN_A) == HD_IDLE && d.choice == HD_ERROR_QUIT, "Quit takes going there and A");
    error(0, still); tap(DM_BTN_LEFT); CHECK(d.focus == HD_ERROR_OK, "left of OK is nothing"); hold(0, right, 200); CHECK(d.focus == HD_ERROR_QUIT, "a stick held right stays on Quit"); hold(0, left, 200); CHECK(d.focus == HD_ERROR_OK, "held left on OK");
    at(0, down); CHECK(d.focus == HD_ERROR_QUIT, "down as right"); at(0, up); CHECK(d.focus == HD_ERROR_OK, "up as left");
    uint32_t drawn = d.rev; tap(DM_BTN_RIGHT); CHECK(d.rev != drawn, "the choice moved: drawn again"); drawn = d.rev; tap(DM_BTN_RIGHT); CHECK(d.focus == HD_ERROR_QUIT && d.rev == drawn, "nowhere further to go: not drawn again"); tap(DM_BTN_LEFT); CHECK(d.rev != drawn, "and back"); drawn = d.rev;
    tap(DM_BTN_PLUS | DM_BTN_MINUS | DM_BTN_X | DM_BTN_Y | DM_BTN_L | DM_BTN_ZR); CHECK(d.phase == HD_OPEN && d.rev == drawn, "the other buttons do nothing");
    at(DM_BTN_A, right); CHECK(d.choice == HD_ERROR_OK, "A and the stick in the same moment: A takes the choice that was in focus"); hold(0, still, 3); error(0, still);
    // The A of the game that ran into the error
    error(DM_BTN_A, right); CHECK(hold(DM_BTN_A, right, 300) == HD_OPEN && d.focus == HD_ERROR_OK, "held as it opens: nothing"); at(0, still); at(DM_BTN_A, still); CHECK(d.phase == HD_SETTLE && d.choice == HD_ERROR_OK, "a new press counts");
    CHECK(hold(DM_BTN_A, still, 100) == HD_SETTLE && at(0, right) == HD_SETTLE && at(0, still) == HD_IDLE, "the game has its input again once all is let go");
    hd_choose(&d, HD_ERROR_QUIT); CHECK(d.choice == HD_ERROR_OK, "once answered nothing changes it"); error(0, still); hd_choose(&d, HD_ERROR_QUIT); CHECK(d.phase == HD_SETTLE && d.choice == HD_ERROR_QUIT, "a click on Quit"); error(0, still); hd_choose(&d, 7); CHECK(d.phase == HD_OPEN, "no such choice");
    // On every page of the host the right button chooses and the bottom one goes back: + and - are neither here, and what closed it stays from the game with either
    for (int i = 0; i < 2; i++) { uint64_t b = i ? DM_BTN_B : DM_BTN_A; error(0, still); at(b, still); CHECK(d.phase == HD_SETTLE && d.choice == HD_ERROR_OK && hold(b, still, 60) == HD_SETTLE && at(0, still) == HD_IDLE, "A and B both close it with their press, and the game waits for it"); }
    error(0, still); hd_mask(&d, DM_BTN_A, still); at(DM_BTN_A, still); CHECK(d.phase == HD_OPEN, "held across the quit prompt");
}
static void t_users(void) {
    front_user u[8]; for (int i = 0; i < 8; i++) u[i] = (front_user){.slot = i, .open = 0};
    u[0].slot = 2; u[1].slot = 5; u[0].open = 1;
    hd_open_users(&d, u, 2, 1, 1, 0, still); CHECK(d.n == 4 && d.focus == 1, "two users, Add user, Skip; the first one not in use is in focus");
    static const int want[4] = {2, 5, FRONT_USER_CREATE, FRONT_USER_SKIP}; tap(DM_BTN_UP);
    for (int i = 0; i < 4; i++) { CHECK(d.focus == i && hd_user_answer(u, 2, 1, 1, i) == want[i], "each in turn"); tap(DM_BTN_DOWN); } CHECK(d.focus == 0, "past the last comes the first"); tap(DM_BTN_UP); CHECK(d.focus == 3, "and back"); tap(DM_BTN_A); CHECK(hd_user_answer(u, 2, 1, 1, d.choice) == FRONT_USER_SKIP, "A takes it");
    hd_open_users(&d, u, 2, 1, 1, 0, still); tap(DM_BTN_B); CHECK(d.phase == HD_IDLE && hd_user_answer(u, 2, 1, 1, d.choice) == FRONT_USER_CANCEL, "B takes none");
    hd_open_users(&d, u, 2, 0, 1, 0, still); CHECK(d.n == 3 && hd_user_answer(u, 2, 0, 1, 2) == FRONT_USER_SKIP && hd_user_answer(u, 2, 0, 1, 3) == FRONT_USER_CANCEL, "no Add user where the game or the host has no room for one"); CHECK(hd_user_answer(u, 2, 1, 0, 2) == FRONT_USER_CREATE && hd_user_answer(u, 2, 1, 0, 3) == FRONT_USER_CANCEL && hd_user_answer(u, 2, 0, 0, 2) == FRONT_USER_CANCEL, "nor Skip");
    hd_open_users(&d, u, 0, 1, 0, 0, still); CHECK(d.n == 1 && d.focus == 0, "nobody yet: Add user"); tap(DM_BTN_DOWN); tap(DM_BTN_A); CHECK(hd_user_answer(u, 0, 1, 0, d.choice) == FRONT_USER_CREATE, "and A adds one"); CHECK(!hd_user_choices(0, 0, 0), "nothing to choose from");
    u[1].open = 1; hd_open_users(&d, u, 2, 0, 0, 0, still); CHECK(d.focus == 0, "all in use: the first"); hd_open_users(&d, u, 2, 1, 0, 0, still); CHECK(d.focus == 2, "or Add user");
    hd_open_users(&d, u, 8, 1, 1, 0, still); int seen = 0; const int32_t down[4] = {0, -F}; for (int i = 0; i < 400; i++) { at(0, down); seen |= 1 << d.focus; } CHECK(seen == 0x3ff, "a stick held down goes over all ten");
}
// A stuck button or stick on any controller ends the wait after HN_SETTLE_S; let go before, it ends at once
static void t_stuck(void) {
    static const int32_t none[4], out[4] = {0, 0, F, 0};
    for (int i = 0; i < 2; i++) {
        uint64_t b = i ? 0 : DM_BTN_A; const int32_t *a = i ? out : none;
        error(0, still); hd_choose(&d, HD_ERROR_OK); CHECK(hold(b, a, 120) == HD_SETTLE, "not before 2 s"); CHECK(hold(b, a, 8) == HD_IDLE && d.choice == HD_ERROR_OK, "over after 2 s, the answer kept");
        error(b, a); hold(b, a, 300); CHECK(d.phase == HD_OPEN, "the next box opens and stays with it held"); tap(DM_BTN_B); CHECK(d.phase == HD_IDLE, "let go: over at once");
    }
}
// A notice that comes while people play: who taps on closes nothing, who pauses or never pauses is heard
static double tapping(uint64_t b, int every, double s) {   // pressed for two steps out of `every`; when the box was answered, or s
    const double t0 = now; for (int i = 0; d.phase == HD_OPEN && now - t0 < s; i++) at(i % every < 2 ? b : 0, still);
    return now - t0;
}
static void t_notice(void) {
    for (int quit = 0; quit < 2; quit++) {
        #define OPEN(b) do { if (quit) hd_open_error(&d, b, still); else hd_open_notice(&d, b, still); CHECK(d.n == 1 + quit && d.focus == 0 && d.back == 0, "OK is A's and B's"); } while (0)
        OPEN(0); hold(0, still, 61); CHECK(tap(DM_BTN_A) == HD_OPEN, "an A in the first second is too soon"); hold(0, still, 40); CHECK(tap(DM_BTN_A) == HD_OPEN, "the next one 0.7 s after it as well"); hold(0, still, 45); CHECK(tap(DM_BTN_A) == HD_IDLE && d.choice == 0, "after a pause it counts");
        OPEN(0); hold(0, still, 64); CHECK(tap(DM_BTN_B) == HD_IDLE && d.choice == 0, "nobody pressed anything: after a second B counts");
        OPEN(DM_BTN_A); CHECK(hold(DM_BTN_A, still, 200) == HD_OPEN, "held since before: nothing"); at(0, still); CHECK(tap(DM_BTN_A) == HD_IDLE, "it was no press, so it kept nobody waiting");
        OPEN(DM_BTN_A); CHECK(tapping(DM_BTN_A, 16, 4.9) >= 4.9 && d.phase == HD_OPEN, "A four times a second: still there after 4.9 s"); hold(0, still, 45); CHECK(d.phase == HD_OPEN && tap(DM_BTN_A) == HD_IDLE, "a pause, and the next A takes it");
        OPEN(0); const double t = tapping(DM_BTN_B, 6, 20); CHECK(t >= 5 && t < 5.2, "a button on rapid fire is heard after five seconds"); hold(0, still, 3);
        OPEN(0); static const int32_t right[4] = {F}; hold(0, right, 5); hold(0, still, 5); at(DM_BTN_RIGHT, still); hold(0, still, 80); CHECK(d.focus == 0, "nothing moves while people still play");
        OPEN(0); hd_choose(&d, 0); CHECK(d.phase == HD_SETTLE && d.choice == 0, "a click or a key counts at once"); hold(0, still, 3);
        #undef OPEN
    }
    front_user u[2] = {{.slot = 0}, {.slot = 1}}; hd_open_users(&d, u, 2, 0, 0, 0, still); CHECK(tap(DM_BTN_A) == HD_IDLE && d.choice == 0, "choosing a user is no notice: at once");
}
int main(void) {
    t_stuck(); t_error(); t_users(); t_notice();
    hd_open_notice(&d, DM_BTN_A, still); hold(DM_BTN_A, still, 100); CHECK(d.phase == HD_OPEN, "GPU lost: the A of the fight does not quit at once"); at(0, still); tap(DM_BTN_LEFT); tap(DM_BTN_RIGHT); CHECK(d.focus == 0, "one choice"); at(DM_BTN_A, still); CHECK(d.choice == 0, "A quits"); hd_open_notice(&d, 0, still); hold(0, still, 66); at(DM_BTN_B, still); CHECK(d.choice == 0, "B too");
    printf("t_host_dialog: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
