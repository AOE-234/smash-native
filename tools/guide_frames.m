// Offline frame budget probe. Build like controller_stage.m. No display, game, or hardware.
// Each sample exercises the input model, layer update and transaction flush, not the compositor.
// Repeat the identical sequence on the same stage to distinguish cold misses from cache churn.
#import <QuartzCore/QuartzCore.h>
#include <stdatomic.h>
static _Atomic unsigned rasterCount;
static _Atomic uint64_t rasterNS;
static void measuredRaster(double start) {
    atomic_fetch_add(&rasterNS,(uint64_t)((CACurrentMediaTime()-start)*1e9));
    atomic_fetch_add(&rasterCount,1);
}
#define CS_RASTER_DONE(start) measuredRaster(start)
#import "ctrl_players_mac.h"

static void run(int n,int hz) {
    pad_kind types[]={PAD_XBOX,PAD_PLAYSTATION,PAD_PRO,PAD_JOYCONS,PAD_JOYCON_L,PAD_PRO2,PAD_JOYCONS2,PAD_JOYCON2_R};
    int32_t zero[4]={0};
    double init=CACurrentMediaTime();
    CSStage *scene=[[CSStage alloc] initWithScale:2];
    fprintf(stderr,"init pads=%d hz=%d %.2f ms\n",n,hz,1e3*(CACurrentMediaTime()-init));
    for(int pass=0;pass<2;pass++) {
        ctrl_guide g={0}; cg_open(&g,0,zero);
        cg_pad pad[8]={0};
        for(int i=0;i<n;i++)pad[i]=(cg_pad){.who=pad+i,.kind=types[i],.player=i+1};
        double worst=0,paint=0; int late=0,missed=0,total=0,samples=0,pending=0;
        for(int frame=0;frame<hz*3;frame++) @autoreleasepool {
            double t=(double)frame/hz,now=10+t;
            int page=t>=1&&t<1.5?CG_TEST:t>=1.75&&t<2.25?CG_CONNECT:CG_LINEUP;
            double exit=t>=2.4?t-2.4:-1;
            for(int i=0;i<n;i++) {
                pad[i].held=t>=.25&&t<1.5?DM_BTN_B:0;
                pad[i].axes[0]=t<.5?0:24000*cos(6*t+i);
                pad[i].axes[1]=t<.5?0:24000*sin(6*t+i);
            }
            double begin=CACurrentMediaTime();
            cg_meet(&g,now,pad,n);
            cg_step(&g,now,0,zero);
            CSPlayer players[8]; const void *owners[8];
            int count=playerModels(&g,players,owners);
            if(page==CG_TEST)players[0].hold=(t-1)/.8;
            scene.radio=(pair_display){.hand=PAD_XBOX,.focus=t>=2};
            double draw=CACurrentMediaTime();
            [scene show:players count:page==CG_TEST?1:count page:page time:t arrival:2+t start:exit];
            [CATransaction flush];
            double end=CACurrentMediaTime(),ms=1000*(end-begin);
            int over=(int)floor(ms*hz/1000);
            unsigned fresh=atomic_exchange(&rasterCount,0);
            double raster=atomic_exchange(&rasterNS,0)*1e-6;
            // Give background paints through this tick's deadline to reach the layer tree.
            CFTimeInterval left=begin+1./hz-CACurrentMediaTime();
            if(left>0) CFRunLoopRunInMode(kCFRunLoopDefaultMode,left,false);
            pending+=scene.pending; samples++; total+=fresh; paint+=raster; late+=over>0; missed+=over; worst=MAX(worst,ms);
            printf("%d,%d,%d,%d,%s,%.4f,%.4f,%.4f,%u,%d,%d\n",hz,n,pass,frame,
                exit>=0?"exit":page==CG_TEST?"controls":page==CG_CONNECT?"connect":t<.25?"idle":t<.5?"held":"sticks",
                ms,1000*(end-draw),raster,fresh,over,scene.pending);
            // Skip elapsed ticks like a display link, but never skip a scenario boundary.
            int endTick=t<.25?hz/4:t<.5?hz/2:t<1?hz:t<1.5?3*hz/2:t<1.75?7*hz/4:
                t<2?2*hz:t<2.25?9*hz/4:t<2.4?12*hz/5:3*hz;
            frame=MIN(frame+over,endTick-1);
        }
        fprintf(stderr,"%dHz pads=%d pass=%d max=%.2f raster=%.1f new=%d over=%d/%d missed=%d pending=%d\n",
            hz,n,pass,worst,paint,total,late,samples,missed,pending);
    }
}
int main(void) { @autoreleasepool {
    puts("hz,pads,pass,frame,phase,turn_ms,show_ms,raster_ms,new,over_budget_intervals,still_pending_at_deadline");
    for(int hz=120;hz>=60;hz/=2)
        for(int n=1;n<=8;n=n==1?4:n*2) @autoreleasepool { run(n,hz); }
    return 0;
}}
