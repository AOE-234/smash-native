// Main-thread effects of controller-screen actions. The name keyboard is a
// child of the guide, so queued game dialogs still wait for the whole guide.
#pragma once
static ControllerPairing *g_radio;
static void guide_radio(int on) {
    static int scanning;
    if(!on) { if(scanning)[g_radio end]; scanning=0; return; }
    scanning=1;
    if(!g_radio)g_radio=[ControllerPairing new];
    ctrl_guide *g=&g_guide;
    double now=CACurrentMediaTime();
    pair_display v=[g_radio step:now air:dm_switch2_bluetooth()];
    v.focus=g->radio.focus;
    v.hand=g->hand==PAD_KEYBOARD?PAD_OTHER:g->hand;
    for(int i=0;i<g->nseats;i++) {
        pad_kind k=g->seats[i].kind;
        uint32_t bit=1u<<pair_column(k);
        v.connected|=bit;
        if(g->mode==CG_CONNECT && !(g->radio.connected & bit))g->connectAt=now;
    }
    if(g->settings) { g->settings=0; [g_radio openXboxSettings]; }
    if(g->mode==CG_CONNECT && now-g->connectAt>=30 && !v.count && v.state!=PAIR_READY)v.failed=1;
    cg_air(g,v.air);
    if(memcmp(&v,&g->radio,sizeof v)) {
        if(v.count>g->radio.count) { g->arrival=now; g->animate=now+.4; }
        g->radio=v; g->rev++;
    }
}
static BoxScrim *g_name_view;
static uint32_t g_name_rev;
static void guide_name_draw(void) {
    if (g_name_view && g_name_rev!=g_osk.rev) { g_name_rev=g_osk.rev; [g_name_view.card changed]; }
}
static void guide_end(void) {
    if(g_name_owner) g_osk=(swkbd_osk){0};   // discard the draft, including a pending OK
    [g_name_view removeFromSuperview]; g_name_view=nil; g_name_owner=NULL;
}
static void guide_name_step(double now) {
    cg_met *m=cg_find(&g_guide,g_name_owner);
    if(m && m->pad.player) osk_step(&g_osk,now,m->pad.held,m->pad.axes);
    if(m && m->pad.player && g_osk.phase==OSK_OPEN)return;
    if(m && m->pad.player && g_osk.ok) {
        NSString *s=[NSString stringWithCharacters:g_osk.text length:g_osk.len];
        playerSetName(m->pad.player,[s stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet]);
    }
    if(m) m->idle=now;
    guide_end(); cg_top_used(&g_guide); g_guide.rev++;
}
static void guide_name_open(cg_met *m) {
    if(g_name_owner)return;
    g_name_owner=m->who;
    NSString *s=playerName(m->pad.player);
    uint16_t text[24]; int len=(int)MIN(s.length,24); [s getCharacters:text range:NSMakeRange(0,len)];
    osk_open(&g_osk,text,len,24,0,m->pad.held,m->pad.axes);
    osk_labels(&g_osk,pad_swaps_xy(m->pad.kind,0));
    NSMutableArray *symbols=[NSMutableArray new];
    for(int i=0;i<PG_N;i++) [symbols addObject:@(pad_glyph(m->pad.kind,0,i))];
    g_name_view=osk_view(g_ui_view.bounds,&g_osk,[NSString stringWithFormat:@"P%d   Name",m->pad.player],@"",@"",symbols,^(int i){
        if(g_name_owner && !ui_stopped()) { osk_press(&g_osk,i); guide_name_draw(); }
    });
    g_name_view.card.hand=m->pad.kind; [g_ui_view addSubview:g_name_view]; g_name_rev=g_osk.rev;
}
static void guide_buzz(int p) {
    if(p<0 || !dm_haptics_active())return;
    dm_vibration_update hit[]={{p,0,{.32f,160,.2f,320}},{p,1,{.32f,160,.2f,320}}};
    dm_haptics_send(hit,2);
    uint64_t epoch=dm_haptics_epoch(p);
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,85*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
        if (dm_haptics_epoch(p)==epoch) { dm_vibration_update off[]={{p,0,{0}},{p,1,{0}}}; dm_haptics_send(off,2); }
    });
}
#include "ctrl_move_mac.h"
static void guide_click(int i) {
    ctrl_guide *g=&g_guide; if(g_name_owner || g->sweep || g->phase!=CG_OPEN)return;
    if(i==GV_PLAY) { if(!g->blocked)cg_close(g); }
    else if(i==GV_BACK || i==GV_NEXT)cg_turn(g,i==GV_NEXT?1:-1);
    else if(i==GV_DETAILS) {
        static const int page[]={CG_XBOX,CG_PLAYSTATION,CG_PRO,CG_JOYCON,CG_SWITCH2,CG_SWITCH2};
        if(!g->radio.focus)g->settings=1; else cg_go(g,page[g->radio.focus]);
    }
    else if(i==GV_HELP) cg_go(g,CG_JOYCON);
    else if(i==GV_CONNECT) { g->mode=CG_CONNECT; g->connectAt=g->now; g->radio.focus=0; g->rev++; cg_top_used(g); }
    else if(i==GV_DONE) cg_go(g,CG_START);
    else if(i>=GV_PLAYER && i<GV_ROW+40) {
        int j=i<GV_ROW?i-GV_PLAYER:(i-GV_ROW)/5;
        if(j<0 || j>=8)return;
        cg_met *m=cg_find(g,[(PlayerCard *)g_ui_view.card ownerAt:j]); if(!m)return;
        m->idle=g->now;
        if(i<GV_ROW)m->edit=!m->edit;
        else { m->row=(i-GV_ROW)%5; cg_choose(g,m); guide_actions(); }
        g->rev++;
    } else if(i>=GV_CARD && i<GV_CARD+6) {
        if(g->mode==CG_CONNECT) { g->radio.focus=(int[]){3,2,0,1,5,4}[i-GV_CARD]; g->rev++; }
        else cg_go(g,cg_ways[i-GV_CARD].page);
    }
    else cg_go(g,i);
}
