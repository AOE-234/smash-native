// Exercise the actual main-thread coordinator with no application, radio,
// device lookup, HID enumeration, real pairing agent or user's log.
#import "ctrl_pair_mac.h"
static int checks, failures;
#define CHECK(c) do { checks++; if(!(c)){fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#c);failures++;} } while(0)

@interface ClassicPad : NSObject
@property NSString *name,*addressString;
@property NSDate *seen;
@property unsigned deviceClassMajor,deviceClassMinor;
@property BOOL isConnected,isPaired,refuse;
@property int removals;
@end
@implementation ClassicPad
- (BOOL)isKindOfClass:(Class)c { return c==IOBluetoothDevice.class || [super isKindOfClass:c]; }
- (NSDate *)getLastInquiryUpdate { return _seen; }
- (void)remove {
    CHECK(!_isConnected && _isPaired && _deviceClassMajor==5 && (_deviceClassMinor==1 || _deviceClassMinor==2));
    _removals++;
    if(!_refuse)_isPaired=NO;
}
@end
static ClassicPad *pad(int index,NSString *name,BOOL saved) {
    ClassicPad *p=[ClassicPad new]; p.name=name; p.isPaired=saved;
    p.deviceClassMajor=5; p.deviceClassMinor=2;
    p.addressString=[NSString stringWithFormat:@"11-22-33-44-55-%02x",index]; return p;
}
@interface Inquiry : NSObject
@property (weak) id delegate;
@property int searchType,inquiryLength;
@property BOOL updateNewDeviceNames,stopped;
@end
@implementation Inquiry
- (void)setSearchCriteria:(uint32_t)s majorDeviceClass:(uint32_t)m minorDeviceClass:(uint32_t)n { CHECK(m==5); }
- (IOReturn)start { CHECK(_searchType==kIOBluetoothDeviceSearchClassic && !_updateNewDeviceNames); return 0; }
- (void)stop { _stopped=YES; }
@end
@interface Attempt : NSObject
@property (weak) id delegate;
@property ClassicPad *device;
@property int starts,answers,stops;
@property IOReturn failure;
@property BOOL working;
@end
@implementation Attempt
- (IOReturn)start { CHECK(!_device.isConnected); _starts++; return _failure; }
- (void)replyUserConfirmation:(BOOL)yes { CHECK(yes); _answers++; }
- (void)stop { CHECK(!(_device.isConnected && _working)); _stops++; }
@end
@interface Visit : ControllerPairing
@property Inquiry *scan;
@property Attempt *attempt;
@property NSMutableString *history;
@property NSArray<ClassicPad *> *all;
@property int count;
@property IOReturn immediate;
@property BOOL input,away,denied;
@property double clock;
@end
@implementation Visit
- (void)observePower {}
- (void)discover {}
- (BOOL)foreground { return !self.away; }
- (CBManagerAuthorization)authorization { return self.denied?CBManagerAuthorizationDenied:CBManagerAuthorizationAllowedAlways; }
- (double)now { return self.clock; }
- (NSDate *)wallClock { return [NSDate dateWithTimeIntervalSince1970:200000+self.clock]; }
- (void)writeLine:(NSString *)line { [self.history appendString:line]; }
- (NSArray *)controllers { return @[]; }
- (BOOL)hasInput:(pair_device *)d { return self.input; }
- (NSArray *)savedDevices {
    NSMutableArray *list=[NSMutableArray array];
    for(ClassicPad *p in self.all)if(p.isPaired)[list addObject:p];
    return list;
}
- (IOBluetoothDeviceInquiry *)makeInquiry {
    self.scan=[Inquiry new]; self.scan.delegate=self; return (id)self.scan;
}
- (IOBluetoothDevicePair *)pairFor:(IOBluetoothDevice *)device {
    self.attempt=[Attempt new]; self.attempt.failure=self.immediate; self.attempt.device=(id)device; self.count++; return (id)self.attempt;
}
- (pair_display)after:(double)sec { self.clock+=sec; return [self step:self.clock air:0]; }
- (void)begin {
    [self after:1]; CHECK(self.scan.delegate==self);
    [self deviceInquiryStarted:(id)self.scan];
}
- (void)found:(ClassicPad *)p {
    p.seen=[self wallClock];
    [self deviceInquiryDeviceFound:(id)self.scan device:(id)p];
}
- (void)complete {
    [self deviceInquiryComplete:(id)self.scan error:0 aborted:NO];
    [self after:.25];
}
@end
static Visit *visit(ClassicPad *target) {
    Visit *v=[Visit new]; v.history=[NSMutableString new];
    ClassicPad *other=pad(2,target.name,YES); other.isConnected=YES;
    ClassicPad *keyboard=pad(3,@"Private keyboard",YES); keyboard.deviceClassMinor=0x10;
    v.all=@[target,keyboard,other]; [v begin]; return v;
}
static void firstVisit(void) {
    for(NSString *name in @[@"Wireless Controller",@"DualSense Wireless Controller",@"Pro Controller",
                            @"Joy-Con (L)",@"Joy-Con (R)",@"8BitDo Pro 2",@""]) {
        ClassicPad *p=pad(1,name,NO); Visit *v=visit(p);
        [v found:p]; [v complete]; CHECK(v.attempt.device==p && v.attempt.starts==1);
        p.isConnected=YES;
        [v devicePairingUserConfirmationRequest:v.attempt numericValue:123456];
        CHECK(v.attempt.answers==1);
        p.isPaired=YES; [v devicePairingFinished:v.attempt error:0];
        CHECK([v after:.25].state==PAIR_WAIT_INPUT);
        v.input=YES; CHECK([v after:.25].state==PAIR_READY);
        [v end]; CHECK(!v.attempt.stops && !p.removals);
        CHECK([v.history containsString:@"input=yes"] && [v.history containsString:@"new pair-new"]);
        CHECK(![v.history containsString:p.addressString] && ![v.history containsString:@"123456"]);
    }
    ClassicPad *l=pad(1,@"Joy-Con (L)",NO), *r=pad(4,@"Joy-Con (R)",NO);
    Visit *v=visit(l); [v found:l]; [v found:r]; [v complete];
    CHECK(v.count==1 && v.attempt.device==l); [v after:.25]; CHECK(v.count==1);
    l.isPaired=l.isConnected=v.input=YES; [v after:.25];
    CHECK(v.count==2 && v.attempt.device==r && !l.removals);
    r.isPaired=r.isConnected=YES; [v after:.25]; [v end];
    CHECK([v.history containsString:@"Joy-Con-L"] && [v.history containsString:@"Joy-Con-R"]);
}
static void secondVisit(void) {
    for(int which=0;which<19;which++) {
        ClassicPad *p=pad(1,@"8BitDo Pro 2 private label",YES); p.deviceClassMinor=1;
        Visit *v=visit(p);
        [v found:p]; [v complete]; Attempt *first=v.attempt;
        CHECK(v.count==1 && first.starts==1 && !p.removals);
        if(which==0) {
            p.isConnected=YES; [v devicePairingUserConfirmationRequest:first numericValue:0];
            [v devicePairingFinished:first error:0]; v.input=YES;
            CHECK(first.answers==1 && [v after:.25].state==PAIR_READY);
        } else if(which==1) {
            [v devicePairingFinished:first error:kBluetoothHCIErrorPageTimeout];
            [v begin]; CHECK([v.history containsString:@"error=4"]); [v complete]; CHECK(!p.removals);
        } else if(which==2) {
            [v devicePairingPINCodeRequest:first]; [v after:.25];
            CHECK([v.history containsString:@"PIN-required"]);
        } else {
            if(which==18) { [v devicePairingFinished:first error:0]; [v after:8]; }
            else [v devicePairingFinished:first error:kBluetoothHCIErrorKeyMissing];
            [v begin]; CHECK(!p.removals);
            if(which!=3)[v found:p];
            switch(which) {
            case 4:p.isConnected=YES; break;
            case 5:p.deviceClassMinor=0x12; break;
            case 6:p.addressString=v.all.lastObject.addressString; break;
            case 7:v.all[1].isPaired=NO; break;
            case 8:v.away=YES; break;
            case 9:v.denied=YES; break;
            case 10:[v step:v.clock air:1]; break;
            case 11:[v end]; break;
            case 12:[v powerChanged:[NSNotification notificationWithName:NSWorkspaceWillSleepNotification object:nil]];break;
            case 13:[v deviceInquiryComplete:(id)v.scan error:0 aborted:YES];break;
            case 14:p.isPaired=NO;break;
            case 15:p.refuse=YES;break;
            case 16:[v after:9];break;
            }
            [v complete];
            if(which>=17) {
                CHECK(p.removals==1 && !p.isPaired && v.count==1);
                if(which==18)v.all[1].isPaired=NO;
                [v after:.25];
                if(which==17) {
                    CHECK(v.count==2 && v.attempt.device==p && v.attempt.starts==1);
                    [v devicePairingFinished:first error:5]; CHECK(v.count==2);
                    p.isPaired=p.isConnected=v.input=YES; [v after:.25];
                    CHECK([v.history containsString:@"input=yes"]);
                    // Same screen, a second hold after disappearing must not
                    // remove the same address again, even after a failed key.
                    [v begin]; [v complete]; p.isConnected=v.input=NO;
                    [v begin]; [v found:p]; [v complete]; CHECK(v.count==3);
                    [v devicePairingFinished:v.attempt error:5]; [v begin]; [v found:p]; [v complete];
                    CHECK(p.removals==1 && p.isPaired);
                } else CHECK(v.count==1 && [v.history containsString:@"saved-list-changed"]);
            } else if(which==15) {
                [v after:5]; CHECK(p.removals==1 && p.isPaired && v.count==1);
            }
        }
        if(which<15 || which==16)CHECK(!p.removals && v.count==1);
        CHECK(!v.all[1].removals && !v.all.lastObject.removals);
        CHECK(![v.history containsString:@"private"] && ![v.history containsString:@"11-22-33"]);
        [v end];
    }
}
static void freshness(void) {
    for(int i=0;i<8;i++) {
        ClassicPad *p=pad(1,@"DualSense Wireless Controller",YES); Visit *v=visit(p);
        if(i==0)p.seen=nil;
        if(i==1)p.seen=[[v wallClock] dateByAddingTimeInterval:-1];
        if(i==2)p.seen=[[v wallClock] dateByAddingTimeInterval:1];
        if(i==3)p.isConnected=YES;
        if(i==4)p.deviceClassMajor=4;
        if(i==5)p.deviceClassMinor=0x22;
        if(i==6)p.addressString=@"broken";
        if(i<3)[v deviceInquiryDeviceFound:(id)v.scan device:(id)p]; else [v found:p];
        if(i==7)p.isConnected=YES;
        [v complete]; CHECK(!v.count && !p.removals); [v end];
    }
}
static void logLimit(void) {
    NSString *root=[NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
    NSFileManager *fm=NSFileManager.defaultManager;
    BOOL made=[fm createDirectoryAtPath:root withIntermediateDirectories:NO attributes:nil error:nil];
    CHECK(made); if(!made)return;
    NSString *file=[root stringByAppendingPathComponent:@"controller pairing.log"];
    for(int n=0;n<900;n++) {
        NSString *entry=[NSString stringWithFormat:@"+0.500 #%d PS4-compatible known try-saved error=0\n",n];
        pair_append(root,[entry dataUsingEncoding:NSUTF8StringEncoding]);
    }
    NSString *history=[NSString stringWithContentsOfFile:file encoding:NSUTF8StringEncoding error:nil];
    CHECK(history.length<=32768 && [history hasPrefix:@"Smash controller pairing\n+"]);
    CHECK([history containsString:@"#899 "] && ![history containsString:@"#0 "]);
    CHECK([fm removeItemAtPath:file error:nil]);
    NSData *personal=[@"Smash controller pairing\nmy own note" dataUsingEncoding:NSUTF8StringEncoding];
    CHECK([personal writeToFile:file atomically:NO]);
    pair_append(root,[@"attempt\n" dataUsingEncoding:NSUTF8StringEncoding]);
    CHECK([personal isEqual:[NSData dataWithContentsOfFile:file]]);
    CHECK([fm removeItemAtPath:file error:nil]);
    CHECK(rmdir(root.fileSystemRepresentation)==0);
}
// The link is up, the pairing is not finished, and the screen goes away.
static void leftWhileConnecting(void) {
    for(int known=0;known<2;known++)for(int way=0;way<4;way++) {
        ClassicPad *p=pad(1,@"DualSense Wireless Controller",known); Visit *v=visit(p);
        [v found:p]; [v complete]; Attempt *a=v.attempt; CHECK(a.starts==1 && !a.stops);
        p.isConnected=YES; if(way==3)v.input=a.working=YES;   // already works: stays connected
        if(way==0 || way==3)[v end];   // PLAY
        else if(way==1)[v powerChanged:[NSNotification notificationWithName:NSWorkspaceWillSleepNotification object:nil]];
        else [v step:v.clock air:1];   // Bluetooth off
        CHECK(a.stops==(way==3?0:1) && !a.delegate && !p.removals && p.isPaired==known);
        [v devicePairingFinished:a error:0]; CHECK(v.count==1);
        [v end]; CHECK(a.stops==(way==3?0:1));
    }
}
int main(void) {
    @autoreleasepool {
        (void)ct_status; (void)ct_launch;
        ClassicPad *p=pad(1,@"Pro Controller",YES); Visit *v=visit(p);
        v.immediate=kIOReturnError; [v found:p]; [v complete]; CHECK(v.count==1 && !p.removals);
        [v begin]; [v found:p]; [v complete]; CHECK(p.removals==1); [v end];
        firstVisit(); secondVisit(); leftWhileConnecting(); freshness(); logLimit();
        printf("Classic pairing: %d checks, %d failed\n",checks,failures);
    }
    return failures?1:0;
}
