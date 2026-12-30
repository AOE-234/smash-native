// Signed command-line caller, never a foreground application. Launch only
// the two named helpers and send only Q. Record authenticated PIDs for exit
// checks without using Launch Services completion as a readiness signal.
#ifndef CT_LIVE_CHECK
#error Build only with tools/pair_test/build.sh --live-check
#endif
#import <Foundation/Foundation.h>
#import <signal.h>
static NSMutableSet<NSNumber *> *peers;
static void ct_checkedPeer(pid_t pid) {
    @synchronized(peers) { [peers addObject:@(pid)]; }
}
#import "client.h"

static double elapsed(void) { return NSProcessInfo.processInfo.systemUptime; }
static void pump(void) {
    [NSRunLoop.currentRunLoop runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:.005]];
}
static BOOL exited(NSUInteger expected) {
    NSSet *batch;
    @synchronized(peers) { batch=[peers copy]; [peers removeAllObjects]; }
    if(batch.count!=expected)return NO;
    double until=elapsed()+5;
    for(NSNumber *p in batch) {
        while(kill(p.intValue,0)==0) {
            if(elapsed()>=until)return NO;
            pump();
        }
        if(errno!=ESRCH)return NO;
    }
    return YES;
}
static BOOL check(NSURL *url,BOOL real,int number,int count,double *seconds) {
    __block int replies=0;
    __block BOOL ok=YES;
    __block double slowest=0;
    const double began=elapsed();
    for(int i=0;i<count;i++) {
        double start=elapsed();
        ct_launch(url,'Q',^BOOL(char phase) { return phase=='Q'; },^(char result,NSString * __unused report) {
            double duration=elapsed()-start;
            slowest=MAX(slowest,duration);
            BOOL expected=real ? result=='F' : (result=='N' || result=='Y');
            printf("%02d %s %c %.3f s\n",number,real?"production":"query-only",result ?: '-',duration);
            if(!expected || duration>=1) {
                fprintf(stderr,"unexpected result or latency: %s\n",ct_status(result).UTF8String);
                ok=NO;
            }
            replies++;
        });
    }
    while(replies<count && elapsed()-began<12)pump();
    if(replies!=count || !exited(count)) {
        fprintf(stderr,"missing authenticated response or helper did not exit\n");
        return NO;
    }
    printf("exit after %.3f s\n",elapsed()-began);
    *seconds=slowest;
    return ok;
}
int main(int argc,const char **argv) {
    @autoreleasepool {
        if(argc!=3)return 2;
        setvbuf(stdout,NULL,_IOLBF,0);
        peers=[NSMutableSet set];
        NSURL *real=[NSURL fileURLWithPath:@(argv[1])], *fixture=[NSURL fileURLWithPath:@(argv[2])];
        if(![real.lastPathComponent isEqual:@"Controller Helper.app"] ||
           ![fixture.lastPathComponent isEqual:@"Query Fixture.app"])return 2;
        for(int mode=0;mode<2;mode++) {
            double first=0, minimum=100, maximum=0, total=0;
            for(int i=1;i<=20;i++) @autoreleasepool {
                double t=0;
                if(!check(mode?fixture:real,!mode,i,1,&t))return 1;
                if(i==1)first=t;
                minimum=MIN(minimum,t); maximum=MAX(maximum,t); total+=t;
            }
            printf("%s 20/20 mutual authentication and exit, first %.3f min %.3f mean %.3f max %.3f s\n",
                mode?"query-only":"production",first,minimum,total/20,maximum);
        }
        double parallel=0;
        if(!check(fixture,NO,21,2,&parallel))return 1;
        printf("two concurrent query-only helpers authenticated and exited, max %.3f s\n",parallel);
    }
    return 0;
}
