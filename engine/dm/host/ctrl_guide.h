// Controller lineup, live controls, connection instructions and five help pages.
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include "host_nav.h"
#include "pad_glyph.h"
#include "ctrl_pair.h"

typedef enum { CG_IDLE, CG_OPEN, CG_SETTLE } cg_phase;   // as osk_phase
enum { CG_NONE, CG_JOYCON, CG_SWITCH2, CG_PRO, CG_XBOX, CG_PLAYSTATION, CG_PAGES };
#define CG_ELSE (1u << CG_PAGES)   // in connected: a controller is there that none of the pages is about
#define CG_TAP_S 0.50   // L or R held longer turns nothing: it is half of a hold, or a hand that waits for the other
#define CG_CLOSE(k) (((k) == PAD_JOYCON_L || (k) == PAD_JOYCON2_L) ? DM_BTN_MINUS : DM_BTN_PLUS)
enum { CG_KNOWN, CG_NEW, CG_MET = 32, CG_SEATS = 16, CG_PLAYERS = 8 };
enum { CG_LINEUP, CG_TEST, CG_CONNECT };
// Help uses CG_LINEUP with a page number. Connect uses A to open that page.
static inline uint64_t cg_play_buttons(int mode,pad_kind k) {
    return mode==CG_TEST ? 0 : CG_CLOSE(k) | (mode==CG_LINEUP ? DM_BTN_A : 0);
}
// No controller, one family, or positions shared by all live controllers.
// With conflicting positions in letter mode no one button describes them.
typedef struct { pad_kind kind; int live, mixed, bottom, conflict; } cg_legend;
static inline void cg_add_pad(cg_legend *v,pad_kind k,int letters) {
    int bottom=pad_kind_by_letters(k,letters);
    if(v->live) {
        v->mixed |= pad_kind_make(v->kind)!=pad_kind_make(k);
        v->conflict |= v->bottom!=bottom;
    } else { v->kind=k; v->bottom=bottom; }
    v->live=1; v->mixed |= pad_kind_sideways(k) || k==PAD_OTHER;
}
typedef struct {
    const void *who; uint64_t held; int waiting, before, letters;
    pad_kind kind; int player; int32_t axes[4]; uint64_t taps; float lt, rt;
} cg_pad;
typedef struct {
    const void *who; int here, state;
    host_nav nav; cg_pad pad; hn_event event;
    uint64_t previous; double hit[4], activity, joined, down, done;
    int reset, tap;
} cg_met;
typedef struct { const void *who; pad_kind kind; int player; uint32_t there; } cg_seat;
typedef struct {
    cg_phase phase; host_nav nav; int page;
    uint64_t lr; int lr_off; double lr_at;
    pad_kind hand; int player; uint32_t connected, mine;
    int custom; cg_seat seats[CG_SEATS]; int nseats; const void *used; int merged;
    cg_met met[CG_MET]; int looked, air;
    uint32_t rev;
    int mode, previousCount; const void *owner;
    double now, began, arrival, sweep, animate, emptyFrame;
    pair_display radio; int requestSetup; double connectAt, returnAt; int stay, readySeen; pad_kind arrivedKind;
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
static inline void cg_reset_keys(ctrl_guide *q) {
    for (int i = 0; i < CG_MET; i++) {
        cg_met *m = &q->met[i]; m->tap = 0; m->done = 0; m->reset = 1;
    }
}
static inline void cg_mask(ctrl_guide *q, uint64_t b, const int32_t a[4]) {
    hn_mask(&q->nav, b, a); q->lr = 0; q->lr_off = 0; cg_reset_keys(q);
}
static inline void cg_open(ctrl_guide *q, uint64_t b, const int32_t a[4]) {
    *q = (ctrl_guide){.phase=CG_OPEN, .rev=q->rev+1}; cg_mask(q, b, a);
}
static inline void cg_close(ctrl_guide *q) {
    if (q->phase != CG_OPEN) return;
    q->phase = CG_SETTLE; q->rev++;
    q->mode = CG_LINEUP; q->page = CG_NONE; q->owner = NULL; q->sweep = 0; q->requestSetup = 0;
    memset(q->met, 0, sizeof q->met);
}
static inline void cg_go(ctrl_guide *q, int page) {
    if (q->phase == CG_OPEN && page >= 0 && page < CG_PAGES && (page != q->page || q->mode)) {
        q->page = page; q->mode = CG_LINEUP; q->owner = NULL; q->lr=0; q->rev++; cg_reset_keys(q);
    }
}
static inline void cg_connect(ctrl_guide *q) {
    q->mode=CG_CONNECT; q->page=CG_NONE; q->owner=NULL;
    q->connectAt=q->now; q->readySeen=q->radio.state==PAIR_READY; q->stay=0; q->returnAt=0; cg_reset_keys(q); q->rev++;
}
static inline void cg_back(ctrl_guide *q) {
    if(q->page)cg_connect(q); else cg_go(q,CG_NONE);
}
static inline void cg_turn(ctrl_guide *q, int by) {
    if(q->mode==CG_CONNECT) {
        q->radio.focus=(q->radio.focus+by+6)%6; q->stay=1; q->connectAt=q->now; q->rev++;
    } else if(q->page)cg_go(q,1+(q->page-1+by+CG_PAGES-1)%(CG_PAGES-1));
}
static inline void cg_arrived(ctrl_guide *q,pad_kind kind,double now) {
    if(q->mode==CG_CONNECT) {
        q->arrivedKind=kind; q->returnAt=now+3; q->stay=0; q->connectAt=now;
    }
}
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
        int arrived = !m || !was[m-q->met], firstSeen = !m;
        if (arrived) {
            if (!m && !(m = empty)) continue;
            *m = (cg_met){.who=p->who,.joined=now-2,.activity=now-2,.reset=1};
        }
        int wake = !p->waiting && (arrived || m->pad.waiting);
        m->here=1;
        uint64_t b=(p->held | p->taps) & 0xffff;
        uint64_t keys=p->letters ? dm_face_by_letter(b) : b;
        // Host-assigned slots are live immediately. Consume only input that
        // was already down on arrival, including a raw pad's joining press.
        if(wake && !first) {
            m->joined=now; q->animate=now+.6; q->rev++;
            cg_arrived(q,p->kind,now);
        }
        m->state=p->waiting?CG_NEW:CG_KNOWN;
        if(firstSeen && p->before && !first) {
            // A previously connected device may report its held buttons late.
            m->nav.masked=keys & cg_play_buttons(CG_LINEUP,p->kind);
        } else if(m->reset || wake || p->waiting || p->kind!=m->pad.kind) {
            hn_mask(&m->nav,keys,p->axes); m->reset=0; m->tap=0; m->done=0;
        }
        m->reset=0;
        int changed = m->previous != b || memcmp(m->pad.axes,p->axes,sizeof p->axes) ||
            m->pad.lt != p->lt || m->pad.rt != p->rt || m->pad.player != p->player;
        if (changed) { q->rev++; m->activity = now; if (q->animate < now+.21) q->animate = now+.21; }
        m->pad = *p; m->pad.held = b;
        m->event = hn_step(&m->nav,now,keys,p->axes,0);
        for(int j=0;j<4;j++)if((m->previous & (1u<<j)) && !(b & (1u<<j)))m->hit[j]=now;
        m->previous = b;
    }
    if (q->owner && !cg_knows(q,q->owner)) cg_go(q,CG_NONE);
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
static inline void cg_player_step(ctrl_guide *q, cg_met *m, double now) {
    hn_event e=m->event; uint64_t held=m->nav.was;
    if(q->mode==CG_TEST) {
        if(q->owner!=m->who)return;
        if(e.pressed&DM_BTN_B)m->done=now;
        if(!(held&DM_BTN_B))m->done=0;
        if(m->done) { q->rev++; if(now-m->done>=.8)cg_go(q,CG_NONE); }
        return;
    }
    uint64_t key=e.pressed&(DM_BTN_X|DM_BTN_Y);
    if(key) { m->tap=key; m->down=now; }
    if(m->tap && !(held&m->tap)) {
        int tap=m->tap; m->tap=0;
        if(now-m->down>CG_TAP_S)return;
        if(tap==DM_BTN_X) { q->mode=CG_TEST; q->owner=m->who; cg_reset_keys(q); q->rev++; }
        if(tap==DM_BTN_Y) { q->radio.focus=0; cg_connect(q); }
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
    int play = 0, mode = q->mode, help = q->page || mode == CG_CONNECT;
    uint64_t helpKeys = 0; const int32_t *stick = NULL;
    for (int i=0;i<CG_MET;i++) {
        cg_met *m = &q->met[i]; if (!m->here || m->state == CG_NEW) continue;
        if ((m->event.pressed & cg_play_buttons(mode,m->pad.kind)) && !(m->event.pressed & DM_BTN_B)) play = 1;
        if (help) {
            helpKeys |= m->nav.was;
            if(mode==CG_CONNECT && (m->event.pressed || m->event.dir ||
               !hn_stick_neutral(m->pad.axes,1) || !hn_stick_neutral(m->pad.axes,0)))q->stay=1;
            if (!hn_stick_neutral(m->pad.axes,0)) stick = m->pad.axes;
        } else if (q->mode == mode) cg_player_step(q,m,now);
    }
    if (help) {
        int32_t zero[4]={0}; hn_dir was = q->nav.dir;
        hn_event e = hn_step(&q->nav,now,q->looked ? helpKeys : b,q->looked ? (stick ?: zero) : a,0);
        int by = q->page ? cg_lr(q,now,q->nav.was) : 0;
        if (e.dir && e.dir != was) by = (e.dir == HN_RIGHT)-(e.dir == HN_LEFT);
        if (mode==CG_CONNECT && q->radio.setup && (e.pressed&DM_BTN_Y)) {
            q->requestSetup=1;
        } else if (mode==CG_CONNECT && (e.pressed&DM_BTN_A)) {
            static const int page[]={CG_XBOX,CG_PLAYSTATION,CG_PRO,CG_JOYCON,CG_SWITCH2,CG_SWITCH2};
            cg_go(q,page[q->radio.focus]);
        } else if (e.pressed & DM_BTN_B) cg_back(q);
        else if (by) cg_turn(q,by);
        else if(mode==CG_CONNECT && q->returnAt && now>=q->returnAt && !q->stay &&
                !q->radio.count && !q->radio.wake && !q->radio.air && !q->radio.settingUp && q->radio.state==PAIR_READY)cg_go(q,CG_NONE);
        if (!q->looked && (e.pressed & cg_play_buttons(mode,q->hand)) && !(e.pressed & DM_BTN_B)) play = 1;
    }
    if (play) {
        cg_go(q,CG_NONE);
        if (q->nseats) { q->sweep = now; q->rev++; } else cg_close(q);
    }
    double t = now-q->began;
    if (q->animate>0) { q->rev++; if(q->animate<=now)q->animate=0; }
    // Match CSStage's empty screen. Each six-second detail only moves for
    // the first quarter second. Include the final frame even on a late tick.
    if (q->looked && !q->page && !q->mode && !q->previousCount && !q->lost &&
        !q->radio.count && !q->radio.wake && !q->radio.air && !q->radio.failed && t>8) {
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
    default: return CG_NONE;
    }
}
// Its bit in connected
static inline uint32_t cg_there(pad_kind k) { int p = cg_page_of(k); return k == PAD_KEYBOARD ? 0 : p == CG_NONE ? CG_ELSE : 1u << p; }
// mine: the bit of the controller in hand itself
static inline void cg_hands(ctrl_guide *q, pad_kind hand, int player, uint32_t connected, uint32_t mine) {
    if (q->hand == hand && q->player == player && q->connected == connected && q->mine == mine) return;
    q->hand = hand; q->player = player; q->connected = connected; q->mine = mine; q->rev++;
}
// Time spent following the setup steps is not a failed pairing attempt.
// Include the first frame back, even when the game was paused offscreen.
static inline void cg_connect_wait(ctrl_guide *g,pair_display *v,double now) {
    if(g->mode!=CG_CONNECT)return;
    if(v->settingUp || g->radio.settingUp)g->connectAt=now;
    // A completed pair can stay in the queue for the rest of this visit.
    // Count its transition once. A second pad of the same kind comes via cg_meet.
    int ready=v->state==PAIR_READY && !v->wake && !v->air && !v->count;
    if(v->count || v->air || v->wake || v->state==PAIR_FAILED)g->returnAt=0;
    else if(ready && !g->readySeen && !g->returnAt)cg_arrived(g,v->kind,now);
    g->readySeen=ready;
    if(g->returnAt && g->stay && now>=g->returnAt)g->returnAt=0;
    if(g->returnAt) {
        v->state=PAIR_READY; v->kind=g->arrivedKind; v->failed=0;
        v->connected|=1u<<pair_column(v->kind);
    } else if(ready)v->state=PAIR_NONE;
    if(now-g->connectAt>=30 && !v->count && v->state!=PAIR_READY)v->failed=1;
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
// Whether it opens with the app: always, but not in a run that presses the buttons itself (DM_KEYS, DM_CTL, DM_FIGHT: nobody is there to close it). DM_NO_GUIDE=1 keeps it away, DM_NO_GUIDE=0 shows it there too
static inline int cg_wanted(const char *no_guide, const char *keys, const char *ctl, const char *fight) {
    if (no_guide && *no_guide) return atoi(no_guide) == 0;
    return !((keys && *keys) || (ctl && *ctl) || (fight && *fight));
}

typedef struct { const char *name, *text; } cg_row;
typedef struct { const char *tab, *title, *say[3][2], *steps[3]; cg_row rows[4]; } cg_page;
static const cg_page cg_pages[CG_PAGES] = {
    [CG_JOYCON] = {"Joy-Con", "Connect a Joy-Con", {{"Allow Bluetooth", "if asked"}, {"Hold side button", "until lights flash"}, {"Let go", "and wait"}},
        {"Allow Bluetooth if your Mac asks.", "Hold the small round button on the Joy-Con's flat side, between the four lights and the SR button on a left one, the SL button on a right one, until its lights flash.", "Let go and wait. Repeat for the other Joy-Con."},
        {{"One player", "Left and right work together on their own."}, {"Two players", "On one Joy-Con, hold SL and SR for 3\xC2\xA0seconds. Then turn both sideways."}, {"Join again", "Hold L on the left and R on the right for 3\xC2\xA0seconds."}}},
    [CG_SWITCH2] = {"Switch 2", "Connect a Switch 2 controller", {{"Allow Bluetooth", "if asked"}, {"Hold round button", "until lights move"}, {"Let go", "and wait"}},
        {"If your Mac asks about Bluetooth, click Allow.", "Hold the small round button until the lights move: on the flat side of a Joy-Con 2, or on the top edge of a Pro Controller 2 beside the USB socket.", "Let go. It connects automatically. Repeat for the other Joy-Con. Next time, just press any button."},
        {{"One player", "Left and right work together on their own."}, {"Two players", "Hold SL and SR on one for 3\xC2\xA0seconds. Sideways, SL grabs and SR shields."}, {"Join again", "Hold L on the left and R on the right for 3\xC2\xA0seconds."}}},
    [CG_PRO] = {"Switch Pro", "Connect a Switch Pro", {{"Allow Bluetooth", "if asked"}, {"Hold top button", "until lights flash"}, {"Let go", "and wait"}},
        {"Allow Bluetooth if your Mac asks.", "Hold the small round button beside the USB socket on the controller's top edge, until the lights at its bottom flash.", "Let go and wait for your controller."},
        {{"Try again", "Turn it off and try again."}, {"Next time", "Press any button to reconnect."}}},
    [CG_XBOX] = {"Xbox", "Connect an Xbox controller", {{"Press Xbox", "to turn on"}, {"Hold top button", "until fast flash"}, {"Let go", "and wait"}},
        {"Press the Xbox button to turn it on.", "Hold the small round button beside the USB socket on its top edge, until the Xbox button flashes fast.", "Let go and wait. If the Mac asks, click Connect."},
        {{"Try again", "Turn it off and try again."}, {"Next time", "Press Xbox to reconnect."}}},
    [CG_PLAYSTATION] = {"PlayStation", "Connect a PlayStation controller", {{"Unplug it", "Hold PS until off"}, {"Hold PS + Create", "to flash"}, {"Let go", "and wait"}},
        {"The controller must be unplugged and off: pull out its cable, then hold the PS button for ten seconds, until its light goes out.", "On a PS5 controller, hold PS and Create together until the light flashes. On a PS4 controller, hold PS and Share together until the light flashes.", "Let go and wait for your controller."},
        {{"Try again", "Turn it off and try again."}, {"Next time", "Press PS to reconnect."}, {"PS4 controller", "Hold PS + Share instead."}}},
};
enum { CG_WAYS=6 };
static const char *const cg_cards[]={"Xbox","PlayStation","Switch Pro","Joy-Con","Switch 2 Pro","Joy-Con 2"};
static const char *const cg_hint[]={"Turn on, then hold top button","Hold both until light flashes","Hold until the lights flash","Hold until the lights flash","Hold until the lights move","Hold until the lights move"};
static const char *const cg_hint_end[]={"Let go when it flashes fast","PS4: hold PS + Share","Then let go","Then let go","Then let go","Then let go"};
static const char cg_failed[]="Couldn’t connect", cg_setup[]="Connect without a mouse";
static const char cg_manual[]="If your Mac asks, click Connect", cg_retry[]="Turn it off and try again";
static const char cg_signal[]="Hold again until it flashes fast", cg_ps_retry[]="Unplug, then hold PS until off";
static const char *const cg_no_air[]={"Turn on Bluetooth on your Mac","Allow Bluetooth in Mac Settings"};
static const char *const cg_modes[2][3]={{"1 player","Use both together","Rejoin: hold L + R (3 sec)"},{"2 players","Hold SL + SR (3 sec)","Then turn sideways"}};
// A controller's name in its seat, and aloud
static inline const char *cg_name(pad_kind k) { static const char *const n[PAD_KINDS] = {"Switch Pro", "Joy-Con", "Joy-Con L", "Joy-Con R", "Switch 2 Pro", "Joy-Con 2", "Joy-Con 2 L", "Joy-Con 2 R", "Xbox", "PlayStation", "Xbox", "PlayStation", "PlayStation", "Controller", "Controller", "Controller"}; return k >= 0 && k < PAD_KINDS ? n[k] : "Controller"; }
static inline const char *cg_name_aloud(pad_kind k) { return pad_kind_sideways(k) ? pad_kind_name(k) : cg_name(k); }
// One Joy-Con held sideways: which of its four buttons (0 right, 1 down, 2 up, 3 left, as it stands upright) is at a place in the player's hands (PG_A right, PG_B bottom, PG_X top, PG_Y left). The left
// one is turned with its top to the left, the right one with its top to the right (pad_jc1.h jc1_sideways_buttons)
static inline int cg_sideways_face(int right, int place) { static const int of[2][4] = {{1, 3, 0, 2}, {2, 0, 3, 1}}; return of[!!right][place & 3]; }
// What the button at a place does in Smash, as the game is set up at first. at: PG_A right, PG_B bottom, PG_X top, PG_Y left, as they sit on the controller
static inline const char *cg_does(int at, pad_kind k, int letters) {
    static const char *const does[4] = {"Attack", "Special", "Jump", "Jump"};
    if (at < PG_A || at > PG_Y) return "";
    return does[pad_kind_by_letters(k, letters) ? at ^ 1 : at];
}
