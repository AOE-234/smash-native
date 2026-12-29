// The controller guide (ctrl_guide.h), the names of the buttons (pad_glyph.h) and the keys that are macOS's (mac_keys.h), without a controller or a window: the pages go round, one press closes it from any
// page and does not reach the game, what is held as it opens does nothing; every kind of controller has its own letters and the last one used is the one that counts; Escape and Control with the arrows
#include "../ctrl_guide.h"
#include "../pad_gone.h"
#include "../mac_keys.h"
#include "../pad_jc1.h"
#include "../input_map.h"
#include <stdio.h>
static int checks, fails;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; fprintf(stderr, "FAIL (line %d): ", __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)
static ctrl_guide q; static double now; static const int32_t still[4];
enum { F = DM_STICK_MAX };
static cg_phase at(uint64_t b, const int32_t a[4]) { now += 0.016; return cg_step(&q, now, b, a); }
static cg_phase tap(uint64_t b) { at(b, still); return at(0, still); }
static cg_phase hold(uint64_t b, const int32_t a[4], int n) { cg_phase p = q.phase; while (n--) p = at(b, a); return p; }
static void fresh(void) { cg_open(&q, 0, still); at(0, still); }

static void t_pages(void) {
    const int32_t right[4] = {F}, left[4] = {-F}, up[4] = {0, F}, rs[4] = {0, 0, F, 0};
    fresh(); CHECK(q.phase == CG_OPEN && q.page == CG_START, "it opens on the first page");
    tap(DM_BTN_R); tap(DM_BTN_LEFT); tap(DM_BTN_A); tap(DM_BTN_B); CHECK(q.page==0 && q.phase==CG_OPEN,"only lights");
    cg_go(&q,CG_JOYCON);
    at(0,right); hold(0,right,300); CHECK(q.page==2,"one turn per lean"); at(0,still); at(0,left); at(0,still);
    CHECK(q.page==1,"back"); tap(DM_BTN_R); CHECK(q.page==2,"R in help");
    tap(DM_BTN_L | DM_BTN_R); CHECK(q.page == 2, "L and R at once: nothing"); at(0, up); at(0, still); at(0, rs); at(0, still); tap(DM_BTN_UP | DM_BTN_X | DM_BTN_Y | DM_BTN_ZL | DM_BTN_ZR | DM_BTN_LS); CHECK(q.page == 2 && q.phase == CG_OPEN, "the rest does nothing");
    cg_go(&q, CG_XBOX); CHECK(q.page == CG_XBOX, "a click on a tab"); cg_go(&q, -1); cg_go(&q, CG_PAGES); CHECK(q.page == CG_XBOX, "no such page"); cg_turn(&q, 1); cg_turn(&q, 1); CHECK(q.page == CG_START, "a click on the arrows goes round");
}
// Holding L and R for three seconds joins two Joy-Cons again, and SL and SR (L and R of one held sideways) splits a pair: neither may turn a page, whichever comes first and however the hands let go
static void t_rejoin(void) {
    static const uint64_t one[2] = {DM_BTN_L, DM_BTN_R}, both = DM_BTN_L | DM_BTN_R;
    for (int page = 0; page < CG_PAGES; page++) for (int first = 0; first < 2; first++) for (int apart = 0; apart <= 60; apart += 6) for (int last = 0; last < 3; last++) {
        fresh(); cg_go(&q, page); uint32_t rev = q.rev;
        hold(one[first], still, apart); hold(both, still, 190); if (last < 2) hold(one[last], still, 1 + apart / 2); hold(0, still, 5);
        CHECK(q.page == page && q.phase == CG_OPEN && q.rev == rev, "page %d: %c first by %d steps, let go %d: turned to %d", page, first ? 'R' : 'L', apart, last, q.page);
    }
    fresh(); hold(DM_BTN_R, still, 190); at(0, still); CHECK(q.page == 0, "R alone held for three seconds, waiting for the other hand"); hold(DM_BTN_L, still, 40); at(0, still); CHECK(q.page == 0, "L for more than half a second too");
    fresh(); at(DM_BTN_L, still); at(both, still); at(DM_BTN_L, still); at(both, still); at(DM_BTN_R, still); at(0, still); CHECK(q.page == 0, "one of them slips and is pressed again");
    // The pads change as the two join: their buttons are gone for a moment and come back, held
    fresh(); hold(both, still, 188); hold(0, still, 3); hold(both, still, 60); at(0, still); CHECK(q.page == 0, "as they join"); fresh(); hold(both, still, 188); hold(0, still, 3); at(DM_BTN_L, still); hold(both, still, 60); at(0, still); CHECK(q.page == 0, "one after the other");
    fresh(); cg_go(&q,CG_JOYCON); at(DM_BTN_R,still); CHECK(q.page==1,"wait for release"); at(0,still); CHECK(q.page==2,"single bumper");
    cg_mask(&q,DM_BTN_L,still); at(DM_BTN_L,still); at(0,still); CHECK(q.page==2,"held on focus");
}
static void t_rejoin_mapped(void) {
    pad_map m; pad_map_default(&m); CHECK(!pad_map_parse(&m,"L=Plus"),"remap");
    fresh(); cg_go(&q,CG_PRO); hold(DM_BTN_L|DM_BTN_R,still,200); at(0,still);
    CHECK(q.page==CG_PRO && q.phase==CG_OPEN && (pad_map_apply(&m,DM_BTN_L)&DM_BTN_PLUS),"physical gesture independent of mapping");
}
static cg_pad pads[4]; static int npads;
static cg_phase met(uint64_t b) { now += 0.016; cg_meet(&q, now, pads, npads); return cg_step(&q, now, b, still); }
static void down(int i, uint64_t b) { pads[i].presses += (b & ~pads[i].held) != 0; pads[i].held = b; }
static uint64_t all_held(void) { uint64_t b = 0; for (int i = 0; i < npads; i++) b |= pads[i].held; return b & 0xffff; }
static cg_phase met_n(int n) { cg_phase p = q.phase; while (n--) p = met(all_held()); return p; }
static void come(int n) { memset(pads, 0, sizeof pads); npads = n; for (int i = 0; i < 4; i++) pads[i].who = &pads[i]; }
// "Press any button", says the guide: the first press of a controller that has just come only says that it is there. Those that were there before close it with their first press
static void t_join(void) {
    for (int k=0;k<PAD_KEYBOARD;k++) for(int before=0;before<2;before++) for(int held=0;held<100;held+=16) {
        come(0); fresh(); met_n(3); npads=1; pads[0].before=before; pads[0].kind=k; pads[0].player=1;
        down(0,CG_CLOSE(k)); met_n(1);
        CHECK(q.phase==(before?CG_SETTLE:CG_OPEN),"kind %d, previously connected %d",k,before);
        if(before)continue;
        met_n(held); down(0,0); met_n(3); CHECK(q.phase==CG_OPEN,"join only");
        if(held<50){down(0,CG_CLOSE(k));met_n(1);CHECK(q.phase==CG_OPEN,"join guard");down(0,0);}
        met_n(65); down(0,CG_CLOSE(k)); CHECK(met_n(1)==CG_SETTLE,"start %d",k);
    }
    come(1); fresh(); met_n(1); npads=2; down(1,DM_BTN_X); down(0,DM_BTN_PLUS); met_n(1); CHECK(q.phase==CG_OPEN,"same frame");
    down(1,0); down(0,0); met_n(70); CHECK(!cg_find(&q,pads[1].who)->edit,"first release doesn't edit");
    down(1,DM_BTN_Y); met_n(200); down(0,DM_BTN_PLUS); met_n(1); CHECK(q.phase==CG_OPEN,"wait for release");
    down(0,0); met_n(123); down(0,DM_BTN_PLUS); met_n(1); CHECK(q.phase==CG_SETTLE,"stuck button ignored");
    come(1); fresh(); met_n(1); npads=0; met_n(3); npads=1; pads[0].before=1; down(0,DM_BTN_PLUS); met_n(1); CHECK(q.phase==CG_OPEN,"reconnect");
    come(0); fresh(); met_n(1); npads=1; pads[0].presses=1; pads[0].taps=DM_BTN_PLUS; met_n(1); pads[0].taps=0; met_n(65);
    CHECK(q.phase==CG_OPEN,"tap between looks joins only"); pads[0].taps=DM_BTN_PLUS; CHECK(met_n(1)==CG_SETTLE,"next tap");
}
static void t_close(void) {
    for(int k=0;k<PAD_KEYBOARD;k++) for(int page=0;page<CG_PAGES;page++) {
        come(1); pads[0].kind=k; fresh(); cg_go(&q,page); met_n(2);
        down(0,CG_CLOSE(k)==DM_BTN_PLUS?DM_BTN_MINUS:DM_BTN_PLUS); met_n(2); down(0,0); met_n(2);
        CHECK(q.phase==CG_OPEN,"other middle button never starts");
        down(0,DM_BTN_A|DM_BTN_B); met_n(2); down(0,0); met_n(2); CHECK(q.phase==CG_OPEN && !q.page,"face goes back");
        down(0,CG_CLOSE(k)); CHECK(met_n(1)==CG_SETTLE,"start"); CHECK(met_n(90)==CG_SETTLE,"wait"); down(0,0);CHECK(met_n(1)==CG_IDLE,"release");
    }
    come(1);down(0,DM_BTN_PLUS);fresh();met_n(140);CHECK(q.phase==CG_OPEN,"already held");
    down(0,0);met_n(1);down(0,DM_BTN_PLUS);CHECK(met_n(140)==CG_IDLE,"stuck while closing");
    come(2); fresh(); met_n(5); q.nseats=2; down(0,DM_BTN_PLUS);down(1,DM_BTN_PLUS);met_n(1);
    CHECK(q.sweep && q.phase==CG_OPEN,"one sweep for both"); down(0,0);down(1,0);CHECK(met_n(40)==CG_IDLE,"ends once");
}
static void t_edit(void) {
    come(2); fresh(); met_n(4); cg_met *a=cg_find(&q,pads[0].who),*b=cg_find(&q,pads[1].who);
    down(0,DM_BTN_X);down(1,DM_BTN_X);met_n(2);down(0,0);down(1,0);met_n(2);
    CHECK(a->edit && b->edit && q.blocked && a->row==CG_LINK,"two menus"); a->row=CG_NAME;
    down(0,DM_BTN_DOWN);down(1,DM_BTN_PLUS);met_n(1);CHECK(a->row==CG_PLACE && !b->edit && q.phase==CG_OPEN,"independent menus");
    down(0,DM_BTN_LEFT);down(1,0);met_n(1);CHECK(a->action==CG_MOVE && a->by==-1,"move");
    down(0,0);met_n(630);CHECK(!a->edit,"timeout");
    a->edit=1;a->idle=now;a->row=CG_CONTROLS;down(0,DM_BTN_A);met_n(1);CHECK(q.mode==CG_TEST,"test");
    down(0,DM_BTN_PLUS);met_n(2);CHECK(q.phase==CG_OPEN && q.mode==CG_TEST,"test Menu");
    down(0,DM_BTN_L|DM_BTN_R);met_n(195);down(0,0);met_n(3);CHECK(q.mode==CG_TEST,"both hands");
    down(0,DM_BTN_R);met_n(55);CHECK(q.mode==CG_CONNECT,"hold to connect"); down(0,0);met_n(3);
    down(0,DM_BTN_B);met_n(1);CHECK(q.mode==CG_LINEUP,"back");down(0,0);met_n(2);
    q.mode=CG_TEST;q.owner=a->who;down(0,DM_BTN_B);met_n(53);CHECK(q.mode==CG_LINEUP,"hold Done");
    down(0,0);met_n(50);down(0,DM_BTN_X);met_n(1);down(0,0);met_n(1);down(0,DM_BTN_A);met_n(1);
    CHECK(q.mode==CG_CONNECT,"two presses to connect");down(0,0);met_n(5);down(0,DM_BTN_A);met_n(1);
    CHECK(q.settings,"Xbox selected deliberately");cg_go(&q,CG_START);down(0,0);met_n(40);uint32_t rev=q.rev;met_n(20);CHECK(q.rev==rev,"idle does not redraw");
}
static void t_empty_frames(void) {
    come(0); fresh(); met_n(1);
    uint32_t rev=q.rev;
    met_n(499); CHECK(q.rev==rev,"empty introduction is still for eight seconds");
    met_n(5); CHECK(q.rev>rev,"detail fades in"); met_n(12); rev=q.rev;
    met_n(350); CHECK(q.rev==rev,"no redraw after the quarter-second fade");
    met_n(20); CHECK(q.rev>rev,"next detail"); rev=q.rev;
    q.radio.air=1; met_n(400); CHECK(q.rev==rev,"Bluetooth off hides the details");
    q.radio.air=0; q.radio.failed=1; met_n(400); CHECK(q.rev==rev,"failure message stays still");
    q.radio.failed=0; npads=1; met_n(2); npads=0; met_n(1); rev=q.rev;
    met_n(100); CHECK(q.rev==rev,"last controller gone: no arrival animation");
}
static void t_wanted(void) {
    CHECK(cg_wanted(NULL, NULL, NULL, NULL) && cg_wanted("", "", "", "") && cg_wanted("0", NULL, NULL, NULL), "it opens with the app"); CHECK(!cg_wanted("1", NULL, NULL, NULL), "DM_NO_GUIDE=1");
    CHECK(!cg_wanted(NULL, "8:A", NULL, NULL) && !cg_wanted(NULL, NULL, "/tmp/ctl", NULL) && !cg_wanted(NULL, NULL, NULL, "fight.tsv"), "a scripted run"); CHECK(cg_wanted("0", "8:A", "/tmp/ctl", "f"), "DM_NO_GUIDE=0 shows it there too");
}
// Not one word that only those who know controllers understand, and none about the Mac's keyboard: the guide is for controllers. Of its tab, its title, what is under its pictures and what is read aloud
static const char *const never[] = {"pair", "sync", "input", "HID", "dual", "merge", "bumper", "slot", "keyboard", "keycap", "escape", "arrow", "shift", "space", "command", "spacebar", NULL};
static void clean(const char *where, const char *s) { if (s) for (const char *const *w = never; *w; w++) CHECK(!pad_name_has(s, *w), "%s says '%s': %s", where, *w, s); }
static int words_in(const char *s) { int n = 0, in = 0; for (; s && *s; s++) { int w = (*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '-'; n += w && !in; in = w; } return n; }
static void t_words(void) {
    CHECK(CG_PAGES == 6, "six pages"); static const char *const tabs[CG_PAGES] = {"Start", "Joy-Con", "Switch 2", "Switch Pro", "Xbox", "PlayStation"};
    for (int p = 0; p < CG_PAGES; p++) {
        const cg_page *g = &cg_pages[p]; CHECK(!strcmp(g->tab, tabs[p]) && g->title && !g->rows[0].name == (p == CG_START), "page %d has its words", p);
        for (int i = 0; i < 3; i++) { CHECK(!g->say[i][0] == (p == CG_START) && !g->say[i][1] == (p == CG_START) && !g->steps[i] == (p == CG_START), "page %d step %d: two lines and its words aloud", p, i); int n = words_in(g->say[i][0]) + words_in(g->say[i][1]); CHECK(n <= 6, "page %d step %d is %d words", p, i, n); for (int l = 0; l < 2; l++) clean(g->tab, g->say[i][l]); clean(g->tab, g->steps[i]); }
        for (int i = 0; i < 4; i++) { CHECK(!g->rows[i].name == !g->rows[i].text, "page %d row %d", p, i); clean(g->tab, g->rows[i].name); clean(g->tab, g->rows[i].text); } clean(g->tab, g->tab); clean(g->tab, g->title);
    }
    // The first page: its words exactly
    static const char *const way[CG_WAYS][3] = {{"Joy-Con", "Hold button", "on the flat side"}, {"Switch Pro", "Hold button", "on the top edge"}, {"Xbox", "Turn on, then hold", "the button on top"}, {"PlayStation", "Hold PS + Create", "PS4: PS + Share"}, {"Joy-Con 2", "Hold button", "on the flat side"}, {"Switch 2 Pro", "Hold button", "on the top edge"}};
    static const int opens[CG_WAYS] = {CG_JOYCON, CG_PRO, CG_XBOX, CG_PLAYSTATION, CG_SWITCH2, CG_SWITCH2};
    for (int i = 0; i < CG_WAYS; i++) { const cg_way *w = &cg_ways[i]; CHECK(!strcmp(w->name, way[i][0]) && !strcmp(w->act, way[i][1]) && !strcmp(w->where, way[i][2]) && w->page == opens[i], "column %d: '%s', '%s', '%s'", i, w->name, w->act, w->where); clean("a column", w->name); clean("a column", w->act); clean("a column", w->where); clean("a column", w->aloud); }
    static const struct { const char *is, *want; } rest[] = {{cg_usb_words, "USB controllers plug right in"}, {cg_join_word, "Join"}, {CG_FULL, "8 players max"}}; for (size_t i = 0; i < sizeof rest / sizeof *rest; i++) { CHECK(!strcmp(rest[i].is, rest[i].want), "'%s'", rest[i].is); clean("the first page", rest[i].is); }
    #define SAYS(have, want) do { CHECK(!strcmp(have, want), "'%s', not '%s'", have, want); clean("the guide", have); } while (0)
    SAYS(cg_wait_words[0][0], "Press any button"); SAYS(cg_wait_words[1][0], "Press a"); SAYS(cg_wait_words[1][1], "button"); SAYS(cg_group[0], "Bluetooth"); SAYS(cg_group[1], "Switch 2 \u00B7 Auto-connect"); SAYS(cg_finish[0], "Hold until lights flash, then click \u201CConnect\u201D in Bluetooth settings"); SAYS(cg_finish[1], "Let go when lights move");
    SAYS(cg_foot[0], "to turn the page"); SAYS(cg_foot[1], "for full steps and controls"); SAYS(cg_foot_none, "Turn on a controller, or connect a new one as shown above");
    SAYS(cg_no_air[0], "Bluetooth is off. Turn it on in System Settings, or use a cable"); SAYS(cg_no_air[1], "Allow Bluetooth in Mac Privacy & Security or use a cable");
    fresh(); { uint32_t r = q.rev; cg_air(&q, 0); CHECK(q.rev == r, "Bluetooth as it was: nothing is drawn"); cg_air(&q, 1); CHECK(q.rev == r + 1 && q.air == 1, "off: drawn"); cg_air(&q, 0); CHECK(q.rev == r + 2, "on again: drawn"); }
    SAYS(cg_modes[0][0], "1 player \u00B7 Together"); SAYS(cg_modes[0][1], "Together automatically"); SAYS(cg_modes[0][2], "Rejoin: Hold L + R \u00B7 3 sec"); SAYS(cg_modes[1][0], "2 players \u00B7 Sideways"); SAYS(cg_modes[1][1], "Hold SL + SR \u00B7 3 sec"); SAYS(cg_modes[1][2], "On one Joy-Con");
    clean("aloud", cg_way_end[0]); clean("aloud", cg_way_end[1]); for (int k = 0; k < PAD_KINDS; k++) clean("a name", cg_name((pad_kind)k));
    for (int k = 0; k < PAD_KINDS; k++) { int w = cg_way_of((pad_kind)k), page = cg_page_of((pad_kind)k); CHECK(w < 0 ? page == CG_START : cg_ways[w].page == page, "kind %d is in the column of its page", k); } CHECK(cg_way_of(PAD_PRO2) == 5 && cg_way_of(PAD_JOYCONS2) == 4, "the two kinds of Switch 2 apart");
    for (int k = 0; k < PAD_KINDS; k++) { int none = k == PAD_GENERIC || k == PAD_OTHER || k == PAD_KEYBOARD, p = cg_page_of((pad_kind)k); CHECK(none ? p == CG_START : p > CG_START && p < CG_PAGES, "a page for each kind that is known: %d", k); CHECK(cg_there((pad_kind)k) == (k == PAD_KEYBOARD ? 0 : none ? CG_ELSE : 1u << p), "kind %d: its bit", k); }
    for (int p = 0; p < CG_PAGES; p++) CHECK(!(CG_ELSE & 1u << p), "an unknown one has no page's bit");
    CHECK(strstr(cg_pages[CG_JOYCON].steps[1], "the SR button on a left one, the SL button on a right one") && !strstr(cg_pages[CG_JOYCON].steps[1], "long button"), "where the button is");
    static const struct { int page; const char *say[3][2], *step; } must[] = {   // word for word
        {CG_JOYCON, {{"Allow Bluetooth", "if asked"}, {"Hold side button", "until lights flash"}, {"Let go", "and wait"}}, "Hold the small round button on the Joy-Con's flat side, between the four lights and the SR button on a left one, the SL button on a right one, until its lights flash."},
        {CG_SWITCH2, {{"Allow Bluetooth", "if asked"}, {"Hold round button", "until lights move"}, {"Let go.", "It connects"}}, "Hold the small round button until the lights move: on the flat side of a Joy-Con 2, or on the top edge of a Pro Controller 2 beside the USB socket."},
        {CG_PRO, {{"Allow Bluetooth", "if asked"}, {"Hold top button", "until lights flash"}, {"Let go", "and wait"}}, "Hold the small round button beside the USB socket on the controller's top edge, until the lights at its bottom flash."},
        {CG_XBOX, {{"Press Xbox", "to turn on"}, {"Hold top button", "until Xbox flashes"}, {"Click Connect", "in Bluetooth"}}, "Hold the small round button beside the USB socket on its top edge, until the Xbox button flashes fast."},
        {CG_PLAYSTATION, {{"Unplug it", "Hold PS until off"}, {"Hold PS + Create", "until light flashes"}, {"Let go", "and wait"}}, "On a PS5 controller, hold PS and Create together until the light flashes. On a PS4 controller, hold PS and Share together until the light flashes."}};
    for (size_t m = 0; m < sizeof must / sizeof *must; m++) { const cg_page *g = &cg_pages[must[m].page]; for (int i = 0; i < 3; i++) for (int l = 0; l < 2; l++) CHECK(!strcmp(g->say[i][l], must[m].say[i][l]), "page %d: '%s'", must[m].page, g->say[i][l]); CHECK(!strcmp(g->steps[1], must[m].step), "page %d: '%s'", must[m].page, g->steps[1]); }
    CHECK(strstr(cg_pages[CG_SWITCH2].steps[2], "Repeat for the other Joy-Con"), "the second Joy-Con 2"); CHECK(strstr(cg_pages[CG_PLAYSTATION].steps[0], "unplugged and off"), "a PlayStation controller off first");
    CHECK(cg_page_of(PAD_JOYCON2_L) == CG_SWITCH2 && cg_page_of(PAD_JOYCON_R) == CG_JOYCON && cg_page_of(PAD_PRO) == CG_PRO, "and the right one");
    CHECK(!strcmp(cg_does(PG_A, PAD_XBOX, 0), "Attack") && !strcmp(cg_does(PG_B, PAD_XBOX, 0), "Special") && !strcmp(cg_does(PG_A, PAD_XBOX, 1), "Special") && !strcmp(cg_does(PG_A, PAD_PRO, 1), "Attack"), "the right button attacks, by letter an Xbox pad's bottom one");
    // One Joy-Con held sideways: the picture's button at each place is the one pad_jc1.h gives the game there
    static const uint64_t own[2][4] = {{DM_BTN_RIGHT, DM_BTN_DOWN, DM_BTN_UP, DM_BTN_LEFT}, {DM_BTN_A, DM_BTN_B, DM_BTN_X, DM_BTN_Y}}, place[4] = {DM_BTN_A, DM_BTN_B, DM_BTN_X, DM_BTN_Y};
    for (int right = 0; right < 2; right++) for (int b = 0; b < 4; b++) CHECK(jc1_sideways_buttons(own[right][cg_sideways_face(right, b)], right) == place[b], "sideways, right %d, place %d", right, b);
    CHECK(jc1_sideways_buttons(DM_BTN_LSL, 0) == DM_BTN_L && jc1_sideways_buttons(DM_BTN_RSR, 1) == DM_BTN_R, "SL grabs as L does, SR is R");
    fresh(); uint32_t rev = q.rev; cg_hands(&q, PAD_XBOX, 1, 1u << CG_XBOX, 1u << CG_XBOX); CHECK(q.rev != rev, "another controller in hand is drawn"); rev = q.rev; cg_hands(&q, PAD_XBOX, 1, 1u << CG_XBOX, 1u << CG_XBOX); CHECK(q.rev == rev, "the same one is not drawn again");
    const struct { int vid, pid; const char *n; pad_kind gc; int may; } dev[] = {{0x045e, 0x0b13, "Xbox Wireless Controller", PAD_XBOX, 1}, {0x045e, 0x0b13, "Xbox Wireless Controller", PAD_PLAYSTATION, 0}, {0x054c, 0x0ce6, "DualSense Wireless Controller", PAD_PLAYSTATION, 1}, {0x054c, 0x0ce6, "DualSense Wireless Controller", PAD_PRO, 0},
        {0x057e, 0x2009, "Pro Controller", PAD_PRO, 1}, {0x057e, 0x2006, "Joy-Con (L)", PAD_JOYCONS, 1}, {0x057e, 0x2007, "Joy-Con (R)", PAD_JOYCON_R, 1}, {0x057e, 0x2006, "Joy-Con (L)", PAD_JOYCON_R, 0}, {0x057e, 0x2006, "Joy-Con (L)", PAD_PRO, 0}, {0x1234, 1, "Some Gamepad", PAD_XBOX, 1}, {0x054c, 0x0ce6, "DualSense Wireless Controller", PAD_GENERIC, 1},
        {0x054c, 0x09cc, "Wireless Controller", pad_kind_of_category("DualShock 4"), 1}, {0x045e, 0x0b13, "Xbox Wireless Controller", pad_kind_of_category("DualShock 4"), 0}};
    for (size_t i = 0; i < sizeof dev / sizeof *dev; i++) CHECK(pad_dev_may_be(pad_dev_kind(dev[i].vid, dev[i].pid, dev[i].n), dev[i].gc) == dev[i].may, "%s as kind %d", dev[i].n, dev[i].gc); CHECK(!pad_dev_may_be(PAD_KINDS, PAD_GENERIC), "a USB device is no controller of GameController's");
}
// Everyone on the first page: how many play, who sits where, and that every change is drawn
static const char id[32]; static cg_seat seat[20]; static int nseat; static char text[64];
static uint32_t sit(const void *used, int merged) { uint32_t r = q.rev; cg_roster(&q, seat, nseat, used, merged); return q.rev - r; }
static void put(int n, const pad_kind *k, const int *player) { nseat = n; for (int i = 0; i < n; i++) seat[i] = (cg_seat){id + i, k ? k[i] : PAD_XBOX, player ? player[i] : i + 1, cg_there(k ? k[i] : PAD_XBOX)}; }
static int says(const char *title, const char *note) { char b[64]; return !strcmp(cg_title(&q, text, sizeof text), title) && !strcmp(cg_note(&q, b, sizeof b), note); }
static int sits(int places, const char *want) {   // want: a digit for each place, which of seats is there, '-' for a free one
    int at[CG_PLAYERS], ok = cg_places(&q, at) == places && (int)strlen(want) == places; for (int i = 0; ok && i < CG_PLAYERS; i++) ok = at[i] == (i < places && want[i] != '-' ? want[i] - '0' : -1); return ok;
}
static void t_roster(void) {
    memset(&q, 0, sizeof q); fresh(); put(0, NULL, NULL); CHECK(sit(&q, 0) && !sit(&q, 0), "nobody: drawn once"); CHECK(says("No controllers connected", "") && sits(4, "----"), "nobody");
    // One Xbox controller, then a second: nothing else tells them apart
    put(1, NULL, NULL); CHECK(sit(id, 0) && !sit(id, 0) && says("1 player ready", "") && sits(4, "0---"), "one, drawn once"); cg_hands(&q, PAD_XBOX, 1, 1u << CG_XBOX, 1u << CG_XBOX); uint32_t rev = q.rev; cg_hands(&q, PAD_XBOX, 1, 1u << CG_XBOX, 1u << CG_XBOX); CHECK(q.rev == rev, "the same in hand");
    put(2, NULL, NULL); cg_hands(&q, PAD_XBOX, 1, 1u << CG_XBOX, 1u << CG_XBOX); CHECK(q.rev == rev && sit(id, 0) && says("2 players ready", "") && sits(4, "01--"), "a second one of the same kind is drawn"); CHECK(sit(id + 1, 0) && q.used == id + 1 && !sit(id + 1, 0), "and that it is the one in hand now");
    // Player 1 goes: player 2 stays where they are
    seat[0] = seat[1]; nseat = 1; CHECK(sit(id + 1, 0) && says("1 player ready", "") && sits(4, "-0--"), "player 2 stays in place 2"); put(3, NULL, (int[]){2, 3, 0}); CHECK(sit(id, 0) && says("2 players ready", "1 more to join") && sits(4, "201-"), "one who waits takes the free place");
    // Every part of a seat counts
    put(2, NULL, NULL); sit(id, 0); seat[1].kind = PAD_PRO; CHECK(sit(id, 0), "another kind"); seat[1].player = 0; CHECK(sit(id, 0), "another player"); seat[1].there = 1; CHECK(sit(id, 0), "another connection"); seat[1].who = id + 9; CHECK(sit(id, 0), "another controller"); CHECK(sit(id, 1) && !sit(id, 7), "all one player"); CHECK(sit(id, 0), "and not"); CHECK(!sit(id, 0), "nothing new");
    // Four large places up to four, eight from the fifth player or controller on
    for (int n = 0; n <= 8; n++) { put(n, NULL, NULL); sit(id, 0); char want[9] = "--------"; for (int i = 0; i < n; i++) want[i] = (char)('0' + i); want[n > 4 ? 8 : 4] = 0; char t[32]; snprintf(t, sizeof t, "%d players ready", n); CHECK(sits(n > 4 ? 8 : 4, want) && (n < 2 || says(t, "")) && cg_joined(&q) == n && !cg_waiting(&q), "%d play", n); }
    put(1, NULL, (int[]){5}); sit(id, 0); CHECK(sits(8, "----0---"), "player 5 alone"); put(5, NULL, (int[]){1, 0, 0, 0, 0}); sit(id, 0); CHECK(sits(8, "01234---") && says("1 player ready", "4 more to join"), "five there, one plays");
    // Who waits: how many more can join, and that nobody can
    put(3, NULL, (int[]){1, 0, 0}); sit(id, 0); CHECK(says("1 player ready", "2 more to join") && sits(4, "012-"), "two wait"); put(1, NULL, (int[]){0}); sit(id, 0); CHECK(says("1 controller connected", ""), "one there, nobody plays"); put(2, NULL, (int[]){0, 0}); sit(id, 0); CHECK(says("2 controllers connected", "") && sits(4, "01--"), "two");
    put(9, NULL, (int[]){1, 2, 3, 4, 5, 6, 7, 8, 0}); sit(id, 0); CHECK(says("8 players ready", "8 players max \u00b7 Xbox waiting") && sits(8, "01234567"), "a ninth"); for (int k = 0; k < PAD_KINDS; k++) { char want[64]; seat[8].kind = (pad_kind)k; sit(id, 0); snprintf(want, sizeof want, "8 players max \u00b7 %s waiting", cg_name((pad_kind)k)); CHECK(says("8 players ready", want), "a ninth of kind %d", k); } put(10, NULL, (int[]){1, 2, 3, 4, 5, 6, 7, 8, 0, 0}); sit(id, 0); CHECK(says("8 players ready", "8 players max"), "a ninth and a tenth"); put(10, NULL, (int[]){1, 2, 3, 4, 5, 6, 0, 0, 0, 0}); sit(id, 0); CHECK(says("6 players ready", "2 more to join") && sits(8, "01234567"), "only as many as there is room for");
    // Every controller is player 1 (DM_PAD_MERGE): each has a place, none is said to be a player of its own
    put(2, (pad_kind[]){PAD_PRO, PAD_XBOX}, (int[]){1, 1}); CHECK(sit(id, 1) && says("2 controllers ready", "Both controllers play as P1") && sits(4, "01--"), "two as one player"); put(5, NULL, (int[]){1, 1, 1, 1, 1}); sit(id, 1); CHECK(says("5 controllers ready", "All controllers play as P1") && sits(8, "01234---"), "five"); put(1, NULL, NULL); sit(id, 1); CHECK(says("1 controller ready", ""), "one"); put(3, NULL, (int[]){1, 1, 1}); sit(id, 1); CHECK(says("3 controllers ready", "All controllers play as P1"), "three");
    // More than there is room for, none at all, and a player number that cannot be
    put(20, NULL, NULL); for (int i = 0; i < 20; i++) seat[i].player = 0; sit(id, 0); CHECK(q.nseats == CG_SEATS && sits(8, "01234567"), "twenty"); cg_roster(&q, NULL, 3, id, 0); CHECK(!q.nseats, "none"); cg_roster(&q, seat, -1, id, 0); CHECK(!q.nseats, "fewer than none"); put(2, NULL, (int[]){99, 1}); sit(id, 0); CHECK(sits(8, "10------"), "player 99");
    for (int i = 0; i < CG_WAYS; i++) { put(1, (pad_kind[]){(pad_kind[]){PAD_JOYCON_L, PAD_PRO, PAD_XBOX, PAD_PLAYSTATION, PAD_JOYCON2_R, PAD_PRO2}[i]}, NULL); sit(id, 0); for (int j = 0; j < CG_WAYS; j++) CHECK(cg_way_there(&q, j) == (i == j), "column %d with one of column %d", j, i); } put(1, (pad_kind[]){PAD_GENERIC}, NULL); sit(id, 0); for (int j = 0; j < CG_WAYS; j++) CHECK(!cg_way_there(&q, j), "an unknown one is in no column");
}
static int is(pad_kind k, int letters, const char *a, const char *b, const char *x, const char *y) { return !strcmp(pad_glyph(k, letters, PG_A), a) && !strcmp(pad_glyph(k, letters, PG_B), b) && !strcmp(pad_glyph(k, letters, PG_X), x) && !strcmp(pad_glyph(k, letters, PG_Y), y); }
static void t_glyphs(void) {
    CHECK(is(PAD_PRO, 0, "a.circle", "b.circle", "x.circle", "y.circle") && is(PAD_PRO2, 1, "a.circle", "b.circle", "x.circle", "y.circle") && is(PAD_JOYCONS, 0, "a.circle", "b.circle", "x.circle", "y.circle") && is(PAD_JOYCONS2, 0, "a.circle", "b.circle", "x.circle", "y.circle"), "Nintendo's letters, whatever DM_PAD_LETTERS says");
    CHECK(is(PAD_XBOX, 0, "b.circle", "a.circle", "y.circle", "x.circle"), "an Xbox pad's by place"); CHECK(is(PAD_XBOX, 1, "a.circle", "b.circle", "x.circle", "y.circle"), "and by letter");
    CHECK(is(PAD_GENERIC, 0, "b.circle", "a.circle", "y.circle", "x.circle") && is(PAD_GENERIC, 1, "a.circle", "b.circle", "x.circle", "y.circle") && !strcmp(pad_glyph(PAD_GENERIC, 0, PG_L), pad_glyph(PAD_XBOX, 0, PG_L)) && pad_swaps_xy(PAD_GENERIC, 0) && !strcmp(pad_kind_name(PAD_GENERIC), "Controller"), "an unknown pad has the usual letters, and no make's name");
    CHECK(!strcmp(pad_spoken(PAD_XBOX, 0, PG_A), "B") && !strcmp(pad_spoken(PAD_XBOX, 1, PG_A), "A") && !strcmp(pad_spoken(PAD_PLAYSTATION, 0, PG_B), "Cross") && !strcmp(pad_spoken(PAD_PLAYSTATION, 0, PG_ZR), "R2") && !strcmp(pad_spoken(PAD_JOYCON_L, 0, PG_PLUS), "Minus") && !strcmp(pad_spoken(PAD_JOYCON2_R, 0, PG_L), "SL") && !strcmp(pad_spoken(PAD_PRO, 0, PG_PLUS), "Plus") && !strcmp(pad_spoken(PAD_KEYBOARD, 0, PG_B), "Escape") && !*pad_spoken(PAD_PRO, 0, PG_N) && !*pad_spoken(PAD_PRO, 0, -1), "the names said aloud");
    for (int k = 0; k < PAD_KINDS; k++) for (int b = PG_A; b <= PG_R; b++) CHECK(*pad_spoken((pad_kind)k, 0, b), "kind %d has a name for %d", k, b);
    CHECK(is(PAD_PLAYSTATION, 0, "circle.circle", "xmark.circle", "triangle.circle", "square.circle") && is(PAD_PLAYSTATION, 1, "xmark.circle", "circle.circle", "square.circle", "triangle.circle"), "a PlayStation pad's signs");
    for (int k = 0; k < PAD_KINDS; k++) if (pad_kind_sideways((pad_kind)k) || k == PAD_OTHER) CHECK(is((pad_kind)k, 0, "circle.grid.cross.right.filled", "circle.grid.cross.down.filled", "circle.grid.cross.up.filled", "circle.grid.cross.left.filled"), "kind %d shows the place, no letter that may be wrong", k);
    static const struct { pad_kind k, make; const char *plus, *minus; } older[] = {{PAD_X360, PAD_XBOX, "Start", "Back"}, {PAD_PS4, PAD_PLAYSTATION, "Options", "Share"}, {PAD_PS3, PAD_PLAYSTATION, "Start", "Select"}};   // as printed on them
    for (size_t i = 0; i < sizeof older / sizeof *older; i++) for (int l = 0; l < 2; l++) for (int b = 0; b < PG_N; b++) {
        pad_kind k = older[i].k; const char *own = b == PG_PLUS ? older[i].plus : b == PG_MINUS ? older[i].minus : NULL;
        CHECK(own ? *pad_glyph(k, l, b) == '=' && !strcmp(pad_glyph(k, l, b) + 1, own) && !strcmp(pad_spoken(k, l, b), own) : !strcmp(pad_glyph(k, l, b), pad_glyph(older[i].make, l, b)) && !strcmp(pad_spoken(k, l, b), pad_spoken(older[i].make, l, b)), "kind %d: button %d is called '%s'", k, b, pad_spoken(k, l, b));
        CHECK(pad_swaps_xy(k, l) == pad_swaps_xy(older[i].make, l), "kind %d: X and Y", k);
    }
    CHECK(!strcmp(pad_spoken(PAD_PLAYSTATION, 0, PG_MINUS), "Create") && !strcmp(pad_spoken(PAD_XBOX, 0, PG_PLUS), "Menu") && !strcmp(pad_spoken(PAD_XBOX, 0, PG_MINUS), "View"), "and the newest of each make");
    CHECK(!strcmp(pad_glyph(PAD_JOYCON_L, 0, PG_L), "=SL") && !strcmp(pad_glyph(PAD_JOYCON2_R, 0, PG_R), "=SR") && !*pad_glyph(PAD_JOYCON_L, 0, PG_PLUS) && *pad_glyph(PAD_JOYCON_L, 0, PG_MINUS) && *pad_glyph(PAD_JOYCON_R, 0, PG_PLUS) && !*pad_glyph(PAD_JOYCON_R, 0, PG_MINUS), "one Joy-Con has SL, SR and one of - and +");
    CHECK(!strcmp(pad_glyph(PAD_KEYBOARD, 1, PG_A), "=Return") && !strcmp(pad_glyph(PAD_KEYBOARD, 0, PG_B), "=Esc") && !strcmp(pad_play_glyph(PAD_KEYBOARD, 0, PG_A), "=J") && !strcmp(pad_play_glyph(PAD_XBOX, 0, PG_A), "b.circle"), "the keyboard's keys");
    CHECK(!*pad_glyph(PAD_PRO, 0, -1) && !*pad_glyph(PAD_PRO, 0, PG_N), "no such button"); CHECK(pad_swaps_xy(PAD_XBOX, 0) && pad_swaps_xy(PAD_PLAYSTATION, 0) && !pad_swaps_xy(PAD_XBOX, 1) && !pad_swaps_xy(PAD_PRO, 0) && !pad_swaps_xy(PAD_JOYCON_L, 0) && !pad_swaps_xy(PAD_OTHER, 0), "whose X is where Y is read");
    static const struct { const char *c; pad_kind k; } gc[] = {{"Xbox One", PAD_XBOX}, {"DualSense", PAD_PLAYSTATION}, {"DualShock 4", PAD_PS4}, {"Switch Pro Controller", PAD_PRO}, {"Nintendo Switch Joy-Con (L/R)", PAD_JOYCONS}, {"Nintendo Switch Joy-Con (L)", PAD_JOYCON_L}, {"Nintendo Switch Joy-Con (R)", PAD_JOYCON_R}, {"MFi", PAD_GENERIC}, {"Some Gamepad", PAD_GENERIC}, {"", PAD_GENERIC}, {NULL, PAD_GENERIC}};
    for (size_t i = 0; i < sizeof gc / sizeof *gc; i++) CHECK(pad_kind_of_category(gc[i].c) == gc[i].k, "category %s", gc[i].c ? gc[i].c : "(none)");
    static const struct { int vid; const char *n; int nin; pad_kind k; } hid[] = {{0x045e, "GamePad-1", 0, PAD_XBOX}, {0x054c, "Wireless Controller", 0, PAD_PLAYSTATION}, {0x057e, "Pro Controller", 0, PAD_PRO}, {0x0f0d, "HORIPAD S", 1, PAD_PRO}, {0x2dc8, "8BitDo Ultimate", 0, PAD_OTHER}, {0x0e6f, "Afterglow for Xbox", 0, PAD_XBOX}, {0x1234, "GC adapter", 0, PAD_OTHER}, {0x1234, "Controller for PS4", 0, PAD_PS4}, {0x1234, "PS3 Gamepad", 0, PAD_PS3}, {0x0e6f, "Afterglow Gamepad for Xbox 360", 0, PAD_X360}, {0x1234, "", 0, PAD_OTHER}, {0x1234, NULL, 0, PAD_OTHER}};
    for (size_t i = 0; i < sizeof hid / sizeof *hid; i++) CHECK(pad_kind_of_usb(hid[i].vid, hid[i].n, hid[i].nin) == hid[i].k, "USB pad %s", hid[i].n ? hid[i].n : "(none)");
}
static void t_last(void) {
    static pad_last l; static const char who[64]; const void *a = who, *b = who + 1;
    CHECK(!pad_last_press(&l, a, 0) && !l.last, "a report without a button"); CHECK(pad_last_press(&l, a, DM_BTN_A) && l.last == a, "a press"); CHECK(!pad_last_press(&l, a, DM_BTN_A) && l.last == a, "held");
    CHECK(pad_last_press(&l, b, DM_BTN_ZL) && l.last == b, "the first press of another one"); CHECK(!pad_last_press(&l, a, DM_BTN_A) && l.last == b, "one held on the first takes nothing back"); CHECK(pad_last_press(&l, a, DM_BTN_A | DM_BTN_B) && l.last == a, "a second button does");
    CHECK(!pad_last_press(&l, a, DM_BTN_B) && !pad_last_press(&l, NULL, 1) && l.last == a, "letting go does not, nor nobody");
    for (int i = 0; i < 64; i++) CHECK(pad_last_press(&l, who + i, 1) && l.last == who + i, "however many come and go");
    static pad_last c; uint64_t held; CHECK(!pad_last_count(&c, a, &held) && !held, "nobody seen"); pad_last_press(&c, a, 0); pad_last_press(&c, a, DM_BTN_A); pad_last_press(&c, a, DM_BTN_A | DM_BTN_B); pad_last_press(&c, a, DM_BTN_B); CHECK(pad_last_count(&c, a, &held) == 2 && held == DM_BTN_B && !pad_last_count(&c, NULL, &held) && !held, "presses are counted, and what is held");
}
static void t_keys(void) {
    enum { LEFT = 123, RIGHT, DOWN, UP, A = 0, F_ = 3, H = 4, M = 46, TAB = 48, ONE = 18 };
    CHECK(mk_key_down(MK_ESCAPE, 0, 0, 1, 0) == MK_LEAVE_FULL, "Escape leaves full screen"); CHECK(mk_key_down(MK_ESCAPE, 0, 0, 0, 0) == MK_GAME, "not in a window"); CHECK(mk_key_down(MK_ESCAPE, 0, 0, 1, 1) == MK_GAME, "not with a box over the game"); CHECK(mk_key_down(MK_ESCAPE, 0, 1, 1, 0) == MK_GAME, "nor the Escape that closed a box, still held");
    CHECK(mk_key_down(MK_ESCAPE, MK_SHIFT, 0, 1, 0) == MK_GAME && mk_key_down(MK_ESCAPE, MK_COMMAND | MK_OPTION, 0, 1, 0) == MK_SYSTEM, "Escape alone; Command-Option-Escape is macOS's");
    for (unsigned k = LEFT; k <= UP; k++) for (int over = 0; over < 2; over++) CHECK(mk_key_down(k, MK_CONTROL, 0, 1, over) == MK_SYSTEM && mk_key_down(k, MK_CONTROL | MK_SHIFT, 1, 0, over) == MK_SYSTEM && mk_key_down(k, 0, 0, 1, over) == MK_GAME && mk_key_down(k, MK_SHIFT, 0, 1, over) == MK_GAME, "Control with arrow %u is macOS's, with Shift or alone the game's", k);
    static const unsigned digits[] = {18, 19, 20, 21, 23, 22, 26, 28, 25, 29}; for (int i = 0; i < 10; i++) CHECK(mk_key_down(digits[i], MK_CONTROL, 0, 1, 0) == MK_SYSTEM && mk_key_down(digits[i], 0, 0, 1, 0) == MK_GAME, "Control and a number: a Space"); CHECK(mk_key_down(24, MK_CONTROL, 0, 1, 0) == MK_GAME && mk_key_down(27, MK_CONTROL, 0, 1, 0) == MK_GAME, "= and - are no numbers");
    CHECK(mk_key_down(H, MK_COMMAND, 0, 1, 0) == MK_SYSTEM && mk_key_down(M, MK_COMMAND, 0, 0, 1) == MK_SYSTEM && mk_key_down(F_, MK_COMMAND | MK_CONTROL, 0, 1, 0) == MK_SYSTEM && mk_key_down(TAB, MK_COMMAND, 0, 1, 0) == MK_SYSTEM, "Command goes to macOS"); CHECK(mk_key_down(A, 0, 0, 1, 0) == MK_GAME && mk_key_down(A, MK_CONTROL, 0, 1, 0) == MK_GAME, "a letter is the game's");
    double last = 0; CHECK(!mk_spaces(&last, 100, 0), "Control never held"); CHECK(mk_spaces(&last, 101, 1) && mk_spaces(&last, 103.9, 0) && !mk_spaces(&last, 104.1, 0), "held, and 3 s after");
}
// A controller that is gone (pad_gone.h). looked: a look every quarter of a second for so long; what it says and when, from the first of them
static pad_watch w_; static double t_; static uint32_t named; static int opened; static double opened_at, named_at;
static void looked(double s, uint32_t mask, int n, int keys, int told, int can) {
    const double from = t_; opened = 0; named = 0; opened_at = named_at = -1;
    for (int i = 0; i < (int)(s * 4 + .5); i++) { uint32_t l; if (pw_look(&w_, t_, mask, n, keys, told, can, &l)) { opened++; opened_at = t_ - from; } if (l) { named |= l; named_at = t_ - from; } t_ += 0.25; }
}
static void anew(uint32_t mask, int n) { memset(&w_, 0, sizeof w_); looked(1, mask, n, 0, 0, 1); }
static void t_gone(void) {
    memset(&w_, 0, sizeof w_); looked(60, 0, 0, 0, 0, 1); CHECK(!opened && !named, "never one there: nothing");
    anew(1, 1); looked(60, 0, 0, 0, 0, 1); CHECK(opened == 1 && opened_at == 3 && !named, "the only one goes: the guide after 3 s, once (%d, %.2f)", opened, opened_at);
    anew(1, 1); looked(2.75, 0, 0, 0, 0, 1); CHECK(!opened, "not before"); looked(1, 1, 1, 0, 0, 1); looked(2.75, 0, 0, 0, 0, 1); CHECK(!opened, "back in time: the wait begins again"); looked(1, 0, 0, 0, 0, 1); CHECK(opened == 1, "gone again");
    looked(20, 1, 1, 0, 0, 1); CHECK(!opened && !named, "it is back"); looked(4, 0, 0, 0, 0, 1); CHECK(opened == 1, "and gone a second time");
    anew(1, 1); looked(30, 0, 0, 0, 0, 0); CHECK(!opened, "it cannot open: it waits"); looked(1, 0, 0, 0, 0, 1); CHECK(opened == 1 && opened_at == 0, "and opens as soon as it can");
    anew(1, 1); looked(30, 0, 0, 1, 0, 1); looked(30, 0, 0, 0, 0, 1); CHECK(!opened, "somebody plays with the keyboard"); anew(1, 1); looked(30, 0, 0, 0, 1, 0); looked(30, 0, 0, 0, 0, 1); CHECK(!opened, "the guide was open and showed it");
    // One of several
    anew(7, 3); looked(60, 3, 2, 0, 0, 1); CHECK(!opened && named == 4 && named_at == 3, "player 3's, after 3 s (0x%x, %.2f)", named, named_at); looked(60, 3, 2, 0, 0, 1); CHECK(!named, "said once");
    anew(7, 3); looked(2.75, 3, 2, 0, 0, 1); looked(60, 7, 3, 0, 0, 1); CHECK(!named, "a short gap in the radio"); anew(7, 3); looked(60, 1, 1, 0, 0, 1); CHECK(named == 6 && !opened, "two at once"); anew(7, 3); looked(10, 3, 2, 0, 1, 0); looked(10, 3, 2, 0, 0, 1); CHECK(!named, "the guide was open and showed it");
    anew(3, 2); looked(1, 1, 1, 0, 0, 1); looked(60, 0, 0, 0, 0, 1); CHECK(opened == 1 && opened_at == 3 && !named, "one after the other: the guide, and no line under it"); anew(3, 2); looked(1, 1, 1, 0, 0, 1); looked(1, 0, 0, 0, 0, 1); looked(9, 1, 1, 0, 0, 1); CHECK(named == 2 && !opened, "and one of them is back in time: only the other is named");
    // Places that change with everybody there
    anew(15, 4); looked(5, 0, 4, 0, 0, 1); CHECK(!named && !opened, "Reassign Players: nobody is gone"); looked(5, 3, 4, 0, 0, 1); CHECK(!named, "nor as they join one by one"); looked(5, 1, 3, 0, 0, 1); CHECK(named == 2, "then one really goes");
    anew(3, 2); looked(10, 1, 2, 0, 0, 1); CHECK(!named, "two Joy-Con join: one player, still two of them"); looked(10, 0, 0, 0, 0, 1); CHECK(opened == 1, "both go");
    static const struct { uint32_t p; const char *is; } line[] = {{1, "Player 1's controller is gone"}, {4, "Player 3's controller is gone"}, {128, "Player 8's controller is gone"}, {6, "Players 2 and 3 lost their controllers"}, {0x16, "Players 2, 3 and 5 lost their controllers"}, {0xfe, "Players 2, 3, 4, 5, 6, 7 and 8 lost their controllers"}};
    for (size_t i = 0; i < sizeof line / sizeof *line; i++) { char s[96]; CHECK(!strcmp(pw_words(line[i].p, s, sizeof s), line[i].is), "'%s'", s); clean("the line", s); } char tiny[8]; pw_words(0xfe, tiny, sizeof tiny); CHECK(strlen(tiny) == 7, "cut, not past its end");
}
// New places for everyone, with the top button, over the running game only
static void seats(int n, int first, int merged) { memset(q.seats, 0, sizeof q.seats); q.nseats = n; q.merged = merged; for (int i = 0; i < n; i++) q.seats[i] = (cg_seat){.kind = PAD_XBOX, .player = first ? first + i : 0}; }
static uint64_t had[2]; static uint32_t hits[2];
static void held(int n_, uint64_t a, uint64_t b, int n) {   // n_ controllers and what each holds, for n steps
    static const char id[2]; while (n--) { const uint64_t is[2] = {a, b}; cg_pad p[2]; for (int i = 0; i < n_; i++) { hits[i] += (is[i] & ~had[i]) != 0; had[i] = is[i]; p[i] = (cg_pad){.who = &id[i], .held = is[i], .presses = hits[i]}; } now += 0.016; cg_meet(&q, now, p, n_); cg_step(&q, now, a | b, still); }
}
static void one(uint64_t a, int n) { held(1, a, 0, n); }
static void two(uint64_t a, uint64_t b, int n) { held(2, a, b, n); }
static void t_again(void) {
    fresh(); seats(2, 1, 0); one(0, 30); one(DM_BTN_X, 200); one(0, 1); CHECK(!q.ask && q.page == CG_START && q.phase == CG_OPEN && !cg_can_again(&q), "as the app starts the top button does nothing");
    fresh(); cg_in_game(&q); seats(2, 1, 0); for (int i = 0; i < 40; i++) { one(DM_BTN_X, 5); one(0, 10); } CHECK(!q.ask, "jump, hit four times a second by someone who still plays: nothing");
    one(0, 650); one(DM_BTN_X, 60); CHECK(!q.ask, "held for less than a second: nothing"); one(0, 1); CHECK(q.blocked,"short release opens menu"); one(DM_BTN_B,1); one(0,1); one(DM_BTN_X, 65); CHECK(q.ask && q.phase == CG_OPEN, "held for a second: it asks for new places");
    q.ask = 0; seats(2, 0, 0); one(DM_BTN_X, 20); seats(2, 1, 0); one(DM_BTN_X, 200); CHECK(!q.ask, "once for each hold, also when the others have their places by then"); one(0, 1); one(DM_BTN_X, 65); CHECK(q.ask, "held again");
    fresh(); cg_open(&q, DM_BTN_X, still); cg_in_game(&q); seats(2, 1, 0); one(DM_BTN_X, 200); CHECK(!q.ask, "held from before the guide: not meant"); fresh(); cg_in_game(&q); seats(2, 1, 0); one(0, 1); cg_go(&q, CG_XBOX); one(DM_BTN_X, 30); cg_go(&q, CG_START); one(DM_BTN_X, 200); CHECK(!q.ask, "nor from another page");
    static const struct { int n, first, merged, page, can; } is[] = {{0, 0, 0, CG_START, 0}, {1, 1, 0, CG_START, 0}, {1, 2, 0, CG_START, 1}, {2, 1, 0, CG_START, 1}, {8, 1, 0, CG_START, 1}, {2, 0, 0, CG_START, 0}, {2, 1, 1, CG_START, 0}, {2, 1, 0, CG_XBOX, 0}};
    for (size_t i = 0; i < sizeof is / sizeof *is; i++) { fresh(); cg_in_game(&q); seats(is[i].n, is[i].first, is[i].merged); cg_go(&q, is[i].page); one(0, 30); CHECK(cg_can_again(&q) == is[i].can, "case %d: offered", (int)i); one(DM_BTN_X, 65); one(0, 1); CHECK(q.ask == is[i].can, "case %d: done", (int)i); }
    fresh(); cg_in_game(&q); cg_open(&q, 0, still); CHECK(!q.during && !q.ask && !q.again, "opened again as the app starts: nothing is left of it");
    // Each by itself: two who hit it in turns, so that it is never up, hold nothing; one who leaves with it down neither
    fresh(); cg_in_game(&q); seats(2, 1, 0); two(0, 0, 1); for (int i = 0; i < 40; i++) { two(DM_BTN_X, 0, 30); two(DM_BTN_X, DM_BTN_X, 10); two(0, DM_BTN_X, 30); two(DM_BTN_X, DM_BTN_X, 10); } CHECK(!q.ask, "two players' jumps, one always down: nobody loses the place");
    two(0, 0, 650); two(DM_BTN_X, 0, 30); for (int i = 0; i < 6; i++) { two(DM_BTN_X, DM_BTN_X, 3); two(DM_BTN_X, 0, 3); } CHECK(q.ask, "one holds it for a second while the other hits it: asked for");
    fresh(); cg_in_game(&q); seats(2, 1, 0); two(0, 0, 1); two(0, DM_BTN_X, 30); one(0, 5); two(0, DM_BTN_X, 100); CHECK(!q.ask, "gone with it down, and back with it down: not meant"); two(0, 0, 1); two(0, DM_BTN_Y, 5); two(0, 0, 1); two(0, DM_BTN_X, 65); CHECK(q.ask, "pressed anew: meant");
}
int main(void) {
    t_pages(); t_rejoin(); t_rejoin_mapped(); t_join(); t_close(); t_edit(); t_empty_frames(); t_wanted(); t_words(); t_roster(); t_gone(); t_again(); t_glyphs(); t_last(); t_keys();
    printf("t_ctrl_guide: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
