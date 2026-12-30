// Build with tools/guide_release.sh. The real guide on a never-ordered window,
// with the game's input, Bluetooth, sound and focus changes stubbed out.
#import "ctrl_players_mac.h"
#include <mach/mach.h>
static NSWindow *g_win;
static NSPanel *g_ui_panel;
static NSView *g_hq_prompt,*g_hq_hold;
static BoxScrim *g_ui_view;
static NSTimer *g_ui_timer;
static CADisplayLink *g_guide_link;
static double g_guide_tick;
static ctrl_guide g_guide;
static void (^g_ui_answer)(void);
static int g_ui, g_ui_down[1],g_ui_drawn,g_mapped,g_at_open_n,g_guide_paused,g_focus_keep;
enum { UI_GUIDE=1 };
#define LOG(...) ((void)0)
#define guide_can_open() (!g_ui_view)
#define ui_take(kind,b,a) (g_ui=(kind),*(b)=0,memset(a,0,sizeof(a)))
#define guide_begin(t,b,a) cg_open(&g_guide,b,a)
#define dm_focus_set(value) ((void)0)
#define hq_blocks_input(phase) 0
#define ui_look(first) ((void)0)
#define ui_rev() g_guide.rev
#define ui_turn(t) ((void)0)
#define ui_symbols() @[]
#define ui_stopped() 0
#define guide_click(i) ((void)0)
#define ui_after() ((void)0)
#define guide_radio(on) ((void)0)
@interface GuideClock : NSObject @end
@implementation GuideClock
- (void)tick:(CADisplayLink *)link { (void)link; }
@end
#include "guide_path.h"

static double memory(void) {
    task_vm_info_data_t vm={0}; mach_msg_type_number_t count=TASK_VM_INFO_COUNT;
    if(task_info(mach_task_self(),TASK_VM_INFO,(task_info_t)&vm,&count)!=KERN_SUCCESS)return -1;
    return vm.phys_footprint/1048576.;
}
static void pump(double seconds) {
    double end=CACurrentMediaTime()+seconds;
    do @autoreleasepool {
        [CATransaction flush];
        CFRunLoopRunInMode(kCFRunLoopDefaultMode,.01,false);
    } while(CACurrentMediaTime()<end);
}
static __weak BoxScrim *view;
static __weak PlayerCard *card;
static __weak CSStage *stage;
static __weak CALayer *root;
static NSHashTable *images;
static BOOL report(int cycle, const char *when) {
    @autoreleasepool {
        NSUInteger live=images.allObjects.count;
        printf("%d %s attached=%d view=%d card=%d stage=%d root=%d images=%lu memory=%.1f MiB\n",
            cycle,when,view.superview!=nil,!!view,!!card,!!stage,!!root,(unsigned long)live,memory());
        return !stage && !live && !view.superview;
    }
}
static BOOL exercise(int cycle) {
    @autoreleasepool {
        view=g_ui_view; card=(PlayerCard *)view.card; stage=card.stage; root=stage.root;
        static cg_pad pads[8];
        pad_kind kinds[]={PAD_XBOX,PAD_PLAYSTATION,PAD_PRO,PAD_JOYCONS,PAD_JOYCON_L,PAD_PRO2,PAD_JOYCONS2,PAD_JOYCON2_R};
        for(int i=0;i<8;i++)pads[i]=(cg_pad){.who=pads+i,.kind=kinds[i],.player=i+1,.axes={21000,12000}};
        cg_meet(&g_guide,10,pads,8); cg_meet(&g_guide,11,pads,8);
        [card changed]; [view layoutSubtreeIfNeeded];
        if(!card.accessibilityChildren.count)return NO;
    }
    double deadline=CACurrentMediaTime()+4;
    while(CACurrentMediaTime()<deadline) {
        pump(.012);
        @autoreleasepool { if(!stage.pending)break; }
    }
    @autoreleasepool {
        if(stage.pending || !root.sublayers.count)return NO;
        for(CALayer *l in root.sublayers)if(l.contents)[images addObject:l.contents];
        if(!images.allObjects.count)return NO;
        report(cycle,"open");
        cg_close(&g_guide); ui_hide(0); g_ui_answer(); g_ui_answer=nil;
    }
    pump(.05);
    @autoreleasepool { ui_hide(1); }
    pump(.25);
    report(cycle,"0.3s");
    pump(.70);
    return report(cycle,"1s");
}
int main(int argc,char **argv) { @autoreleasepool {
    [NSApplication sharedApplication]; [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
    g_win=[[NSWindow alloc] initWithContentRect:NSMakeRect(-100000,-100000,1280,720)
        styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
    g_win.contentView.wantsLayer=YES;
    [g_win displayIfNeeded]; [CATransaction flush];
    images=[NSHashTable weakObjectsHashTable];
    int cycles=argc>1?atoi(argv[1]):10,failed=0;
    for(int i=1;i<=cycles;i++) {
        // The launch guide is opened before [NSApp run]. Its caller's pool
        // survives the entire game. Later opens have their own event pool.
        @autoreleasepool {
            if(i==1)guide_open(0);
            else @autoreleasepool { guide_open(1); }
            if(!exercise(i)) {
                failed++;
                pump(2); report(i,"3s"); pump(3); report(i,"6s");
            }
        }
        pump(.05); report(i,"pool-drained");
        if(failed)break;
    }
    return failed || cycles<1 || g_win.visible;
}}
