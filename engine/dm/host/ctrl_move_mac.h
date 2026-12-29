#pragma once
// Detach before moving: an old queue event must never drive a new occupant.
static void guide_change(cg_met *m,int by) {
    int old=pad_slot_of(&g_slots,m->who); if(old<0 || g_merge)return;
    int p=pad_slot_change(&g_slots,m->who,by,m->pad.held!=0);
    if(p==old)return;
    GCController *c=g_held[old];
    if(c) {
        gcpad_assign(gcpad_of(c),-1); dm_motion_detach(c,old); g_held[old]=nil;
        pad_lights(c,p);
    }
    dm_pad_set_player(old,0,0,0,0,0);
    dm_haptics_apple_controller(old,nil); dm_haptics_apple_set_sink(old,NULL);
    dm_motion_clear_hid(old); dm_motion_clear_joy(old,0); dm_motion_clear_joy(old,1);
    dm_joy_set(old,0,0,0,0); dm_joy_set(old,1,0,0,0); dm_joy_attach(old,0);
    if(p>=0) {
        playerSetName(p+1,playerName(old+1)); playerSetName(old+1,@"");
        if(c) {
            g_held[p]=c; dm_motion_attach(c,p); dm_haptics_apple_controller(p,c);
            gcpad_assign(gcpad_of(c),p);
        }
    }
    for(hid_pad *d=g_hidpads;d;d=d->next) if(d==m->who) {
        d->sink=0; hidpad_lights(d,p); if(p>=0) hidpad_read(d);
    }
    for(gip_pad *d=g_gippads;d;d=d->next) if(d==m->who) {
        dm_gip_lights(d,p); if(p>=0) { gippad_rumble_to(d,p); gippad_read(d); }
    }
    for(jc1_pad *d=g_jc1_pads;d;d=d->next) if(d==m->who) {
        if(p>=0) dm_haptics_apple_set_sink(p,dm_jc1_rumble);
        jc1_pad_sync(d);
    }
    for(s2_pad *d=dm_switch2_pads();d;d=d->next) if(d==m->who && p>=0) {
        dm_haptics_apple_set_sink(p,dm_switch2_rumble); s2pad_read(d);
    }
    dm_pad_players(pad_slot_mask(&g_slots)); pads_motion_changed(nil);
    m->pad.player=p+1; m->reset=1; g_guide.rev++;
    if(p>=0)guide_buzz(p);
}
static void guide_actions(void) {
    for(int j=0;j<CG_MET;j++) {
        cg_met *m=&g_guide.met[j]; if(!m->here || !m->action)continue;
        int action=m->action; m->action=CG_NOOP;
        switch(action) {
        case CG_TYPE: guide_name_open(m); break;
        case CG_CYCLE: playerCycle(m->pad.player,m->by); break;
        case CG_MOVE: guide_change(m,m->by); break;
        case CG_DROP: guide_change(m,0); break;
        case CG_BUZZ: guide_buzz(m->pad.player-1); break;
        }
    }
}
