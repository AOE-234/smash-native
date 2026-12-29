// The host controller screen. Each hand owns its inputs and menu. Only the
// middle key requests Play. The roster and the five help pages are shared.
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include "host_nav.h"
#include "pad_glyph.h"
#include "ctrl_pair.h"

typedef enum { CG_IDLE, CG_OPEN, CG_SETTLE } cg_phase;   // as osk_phase
enum { CG_START, CG_JOYCON, CG_SWITCH2, CG_PRO, CG_XBOX, CG_PLAYSTATION, CG_PAGES };
#define CG_ELSE (1u << CG_PAGES)   // in connected: a controller is there that none of the pages is about
#define CG_TAP_S 0.50   // L or R held longer turns nothing: it is half of a hold, or a hand that waits for the other
#define CG_CLOSE(k) (((k) == PAD_JOYCON_L || (k) == PAD_JOYCON2_L) ? DM_BTN_MINUS : DM_BTN_PLUS)
#define CG_HOLD_S 1.0
enum { CG_KNOWN, CG_NEW, CG_JOINING, CG_MET = 32, CG_SEATS = 16, CG_PLAYERS = 8 };
enum { CG_LINEUP, CG_TEST, CG_CONNECT };
enum { CG_NAME, CG_PLACE, CG_CONTROLS, CG_LINK, CG_LEAVE, CG_ROWS };
enum { CG_NOOP, CG_MOVE, CG_DROP, CG_CYCLE, CG_TYPE, CG_BUZZ };
typedef struct {
    const void *who; uint64_t held; uint32_t presses; int waiting, before;
    pad_kind kind; int player; int32_t axes[4]; uint64_t taps; float lt, rt;
} cg_pad;
typedef struct {
    const void *who; uint32_t presses; int here, state;
    host_nav nav; cg_pad pad; hn_event event;
    uint64_t previous; double since[16], hit[4], activity, joined, idle, top, done, bumper;
    int edit, row, action, by, blocked, reset, fresh, direction;
} cg_met;
typedef struct { const void *who; pad_kind kind; int player; uint32_t there; } cg_seat;
typedef struct {
    cg_phase phase; host_nav nav; int page;
    uint64_t lr; int lr_off; double lr_at;
    pad_kind hand; int player; uint32_t connected, mine;
    int custom; cg_seat seats[CG_SEATS]; int nseats; const void *used; int merged;
    cg_met met[CG_MET]; int looked, air, during, ask, again;
    uint32_t rev;
    int mode, blocked, previousCount; const void *owner;
    double now, began, arrival, sweep, animate, emptyFrame;
    pair_display radio; int settings; double connectAt;
    uint32_t lost; pad_kind missing[CG_PLAYERS];
} ctrl_guide;
static inline cg_met *cg_find(ctrl_guide *q, const void *who) {
    for (int i = 0; i < CG_MET; i++) if (who && q->met[i].here && q->met[i].who == who) return &q->met[i];
    return NULL;
}
static inline int cg_knows(const ctrl_guide *q, const void *who) {
    for (int i = 0; i < CG_MET; i++) if (q->met[i].here && who == q->met[i].who) return 1;
    return 0;
}
static inline void cg_top_used(ctrl_guide *q) {
    for (int i = 0; i < CG_MET; i++) {
        cg_met *m = &q->met[i]; m->top = m->done = m->bumper = 0; m->reset = 1;
    }
}
static inline void cg_mask(ctrl_guide *q, uint64_t b, const int32_t a[4]) {
    hn_mask(&q->nav, b, a); q->lr = 0; q->lr_off = 0; cg_top_used(q);
}
static inline void cg_open(ctrl_guide *q, uint64_t b, const int32_t a[4]) {
    *q = (ctrl_guide){.phase=CG_OPEN, .rev=q->rev+1}; cg_mask(q, b, a);
}
static inline void cg_in_game(ctrl_guide *q) { q->during = 1; }
static inline void cg_close(ctrl_guide *q) {
    if (q->phase != CG_OPEN) return;
    q->phase = CG_SETTLE; q->rev++;
    q->mode = CG_LINEUP; q->page = CG_START; q->owner = NULL; q->sweep = 0; q->settings = 0;
    memset(q->met, 0, sizeof q->met);
}
static inline void cg_go(ctrl_guide *q, int page) {
    if (q->phase == CG_OPEN && page >= 0 && page < CG_PAGES && (page != q->page || q->mode)) {
        q->page = page; q->mode = CG_LINEUP; q->owner = NULL; q->rev++; cg_top_used(q);
    }
}
static inline void cg_turn(ctrl_guide *q, int by) { cg_go(q, ((q->page + by) % CG_PAGES + CG_PAGES) % CG_PAGES); }
// The controllers there are, before every step: the first time those that were there as the guide opened
static inline void cg_meet(ctrl_guide *q, double now, const cg_pad *pads, int n) {
    if (q->phase != CG_OPEN) return;
    int first = !q->looked, was[CG_MET]; q->looked = 1; q->now = now;
    if (first) { q->began = now; q->arrival = now - 2; }
    if (n != q->previousCount) {
        q->arrival = !first && n > q->previousCount ? now : now-2;
        q->previousCount = n; q->rev++; q->animate = now + .4;
        if (!n) { q->began = now; q->animate = q->emptyFrame = 0; }
    }
    for (int i = 0; i < CG_MET; i++) { was[i] = q->met[i].here; q->met[i].here = 0; }
    for (int i = 0; i < n; i++) {
        const cg_pad *p = &pads[i]; cg_met *m = NULL, *empty = NULL;
        if (!p->who) continue;
        for (int j = 0; j < CG_MET; j++) {
            if (q->met[j].who == p->who) m = &q->met[j];
            else if (!q->met[j].here && !was[j] && (!empty || !q->met[j].who)) empty = &q->met[j];
        }
        int returned = m && !was[m-q->met];
        if (!m || returned) {
            if (!m && !(m = empty)) continue;
            int ready = !returned && !p->waiting && (first || p->before);
            *m = (cg_met){.who=p->who, .presses=first ? p->presses : returned ? m->presses : 0,
                .state=ready?CG_KNOWN:CG_NEW, .joined=now-2, .activity=now-2, .reset=first};
        }
        m->here = 1; m->fresh = 0; m->action = CG_NOOP;
        uint64_t b = (p->held | p->taps) & 0xffff;
        if (m->state == CG_NEW && !p->waiting && p->presses != m->presses) {
            m->state = CG_JOINING; m->joined = now; m->fresh = 1; m->action = CG_BUZZ;
            q->animate = now + 1; q->rev++;
        }
        if (m->state == CG_JOINING && (!b || now-m->joined>=5)) m->state = CG_KNOWN;
        if (m->reset || m->state != CG_KNOWN || (p->kind != m->pad.kind && m->pad.who)) {
            hn_mask(&m->nav,b,p->axes); m->reset = 0; m->top = m->done = m->bumper = 0;
        }
        m->presses = p->presses;
        int changed = m->previous != b || memcmp(m->pad.axes,p->axes,sizeof p->axes) ||
            m->pad.lt != p->lt || m->pad.rt != p->rt || m->pad.player != p->player;
        if (changed) { q->rev++; m->activity = now; if (q->animate < now+.21) q->animate = now+.21; }
        m->pad = *p; m->pad.held = b;
        m->event = hn_step(&m->nav,now,b,p->axes,0);
        int wasBlocked=m->blocked;
        m->blocked = m->state != CG_NEW && now-m->joined < 1;
        for (int j=0;j<16;j++) {
            unsigned bit = 1u<<j;
            if ((b & bit) && !(m->previous & bit)) m->since[j] = now;
            if (j<4 && (m->previous & bit) && !(b & bit)) m->hit[j] = now;
            if ((b & bit) && now-m->since[j]<5 && !(bit == CG_CLOSE(p->kind) && (m->event.pressed & bit))) m->blocked = 1;
        }
        if(m->blocked!=wasBlocked)q->rev++;
        m->previous = b;
    }
    if (q->owner && !cg_knows(q,q->owner)) cg_go(q,CG_START);
}
// Every place is free again: the next press of each controller is for its place, and closes nothing
static inline void cg_again(ctrl_guide *q) { if (q->phase != CG_OPEN) return; for (int i = 0; i < CG_MET; i++) if (q->met[i].here) { q->met[i].state = CG_NEW; q->met[i].edit = 0; } q->lost = 0; cg_top_used(q); q->again = 1; q->rev++; }
static inline int cg_can_again(const ctrl_guide *q) {   // not for one player who is player 1 already
    if (!q->during || q->page != CG_START || q->mode || q->merged) return 0;
    if(q->lost && q->nseats) return 1;
    for (int i = 0; i < q->nseats; i++) if (q->seats[i].player > (q->nseats == 1)) return 1; return 0;
}
// L and R as they are held now (without what was held before the guide had them): the page to turn by, once both are up again
static inline int cg_lr(ctrl_guide *q, double now, uint64_t held) {
    held &= DM_BTN_L | DM_BTN_R;
    if (held) {
        if (!q->lr) { q->lr_at = now; q->lr_off = 0; }
        q->lr |= held; if (q->lr == (DM_BTN_L | DM_BTN_R)) q->lr_off = 1;
        return 0;
    }
    int by = q->lr && !q->lr_off && now - q->lr_at <= CG_TAP_S ? (q->lr & DM_BTN_R ? 1 : -1) : 0;
    q->lr = 0;
    return by;
}
static inline void cg_choose(ctrl_guide *q, cg_met *m) {
    if (m->row == CG_NAME) m->action = CG_TYPE;
    if (m->row == CG_PLACE) { m->action = CG_MOVE; m->by = 1; }
    if (m->row == CG_CONTROLS) { q->mode = CG_TEST; q->owner = m->who; m->edit = 0; cg_top_used(q); }
    if (m->row == CG_LINK) {
        q->mode=CG_CONNECT; q->owner=m->who; m->edit=0; q->radio.focus=0;
        q->connectAt=q->now; cg_top_used(q);
    }
    if (m->row == CG_LEAVE && !q->merged) { m->action = CG_DROP; m->edit = 0; m->state = CG_NEW; }
    q->rev++;
}
static inline void cg_player_step(ctrl_guide *q, cg_met *m, double now) {
    hn_event e = m->event; uint64_t held = m->nav.was;
    if (q->mode == CG_TEST) {
        if (q->owner != m->who) return;
        if (e.pressed & DM_BTN_B) m->done = now;
        if (!(held & DM_BTN_B)) m->done = 0;
        uint64_t side = held & (DM_BTN_L|DM_BTN_R);
        uint64_t together=side;
        for(int i=0;i<CG_MET;i++)if(q->met[i].here)together|=q->met[i].pad.held & (DM_BTN_L|DM_BTN_R);
        if (!side) m->bumper = 0;
        else if (held != side || together == (DM_BTN_L|DM_BTN_R)) m->bumper = -1;
        else if (!m->bumper) { m->bumper = now; m->direction = side == DM_BTN_L ? -1 : 1; }
        if (m->done || m->bumper>0) q->rev++;
        if (m->done && now-m->done >= .8) cg_go(q,CG_START);
        else if (m->bumper>0 && now-m->bumper >= .8) { q->mode = CG_CONNECT; q->connectAt=now; q->radio.focus=0; cg_top_used(q); q->rev++; }
        return;
    }
    if (m->edit) {
        if (e.pressed || e.dir) { m->idle = now; q->rev++; }
        if (e.pressed & (DM_BTN_B|CG_CLOSE(m->pad.kind)) || now-m->idle>=10) { m->edit = 0; q->rev++; }
        else if (e.dir == HN_UP || e.dir == HN_DOWN) m->row = (m->row + CG_ROWS + (e.dir == HN_UP ? -1 : 1)) % CG_ROWS;
        else if ((e.dir == HN_LEFT || e.dir == HN_RIGHT) && m->row <= CG_PLACE && !q->merged) {
            m->by = e.dir == HN_LEFT ? -1 : 1; m->action = m->row == CG_PLACE ? CG_MOVE : CG_CYCLE;
        } else if (e.pressed & DM_BTN_A) cg_choose(q,m);
        return;
    }
    if (e.pressed & DM_BTN_X) m->top = now;
    if (m->top>0) {
        if (!(held & DM_BTN_X)) { m->edit = 1; m->row = CG_LINK; m->idle = now; m->top = 0; q->rev++; }
        else if (cg_can_again(q)) {
            q->rev++;
            if (now-m->top >= CG_HOLD_S) { q->ask = 1; cg_top_used(q); }
        }
    }
}
static inline cg_phase cg_step(ctrl_guide *q, double now, uint64_t b, const int32_t a[4]) {
    q->now = now;
    if (q->sweep) {
        if (now-q->sweep >= .57) { q->sweep = 0; cg_close(q); }
        else q->rev++;
        return q->phase;
    }
    if (q->phase == CG_SETTLE && hn_settled(&q->nav, now, b, a)) q->phase = CG_IDLE;
    if (q->phase != CG_OPEN) return q->phase;
    int blocked = 0, play = 0, mode = q->mode, help = q->page || mode == CG_CONNECT;
    uint64_t helpKeys = 0; const int32_t *stick = NULL;
    for (int i=0;i<CG_MET;i++) {
        cg_met *m = &q->met[i]; if (!m->here || m->state == CG_NEW) continue;
        if (m->edit || m->blocked) blocked = 1;
        if (help && m->edit && now-m->idle>=10) {m->edit=0; q->rev++;}
        if (m->state == CG_KNOWN && !m->edit && mode != CG_TEST && (m->event.pressed & CG_CLOSE(m->pad.kind))) play = 1;
        if (help) {
            helpKeys |= m->nav.was;
            if (!hn_stick_neutral(m->pad.axes,0)) stick = m->pad.axes;
        } else if (q->mode == mode && !q->ask) cg_player_step(q,m,now);
        if (m->edit) blocked = 1;
    }
    if (blocked != q->blocked) { q->blocked = blocked; q->rev++; }
    if (help) {
        int32_t zero[4]={0}; hn_dir was = q->nav.dir;
        hn_event e = hn_step(&q->nav,now,q->looked ? helpKeys : b,q->looked ? (stick ?: zero) : a,0);
        int by = cg_lr(q,now,q->nav.was);
        if (e.dir && e.dir != was) by = (e.dir == HN_RIGHT)-(e.dir == HN_LEFT);
        if (mode==CG_CONNECT && (e.pressed&DM_BTN_A)) {
            static const int page[]={CG_XBOX,CG_PLAYSTATION,CG_PRO,CG_JOYCON,CG_SWITCH2,CG_SWITCH2};
            if(!q->radio.focus)q->settings=1; else cg_go(q,page[q->radio.focus]);
        } else if(mode==CG_CONNECT && e.dir) {
            q->radio.focus=(q->radio.focus+((e.dir==HN_LEFT || e.dir==HN_UP)?5:1))%6; q->rev++;
        } else if (e.pressed & (DM_BTN_A|DM_BTN_B|DM_BTN_MINUS)) cg_go(q,CG_START);
        else if (by) cg_turn(q,by);
        if (!q->looked && (e.pressed & CG_CLOSE(q->hand))) play = 1;
    }
    if (play && !blocked && !q->ask) {
        cg_go(q,CG_START);
        if (q->nseats) { q->sweep = now; q->rev++; } else cg_close(q);
    }
    double t = now-q->began;
    if (q->animate>0) { q->rev++; if(q->animate<=now)q->animate=0; }
    // Match CSStage's empty screen. Each six-second detail only moves for
    // the first quarter second. Include the final frame even on a late tick.
    if (q->looked && !q->page && !q->mode && !q->previousCount && !q->lost &&
        !q->radio.count && !q->radio.air && !q->radio.failed && t>8) {
        double end = 8 + 6 * (int)((t-8)/6) + .25;
        double frame = t < end ? t : end;
        if (frame != q->emptyFrame) { q->emptyFrame = frame; q->rev++; }
    }
    return q->phase;
}
// The page about a kind of controller; the first one when none is
static inline int cg_page_of(pad_kind k) {
    switch (k) {
    case PAD_JOYCONS: case PAD_JOYCON_L: case PAD_JOYCON_R: return CG_JOYCON;
    case PAD_PRO2: case PAD_JOYCONS2: case PAD_JOYCON2_L: case PAD_JOYCON2_R: return CG_SWITCH2;
    case PAD_PRO: return CG_PRO;
    case PAD_XBOX: case PAD_X360: return CG_XBOX;
    case PAD_PLAYSTATION: case PAD_PS4: case PAD_PS3: return CG_PLAYSTATION;
    default: return CG_START;
    }
}
// Its bit in connected
static inline uint32_t cg_there(pad_kind k) { int p = cg_page_of(k); return k == PAD_KEYBOARD ? 0 : p == CG_START ? CG_ELSE : 1u << p; }
// mine: the bit of the controller in hand itself
static inline void cg_hands(ctrl_guide *q, pad_kind hand, int player, uint32_t connected, uint32_t mine) {
    if (q->hand == hand && q->player == player && q->connected == connected && q->mine == mine) return;
    q->hand = hand; q->player = player; q->connected = connected; q->mine = mine; q->rev++;
}
static inline void cg_air(ctrl_guide *q, int air) { if (q->air != air) { q->air = air; q->rev++; } }
// Everyone there is, called with cg_hands. The bits of connected cannot tell two controllers of one kind from one, so any seat that comes, goes, joins, changes or is used is drawn
static inline void cg_roster(ctrl_guide *q, const cg_seat *s, int n, const void *used, int merged) {
    if (n > CG_SEATS) n = CG_SEATS;
    if (n < 0 || !s) n = 0;
    int same = q->nseats == n && q->used == used && q->merged == !!merged;
    for (int i = 0; same && i < n; i++) same = q->seats[i].who == s[i].who && q->seats[i].kind == s[i].kind && q->seats[i].player == s[i].player && q->seats[i].there == s[i].there;
    if (same) return;
    for (int i = 0; i < n; i++) q->seats[i] = s[i];
    q->nseats = n; q->used = used; q->merged = !!merged; q->rev++;
}
static inline int cg_joined(const ctrl_guide *q) { int n = 0; for (int i = 0; i < q->nseats; i++) n += q->seats[i].player > 0; return n; }
static inline int cg_waiting(const ctrl_guide *q) { return q->nseats - cg_joined(q); }
// Where everyone sits: 4 places, or 8 once there is a fifth player or controller. at: which of seats is in a place, -1 a free one. A player keeps the place of their number whoever leaves; who waits, and
// every controller when all are player 1, takes the first free one. More than there are places for are not shown
static inline int cg_places(const ctrl_guide *q, int at[CG_PLAYERS]) {
    int n = 4; for (int i = 0; i < CG_PLAYERS; i++) at[i] = -1;
    for (int i = 0; i < q->nseats; i++) if (q->nseats > 4 || q->seats[i].player > 4) n = CG_PLAYERS;
    for (int pass = 0; pass < 2; pass++) for (int i = 0; i < q->nseats; i++) {
        int p = q->seats[i].player, own = !q->merged && p > 0 && p <= CG_PLAYERS;
        if (own != !pass) continue;
        int c = own ? p - 1 : 0; if (!own || at[c] >= 0) { for (c = 0; c < n && at[c] >= 0; c++) {} }
        if (c < n) at[c] = i;
    }
    return n;
}
// Whether it opens with the app: always, but not in a run that presses the buttons itself (DM_KEYS, DM_CTL, DM_FIGHT: nobody is there to close it). DM_NO_GUIDE=1 keeps it away, DM_NO_GUIDE=0 shows it there too
static inline int cg_wanted(const char *no_guide, const char *keys, const char *ctl, const char *fight) {
    if (no_guide && *no_guide) return atoi(no_guide) == 0;
    return !((keys && *keys) || (ctl && *ctl) || (fight && *fight));
}

// ---- The words. say: under the pictures of the steps, two lines each, six words at most together; the rest is what VoiceOver reads in their place: steps, what to do, in order; rows: a name and what there
// is to know about it. The first page has none of these: its words are cg_ways, cg_title and those after them
typedef struct { const char *name, *text; } cg_row;
typedef struct { const char *tab, *title, *say[3][2], *steps[3]; cg_row rows[4]; } cg_page;
static const cg_page cg_pages[CG_PAGES] = {
    [CG_START] = {"Start", "No controllers connected", {{0}}, {0}, {{0}}},   // cg_title once one is there
    [CG_JOYCON] = {"Joy-Con", "Connect a Switch 1 Joy-Con", {{"Allow Bluetooth", "if asked"}, {"Hold side button", "until lights flash"}, {"Let go", "and wait"}},
        {"Allow Bluetooth if your Mac asks.", "Hold the small round button on the Joy-Con's flat side, between the four lights and the SR button on a left one, the SL button on a right one, until its lights flash.", "Let go and wait. Repeat for the other Joy-Con."},
        {{"One player", "Left and right work together on their own."}, {"Two players", "On one Joy-Con, hold SL and SR for 3\xC2\xA0seconds. Then turn both sideways."}, {"Join again", "Hold L on the left and R on the right for 3\xC2\xA0seconds."}}},
    [CG_SWITCH2] = {"Switch 2", "Connect a Switch 2 controller", {{"Allow Bluetooth", "if asked"}, {"Hold round button", "until lights move"}, {"Let go.", "It connects"}},
        {"If your Mac asks about Bluetooth, click Allow.", "Hold the small round button until the lights move: on the flat side of a Joy-Con 2, or on the top edge of a Pro Controller 2 beside the USB socket.", "Let go. It connects automatically. Repeat for the other Joy-Con. Next time, just press any button."},
        {{"One player", "Left and right work together on their own."}, {"Two players", "Hold SL and SR on one for 3\xC2\xA0seconds. Sideways, SL grabs and SR shields."}, {"Join again", "Hold L on the left and R on the right for 3\xC2\xA0seconds."}}},
    [CG_PRO] = {"Switch Pro", "Connect a Switch 1 Pro Controller", {{"Allow Bluetooth", "if asked"}, {"Hold top button", "until lights flash"}, {"Let go", "and wait"}},
        {"Allow Bluetooth if your Mac asks.", "Hold the small round button beside the USB socket on the controller's top edge, until the lights at its bottom flash.", "Let go and wait for your controller."},
        {{"With a cable", "Plug it into your Mac and press any button."}, {"Next time", "Just press any button. It connects by itself."}}},
    [CG_XBOX] = {"Xbox", "Connect an Xbox controller", {{"Press Xbox", "to turn on"}, {"Hold top button", "until Xbox flashes"}, {"Click Connect", "in Bluetooth"}},
        {"Press the Xbox button to turn it on.", "Hold the small round button beside the USB socket on its top edge, until the Xbox button flashes fast.", "On your Mac, open System Settings, then Bluetooth. Click Connect next to its name."},
        {{"With a cable", "Plug it into your Mac and press any button."}, {"Next time", "Press the Xbox button. It connects by itself."}}},
    [CG_PLAYSTATION] = {"PlayStation", "Connect a PS5 or PS4 controller", {{"Unplug it", "Hold PS until off"}, {"Hold PS + Create", "until light flashes"}, {"Let go", "and wait"}},
        {"The controller must be unplugged and off: pull out its cable, then hold the PS button for ten seconds, until its light goes out.", "On a PS5 controller, hold PS and Create together until the light flashes. On a PS4 controller, hold PS and Share together until the light flashes.", "Let go and wait for your controller."},
        {{"With a cable", "Plug it into your Mac and press any button."}, {"Next time", "Press the PS button. It connects by itself."}, {"On a PS4 controller", "Hold PS + Share instead."}}},
};
// The first page's columns, how each kind connects over Bluetooth: act and where are the two lines under its pictures, aloud what VoiceOver says instead (cg_way_end goes on from it). The two of Switch 2
// connect by themselves, the others from the Mac's settings, which is said once under each group. A click opens page
typedef struct { const char *name; int page; const char *act, *where, *aloud; } cg_way;
enum { CG_WAYS = 6, CG_BY_SETTINGS = 4 };   // the first CG_BY_SETTINGS of them end in the Mac's Bluetooth settings
static const cg_way cg_ways[CG_WAYS] = {
    {"Joy-Con", CG_JOYCON, "Hold button", "on the flat side", "Hold the small round button on the flat side"},
    {"Switch Pro", CG_PRO, "Hold button", "on the top edge", "Hold the small round button on the top edge, beside the USB socket,"},
    {"Xbox", CG_XBOX, "Turn on, then hold", "the button on top", "Press the Xbox button to turn it on, then hold the small round button on the top edge"},
    {"PlayStation", CG_PLAYSTATION, "Hold PS + Create", "PS4: PS + Share", "Hold PS and Create together, or PS and Share on a PS4 controller,"},
    {"Joy-Con 2", CG_SWITCH2, "Hold button", "on the flat side", "Hold the small round button on the flat side"},
    {"Switch 2 Pro", CG_SWITCH2, "Hold button", "on the top edge", "Hold the small round button on the top edge, beside the USB socket,"},
};
static const char cg_usb_words[] = "USB controllers plug right in", cg_join_word[] = "Join", cg_first_word[] = "First to press is P1", cg_again_word[] = "Hold to Reassign Players";   // cg_join_word: in place of a number
static const char *const cg_wait_words[2][2] = {{"Press any button", NULL}, {"Press a", "button"}};   // in one of 4 seats, of 8
static const char *const cg_group[2] = {"Bluetooth", "Switch 2 \xC2\xB7 Auto-connect"}, *const cg_finish[2] = {"Hold until lights flash, then click \xE2\x80\x9C" "Connect\xE2\x80\x9D in Bluetooth settings", "Let go when lights move"};   // over and under the columns of each group
static const char *const cg_foot[2] = {"to turn the page", "for full steps and controls"}, cg_foot_none[] = "Turn on a controller, or connect a new one as shown above";   // the first page's is the second; cg_foot_none: no controller is there whose buttons could be named
static const char *const cg_no_air[2] = {"Bluetooth is off. Turn it on in System Settings, or use a cable", "Allow Bluetooth in Mac Privacy & Security or use a cable"};   // instead of the foot (air 1, 2)
static const char *const cg_modes[2][3] = {{"1 player \xC2\xB7 Together", "Together automatically", "Rejoin: Hold L + R \xC2\xB7 3 sec"}, {"2 players \xC2\xB7 Sideways", "Hold SL + SR \xC2\xB7 3 sec", "On one Joy-Con"}};   // the two ways to hold Joy-Con
static const char *const cg_way_end[2] = {" until the lights flash, then click Connect in Bluetooth settings", " until the lights move. Let go, and it connects"};   // aloud, after cg_ways' own words: the Mac's settings, by itself
// The column a controller belongs to, -1 none; whether one of a column's kind is there
static inline int cg_way_of(pad_kind k) { k = pad_kind_make(k); return k == PAD_PRO2 ? 5 : k == PAD_JOYCONS2 || k == PAD_JOYCON2_L || k == PAD_JOYCON2_R ? 4 : k == PAD_JOYCONS || k == PAD_JOYCON_L || k == PAD_JOYCON_R ? 0 : k == PAD_PRO ? 1 : k == PAD_XBOX ? 2 : k == PAD_PLAYSTATION ? 3 : -1; }
static inline int cg_way_there(const ctrl_guide *q, int way) { for (int i = 0; i < q->nseats; i++) if (cg_way_of(q->seats[i].kind) == way) return 1; return 0; }
// A controller's name in its seat, and aloud
static inline const char *cg_name(pad_kind k) { static const char *const n[PAD_KINDS] = {"Switch Pro", "Joy-Con", "Joy-Con L", "Joy-Con R", "Switch 2 Pro", "Joy-Con 2", "Joy-Con 2 L", "Joy-Con 2 R", "Xbox", "PlayStation", "Xbox", "PlayStation", "PlayStation", "Controller", "Controller", "Controller"}; return k >= 0 && k < PAD_KINDS ? n[k] : "Controller"; }
static inline const char *cg_name_aloud(pad_kind k) { return pad_kind_sideways(k) ? pad_kind_name(k) : cg_name(k); }
// How many play; how many are there while none has joined, or when all of them are player 1 together
static inline const char *cg_title(const ctrl_guide *q, char *to, size_t size) {
    int p = cg_joined(q), n = q->nseats, all = !p || q->merged; if (!n) return cg_pages[CG_START].title;
    int of = all ? n : p; snprintf(to, size, "%d %s%s %s", of, all ? "controller" : "player", of == 1 ? "" : "s", p ? "ready" : "connected"); return to;
}
// Beside it: how many of those who wait can still join, or that eight play and who waits; that several controllers are one player. "" when there is nothing to add, or nobody plays yet
#define CG_FULL "8 players max"
static inline const char *cg_note(const ctrl_guide *q, char *to, size_t size) {
    int p = cg_joined(q), w = cg_waiting(q), room = CG_PLAYERS - p; if (!p) return q->again && q->nseats > 1 ? cg_first_word : "";
    if (q->merged) return q->nseats < 2 ? "" : q->nseats == 2 ? "Both controllers play as P1" : "All controllers play as P1";
    if (!w) return "";
    if (room > 0) { snprintf(to, size, "%d more to join", w < room ? w : room); return to; }
    if (w > 1) return CG_FULL;
    for (int i = 0; i < q->nseats; i++) if (!q->seats[i].player) snprintf(to, size, CG_FULL " \xC2\xB7 %s waiting", cg_name(q->seats[i].kind));
    return to;
}
// One Joy-Con held sideways: which of its four buttons (0 right, 1 down, 2 up, 3 left, as it stands upright) is at a place in the player's hands (PG_A right, PG_B bottom, PG_X top, PG_Y left). The left
// one is turned with its top to the left, the right one with its top to the right (pad_jc1.h jc1_sideways_buttons)
static inline int cg_sideways_face(int right, int place) { static const int of[2][4] = {{1, 3, 0, 2}, {2, 0, 3, 1}}; return of[!!right][place & 3]; }
// What the button at a place does in Smash, as the game is set up at first. at: PG_A right, PG_B bottom, PG_X top, PG_Y left, as they sit on the controller
static inline const char *cg_does(int at, pad_kind k, int letters) {
    static const char *const does[4] = {"Attack", "Special", "Jump", "Jump"};
    if (at < PG_A || at > PG_Y) return "";
    return does[pad_kind_by_letters(k, letters) ? at ^ 1 : at];
}
