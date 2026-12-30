// Measure the final, asynchronous layer update independently of drawing and
// input. A never-ordered window provides a real backing tree. No game or pad.
#import "ctrl_art_mac.h"
// Route only the guide's explicit transactions through a stopwatch. Time
// spent in the outermost commit includes Core Animation's image transfer.
static double commitTime;
@interface ProbeTransaction : NSObject @end
@implementation ProbeTransaction
+ (void)begin { [CATransaction begin]; }
+ (void)setDisableActions:(BOOL)value { [CATransaction setDisableActions:value]; }
+ (void)commit {
    double start=CACurrentMediaTime();
    [CATransaction commit];
    commitTime+=CACurrentMediaTime()-start;
}
@end
#define CATransaction ProbeTransaction
#import "ctrl_players_mac.h"
#undef CATransaction
#include <mach/mach.h>
static double footprint(void) {
    task_vm_info_data_t vm={0}; mach_msg_type_number_t n=TASK_VM_INFO_COUNT;
    if(task_info(mach_task_self(),TASK_VM_INFO,(task_info_t)&vm,&n)!=KERN_SUCCESS)return -1;
    return vm.phys_footprint/1048576.;
}
static double peak, start;
static int samples;
static NSHashTable *images, *layers, *bitmaps;
@interface CommitStage : CSStage @end
@implementation CommitStage
- (void)present {
    BOOL pending=self.pending;
    double before=CACurrentMediaTime();
    commitTime=0;
    [super present];
    double shown=CACurrentMediaTime();
    if(!pending || self.pending)return;
    [CATransaction flush];
    double flushed=CACurrentMediaTime(), memory=footprint();
    peak=MAX(peak,memory);
    for(CSBitmap *b in [[self valueForKey:@"_live"] objectEnumerator])[bitmaps addObject:b];
    for(CALayer *layer in self.root.sublayers) {
        [layers addObject:layer];
        if(layer.contents)[images addObject:layer.contents];
    }
    printf("%.2f %.2f %.2f %.2f %.2f %.1f\n",1000*(before-start),1000*(shown-before-commitTime),1000*commitTime,1000*(flushed-shown),1000*(flushed-start),memory);
    samples++;
}
@end
static BOOL update(CSStage *stage,int count,int page,double exit) {
    static pad_kind kinds[]={PAD_XBOX,PAD_PLAYSTATION,PAD_PRO,PAD_JOYCONS,PAD_JOYCON_L,PAD_PRO2,PAD_JOYCONS2,PAD_JOYCON2_R};
    CSPlayer pads[8]={0};
    for(int i=0;i<count;i++)pads[i]=(CSPlayer){.seat=i+1,.age=1,.kind=kinds[i],.response=1,.keys=DM_BTN_B,.lx=.7,.ly=.4};
    stage.radio=(pair_display){.hand=PAD_XBOX};
    int previous=samples;
    printf("%d %d %d ",count,page,exit>=0);
    start=CACurrentMediaTime();
    [stage show:pads count:page==CG_TEST?1:count page:page time:1 arrival:1 start:exit];
    while(stage.pending && CACurrentMediaTime()-start<6)
        CFRunLoopRunInMode(kCFRunLoopDefaultMode,.01,true);
    return samples==previous+1;
}
int main(int argc,char **argv) { @autoreleasepool {
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
    NSWindow *window=[[NSWindow alloc] initWithContentRect:NSMakeRect(-100000,-100000,1920,1080)
        styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
    window.releasedWhenClosed=NO;
    window.contentView.wantsLayer=YES;
    [window displayIfNeeded]; [CATransaction flush];
    __weak CSStage *weakStage;
    __weak CALayer *weakRoot;
    bitmaps=[NSHashTable weakObjectsHashTable];
    images=[NSHashTable weakObjectsHashTable]; layers=[NSHashTable weakObjectsHashTable];
    printf("initial %.1f MiB\npads page sweep prepare_ms apply_ms commit_ms flush_ms total_ms footprint_MiB\n",footprint());
    @autoreleasepool {
        CommitStage *stage=[[CommitStage alloc]initWithScale:2]; weakStage=stage; weakRoot=stage.root;
        if(argc<2 || strcmp(argv[1],"detached")) [window.contentView.layer addSublayer:stage.root];
        [CATransaction flush];
        for(int pass=0;pass<3;pass++)for(int n=1;n<=8;n=n==1?4:n*2)
            for(int i=0;i<5;i++) @autoreleasepool {
                int page=(int[]){CG_LINEUP,CG_TEST,CG_CONNECT,CG_LINEUP,CG_LINEUP}[i];
                if(!update(stage,n,page,i==4?.35:-1))return 1;
                CFRunLoopRunInMode(kCFRunLoopDefaultMode,.035,false);
            }
        [stage.root removeFromSuperlayer]; [CATransaction flush];
    }
    for(int i=0;i<10;i++) @autoreleasepool {
        [CATransaction flush];
        CFRunLoopRunInMode(kCFRunLoopDefaultMode,.1,false);
    }
    printf("bitmaps %lu\n",(unsigned long)bitmaps.allObjects.count);
    printf("live after close: root %d layers %lu images %lu\n",weakRoot!=nil,(unsigned long)layers.allObjects.count,(unsigned long)images.allObjects.count);
    printf("samples %d peak %.1f MiB remaining %.1f MiB released %d\n",samples,peak,footprint(),!weakStage);
    return weakStage || weakRoot || layers.allObjects.count || images.allObjects.count ||
        bitmaps.allObjects.count || samples!=45 || window.visible;
}}
