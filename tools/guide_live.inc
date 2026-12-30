// Only compiled into the private timing executable. Replay identical pads before
// and after pipeline preparation without scanning, pairing or using real input.
#include <mach/mach.h>
static double guide_footprint(void) {
    task_vm_info_data_t vm={0}; mach_msg_type_number_t count=TASK_VM_INFO_COUNT;
    if(task_info(mach_task_self(),TASK_VM_INFO,(task_info_t)&vm,&count)!=KERN_SUCCESS)return -1;
    return vm.phys_footprint/1048576.;
}
static void guide_sample(double now) {
    static double start,previous,previousEnd,previousTarget;
    double target=g_guide_link.targetTimestamp;
    if(!start) {
        start=now;
        fprintf(stderr,"guide drawable %.0f x %.0f density %.1f\n",g_layer.drawableSize.width,g_layer.drawableSize.height,
            ((PlayerCard *)g_ui_view.card).stage.density);
    }
    BOOL waiting=((PlayerCard *)g_ui_view.card).stage.pending;
    double elapsed=now-start, t=fmod(elapsed,1.5);
    int n=(int[]){1,4,8}[(int)(elapsed/1.5)%3];
    if(elapsed>=13.5) {
        __weak CSStage *stage=((PlayerCard *)g_ui_view.card).stage;
        NSHashTable *images=[NSHashTable weakObjectsHashTable];
        for(CALayer *layer in stage.root.sublayers)if(layer.contents)[images addObject:layer.contents];
        __weak BoxScrim *view=g_ui_view;
        fprintf(stderr,"guide closing images %lu footprint %.1f MiB\n",(unsigned long)images.allObjects.count,guide_footprint());
        cg_close(&g_guide); ui_after();
        for(int i=0;i<3;i++) {
            int delay=(int[]){1,3,6}[i];
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW,delay*(int64_t)NSEC_PER_SEC),dispatch_get_main_queue(),^{ @autoreleasepool {
                fprintf(stderr,"guide release %d s stage %d images %lu attached %d footprint %.1f MiB\n",
                    delay,stage!=nil,(unsigned long)images.allObjects.count,view.superview!=nil,guide_footprint());
            }});
        }
        return;
    }
    static cg_pad pad[8];
    static const pad_kind kinds[]={PAD_XBOX,PAD_PLAYSTATION,PAD_PRO,PAD_JOYCONS,PAD_JOYCON_L,PAD_PRO2,PAD_JOYCONS2,PAD_JOYCON2_R};
    ctrl_guide *g=&g_guide;
    for(int i=0;i<n;i++) {
        pad[i]=(cg_pad){.who=pad+i,.kind=kinds[i],.player=i+1,.held=t<.75?DM_BTN_B:0,
            .axes={24000*cos(6*t+i),24000*sin(6*t+i)}};
    }
    g->mode=CG_LINEUP; g->owner=NULL; g->sweep=0;
    cg_meet(g,now,pad,n); cg_step(g,now,0,(int32_t[4]){0});
    if(t>=.4 && t<.65) { g->mode=CG_TEST; g->owner=pad; }
    else if(t>=.65 && t<.9) { g->mode=CG_CONNECT; g->radio=(pair_display){.hand=PAD_XBOX,.focus=t>=.8}; }
    else if(t>=.9)g->sweep=now-t+.9;
    g->rev++;
    double draw=CACurrentMediaTime();
    ui_show();
    double end=CACurrentMediaTime();
    fprintf(stderr,"guide-frame %.5f %d %d %d %.3f %.3f %.3f %.3f %u %d %d %.3f %.3f\n",
        elapsed,n,g->mode,!!g->sweep,previous?1e3*(now-previous):0,1e3*(end-now),1e3*(end-draw),
        atomic_exchange(&guide_raster_ns,0)*1e-6,atomic_exchange(&guide_paints,0),(int)g_win.screen.maximumFramesPerSecond,waiting,
        previousEnd?1e3*(now-previousEnd):0,previousTarget?1e3*(target-previousTarget):0);
    previousTarget=target; previousEnd=end;
    previous=now;
}
