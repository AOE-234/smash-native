// The Home button's hold and quit prompt (home_quit.h): the hold time, letting go early, A and B in the prompt, a button already held when it opens, Home closing it,
// the settle phase that keeps the closing B from the game, losing the focus, the hold indicator, the switch, a front end's texts and the setting's log word
#include "../home_quit.h"
#include <stdio.h>

static int checks, fails;
#define CHECK(c, msg) do { checks++; if (!(c)) { fails++; fprintf(stderr, "FAIL: %s (line %d)\n", msg, __LINE__); } } while (0)

int main(void) {
    home_quit q = {0};
    CHECK(hq_step(&q, 0, 0, 0, 0) == HQ_IDLE, "nothing pressed: idle");
    CHECK(hq_step(&q, 1.0, 1, 0, 0) == HQ_HOLDING, "Home pressed: the hold starts");
    CHECK(hq_ring(&q, 1.1) == -1, "a short press shows no indicator");
    CHECK(hq_ring(&q, 1.0 + HQ_RING_S + (HQ_HOLD_S - HQ_RING_S) / 2) > 0.49 && hq_ring(&q, 1.0 + HQ_RING_S + (HQ_HOLD_S - HQ_RING_S) / 2) < 0.51, "half way the ring is half full");
    CHECK(hq_step(&q, 2.9, 1, 0, 0) == HQ_HOLDING, "1.9 s: still holding");
    CHECK(!hq_blocks_input(q.phase), "the game keeps its input while Home is held");
    CHECK(hq_step(&q, 3.0, 1, 0, 0) == HQ_PROMPT, "2 s: the prompt opens");
    CHECK(hq_ring(&q, 3.0) == -1, "the indicator goes when the prompt opens");
    CHECK(hq_blocks_input(q.phase), "the prompt takes the controllers");
    CHECK(hq_step(&q, 3.5, 0, 0, 0) == HQ_PROMPT, "letting go of Home keeps the prompt open");
    CHECK(hq_step(&q, 4.0, 0, 1, 0) == HQ_QUIT, "A quits");
    CHECK(hq_step(&q, 4.1, 0, 0, 0) == HQ_QUIT, "quit is final");
    hq_cancel(&q);
    CHECK(q.phase == HQ_QUIT, "a focus loss after quit changes nothing");

    // From the keyboard
    CHECK(hq_answer(&(home_quit){.phase = HQ_HOLDING}, 1, 1) == HQ_HOLDING && hq_answer(&(home_quit){0}, 1, 1) == HQ_IDLE, "Return means nothing before the prompt is open");
    q = (home_quit){.phase = HQ_PROMPT}; CHECK(hq_answer(&q, 5, 0) == HQ_SETTLE && hq_step(&q, 5.1, 0, 0, 0) == HQ_IDLE, "Escape closes it"); q = (home_quit){.phase = HQ_PROMPT}; CHECK(hq_answer(&q, 5, 1) == HQ_QUIT && hq_answer(&q, 6, 0) == HQ_QUIT, "Return quits");

    q = (home_quit){0};
    hq_step(&q, 0, 1, 0, 0);
    CHECK(hq_step(&q, 1.0, 0, 0, 0) == HQ_IDLE, "let go before 2 s: nothing happens");
    CHECK(hq_step(&q, 5.0, 0, 0, 0) == HQ_IDLE, "and nothing later either");

    q = (home_quit){0};
    hq_step(&q, 0, 1, 0, 0); hq_step(&q, 2.0, 1, 0, 0);
    CHECK(hq_step(&q, 2.5, 1, 0, 1) == HQ_SETTLE, "B closes the prompt");
    CHECK(hq_blocks_input(q.phase), "the B that closed it does not reach the game");
    CHECK(hq_step(&q, 2.6, 1, 0, 0) == HQ_SETTLE, "Home still down: still settling");
    CHECK(hq_step(&q, 2.7, 0, 0, 0) == HQ_IDLE, "all up: the game has the controllers again");
    CHECK(hq_step(&q, 2.8, 1, 0, 0) == HQ_HOLDING, "a new press starts a new hold");

    q = (home_quit){0};
    hq_step(&q, 0, 1, 1, 1);
    CHECK(hq_step(&q, 2.0, 1, 1, 1) == HQ_PROMPT, "A and B held through the hold: the prompt opens");
    CHECK(hq_step(&q, 2.1, 1, 1, 1) == HQ_PROMPT, "an A or B already held when it opens does not count");
    CHECK(hq_step(&q, 2.2, 1, 0, 1) == HQ_PROMPT, "A released, B still held");
    CHECK(hq_step(&q, 2.3, 1, 1, 1) == HQ_QUIT, "A pressed again quits");

    q = (home_quit){0};
    hq_step(&q, 0, 1, 0, 0); hq_step(&q, 2.0, 1, 0, 0);
    CHECK(hq_step(&q, 2.1, 1, 0, 0) == HQ_PROMPT, "Home still held from the hold does not close it");
    hq_step(&q, 2.2, 0, 0, 0);
    CHECK(hq_step(&q, 2.3, 1, 0, 0) == HQ_SETTLE, "a new press of Home closes it");

    q = (home_quit){0};
    hq_step(&q, 0, 1, 0, 0); hq_step(&q, 2.0, 1, 0, 0);
    CHECK(hq_step(&q, 2.1, 0, 1, 1) == HQ_SETTLE, "A and B at once: the safe one wins");

    q = (home_quit){0};
    hq_step(&q, 0, 1, 0, 0); hq_step(&q, 2.0, 1, 0, 0);
    hq_cancel(&q);
    CHECK(q.phase == HQ_IDLE && !hq_blocks_input(q.phase), "a focus loss closes the prompt");
    CHECK(hq_step(&q, 3.0, 1, 0, 0) == HQ_IDLE, "a Home held through the focus change needs a new press");
    hq_step(&q, 3.1, 0, 0, 0);
    CHECK(hq_step(&q, 3.2, 1, 0, 0) == HQ_HOLDING, "then a press holds again");

    // A stuck button, on a controller lying aside too, keeps the input from the game for HQ_SETTLE_S, not for good: B, A or Home itself
    for (int k = 0; k < 3; k++) {
        int home = k == 2, a = k == 1, b = !k; q = (home_quit){0};
        hq_step(&q, 0, 1, a, 0); hq_step(&q, 2.0, 1, a, 0);
        hq_step(&q, 9.0, home, a, 0);
        CHECK(hq_step(&q, 10.0, home, a, 1) == HQ_SETTLE, "B closes it, another button is down");
        CHECK(hq_step(&q, 10.0 + HQ_SETTLE_S - 0.01, home, a, b) == HQ_SETTLE && hq_blocks_input(q.phase), "still down: the game waits, the time counts from the closing, not from the hold");
        CHECK(hq_step(&q, 10.0 + HQ_SETTLE_S, home, a, b) == HQ_IDLE && !hq_blocks_input(q.phase), "still down after 2 s: the game has the controllers again");
        CHECK(hq_step(&q, 30.0, home, a, b) == HQ_IDLE, "and keeps them: a Home that never came up starts no new hold");
        hq_step(&q, 30.1, 0, a, b); hq_step(&q, 30.2, 1, a, b);
        CHECK(hq_step(&q, 32.2, 1, a, b) == HQ_PROMPT && hq_step(&q, 40.0, 1, a, b) == HQ_PROMPT, "the prompt opens again, and the stuck button does not answer it");
    }

    // The third choice: the top button, fresh, and the guide once it is let go; A, B and Home come first
#define STEP3(t, h, a, b, top) (q.x = (top), hq_step(&q, t, h, a, b), hq_third(&q, t))
#define ASK3() (q = (home_quit){0}, STEP3(0, 1, 0, 0, 0), STEP3(2.0, 1, 0, 0, 0))
    CHECK(ASK3() == HQ_PROMPT && STEP3(2.1, 0, 0, 0, 0) == HQ_PROMPT && STEP3(2.2, 0, 0, 0, 1) == HQ_SETTLE && q.third, "the top button closes the question for the guide");
    CHECK(STEP3(2.3, 0, 0, 0, 1) == HQ_SETTLE && hq_blocks_input(q.phase) && STEP3(2.4, 0, 0, 0, 0) == HQ_IDLE && q.third, "which comes once it is let go");
    ASK3(); STEP3(2.1, 0, 0, 0, 0); STEP3(2.2, 0, 0, 0, 1); CHECK(STEP3(4.1, 0, 0, 0, 1) == HQ_SETTLE && STEP3(4.3, 0, 0, 0, 1) == HQ_IDLE, "stuck: not for good");
    ASK3(); STEP3(2.1, 0, 0, 0, 0); CHECK(STEP3(2.2, 0, 1, 0, 1) == HQ_QUIT && !q.third, "with A: A, as ever"); ASK3(); STEP3(2.1, 0, 0, 0, 0); CHECK(STEP3(2.2, 0, 0, 1, 1) == HQ_SETTLE && !q.third, "with B: B, as ever");
    ASK3(); STEP3(2.1, 0, 0, 0, 0); CHECK(STEP3(2.2, 1, 0, 0, 1) == HQ_SETTLE && !q.third && STEP3(2.3, 0, 0, 0, 1) == HQ_IDLE, "with Home: Home, and the settling does not wait for the top button");
    q = (home_quit){0}; STEP3(0, 1, 0, 0, 1); CHECK(STEP3(2.0, 1, 0, 0, 1) == HQ_PROMPT && STEP3(9.0, 0, 0, 0, 1) == HQ_PROMPT && STEP3(9.1, 0, 0, 0, 0) == HQ_PROMPT && STEP3(9.2, 0, 0, 0, 1) == HQ_SETTLE, "held as it opens: only a new press counts");
    ASK3(); STEP3(2.1, 0, 0, 0, 0); STEP3(2.2, 0, 0, 0, 1); hq_cancel(&q); CHECK(q.phase == HQ_IDLE && !q.third, "the window is left meanwhile: no guide");

    CHECK(hq_enabled(NULL) && hq_enabled("1") && hq_enabled(""), "on by default");
    CHECK(!hq_enabled("0"), "DM_HOME_QUIT=0: off");

    char out[64];
    hq_text_line("Hold\nQuit Zelda?\nLost\nQuit\nCancel", HQ_TEXT_TITLE, "d", out, sizeof out);
    CHECK(!strcmp(out, "Quit Zelda?"), "a line of the text");
    hq_text_line("Hold\nQuit Zelda?\nLost\nQuit\nCancel", HQ_TEXT_CANCEL, "d", out, sizeof out);
    CHECK(!strcmp(out, "Cancel"), "the last line");
    hq_text_line("Hold\n\nLost", HQ_TEXT_TITLE, "Quit Mario?", out, sizeof out);
    CHECK(!strcmp(out, "Quit Mario?"), "an empty line takes the default");
    hq_text_line("Hold", HQ_TEXT_QUIT, "Quit", out, sizeof out);
    CHECK(!strcmp(out, "Quit"), "a missing line takes the default");
    hq_text_line(NULL, HQ_TEXT_HOLD, "Keep holding to quit", out, sizeof out);
    CHECK(!strcmp(out, "Keep holding to quit"), "no text: the defaults");
    char small[4]; hq_text_line("Abcdef", 0, "d", small, sizeof small);
    CHECK(!strcmp(small, "Abc"), "a long line is cut to the buffer");

    CHECK(!strcmp(hq_in_app_name(0), "system") && !strcmp(hq_in_app_name(1), "app") && !strcmp(hq_in_app_name(-1), "unavailable"), "the setting's words");
    CHECK(!strcmp(hq_in_app_name(0x7fffffffffffffffL), "off"), "disabled is off");

    printf("t_home_quit: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
