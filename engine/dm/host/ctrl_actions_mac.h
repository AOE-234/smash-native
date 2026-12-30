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
        if(!g->seats[i].player && v.state==PAIR_READY && pair_column(v.kind)==pair_column(k))v.wake=1;
    }
    if(g->requestSetup) {
        g->requestSetup=0;
        if(g->mode==CG_CONNECT && v.setup) { [g_radio setupXbox]; v.setup=0; v.settingUp=1; }
    }
    cg_connect_wait(g,&v,now);
    cg_air(g,v.air);
    if(memcmp(&v,&g->radio,sizeof v)) {
        if(v.count>g->radio.count) { g->arrival=now; g->animate=now+.4; }
        g->radio=v; g->rev++;
    }
}
static void guide_click(int i) {
    ctrl_guide *g=&g_guide; if(g->sweep || g->phase!=CG_OPEN)return;
    if(i==GV_PLAY && g->mode!=CG_TEST)cg_close(g);
    else if(i==GV_BACK || i==GV_NEXT)cg_turn(g,i==GV_NEXT?1:-1);
    else if(i==GV_DETAILS) {
        static const int pages[]={CG_XBOX,CG_PLAYSTATION,CG_PRO,CG_JOYCON,CG_SWITCH2,CG_SWITCH2};
        cg_go(g,pages[g->radio.focus]);
    } else if(i==GV_SETUP) { if(g->mode==CG_CONNECT && g->radio.setup)g->requestSetup=1; }
    else if(i==GV_CONNECT) { g->radio.focus=0; cg_connect(g); }
    else if(i==GV_DONE)cg_back(g);
    else if(i==GV_CONTROLS) {
        cg_met *m=cg_find(g,g->used);
        if(!m || !m->pad.player)for(int j=0;j<CG_MET;j++)if(g->met[j].here && g->met[j].pad.player){m=&g->met[j]; break;}
        if(m && m->pad.player){g->owner=m->who;g->mode=CG_TEST;cg_reset_keys(g);g->rev++;}
    } else if(i>=GV_CARD && i<GV_CARD+6 && g->mode==CG_CONNECT) {
        g->radio.focus=i-GV_CARD; g->connectAt=g->now; g->stay=1; g->rev++;
    } else if(i>0 && i<CG_PAGES)cg_go(g,i);
}
