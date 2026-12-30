// No NSApplication, radio, HID enumeration or real controller objects. Exercise
// the production delegate and timer paths against a virtual clock and fakes.
#import "ctrl_xbox_mac.h"
static int checks, failures;
#define CHECK(x) do { checks++; if(!(x)) { fprintf(stderr,"line %d: %s\n",__LINE__,#x); failures++; } } while(0)
static NSData *beacon(void) { return [NSData dataWithBytes:"\006\000\003\000\200" length:5]; }

@interface Pad : NSObject
@property NSUUID *identifier;
@property NSString *name;
@property BOOL paired, pressed;
@property CBPeripheralState state;
@property (weak) id delegate;
@end
@implementation Pad
- (instancetype)init {
    if((self=[super init])) { _identifier=[NSUUID UUID]; _name=@"Xbox Wireless Controller"; }
    return self;
}
- (BOOL)isKindOfClass:(Class)c { return c==CBPeer.class || c==CBPeripheral.class || [super isKindOfClass:c]; }
- (id)extendedGamepad { return self; }
- (id)buttonA { return self; }
- (NSDictionary *)buttons { return @{@"A":self}; }
- (BOOL)isPressed { return _pressed; }
- (NSString *)productCategory { return _name; }
@end

@interface Agent : NSObject <LEAgent>
@property (weak) id delegate;
@property NSArray *list;
@property Pad *expected;
@property int requests, removals;
@property Pad *removed;
@property BOOL raises, missingRemoval, wrongRemoval, refuse, throwsOnRemove;
@end
@implementation Agent
- (NSArray *)retrievePairedPeers { return _list; }
- (BOOL)isPeerPaired:(CBPeer *)p {
    if(_raises)@throw [NSException exceptionWithName:@"Offline" reason:@"simulation" userInfo:nil];
    return ((Pad *)(id)p).paired;
}
- (void)pairPeer:(CBPeer *)p { CHECK(self.delegate && p==(id)_expected && !_expected.paired); _requests++; }
- (BOOL)respondsToSelector:(SEL)selector {
    if(selector==@selector(unpairPeer:) && _missingRemoval)return NO;
    return [super respondsToSelector:selector];
}
- (NSMethodSignature *)methodSignatureForSelector:(SEL)selector {
    if(selector==@selector(unpairPeer:) && _wrongRemoval)return [NSMethodSignature signatureWithObjCTypes:"B@:@"];
    return [super methodSignatureForSelector:selector];
}
- (void)unpairPeer:(CBPeer *)peer {
    _removals++; _removed=(Pad *)(id)peer;
    CHECK(_removals==1 && _removed==_expected && _removed.paired && [_list containsObject:_removed]);
    if(_throwsOnRemove)@throw [NSException exceptionWithName:@"Offline" reason:@"simulation" userInfo:nil];
    if(_refuse)return;
    NSMutableArray *updated=[_list mutableCopy]; [updated removeObjectIdenticalTo:_removed];
    _list=updated; _removed.paired=NO;
}
@end
@interface Wrong : Agent @end
@implementation Wrong
- (NSMethodSignature *)methodSignatureForSelector:(SEL)selector {
    if(selector==@selector(isPeerPaired:))return [NSMethodSignature signatureWithObjCTypes:"v@:@"];
    return [super methodSignatureForSelector:selector];
}
@end
@interface Radio : NSObject
@property id sharedPairingAgent;
@property (weak) id delegate;
@property CBManagerState state;
@property BOOL isScanning;
@property int connects, releases;
@end
@implementation Radio
- (void)scanForPeripheralsWithServices:(id)services options:(id)options {
    CHECK(!services); _isScanning=YES;
}
- (void)stopScan { _isScanning=NO; }
- (void)connectPeripheral:(Pad *)p options:(id)options {
    Agent *a=_sharedPairingAgent;
    BOOL known=p.paired || [a.list containsObject:p];
    CHECK(p==a.expected && (a.delegate!=nil || (known && _releases==1)));
    _connects++; p.state=CBPeripheralStateConnecting;
}
- (void)cancelPeripheralConnection:(Pad *)p {
    CHECK(p==[(Agent *)_sharedPairingAgent expected] && (p.paired || p.state==CBPeripheralStateConnecting));
    _releases++; p.state=CBPeripheralStateDisconnected;
}
@end
@interface Run : ControllerPairLE
@property Agent *a;
@property Radio *radio;
@property Pad *spare, *target;
@property NSMutableString *lines;
@property NSArray *pads;
@property double clock;
@property BOOL defer, denied, pending;
@property (copy) void (^reply)(NSArray *,NSException *);
@property int snapshots;
@end
@implementation Run
@synthesize target=_testPad;
- (instancetype)init {
    if((self=[super init])) {
        _lines=[NSMutableString string];
        NSMutableString *lines=_lines;
        self.log=^(NSString *line) { [lines appendFormat:@"%@\n",line]; };
        _a=[Agent new]; _spare=[Pad new]; _spare.paired=YES; _testPad=[Pad new];
        _a.list=@[_spare]; _a.expected=_testPad; _pads=@[];
        [self start];
    }
    return self;
}
- (double)now { return _clock; }
- (CBManagerAuthorization)authorization {
    return _pending?CBManagerAuthorizationNotDetermined:_denied?CBManagerAuthorizationDenied:CBManagerAuthorizationAllowedAlways;
}
- (CBCentralManager *)makeCentral {
    _radio=[Radio new]; _radio.state=CBManagerStatePoweredOn; _radio.sharedPairingAgent=_a;
    return (id)_radio;
}
- (void)query:(void (^)(NSArray *, NSException *))reply {
    if(_defer)self.reply=reply; else reply([_a retrievePairedPeers],nil);
}
- (NSArray *)controllers { return _pads; }
- (void)hidSnapshot { _snapshots++; }
- (void)ready { [self centralManagerDidUpdateState:(id)_radio]; }
- (void)found {
    [self centralManager:(id)_radio didDiscoverPeripheral:(id)_testPad
        advertisementData:@{CBAdvertisementDataManufacturerDataKey:beacon()} RSSI:@(-40)];
}
- (void)disconnect {
    _testPad.state=CBPeripheralStateDisconnected;
    [self centralManager:(id)_radio didDisconnectPeripheral:(id)_testPad error:nil];
}
- (void)connected {
    _testPad.state=CBPeripheralStateConnected;
    [self centralManager:(id)_radio didConnectPeripheral:(id)_testPad];
}
- (void)after:(double)seconds { _clock+=seconds; [self tick]; }
- (void)reach {
    [self ready]; CHECK(self.state==LESearching && _radio.isScanning && !self.connectingName);
    [self found]; CHECK(_radio.connects==1 && !_radio.isScanning && _a.delegate==self);
    CHECK([self.connectingName isEqual:_testPad.name] && self.connectionSerial==1);
    [self connected]; CHECK(!_a.requests && [self.connectingName isEqual:_testPad.name]);
}
- (void)bondNow {
    _testPad.paired=YES; _a.list=@[_spare,_testPad]; [self after:.5];
    CHECK(self.state==LEPaired && !_a.delegate);
}
- (void)press {
    _pads=@[_testPad]; _testPad.pressed=YES; [self tick]; CHECK(self.state==LEPaired || self.state==LEWake);
    _testPad.pressed=NO; [self tick]; _testPad.pressed=YES; [self tick]; CHECK(self.state==LEInputWorks);
}
- (void)verifyStop {
    int connects=_radio.connects, releases=_radio.releases, requests=_a.requests, removals=_a.removals;
    [self stop]; [self stop];
    CHECK(!_radio.isScanning && !_a.delegate && !_testPad.delegate);
    [self chooseReplace:YES]; [self ready]; [self found]; [self connected]; [self after:400];
    [self pairingAgent:_a peerDidRequestPairing:(id)_testPad type:0 passkey:nil];
    [self pairingAgent:_a peerDidCompletePairing:(id)_testPad];
    if(_reply) { self.reply(_a.list,nil); self.reply=nil; }
    CHECK(self.state==LEIdle && connects==_radio.connects && releases==_radio.releases &&
          requests==_a.requests && removals==_a.removals);
}
@end

static void readiness(void) {
    for(int path=0;path<8;path++) {
        Run *r=[Run new];
        __block NSUInteger ticket=0;
        r.prepareConnection=^(NSString *name,NSUInteger serial) {
            CHECK([name isEqual:@"Xbox Wireless Controller"]); ticket=serial;
        };
        [r ready]; [r found];
        CHECK(ticket==1 && !r.radio.connects && r.preparingConnection && !r.connectingName && !r.helperReady);
        CHECK(![r resumeConnection:ticket+1 ready:YES] && !r.radio.connects);
        if(path==0) {
            CHECK([r resumeConnection:ticket ready:YES] && r.helperReady && r.radio.connects==1);
            CHECK(![r resumeConnection:ticket ready:YES] && r.radio.connects==1);
        } else if(path==1) {
            [r after:2.99]; CHECK(!r.radio.connects); [r after:.02];
            CHECK(!r.helperReady && r.radio.connects==1 && r.connectingName);
            CHECK(![r resumeConnection:ticket ready:YES] && r.radio.connects==1);
        } else if(path==2) {
            CHECK(![r resumeConnection:ticket ready:NO] && r.radio.connects==1 && !r.helperReady);
        } else if(path==3) {
            [r stop]; CHECK(![r resumeConnection:ticket ready:YES] && !r.radio.connects);
        } else if(path==4) {
            r.target.paired=YES;
            CHECK(![r resumeConnection:ticket ready:YES] && !r.radio.connects && r.state==LEPaired);
        } else if(path==5) {
            r.target.identifier=r.spare.identifier;
            CHECK(![r resumeConnection:ticket ready:YES] && !r.radio.connects && r.state==LEFailed);
        } else if(path==6) {
            r.clock+=3.1; CHECK(![r resumeConnection:ticket ready:YES] && r.radio.connects==1 && !r.helperReady);
        } else {
            r.radio.state=CBManagerStatePoweredOff; [r ready];
            CHECK(![r resumeConnection:ticket ready:YES] && !r.radio.connects);
        }
        [r verifyStop];
    }
}
static void candidates(void) {
    NSData *d=beacon();
    CHECK(le_candidate(@"xBoX",d,NO,NO));
    CHECK(!le_candidate(@"Xbox",d,YES,NO)); CHECK(!le_candidate(@"Xbox",d,NO,YES));
    CHECK(!le_candidate(@"Microsoft Mouse",d,NO,NO)); CHECK(!le_candidate(nil,d,NO,NO));
    CHECK(!le_candidate(@"Xbox",nil,NO,NO)); CHECK(!le_candidate(@"Xbox",(id)@"invalid",NO,NO));
    for(NSUInteger i=0;i<5;i++)CHECK(!le_candidate(@"Xbox",[d subdataWithRange:NSMakeRange(0,i)],NO,NO));
    for(int i=0;i<3;i++) {
        NSMutableData *m=[d mutableCopy]; ((uint8_t *)m.mutableBytes)[i]=i==2?0:1;
        CHECK(!le_candidate(@"Xbox",m,NO,NO));
    }
    Run *r=[Run new]; r.target.paired=YES; r.a.list=@[r.spare,r.target]; [r ready]; [r found];
    CHECK(r.knownXbox==2 && !r.radio.connects && !r.a.delegate); [r verifyStop];
    r=[Run new]; [r ready]; r.target.paired=YES; [r found]; CHECK(!r.radio.connects); [r verifyStop];
    r=[Run new]; [r ready]; r.a.list=@[r.spare,r.target]; [r found];
    CHECK(!r.radio.connects && r.state==LEFailed); [r verifyStop];
}
static void preflight(void) {
    Run *r=[Run new]; r.radio.sharedPairingAgent=[NSObject new]; [r ready];
    CHECK(r.state==LEFailed && !r.radio.isScanning && [r.lines containsString:@"retrievePairedPeers"]); [r verifyStop];
    r=[Run new]; r.radio.sharedPairingAgent=[Wrong new]; [r ready];
    CHECK(r.state==LEFailed && [r.lines containsString:@"isPeerPaired:"]); [r verifyStop];
    r=[Run new]; r.a.raises=YES; [r ready]; CHECK(r.state==LEFailed && !r.radio.isScanning); [r verifyStop];
    r=[Run new]; r.a.list=@[]; [r ready]; CHECK(r.state==LESearching && r.radio.isScanning); [r verifyStop];
    r=[Run new]; r.denied=YES; [r ready]; CHECK(r.state==LEFailed && !r.radio.isScanning); [r verifyStop];
    r=[Run new]; r.radio.state=CBManagerStatePoweredOff; [r ready]; CHECK(r.state==LEFailed); [r verifyStop];
    r=[Run new]; r.a.delegate=r.spare; [r ready]; CHECK(r.state==LEFailed && r.a.delegate==r.spare);
    r.a.delegate=nil; [r verifyStop];
    r=[Run new]; r.defer=YES; [r ready]; [r after:60]; CHECK(r.state==LEFailed);
    [r start]; r.reply(r.a.list,nil); r.reply=nil; CHECK(r.state==LEChecking && !r.radio.isScanning); [r verifyStop];
    r=[Run new]; [r ready]; r.defer=YES; [r found]; [r stop]; r.reply(r.a.list,nil); r.reply=nil;
    CHECK(!r.radio.connects && !r.a.delegate); [r verifyStop];
}

static void pairing(void) {
    Run *r=[Run new]; r.pending=YES; r.radio.state=CBManagerStateUnauthorized; [r ready]; [r after:179];
    CHECK(r.state==LEChecking); r.pending=NO; r.radio.state=CBManagerStatePoweredOn;
    [r after:.5]; CHECK(r.state==LESearching); [r after:300]; CHECK(r.state==LEFailed); [r verifyStop];
    r=[Run new]; [r ready]; [r found]; [r connected];
    CHECK(!r.a.requests && [r.lines containsString:@"plain connection"]); [r bondNow]; [r verifyStop];
    r=[Run new]; [r reach]; [r connected]; CHECK(r.a.requests==0);
    CHECK([r.lines containsString:@"+0.000 step=1 connected"] && ![r.lines containsString:@"pairPeer sent"]);
    [r pairingAgent:r.a peerDidCompletePairing:(id)r.spare]; CHECK(!r.pairedAtStep);
    [r pairingAgent:r.a peerDidRequestPairing:(id)r.target type:1 passkey:@829514];
    NSError *e=[NSError errorWithDomain:@"TestDomain" code:-47 userInfo:@{NSLocalizedDescriptionKey:@"secret"}];
    [r pairingAgent:r.a peerDidFailToCompletePairing:(id)r.target error:e];
    CHECK([r.lines containsString:@"domain=TestDomain code=-47"] && ![r.lines containsString:@"secret"] && ![r.lines containsString:@"829514"]);
    [r pairingAgent:r.a peerDidCompletePairing:(id)r.target];
    CHECK(r.observedBond && r.pairedAtStep==1 && !r.a.delegate);
    [r press]; r.pads=@[]; [r tick]; r.pads=@[[Pad new]]; [r tick];
    CHECK(r.state==LEReturned && ![r.lines containsString:r.target.identifier.UUIDString]); [r verifyStop];
    r=[Run new]; [r reach]; CHECK(r.radio.connects==1); [r after:59.9]; CHECK(r.state==LEPairing);
    [r after:.11]; CHECK(r.state==LEFailed && r.a.requests==0); [r verifyStop];
    r=[Run new]; [r reach]; [r bondNow]; CHECK(r.pairedAtStep==1 && !r.connectingName);
    [r press]; r.pads=@[[Pad new]]; [r tick]; CHECK(r.state==LEFailed); [r verifyStop];
    r=[Run new]; [r reach]; [r bondNow]; [r press]; r.pads=@[]; [r tick];
    r.pads=@[[Pad new],[Pad new]]; [r tick]; CHECK(r.state==LEFailed); [r verifyStop];
    r=[Run new]; [r reach]; [r bondNow]; [r after:10]; [r after:10];
    CHECK(r.radio.releases==1 && r.radio.connects==2); [r after:12]; CHECK(r.state==LEFailed);
    [r retry]; [r ready]; CHECK(!r.radio.isScanning && !r.radio.connects && r.state==LEWake); [r verifyStop];
    for(int variant=0;variant<3;variant++) {
        r=[Run new]; [r reach]; [r bondNow]; [r after:10];
        if(variant!=0)r.target.paired=NO;
        if(variant!=1)r.a.list=@[r.spare];
        [r after:10]; CHECK(r.radio.connects==(variant==2?1:2)); [r verifyStop];
    }
    r=[Run new]; [r reach]; [r disconnect]; [r found]; [r connected];
    CHECK(r.a.requests==0 && r.radio.connects==2); [r bondNow]; CHECK(r.pairedAtStep==2); [r verifyStop];
    r=[Run new]; [r reach]; Pad *first=r.target; [r disconnect]; r.target=[Pad new]; [r found];
    CHECK(r.radio.connects==1); [r after:5]; r.a.expected=r.target; [r found]; [r connected];
    CHECK(r.radio.connects==2 && r.a.requests==0 && [r.lines containsString:@"identity changed"]);
    first.paired=YES; [r after:.5]; CHECK(r.pairedAtStep==1 && r.a.requests==0); [r verifyStop];
    r=[Run new]; [r reach]; r.defer=YES; [r after:60]; [r bondNow];
    CHECK(r.pairedAtStep==1 && r.a.requests==0); [r verifyStop];
    r=[Run new]; [r reach]; [r disconnect]; [r after:300]; [r retry]; [r ready];
    CHECK(r.state==LESearchAgain); [r found]; [r connected]; CHECK(r.a.requests==0); [r verifyStop];
}

// Five identically named Xbox entries plus an unrelated device. The order
// changes deliberately. Neither a name nor a position authorizes removal.
static Run *known(void) {
    Run *r=[Run new]; r.target.paired=YES;
    NSMutableArray *list=[NSMutableArray arrayWithObjects:r.spare,r.target,nil];
    for(int i=0;i<4;i++) {
        Pad *p=[Pad new]; p.paired=YES; if(i==3)p.name=@"Headphones";
        [list addObject:p];
    }
    r.a.list=list; [r ready]; [r found];
    CHECK(r.state==LEKnown && r.knownXbox==5 && !r.radio.connects && !r.a.delegate && !r.a.removals);
    return r;
}
static Run *offered(void) {
    Run *r=known(); [r after:19.9]; CHECK(r.state==LEKnown);
    [r after:.11]; CHECK(r.state==LEOffer && !r.radio.connects && !r.a.removals); return r;
}
static Run *existing(void) {
    Run *r=offered(); [r chooseReplace:YES]; [r chooseReplace:YES];
    CHECK(r.state==LEConnecting && r.radio.connects==1 && !r.a.requests && !r.a.removals);
    [r connected]; CHECK(!r.a.requests && !r.a.removals);
    return r;
}
static Run *refreshSignal(void) {
    Run *r=existing(); [r disconnect]; [r after:19.99]; [r found];
    CHECK(!r.a.removals); [r after:.02];
    CHECK(!r.a.removals && r.state==LERefreshSignal); return r;
}
static void replacement(void) {
    // The known-entry attempt and the new connection each need their own
    // empty baseline. A late reply for the old link must not start the new one.
    Run *gated=offered();
    __block NSUInteger serial=0;
    gated.prepareConnection=^(NSString *name,NSUInteger ticket) {
        CHECK([name isEqual:@"Xbox Wireless Controller"]); serial=ticket;
    };
    [gated chooseReplace:YES]; [gated after:2.8];
    CHECK(serial==1 && !gated.radio.connects && [gated resumeConnection:serial ready:YES]);
    [gated connected]; [gated disconnect]; [gated after:19.9]; [gated found];
    CHECK(!gated.a.removals);
    [gated after:.2]; [gated found]; [gated after:.25];
    CHECK(gated.a.removals==1 && serial==2 && gated.radio.connects==1);
    CHECK(![gated resumeConnection:1 ready:YES] && gated.radio.connects==1);
    CHECK([gated resumeConnection:2 ready:YES] && gated.radio.connects==2);
    [gated verifyStop];
    Run *r=known(); [r chooseReplace:YES]; CHECK(!r.radio.connects); [r after:5]; [r found];
    CHECK(r.state==LEOffer); [r chooseReplace:NO]; [r chooseReplace:YES];
    CHECK(!r.radio.connects && !r.a.removals && r.state==LEFailed); [r verifyStop];
    r=known(); r.pads=@[r.target]; [r tick]; CHECK(r.radio.isScanning && r.state==LEKnown);
    r.target.pressed=YES; [r tick];
    CHECK(!r.radio.connects && !r.a.removals && r.state==LEInputWorks); [r verifyStop];
    r=offered(); r.pads=@[r.target]; [r chooseReplace:YES]; CHECK(!r.radio.connects && !r.a.removals); [r verifyStop];
    r=offered(); [r after:120]; CHECK(r.state==LEFailed && !r.radio.connects); [r verifyStop];
    r=existing(); r.pads=@[r.target]; [r after:20]; r.target.pressed=YES; [r found];
    CHECK(!r.a.removals && !r.a.requests && r.radio.connects==1); [r verifyStop];
    r=existing(); [r pairingAgent:r.a peerDidCompletePairing:(id)r.target]; [r after:20];
    CHECK(r.observedBond && !r.a.removals); [r verifyStop];
    r=refreshSignal(); [r after:60]; CHECK(!r.a.removals && r.state==LEFailed); [r verifyStop];
    r=refreshSignal(); NSArray *original=r.a.list; r.a.list=original.reverseObjectEnumerator.allObjects;
    [r found]; [r found]; [r chooseReplace:YES];
    CHECK(r.a.removals==1 && r.a.removed==r.target && r.a.list.count==5 && !r.a.requests);
    for(Pad *p in original)if(p!=r.target)CHECK([r.a.list containsObject:p] && p.paired);
    CHECK(r.radio.connects==1);
    [r after:.25]; CHECK(r.radio.connects==2 && !r.a.requests);
    [r connected]; CHECK(r.a.requests==0 && r.a.removals==1);
    [r pairingAgent:r.a peerDidCompletePairing:(id)r.target]; [r press]; CHECK(r.state==LEInputWorks);
    CHECK(![r.lines containsString:r.target.identifier.UUIDString] && ![r.lines containsString:r.spare.identifier.UUIDString]);
    [r verifyStop];
    r=offered(); r.a.list=@[r.target]; [r chooseReplace:YES];
    CHECK(!r.radio.connects && !r.a.removals && r.state==LEFailed); [r verifyStop];
    r=refreshSignal(); r.a.refuse=YES; [r found]; [r after:.25]; [r after:8];
    CHECK(r.a.removals==1 && r.state==LEFailed && r.radio.connects==1);
    [r retry]; [r ready]; [r found]; [r after:20]; [r chooseReplace:YES]; [r after:30]; [r found];
    CHECK(r.a.removals==1 && !r.radio.connects); [r verifyStop];
    r=refreshSignal(); r.a.throwsOnRemove=YES; [r found];
    CHECK(r.a.removals==1 && r.radio.connects==1 && r.state==LEFailed); [r verifyStop];
    r=refreshSignal(); [r found]; r.a.list=@[r.spare]; [r after:.25];
    CHECK(r.state==LEFailed && r.a.removals==1 && r.radio.connects==1); [r verifyStop];
    r=refreshSignal(); [r found];
    [r pairingAgent:r.a peerDidCompletePairing:(id)r.target];
    CHECK(!r.observedBond && r.radio.connects==1);
    [r after:.25]; CHECK(r.radio.connects==2 && r.a.removals==1); [r verifyStop];
    r=offered(); [r chooseReplace:YES]; r.target.state=CBPeripheralStateDisconnected;
    NSError *e=[NSError errorWithDomain:CBErrorDomain code:CBErrorPeerRemovedPairingInformation userInfo:nil];
    [r centralManager:(id)r.radio didFailToConnectPeripheral:(id)r.target error:e];
    CHECK([r.lines containsString:@"peer removed pairing information"] && !r.a.removals); [r verifyStop];
    r=refreshSignal(); [r found]; [r after:2];
    CHECK(r.state==LERefreshSignal && r.radio.isScanning && r.radio.connects==1);
    Pad *originalTarget=r.target; r.target=[Pad new]; [r after:6]; [r found];
    CHECK(r.radio.connects==1); r.target=originalTarget; [r found]; CHECK(r.radio.connects==2);
    [r verifyStop];
}
static void guardCases(void) {
    for(int change=0;change<12;change++) {
        Run *r=refreshSignal();
        NSMutableArray *changed=[r.a.list mutableCopy];
        switch(change) {
        case 0: [changed removeObject:r.spare]; break;
        case 1: [changed removeObject:r.target]; break;
        case 2: [changed removeLastObject]; [changed addObject:[Pad new]]; break;
        case 3: [changed addObject:r.target]; break;
        case 4: r.a.missingRemoval=YES; break;
        case 5: r.a.wrongRemoval=YES; break;
        case 6: r.target.paired=NO; break;
        case 7: r.denied=YES; break;
        case 8: r.target.delegate=r.spare; break;
        case 9: r.radio.state=CBManagerStatePoweredOff; break;
        case 10: [changed addObject:[Pad new]]; break;
        case 11: r.a.delegate=nil; break;
        }
        r.a.list=changed; [r found];
        CHECK(!r.a.removals && r.state==LEFailed && r.radio.connects==1);
        r.target.delegate=nil; [r verifyStop];
    }
    Run *r=refreshSignal(); Pad *chosen=r.target; r.target=r.spare; [r found];
    CHECK(!r.a.removals && r.state==LEFailed); r.target=chosen; [r verifyStop];
    for(int variant=0;variant<5;variant++) {
        r=refreshSignal(); r.defer=YES; [r found]; CHECK(r.reply!=nil);
        if(variant==0)r.target.identifier=r.spare.identifier;
        if(variant==1)[r after:1.6];
        if(variant==2)r.pads=@[r.target];
        if(variant==3)[r centralManager:(id)r.radio didDiscoverPeripheral:(id)r.target advertisementData:@{} RSSI:@(-50)];
        if(variant==4)r.a.list=@[r.target];
        if(r.reply)r.reply(r.a.list,nil);
        r.reply=nil;
        CHECK(!r.a.removals && r.radio.connects==1); [r verifyStop];
    }
    for(int i=0;i<10;i++) {
        if(i==0)r=known();
        else if(i==1)r=offered();
        else if(i==2) { r=offered(); r.defer=YES; [r chooseReplace:YES]; }
        else if(i==3)r=existing();
        else {
            r=refreshSignal();
            if(i==5) { r.defer=YES; [r found]; }
            if(i>=6) { [r found]; CHECK(r.a.removals==1); }
            if(i==7) { r.defer=YES; [r after:.25]; }
            if(i>=8)[r after:.25];
            if(i==9)[r connected];
        }
        [r verifyStop];
    }
}
// The real guide adapter with a fake radio and helper. No process launches.
@interface FakeSteps : CTSetupGuide
@property(copy) void (^returned)(void);
@end
@implementation FakeSteps
@synthesize returned=_fakeReturn;
- (void)present:(void (^)(void))returned { _fakeReturn=[returned copy]; }
- (void)cancel { _fakeReturn=nil; }
@end
@interface Screen : ControllerXbox
@property FakeSteps *steps;
@property Run *run;
@property BOOL inFront, trusted;
@property char scope;
@property int queries, prompts, watches;
@property(copy) CTProgress live;
@property(copy) CTResult reply;
@end
@implementation Screen
@synthesize steps=_fakeSteps;
- (CTSetupGuide *)makeSteps { _fakeSteps=[FakeSteps new]; return _fakeSteps; }
- (BOOL)foreground { return _inFront; }
- (ControllerPairLE *)makeSession { _run=[Run new]; return _run; }
- (void)launch:(char)request live:(CTProgress)live done:(CTResult)done {
    if(request=='Q') { _queries++; done(_scope ?: (_trusted?'Y':'N'),nil); }
    if(request=='A')_prompts++;
    if(request=='X')_watches++;
    if(request!='Q') { _live=live; _reply=done; }
}
- (pair_display)view {
    pair_display d={0}; [self display:&d at:3]; return d;
}
@end
// Replay the real ordering with a separate GC object (no Bluetooth ID
// available to the game). A second, already playing Xbox is in the baseline.
static Run *arriving(Screen *screen,BOOL first,BOOL probe,BOOL alreadyOn) {
    screen.inFront=YES; screen.scope=first?'H':'B';
    [screen advance:0 classic:NO];
    Run *r=screen.run;
    CHECK(r.guide.allowReplacement && !screen.view.setup && !screen.prompts);
    r.guide.testInput=probe;
    r.target.paired=YES; r.a.list=@[r.spare,r.target];
    Pad *gc=[Pad new];
    r.pads=alreadyOn?@[r.spare,gc]:@[r.spare]; r.spare.pressed=YES; [r ready];
    if(alreadyOn) {
        r.target.state=CBPeripheralStateConnected;
        [r found]; [r tick];
    } else if(first) {
        [r centralManager:(id)r.radio didDiscoverPeripheral:(id)r.target
            advertisementData:@{CBAdvertisementDataManufacturerDataKey:[beacon() subdataWithRange:NSMakeRange(0,3)]} RSSI:@(-42)];
        CHECK(r.state==LESearching);
        r.pads=@[r.spare,gc]; [r after:3]; [r found]; [r tick];
    } else {
        [r found]; r.pads=@[r.spare,gc]; [r after:.016];
    }
    CHECK(r.state==LEKnown && r.guideBusy && r.radio.isScanning && !r.a.removals && !r.guideReady);
    CHECK([r.lines containsString:@"GC present=1"]==!alreadyOn);
    return r;
}
static void knownReturns(void) {
    for(int path=0;path<11;path++) {
        Screen *s=[Screen new]; Run *r=arriving(s,path%2,path==1,path==10);
        Pad *gc=r.pads.lastObject;
        if(path==0 || path==1) {
            gc.pressed=YES; [r tick]; [r after:6]; [r found];
            CHECK(r.state==LEInputWorks && !r.a.removals && !r.radio.connects);
            if(path==0)CHECK(r.guideReady && !r.radio.isScanning);
            else {
                r.pads=@[r.spare]; [r tick]; r.pads=@[r.spare,[Pad new]]; [r tick];
                CHECK(r.state==LEReturned);
            }
        } else if(path==2) {
            [r after:5]; CHECK(s.view.refresh && !s.view.manual);
            [r after:15]; CHECK(!r.a.removals && !r.radio.connects && r.state==LEFailed);
        } else {
            [r after:5]; [r found]; CHECK(!r.radio.connects && !r.a.removals && r.state==LEConnecting && !s.view.manual);
            [r after:19.99]; [r found]; [r after:.02];
            CHECK(!r.a.removals && r.state==LERefreshSignal && s.view.refresh);
            if(path==3) {
                r.defer=YES; [r found]; gc.pressed=YES;
                if(r.reply)r.reply(r.a.list,nil);
                r.reply=nil;
                CHECK(r.guideReady && !r.a.removals);
                CHECK(r.guide.lastSignal[r.target.identifier].doubleValue==r.clock);
                [s advance:1 classic:NO]; [s advance:2 classic:NO];
                Run *next=s.run; next.clock=r.clock+.5; next.a=r.a; next.radio.sharedPairingAgent=r.a;
                next.target=r.target; next.pads=r.pads; [next ready]; [next found];
                CHECK(next.state==LESearching && !next.a.removals && !next.radio.connects);
            } else if(path==4) {
                r.pads=@[r.spare,gc,[Pad new]]; [r found];
                CHECK(r.state==LEFailed && !r.a.removals);
            } else if(path==5) {
                [r centralManager:(id)r.radio didDiscoverPeripheral:(id)r.spare
                    advertisementData:@{CBAdvertisementDataManufacturerDataKey:beacon()} RSSI:@(-45)];
                CHECK(r.state==LEFailed && !r.a.removals);
            } else if(path==8) {
                r.defer=YES; [r found]; void (^old)(NSArray *, NSException *)=r.reply;
                r.pads=@[r.spare]; [r tick]; [r found];
                if(old)old(r.a.list,nil);
                CHECK(!r.a.removals);
                r.a.list=@[r.target]; if(r.reply)r.reply(r.a.list,nil);
                r.reply=nil; CHECK(r.state==LEFailed && !r.a.removals);
            } else if(path==9) {
                r.target.state=CBPeripheralStateConnected; [r found]; [r after:.25];
                CHECK(r.removedEntry && !r.radio.connects && r.radio.isScanning);
                r.pads=@[r.spare]; [r tick];
                r.target.paired=YES; r.a.list=@[r.spare,r.target]; [r after:2];
                r.pads=@[r.spare,gc]; [r tick]; CHECK(r.guideReady && r.a.removals==1);
            } else if(path==10) {
                // On at screen open, never a newcomer. Repeated pairing
                // signals still target only the advertised identifier.
                [r found];
                CHECK(r.a.removals==1 && r.a.removed==r.target && r.spare.paired);
            } else {
                [r found]; CHECK(r.a.removals==1 && r.a.removed==r.target && r.spare.paired);
                [r after:.25]; CHECK(r.removedEntry && s.watches==1 && s.live('R'));
                [r connected]; CHECK(!r.guideReady && r.radio.connects==1);
                if(path==6) {
                    [r after:60]; CHECK(r.state==LEFailed);
                    [s advance:2 classic:NO]; CHECK(s.view.failed && s.view.refresh && s.run!=r);
                    Run *fresh=s.run; fresh.a=r.a; fresh.radio.sharedPairingAgent=r.a;
                    fresh.target=r.target; fresh.target.state=CBPeripheralStateDisconnected;
                    fresh.pads=@[r.spare]; [fresh ready]; [fresh found];
                    CHECK(s.watches==2 && s.live('R') && fresh.radio.connects==1 && r.a.removals==1);
                    CHECK([fresh.guide.removed containsObject:r.target.identifier]);
                } else {
                    [r bondNow]; [r tick]; CHECK(!r.guideReady);
                    r.pads=@[r.spare,[Pad new]]; [r tick]; CHECK(r.guideReady);
                }
            }
        }
        [s suspend]; s.live=nil; s.reply=nil; [r verifyStop];
    }
}
static void guide(void) {
    (void)ct_launch; (void)ct_status;
    for(int enabled=0;enabled<2;enabled++) {
        Run *r=known(); LEGuidePolicy *policy=[LEGuidePolicy new];
        policy.foreground=^BOOL{ return YES; }; policy.allowReplacement=enabled; r.guide=policy;
        [r after:5]; [r found];
        if(!enabled) { CHECK(!r.a.removals && !r.radio.connects && r.state==LEFailed); [r verifyStop]; continue; }
        CHECK(r.radio.connects==1 && !r.a.removals);
        [r connected]; [r disconnect]; [r after:20]; CHECK(!r.a.removals);
        [r found]; CHECK(r.a.removals==1 && [policy.removed containsObject:r.target.identifier]);
        [r after:.25]; CHECK(r.radio.connects==2);
        NSUUID *first=r.target.identifier; [r verifyStop];
        r=known(); r.guide=policy; [policy.removed addObject:r.target.identifier];
        [r after:5]; [r found]; CHECK(!r.a.removals && !r.radio.connects); [r verifyStop];
        r=known(); r.guide=policy; [r after:5]; [r found]; [r disconnect]; [r after:20]; [r found];
        CHECK(r.a.removals==1 && [policy.removed containsObject:first]); [r verifyStop];
        r=known(); r.guide=policy; [r after:20]; CHECK(!r.radio.connects && !r.a.removals); [r verifyStop];
        r=known(); r.guide=policy; [r after:5]; [r found]; [r disconnect]; [r after:20];
        policy.foreground=^BOOL{ return NO; }; [r found]; CHECK(!r.a.removals); [r verifyStop];
    }
    Screen *cancel=[Screen new]; cancel.inFront=YES;
    [cancel advance:0 classic:YES]; [cancel setup]; [cancel suspend]; cancel.reply('G',nil);
    CHECK(!cancel.steps && !cancel.live('A')); cancel.live=nil; cancel.reply=nil;
    Screen *retry=[Screen new]; retry.inFront=YES;
    [retry advance:0 classic:YES]; [retry setup]; retry.reply('G',nil);
    CHECK(retry.steps.returned && !retry.view.setup);
    if(retry.steps.returned)retry.steps.returned();
    CHECK(retry.view.setup && retry.queries==2);
    [retry setup]; retry.reply('G',nil); [retry suspend];
    CHECK(!retry.steps.returned); retry.live=nil; retry.reply=nil;
    for(int i=0;i<5;i++) {
        Screen *s=[Screen new]; s.inFront=YES;
        [s advance:0 classic:YES]; CHECK(!s.run && s.view.setup && !s.prompts);
        [s setup]; [s setup]; CHECK(s.prompts==1 && !s.view.setup);
        s.reply('G',nil); CHECK(s.steps.returned && s.view.settingUp && !s.view.setup);
        s.inFront=NO; [s advance:.25 classic:NO]; CHECK(!s.run);
        if(s.steps.returned)s.steps.returned();
        s.inFront=s.trusted=YES; [s advance:.5 classic:NO];
        CHECK(!s.view.setup && !s.view.settingUp && s.queries==2 && !s.live('A'));
        Run *r=s.run; [r ready]; [r found];
        CHECK(s.busy && s.watches==1 && !r.radio.connects && s.live('X'));
        CHECK(s.view.count==1 && s.view.kind==PAD_XBOX && !s.view.manual);
        if(i==0) {
            [s suspend]; CHECK(!s.live('R')); s.reply('!',nil); CHECK(!r.radio.connects && !s.busy);
        } else {
            if(i==1) { s.reply('N',nil); CHECK(s.view.manual && !s.view.setup);
                [s setup]; CHECK(s.prompts==1); }
            if(i==2) { [r after:3.01]; CHECK(!s.live('R') && s.view.manual); }
            if(i==3) { CHECK(s.live('R')); CHECK(!s.view.manual); s.reply('U',nil); CHECK(s.view.manual); }
            if(i==4) { CHECK(s.live('R')); s.reply('P',nil); CHECK(!s.view.manual); }
            CHECK(r.radio.connects==1); [r connected]; [r bondNow]; r.pads=@[r.target]; [r tick];
            [s advance:1 classic:NO]; CHECK(!s.busy && s.view.state==PAIR_READY && !s.view.count);
            if(i==1)CHECK(s.view.setup);
            [s advance:2 classic:NO]; CHECK(s.run!=r); [s advance:3 classic:YES]; CHECK(!s.run.radio.isScanning);
        }
        [s suspend]; s.live=nil; s.reply=nil;
    }
}
// Method metadata only. Never instantiate a real central or an agent.
static void installedTypes(void) {
    Class agent=objc_getClass("CBPairingAgent");
    CHECK(le_method(objc_getClass("CBCentralManager"),@selector(sharedPairingAgent),"@@:"));
    CHECK(le_method(agent,@selector(retrievePairedPeers),"@@:"));
    CHECK(le_method(agent,@selector(isPeerPaired:),"B@:@"));
    CHECK(le_method(agent,@selector(delegate),"@@:"));
    CHECK(le_method(agent,@selector(setDelegate:),"v@:@"));
    CHECK(le_method(agent,@selector(unpairPeer:),"v@:@"));
}
int main(void) {
    @autoreleasepool {
        installedTypes(); guide(); knownReturns(); readiness(); candidates(); preflight(); pairing(); replacement(); guardCases();
        printf("Offline checks %d, failed %d\n",checks,failures);
    }
    return failures?1:0;
}
