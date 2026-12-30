// Include once in an ARC Objective-C translation unit. Use on the main thread.
// The owner keeps this session alive, consumes state/logs and calls stop on exit.
// No UI, game dependencies, preference changes or writes to controller values.
#pragma once
#import <Foundation/Foundation.h>
#import <CoreBluetooth/CoreBluetooth.h>
#import <GameController/GameController.h>
#import <IOKit/hid/IOHIDManager.h>
#import <objc/runtime.h>

typedef NS_ENUM(NSInteger, LEPairState) {
    LEIdle, LEChecking, LESearching, LEKnown, LEOffer, LERefreshSignal, LESearchAgain, LEFound, LEConnecting, LEPairing,
    LEPaired, LEWake, LEInputWorks, LEReturned, LEFailed
};
// One policy per open screen, shared across searches and sleep. The test
// app uses the same consent rules, then checks input and an off/on cycle.
@interface LEGuidePolicy : NSObject
@property(nonatomic) BOOL allowReplacement;
@property(nonatomic) BOOL testInput;
@property(nonatomic,copy) BOOL (^foreground)(void);
@property(nonatomic,readonly) NSMutableSet<NSUUID *> *removed;
@property(nonatomic,readonly) NSMutableDictionary<NSUUID *,NSNumber *> *lastSignal;
@end
@implementation LEGuidePolicy
- (instancetype)init {
    if((self=[super init])) { _removed=[NSMutableSet new]; _lastSignal=[NSMutableDictionary new]; }
    return self;
}
@end

@interface ControllerPairLE : NSObject <CBCentralManagerDelegate>
@property(nonatomic,strong) LEGuidePolicy *guide;
@property(nonatomic,readonly) BOOL guideBusy;
@property(nonatomic,readonly) BOOL guideReady;
@property(nonatomic,readonly) BOOL removedEntry;
@property(nonatomic,readonly) LEPairState state;
@property(nonatomic,readonly) NSString *reason;
@property(nonatomic,readonly) NSUInteger knownXbox;
@property(nonatomic,readonly) NSInteger pairedAtStep;
// Available only for an outstanding connection initiated by this session.
@property(nonatomic,readonly) NSString *connectingName;
@property(nonatomic,readonly) NSUInteger connectionSerial;
// Optional main-thread barrier. The owner calls resumeConnection:ready: once.
// A missing reply falls back to an ordinary connection after three seconds.
@property(nonatomic,copy) void (^prepareConnection)(NSString *name, NSUInteger serial);
@property(nonatomic,readonly) BOOL preparingConnection;
@property(nonatomic,readonly) BOOL helperReady;
- (BOOL)resumeConnection:(NSUInteger)serial ready:(BOOL)ready;
@property(nonatomic,readonly) BOOL observedBond;
@property(nonatomic,copy) void (^log)(NSString *line);
- (void)start;
- (void)retry;
- (void)chooseReplace:(BOOL)approved;
- (void)stop;
@end

static BOOL le_xbox(NSString *s) {
    return [s isKindOfClass:NSString.class] && [s localizedCaseInsensitiveContainsString:@"Xbox"];
}
static BOOL le_candidate(NSString *name,NSData *data,BOOL paired,BOOL connected) {
    if(paired || connected || !le_xbox(name) || ![data isKindOfClass:NSData.class] || data.length<5)return NO;
    const uint8_t *p=data.bytes;
    return p[0]==6 && p[1]==0 && p[2]==3; // Swift Pair. Log the two following fields for firmware differences.
}

// Private ABI as observed on macOS 27, checked before use. Never performSelector
// with scalar arguments. No attempt to call a selector with an unknown ABI.
@protocol LEAgent <NSObject>
- (NSArray *)retrievePairedPeers;
- (BOOL)isPeerPaired:(CBPeer *)peer;
- (id)delegate;
- (void)setDelegate:(id)delegate;
- (void)unpairPeer:(CBPeer *)peer;
@end
@protocol LECentral <NSObject>
- (id<LEAgent>)sharedPairingAgent;
@end
static BOOL le_types(NSMethodSignature *sig,const char *types) {
    if(!sig || strlen(types)!=1+sig.numberOfArguments ||
       strcmp(sig.methodReturnType,(char[]){types[0],0}))return NO;
    for(NSUInteger i=0;i<sig.numberOfArguments;i++)
        if(strcmp([sig getArgumentTypeAtIndex:i],(char[]){types[i+1],0}))return NO;
    return YES;
}
static inline BOOL le_method(Class cls,SEL selector,const char *types) {
    Method m=class_getInstanceMethod(cls,selector);
    return m && le_types([NSMethodSignature signatureWithObjCTypes:method_getTypeEncoding(m)],types);
}
static BOOL le_signature(id object,SEL selector,const char *types) {
    @try {
        return [object respondsToSelector:selector] && le_types([object methodSignatureForSelector:selector],types);
    } @catch(NSException *e) { return NO; }
}

typedef NS_ENUM(int, LEWait) {
    LEPreflight, LEScan, LEVerify, LEConnect, LEObserve,
    LEKnownWait, LEChoice, LECheckOld, LETryOld, LEFresh, LECheckRemoval, LEConfirmRemoval,
    LETransition, LEFinal, LEAwaitPad, LEReleased, LEReconnect, LEPress, LEOff, LEOn
};
@implementation ControllerPairLE {
    CBCentralManager *_central;
    id<LEAgent> _agent;
    CBPeripheral *_target;
    // Only the known-controller flow can set these. A fresh pairing signal
    // identifies one saved peer. Never select by name, GC arrival or position.
    NSUUID *_chosen, *_approved, *_advertised;
    NSSet<NSUUID *> *_knownIDs, *_expectedIDs, *_initialIDs;
    double _advertAt, _knownSince, _nextVerify;
    BOOL _removalUsed, _verifying, _knownInput;
    NSUInteger _removalCheck;
    NSTimer *_timer;
    LEWait _wait;
    NSInteger _step;
    NSUUID *_selected;
    NSString *_signalName, *_requestName;
    double _prepareUntil;
    // Save only identifiers and step numbers across retry. Peripheral objects
    // belong to one central and must not be reused by a replacement central.
    NSMutableDictionary<NSUUID *,NSNumber *> *_priorSteps;
    NSMutableDictionary<NSUUID *,CBPeripheral *> *_priorPeers;
    double _preferUntil;
    NSSet<NSUUID *> *_initial, *_lastXbox;
    NSString *_outcome;
    double _stepStart, _listPoll, _endTime;
    BOOL _lost, _listPending, _permissionPending, _inStep;
    double _deadline, _scanEnd, _nextPoll, _started;
    BOOL _registered, _checking, _sawUp, _owned;
    NSArray<GCController *> *_before;
    GCController *_pad, *_arrived;
    NSMutableSet<NSString *> *_seen;
    NSSet<NSUUID *> *_spares;
    dispatch_queue_t _queries;
}
- (BOOL)guideBusy { return _central && (_wait==LEVerify || (_state>=LEKnown && _state<=LEWake)); }
- (double)now { return NSProcessInfo.processInfo.systemUptime; }
- (void)record:(NSString *)format,... NS_FORMAT_FUNCTION(1,2) {
    if(!_log)return;
    va_list args; va_start(args,format);
    NSString *line=[[NSString alloc] initWithFormat:format arguments:args]; va_end(args);
    _log([NSString stringWithFormat:@"+%.3f step=%ld %@",[self now]-_started,(long)_step,line]);
}
- (void)error:(NSError *)error operation:(NSString *)op {
    if(error)[self record:@"%@ domain=%@ code=%ld",op,error.domain,(long)error.code];
    if([error.domain isEqual:CBErrorDomain]) {
        if(error.code==CBErrorPeerRemovedPairingInformation)[self record:@"peer removed pairing information"];
        if(error.code==CBErrorEncryptionTimedOut)[self record:@"encryption timed out"];
    }
}
- (void)wait:(LEWait)wait seconds:(double)seconds {
    _wait=wait; _deadline=[self now]+seconds;
}
- (BOOL)releaseAgent {
    if(!_registered)return YES;
    _registered=NO;
    @try {
        if(!le_signature(_agent,@selector(delegate),"@@:") ||
           !le_signature(_agent,@selector(setDelegate:),"v@:@"))return NO;
        if(_agent.delegate==self)_agent.delegate=nil;
        return _agent.delegate!=self;
    } @catch(NSException *e) { [self record:@"delegate release exception %@",e.name]; return NO; }
}
- (void)endLog:(NSString *)outcome {
    if(!_inStep)return;
    double end=_wait==LETransition && ![outcome isEqual:@"bond"]?_endTime:[self now];
    [self record:@"ended %@ after %.3f s",outcome,end-_stepStart];
    _inStep=NO;
}
- (void)finish:(LEPairState)state {
    if(_central) {
        [self endLog:state==LEIdle?@"stopped":@"error"];
        if(_lastXbox) {
            NSMutableSet *added=[_lastXbox mutableCopy];
            [added minusSet:_spares ?: _initial ?: _lastXbox];
            [self record:@"end Xbox=%lu added=%d newEntries=%lu",(unsigned long)_lastXbox.count,
                _selected && [added containsObject:_selected],(unsigned long)added.count];
        }
    }
    if(_central && _guide && (_chosen || _selected)) {
        NSUUID *peer=_chosen ?: _selected;
        if(state==LEFailed && _removedEntry)[_guide.lastSignal removeObjectForKey:peer];
        else _guide.lastSignal[peer]=@([self now]);
    }
    _state=state;
    [_timer invalidate]; _timer=nil;
    CBCentralManager *old=_central; _central=nil; old.delegate=nil;
    if(old.isScanning)[old stopScan];
    if(![self releaseAgent]) {
        [self record:@"Could not restore pairing delegate"];
        if(state!=LEIdle) { _state=LEFailed; _reason=@"Pairing delegate unavailable."; }
    }
    _agent=nil; _preparingConnection=NO; _helperReady=NO;
    // Releasing our own central drops its interest, including pending connects.
    _target=nil; _signalName=nil; _requestName=nil; _owned=NO; _pad=nil; _priorPeers=nil;
    _chosen=nil; _approved=nil; _advertised=nil; _verifying=NO; _arrived=nil;
    _knownIDs=nil; _expectedIDs=nil; _initialIDs=nil;
    _outcome=nil; _inStep=NO;
    _checking=NO; _seen=nil; _listPending=NO; _permissionPending=NO;
}
- (void)stop {
    if(_central)[self record:@"stop"];
    [self finish:LEIdle];
    _initial=nil; _spares=nil; _lastXbox=nil; _selected=nil; _before=nil; _knownInput=NO;
    _step=0; _pairedAtStep=0; _priorSteps=nil; _removedEntry=NO;
    // Screen owners keep the once-per-identifier latch in their policy.
    if(_guide)_removalUsed=NO;
}
- (void)fail:(NSString *)reason {
    _reason=reason; [self record:@"failed %@",reason]; [self finish:LEFailed];
}
- (void)exception:(NSException *)error {
    [self record:@"exception %@",error.name]; [self fail:@"Bluetooth call failed."];
}
- (BOOL)check:(id)obj selector:(SEL)sel types:(const char *)types {
    if(le_signature(obj,sel,types))return YES;
    [self record:@"missing or changed %@",NSStringFromSelector(sel)];
    [self fail:@"Bluetooth method unavailable."]; return NO;
}
- (CBCentralManager *)makeCentral {
    return [[CBCentralManager alloc] initWithDelegate:self queue:dispatch_get_main_queue()
        options:@{CBCentralManagerOptionShowPowerAlertKey:@NO}];
}
- (CBManagerAuthorization)authorization { return CBManager.authorization; }
- (NSArray *)controllers { return GCController.controllers; }
- (void)start { [self stop]; [self retry]; }
- (void)retry {
    if(_central)return;
    if(_removedEntry)[self stop]; // New scan and saved list, no stale input-only latch.
    // Failed attempts retain only the identity, baseline and position needed
    // for retry. An explicit stop (or fresh start) forgets this context.
    _guideReady=NO; _started=[self now]; _state=LEChecking; _reason=nil;
    _knownXbox=0; _observedBond=NO; _nextPoll=0; _lastXbox=nil;
    if(!_priorSteps)_priorSteps=[NSMutableDictionary dictionary];
    _priorPeers=[NSMutableDictionary dictionary];
    _seen=[NSMutableSet new];
    if(!_queries)_queries=dispatch_queue_create("local.controller.paired-peers",DISPATCH_QUEUE_SERIAL);
    [self wait:LEPreflight seconds:180];
    [self record:@"checking Bluetooth"];
    _central=[self makeCentral];
    if(!_central) { [self fail:@"Bluetooth unavailable."]; return; }
    __weak ControllerPairLE *weak=self;
    _timer=[NSTimer scheduledTimerWithTimeInterval:1.0/60 repeats:YES block:^(NSTimer * __unused t) {
        [weak tick];
    }];
}

// retrievePairedPeers sends synchronous IPC. Keep it off the UI queue. The
// central is a per-start token. A late reply cannot cross a stop or retry.
- (void)query:(void (^)(NSArray *, NSException *))reply {
    id<LEAgent> agent=_agent;
    dispatch_async(_queries,^{
        @try {
            NSArray *list=[[agent retrievePairedPeers] copy];
            dispatch_async(dispatch_get_main_queue(),^{ reply(list,nil); });
        } @catch(NSException *e) {
            dispatch_async(dispatch_get_main_queue(),^{ reply(nil,e); });
        }
    });
}
- (void)peers:(void (^)(NSSet<NSUUID *> *,NSSet<NSUUID *> *))next {
    __weak CBCentralManager *token=_central;
    NSInteger requestedAt=_step, previousBond=_pairedAtStep;
    LEWait phase=_wait;
    BOOL guarded=phase>=LEKnownWait && phase<=LEConfirmRemoval;
    [self query:^(NSArray *list, NSException *error) {
        if(self->_central!=token || !token || requestedAt!=self->_step || previousBond!=self->_pairedAtStep)return;
        if(guarded && phase!=self->_wait)return;
        if(error) { [self exception:error]; return; }
        @try {
            if(![list isKindOfClass:NSArray.class]) { [self fail:@"No paired device list."]; return; }
            NSMutableSet *ids=[NSMutableSet set], *xboxes=[NSMutableSet set];
            for(CBPeer *peer in list) {
                if(![peer isKindOfClass:CBPeer.class] || !peer.identifier || [ids containsObject:peer.identifier]) {
                    [self fail:@"Invalid paired device list."]; return;
                }
                [ids addObject:peer.identifier];
                if([peer isKindOfClass:CBPeripheral.class] && le_xbox(((CBPeripheral *)peer).name)) {
                    // Either source protects a listed peer, even while the cache catches up.
                    if(![self->_agent isPeerPaired:peer])[self record:@"paired list ahead of cache"];
                    [xboxes addObject:peer.identifier];
                }
            }
            self->_lastXbox=xboxes;
            if(self->_wait==LEPreflight) {
                self->_initialIDs=[ids copy]; self->_knownXbox=xboxes.count;
                [self record:@"check Xbox=%lu",(unsigned long)xboxes.count];
            }
            if(!self->_pairedAtStep) {
                for(NSUUID *prior in self->_priorSteps) {
                    if([ids containsObject:prior]) {
                        [self formerBond:prior source:@"paired list"]; return;
                    }
                }
            }
            if([self attempting] && [ids containsObject:self->_selected]) {
                if(self->_wait==LEVerify)[self record:@"find Xbox=%lu paired=1",(unsigned long)xboxes.count];
                [self bond:@"retrievePairedPeers"]; return;
            }
            if(self->_spares && !(self->_wait==LEPreflight && self->_step==2) &&
               ![self->_spares isSubsetOfSet:xboxes]) {
                [self fail:@"Known controller list changed."]; return;
            }
            next(ids,xboxes);
        } @catch(NSException *e) { [self exception:e]; }
    }];
}
- (BOOL)prepareAgent {
    @try {
        if(![self check:_central selector:@selector(sharedPairingAgent) types:"@@:"])return NO;
        _agent=[(id<LECentral>)_central sharedPairingAgent];
        if(![self check:_agent selector:@selector(retrievePairedPeers) types:"@@:"] ||
           ![self check:_agent selector:@selector(isPeerPaired:) types:"B@:@"] ||
           ![self check:_agent selector:@selector(delegate) types:"@@:"] ||
           ![self check:_agent selector:@selector(setDelegate:) types:"v@:@"])return NO;
        if(_agent.delegate) { [self fail:@"Pairing agent busy."]; return NO; }
        return YES;
    } @catch(NSException *e) { [self exception:e]; return NO; }
}
- (void)search {
    [_central scanForPeripheralsWithServices:nil options:@{CBCentralManagerScanOptionAllowDuplicatesKey:@YES}];
    _state=_step?LESearchAgain:(_selected?LERefreshSignal:LESearching);
    [self wait:LEScan seconds:_guide && _selected?20:300]; _scanEnd=_deadline;
    _preferUntil=[self now]+5;
    _listPending=NO; _listPoll=[self now]+2; [_seen removeAllObjects];
    [self record:@"search for step=%ld",(long)_step+1];
}
- (void)inputOnly {
    if(_central.isScanning)[_central stopScan];
    _checking=NO;
    if(!_pairedAtStep)_pairedAtStep=_step;
    if(!_pairedAtStep)_knownInput=YES; // A bond can return during the scan after removal.
    if(![self releaseAgent]) { [self fail:@"Pairing delegate unavailable."]; return; }
    [self record:@"already paired at step=%ld, input only",(long)_pairedAtStep];
    _state=LEWake; [self wait:LEPress seconds:90];
}
- (void)centralManagerDidUpdateState:(CBCentralManager *)central {
    if(central!=_central)return;
    CBManagerAuthorization auth=[self authorization];
    [self record:@"Bluetooth state=%ld authorization=%ld",(long)central.state,(long)auth];
    if(_wait==LEPreflight && auth==CBManagerAuthorizationNotDetermined) {
        _permissionPending=YES; return;
    }
    _permissionPending=NO;
    if(central.state==CBManagerStateUnknown && _wait==LEPreflight)return;
    if(central.state==CBManagerStateUnauthorized || auth!=CBManagerAuthorizationAllowedAlways) {
        [self fail:@"Bluetooth permission needed."]; return;
    }
    if(central.state!=CBManagerStatePoweredOn) { [self fail:@"Bluetooth is off or unavailable."]; return; }
    if(_wait!=LEPreflight || _checking || ![self prepareAgent])return;
    _checking=YES; [self wait:LEPreflight seconds:60];
    [self peers:^(NSSet *ids, NSSet *xboxes) {
        self->_checking=NO;
        if(self->_knownInput || self->_pairedAtStep || (self->_selected && [ids containsObject:self->_selected])) {
            // A previous run bonded, possibly after its last callback. Never
            // reopen that connection on retry. Observe GameController only.
            [self inputOnly]; return;
        }
        if(self->_step==2) {
            self->_step=0; self->_selected=nil; self->_spares=nil; self->_before=nil;
            [self->_priorSteps removeAllObjects];
        }
        self->_initial=xboxes;
        if(!self->_selected)self->_before=[[self controllers] copy];
        [self search];
    }];
}
// All entry checks use the complete set of paired identifiers, including
// non-Xbox devices. The only removal below is reachable from chooseReplace:YES.
- (BOOL)registerAgent:(CBPeripheral *)p {
    if((_agent.delegate && _agent.delegate!=self) || p.delegate) {
        [self fail:@"Bluetooth device busy."]; return NO;
    }
    _registered=YES;
    if(_agent.delegate!=self)_agent.delegate=self;
    if(_agent.delegate!=self) { [self fail:@"Pairing agent unavailable."]; return NO; }
    return YES;
}
- (void)useKnown {
    if(_central.isScanning)[_central stopScan];
    if(![self releaseAgent]) { [self fail:@"Pairing delegate unavailable."]; return; }
    [self record:@"existing controller, no replacement"];
    _preparingConnection=NO; _helperReady=NO;
    // A held pairing button may still be advertising after a successful
    // input. Do not start a second attempt from the tail of that burst.
    if(_guide && _chosen)_guide.lastSignal[_chosen]=@([self now]);
    _knownInput=YES; _chosen=nil; _approved=nil;
    _state=LEPaired; [self wait:LEPress seconds:90];
}
// A GC object has no public Bluetooth peer identifier. Only a button on
// the sole newcomer can end observation. Never use GC to pick a peer.
- (BOOL)knownInputHandled {
    GCController *pad=[self newXbox:[self controllers]];
    if(!_central)return YES; // Ambiguous input already stopped the session.
    if(pad!=_arrived) {
        _arrived=pad;
        _advertised=nil; // No signal preceding this change authorizes removal.
        [self record:@"known Xbox GC present=%d, still observing pairing signals",pad!=nil];
        if(_wait==LECheckRemoval) {
            _state=LERefreshSignal; [self wait:LEFresh seconds:60];
        }
    }
    if(!pad)return NO;
    for(GCControllerButtonInput *button in pad.extendedGamepad.buttons.allValues) {
        if(!button.isPressed)continue;
        [self record:@"INPUT button on arriving Xbox"];
        [self useKnown];
        if(!_central)return YES;
        if(_guide && !_guide.testInput) {
            _guideReady=YES; [self finish:LEInputWorks];
        } else {
            _pad=pad; _state=LEInputWorks; [self wait:LEOff seconds:90];
        }
        return YES;
    }
    return NO;
}
- (void)offer {
    _state=LEOffer; [self wait:LEChoice seconds:120];
    if(!_guide) { [self record:@"awaiting explicit choice"]; return; }
    // Only a current signal, never the expiry of the observation timer.
    [self chooseReplace:_guide.allowReplacement && _guide.foreground() &&
        [_advertised isEqual:_chosen] && [self now]-_advertAt<=1.5 &&
        ![_guide.removed containsObject:_chosen]];
}
- (void)knownSignal:(CBPeripheral *)p advertisement:(NSDictionary *)ad {
    BOOL mode=le_candidate(ad[CBAdvertisementDataLocalNameKey] ?: p.name,
        ad[CBAdvertisementDataManufacturerDataKey],NO,NO) && ![ad[CBAdvertisementDataIsConnectable] isEqual:@NO];
    if(![_chosen isEqual:p.identifier]) {
        if(mode && !_removalUsed)[self fail:@"Another Xbox is in pairing mode. Try one at a time."];
        return;
    }
    if(_wait!=LEConfirmRemoval && [self knownInputHandled])return;
    [self record:@"selected advertisement pairing=%d",mode];
    _advertised=mode?[p.identifier copy]:nil; _advertAt=[self now];
    if(!mode)return;
    if(_wait==LEKnownWait && _advertAt-_knownSince>=5) { [self offer]; return; }
    if(_wait==LEFresh)[self checkRemoval];
}
- (void)chooseReplace:(BOOL)approved {
    if(!_central || _wait!=LEChoice || _state!=LEOffer)return;
    [self record:@"replace choice=%d",approved];
    if(!approved) { [self fail:@"Controller left unchanged."]; return; }
    if([self knownInputHandled])return;
    if(_removalUsed) { [self fail:@"One replacement per launch."]; return; }
    _approved=[_chosen copy]; _state=LEConnecting;
    [self wait:LECheckOld seconds:5];
    [self peers:^(NSSet *ids, NSSet * __unused xbox) {
        if([self knownInputHandled])return;
        CBPeripheral *p=self->_target;
        if(![self->_approved isEqual:p.identifier] || ![ids isEqualToSet:self->_knownIDs] ||
           ![ids containsObject:self->_approved] || ![self->_agent isPeerPaired:p]) {
            [self fail:@"Saved controller list changed."]; return;
        }
        if(![self registerAgent:p])return;
        [self wait:LETryOld seconds:20];
        [self record:@"trying existing entry, state=%ld",(long)p.state];
        if(!self->_arrived && p.state==CBPeripheralStateDisconnected)[self submitConnection:p];
    }];
}
- (void)checkRemoval {
    NSUInteger check=++_removalCheck;
    [self wait:LECheckRemoval seconds:5];
    [self peers:^(NSSet *ids, NSSet * __unused xbox) {
        if(check!=self->_removalCheck || [self knownInputHandled] || self->_wait!=LECheckRemoval)return;
        CBPeripheral *p=self->_target;
        if(!le_signature(self->_agent,@selector(unpairPeer:),"v@:@")) {
            [self fail:@"This Mac cannot replace the saved entry."]; return;
        }
        if((self->_guide && (!self->_guide.allowReplacement || !self->_guide.foreground() ||
              [self->_guide.removed containsObject:self->_approved])) ||
           self->_removalUsed || ![self->_approved isEqual:self->_chosen] ||
           ![self->_approved isEqual:p.identifier] || ![self->_advertised isEqual:self->_approved] ||
           [self now]-self->_advertAt>1.5 || ![ids isEqualToSet:self->_knownIDs] ||
           ![ids containsObject:self->_approved] || ![self->_agent isPeerPaired:p] ||
           self->_agent.delegate!=self || p.delegate || self->_central.state!=CBManagerStatePoweredOn ||
           [self authorization]!=CBManagerAuthorizationAllowedAlways) {
            [self fail:@"Could not confirm the same controller and saved entry."]; return;
        }
        NSMutableSet *expected=[ids mutableCopy];
        [expected removeObject:self->_approved];
        self->_expectedIDs=[expected copy];
        [self->_guide.removed addObject:self->_approved];
        self->_removalUsed=YES; // Latch before dispatch, including exceptions and reentry.
        [self wait:LEConfirmRemoval seconds:8]; self->_nextVerify=[self now]+.25;
        [self record:@"requesting single entry removal, saved=%lu",(unsigned long)ids.count];
        [self->_agent unpairPeer:p];
    }];
}
- (void)verifyRemoval {
    _verifying=YES;
    [self peers:^(NSSet *ids, NSSet *xbox) {
        self->_verifying=NO; self->_nextVerify=[self now]+.25;
        if([ids isEqualToSet:self->_knownIDs])return; // The operation is asynchronous.
        if(![ids isEqualToSet:self->_expectedIDs] || ![self->_approved isEqual:self->_target.identifier]) {
            [self fail:@"Unexpected change to the saved device list."]; return;
        }
        if([self->_agent isPeerPaired:self->_target])return;
        [self record:@"confirmed exactly one entry gone, saved=%lu",(unsigned long)ids.count];
        self->_removedEntry=YES;
        // A lingering GC object from the old link must neither stop the new
        // connection nor be credited as its return.
        self->_before=[[self controllers] copy];
        if(self->_arrived && ![self->_before containsObject:self->_arrived])self->_arrived=nil;
        self->_helperReady=NO; self->_requestName=nil;
        CBPeripheral *p=self->_target;
        self->_initialIDs=[ids copy]; self->_initial=xbox; self->_spares=xbox;
        self->_selected=self->_approved; self->_chosen=nil; self->_approved=nil;
        if(p.state!=CBPeripheralStateDisconnected || ![self->_advertised isEqual:p.identifier] ||
           [self now]-self->_advertAt>1.5) {
            [self search]; return;
        }
        if(![self registerAgent:p])return;
        [self->_central stopScan]; self->_owned=YES; self->_state=LEConnecting;
        [self beginStep:1];
        [self wait:LEConnect seconds:12]; [self record:@"connect as new"];
        [self submitConnection:p];
    }];
}
- (void)submitConnection:(CBPeripheral *)p {
    _connectionSerial++; _helperReady=NO;
    _requestName=[_signalName copy];
    if(!_prepareConnection) { [_central connectPeripheral:p options:nil]; return; }
    _preparingConnection=YES; _prepareUntil=[self now]+3;
    [self record:@"waiting for connection readiness"];
    _prepareConnection(_requestName,_connectionSerial);
}
- (BOOL)resumeConnection:(NSUInteger)serial ready:(BOOL)ready {
    if(!_preparingConnection || serial!=_connectionSerial)return NO;
    _preparingConnection=NO;
    if(!_central || _knownInput || _pairedAtStep || (_wait!=LEConnect && _wait!=LETryOld))return NO;
    if(_wait==LETryOld && ([self knownInputHandled] || _arrived))return NO;
    @try {
        if(![(_approved ?: _selected) isEqual:_target.identifier] || _target.delegate ||
           _agent.delegate!=self || _central.state!=CBManagerStatePoweredOn ||
           _target.state!=CBPeripheralStateDisconnected) {
            [self fail:@"Controller changed while waiting."]; return NO;
        }
        if(_wait==LETryOld) {
            if(![_agent isPeerPaired:_target]) { [self fail:@"Saved entry changed."]; return NO; }
        } else if(![self stillUnpaired])return NO;
        _helperReady=ready && [self now]<_prepareUntil;
        [self record:@"connectPeripheral helperReady=%d",_helperReady];
        [self wait:_wait seconds:_wait==LETryOld?20:12];
        [_central connectPeripheral:_target options:nil];
        return _helperReady;
    } @catch(NSException *e) { [self exception:e]; return NO; }
}
- (NSString *)connectingName {
    if(_preparingConnection || !_central || !_requestName || _pairedAtStep || _knownInput ||
       (_wait!=LETryOld && _wait!=LEConnect && _wait!=LEObserve) ||
       ![(_approved ?: _selected) isEqual:_target.identifier] ||
       (_target.state!=CBPeripheralStateConnecting && _target.state!=CBPeripheralStateConnected) ||
       (_target.name.length && ![_target.name isEqual:_requestName]))return nil;
    return _requestName;
}
- (void)beginStep:(NSInteger)step {
    _step=step; _stepStart=[self now]; _inStep=YES;
    _listPending=NO; _listPoll=_stepStart+2;
    _wait=LEConnect;
    _lost=NO; _outcome=nil;
    [self record:@"begin"];
}
- (void)centralManager:(CBCentralManager *)central didDiscoverPeripheral:(CBPeripheral *)p
    advertisementData:(NSDictionary *)ad RSSI:(NSNumber *)rssi {
    if(central!=_central || !p.identifier)return;
    if(_chosen) {
        [self knownSignal:p advertisement:ad]; return;
    }
    if(_wait!=LEScan || [self now]>=_scanEnd)return;
    BOOL other=_selected && ![_selected isEqual:p.identifier];
    NSData *data=ad[CBAdvertisementDataManufacturerDataKey];
    if(![data isKindOfClass:NSData.class])data=nil;
    NSString *name=ad[CBAdvertisementDataLocalNameKey] ?: p.name;
    const uint8_t *bytes=data.bytes;
    if(!le_xbox(name) && !(data.length>=2 && bytes[0]==6 && !bytes[1]))return;
    BOOL eligible=le_candidate(name,data,NO,NO);
    NSMutableString *summary=[NSMutableString stringWithFormat:@"advert Xbox=%d bytes=%lu prefix=",le_xbox(name),(unsigned long)data.length];
    for(NSUInteger i=0;i<MIN(data.length,5u);i++)[summary appendFormat:@"%02x",bytes[i]];
    [summary appendFormat:@" matchesAdvert=%d other=%d",eligible,other];
    if(![_seen containsObject:summary] && _seen.count<80) { [_seen addObject:summary]; [self record:@"%@",summary]; }
    // A former target may now advertise as known, even during the five
    // seconds reserved for the most recent target. This is observation only.
    if(other && _priorSteps[p.identifier]) {
        @try {
            if([_agent isPeerPaired:p]) { [self formerBond:p.identifier source:@"advertisement"]; return; }
        } @catch(NSException *e) { [self exception:e]; return; }
    }
    if(!eligible || (other && (_removedEntry || _step==0 || [self now]<_preferUntil)))return;
    if(_guide && !_selected) {
        if(!_guide.foreground() || [ad[CBAdvertisementDataIsConnectable] isEqual:@NO])return;
        // Do not loop on a declined or failed attempt. A new burst may retry.
        NSNumber *last=_guide.lastSignal[p.identifier];
        _guide.lastSignal[p.identifier]=@([self now]);
        if(last && [self now]-last.doubleValue<4)return;
    }
    // Preserve the scan-start baseline for known pads that woke before
    // advertising. For new pads only count arrivals after this discovery.
    NSArray *atDiscovery=(!_selected && _guide)?[[self controllers] copy]:nil;
    NSUUID *discovered=[p.identifier copy];
    [self wait:LEVerify seconds:5];
    [self peers:^(NSSet *ids, NSSet *xboxes) {
        if(![discovered isEqual:p.identifier]) { [self fail:@"Controller changed."]; return; }
        if(self->_guide && !self->_guide.foreground()) { [self stop]; return; }
        BOOL paired=[self->_agent isPeerPaired:p] || [ids containsObject:p.identifier];
        [self record:@"find Xbox=%lu paired=%d",(unsigned long)xboxes.count,paired];
        if(paired && self->_priorSteps[p.identifier]) {
            [self formerBond:p.identifier source:@"rediscovery"]; return;
        }
        if(paired && self->_selected && !other) {
            if(self->_owned)[self bond:@"late at rediscovery"]; else [self inputOnly];
            return;
        }
        if(other && (paired || ![xboxes isEqualToSet:self->_spares])) {
            [self record:@"skip other identity, paired or saved entries changed"];
            self->_wait=LEScan; self->_deadline=self->_scanEnd; return;
        }
        if(!self->_selected && paired) {
            if(![ids isEqualToSet:self->_initialIDs] || ![ids containsObject:p.identifier] ||
               ![self->_agent isPeerPaired:p]) { [self fail:@"Saved controller list changed."]; return; }
            self->_signalName=[name copy]; self->_knownIDs=[ids copy]; self->_chosen=[p.identifier copy]; self->_target=p;
            self->_knownSince=[self now];
            self->_state=LEKnown; [self wait:LEKnownWait seconds:20];
            [self record:@"known Xbox, observing only"]; return;
        }
        if(atDiscovery)self->_before=atDiscovery;
        if(self->_step==0 && ![ids isEqualToSet:self->_initialIDs]) {
            [self fail:@"Saved controller list changed."]; return;
        }
        if(paired || p.state!=CBPeripheralStateDisconnected || [ad[CBAdvertisementDataIsConnectable] isEqual:@NO]) {
            self->_wait=LEScan; self->_deadline=self->_scanEnd; return;
        }
        if(self->_owned && ![self stillUnpaired])return;
        self->_state=LEFound;
        [central stopScan];
        if(![self registerAgent:p])return;
        if([self->_agent isPeerPaired:p]) {
            if(other) {
                if(self->_priorSteps[p.identifier]) { [self formerBond:p.identifier source:@"before connect"]; return; }
                [self search]; return;
            }
            if(self->_selected) {
                if(self->_owned)[self bond:@"late before connect"]; else [self inputOnly];
            }
            else {
                if(![self releaseAgent]) { [self fail:@"Pairing delegate unavailable."]; return; }
                [self search];
            }
            return;
        }
        if(p.state!=CBPeripheralStateDisconnected) { [self fail:@"Controller busy."]; return; }
        if(other) {
            if(self->_owned && ![self stillUnpaired])return;
            self->_priorSteps[self->_selected]=@(self->_step);
            if(self->_target)self->_priorPeers[self->_selected]=self->_target;
            [self->_priorSteps removeObjectForKey:p.identifier];
            [self->_priorPeers removeObjectForKey:p.identifier];
            self->_selected=p.identifier;
            [self record:@"identity changed"];
        }
        if(!self->_selected) { self->_spares=xboxes; self->_selected=p.identifier; }
        self->_target=p; self->_signalName=[name copy];
        self->_owned=YES; self->_state=LEConnecting;
        [self beginStep:self->_step+1];
        [self wait:LEConnect seconds:12]; [self record:@"connect"];
        [self submitConnection:p];
    }];
}

// Once any source reports a bond, latch it. No later callback may pair again.
- (BOOL)attempting { return _owned && !_pairedAtStep && _step>=1 && _step<=2; }
- (void)formerBond:(NSUUID *)identifier source:(NSString *)source {
    NSNumber *step=_priorSteps[identifier];
    if(!_central || _pairedAtStep || !step)return;
    [self endLog:@"superseded by late bond"];
    [self record:@"late bond of former target step=%ld source=%@",(long)step.integerValue,source];
    // Invalidate the replacement's callbacks first. Never answer requests
    // for the old identity or start a new pairing on its behalf.
    CBPeripheral *replacement=_target;
    _step=step.integerValue; _selected=identifier;
    _target=_priorPeers[identifier]; _owned=_target!=nil;
    if(_owned)[self bond:source]; else [self inputOnly];
    // Only withdraw a pending request we made, never disconnect a live pad.
    @try {
        if(replacement.state==CBPeripheralStateConnecting &&
           ![_lastXbox containsObject:replacement.identifier] && ![_agent isPeerPaired:replacement])
            [_central cancelPeripheralConnection:replacement];
    } @catch(NSException *e) { [self exception:e]; }
}
- (void)bond:(NSString *)source {
    if(![self attempting])return;
    [self endLog:@"bond"];
    _preparingConnection=NO; _helperReady=NO;
    _pairedAtStep=_step; _observedBond=YES; _state=LEPaired; _checking=NO;
    if(_central.isScanning)[_central stopScan];
    [self record:@"PAIRED step=%ld source=%@",(long)_pairedAtStep,source];
    if(![self releaseAgent]) { [self fail:@"Pairing delegate unavailable."]; return; }
    [self wait:LEAwaitPad seconds:10];
}
- (BOOL)stillUnpaired {
    if(![self attempting])return NO;
    @try {
        for(NSUUID *prior in _priorPeers) {
            if([_agent isPeerPaired:_priorPeers[prior]]) {
                [self formerBond:prior source:@"isPeerPaired"]; return NO;
            }
        }
        if(![_agent isPeerPaired:_target])return YES;
        [self bond:@"isPeerPaired"];
    } @catch(NSException *e) { [self exception:e]; }
    return NO;
}
- (void)confirmBefore:(void (^)(void))action {
    if(![self stillUnpaired])return;
    NSInteger step=_step;
    [self peers:^(NSSet *ids,NSSet * __unused xboxes) {
        if(step!=self->_step || ![self stillUnpaired])return;
        if([ids containsObject:self->_target.identifier]) { [self bond:@"retrievePairedPeers"]; return; }
        action();
    }];
}
- (void)centralManager:(CBCentralManager *)central didConnectPeripheral:(CBPeripheral *)p {
    if(central!=_central || p!=_target)return;
    [self record:@"connected"];
    if(_wait!=LEConnect || ![self stillUnpaired])return;
    _state=LEPairing;
    [self wait:LEObserve seconds:60];
    [self record:@"plain connection, waiting for macOS"];
}
- (void)centralManager:(CBCentralManager *)central didFailToConnectPeripheral:(CBPeripheral *)p error:(NSError *)error {
    if(central!=_central || p!=_target)return;
    _requestName=nil; [self record:@"connect failed"]; [self error:error operation:@"connect"];
    if(_wait==LEConnect)[self conclude:@"error connecting" lost:YES];
}
- (void)centralManager:(CBCentralManager *)central didDisconnectPeripheral:(CBPeripheral *)p error:(NSError *)error {
    if(central!=_central || p!=_target)return;
    _requestName=nil; [self record:@"disconnected"]; [self error:error operation:@"disconnect"];
    [self conclude:@"disconnected" lost:YES];
}
- (BOOL)matches:(CBPeer *)peer agent:(id)agent {
    return _registered && _agent==agent && [peer isKindOfClass:CBPeer.class] &&
        [(_chosen ?: _selected) isEqual:peer.identifier];
}
- (void)pairingAgent:(id)agent peerDidRequestPairing:(CBPeer *)peer type:(NSInteger)type passkey:(NSNumber *)key {
    if(agent==_agent)[self record:@"request callback target=%d type=%ld",[self matches:peer agent:agent],(long)type];
}
- (void)pairingAgent:(id)agent peerDidCompletePairing:(CBPeer *)peer {
    if(!agent || _agent!=agent)return;
    [self record:@"bond callback target=%d",[self matches:peer agent:agent]];
    if([peer isKindOfClass:CBPeer.class] && peer.identifier && _priorSteps[peer.identifier])
        [self formerBond:peer.identifier source:@"agent complete"];
    else if([self matches:peer agent:agent]) {
        if(_wait==LEConfirmRemoval) { [self record:@"late callback, still verifying saved list"]; return; }
        if(_chosen) { [self record:@"bond on existing link"]; _observedBond=YES; [self useKnown]; }
        else [self bond:@"agent complete"];
    }
}
- (void)pairingAgent:(id)agent peerDidFailToCompletePairing:(CBPeer *)peer error:(NSError *)error {
    if(agent!=_agent)return;
    [self record:@"failure callback target=%d",[self matches:peer agent:agent]];
    [self error:error operation:@"agent pairing"];
}
- (void)pairingAgent:(id)agent peerDidUnpair:(CBPeer *)peer {
    if(agent==_agent)[self record:@"unpair callback target=%d",[self matches:peer agent:agent]];
}
- (void)conclude:(NSString *)reason lost:(BOOL)lost {
    if(!_inStep || ![self attempting])return;
    if(lost) { _lost=YES; _outcome=reason; _endTime=[self now]; }
    if(_wait==LETransition)return;
    _outcome=reason; _endTime=[self now];
    [self wait:LETransition seconds:5];
    [self confirmBefore:^{
        if(self->_wait!=LETransition)return;
        [self endLog:self->_outcome];
        if(self->_step==2) { [self fail:@"Pairing did not finish."]; return; }
        if(self->_lost || self->_target.state!=CBPeripheralStateConnected) {
            // A pending connect has no built-in timeout. Cancel only our own
            // still-unpaired request, never a live connection on this path.
            if(self->_target.state==CBPeripheralStateConnecting && [self stillUnpaired])
                [self->_central cancelPeripheralConnection:self->_target];
            if(![self attempting])return;
            [self search];
        } else {
            [self fail:@"Pairing timed out."];
        }
    }];
}

- (void)hidSnapshot {
    IOHIDManagerRef manager=IOHIDManagerCreate(kCFAllocatorDefault,kIOHIDOptionsTypeNone);
    if(!manager) { [self record:@"IOHIDManager creation failed"]; return; }
    NSMutableArray *matches=[NSMutableArray array];
    for(NSNumber *usage in @[@(kHIDUsage_GD_GamePad),@(kHIDUsage_GD_Joystick)])
        [matches addObject:@{@kIOHIDDeviceUsagePageKey:@(kHIDPage_GenericDesktop),@kIOHIDDeviceUsageKey:usage}];
    IOHIDManagerSetDeviceMatchingMultiple(manager,(__bridge CFArrayRef)matches);
    NSSet *devices=CFBridgingRelease(IOHIDManagerCopyDevices(manager));
    [self record:@"HID gamepads/joysticks=%lu",(unsigned long)devices.count];
    for(id obj in devices) {
        IOHIDDeviceRef d=(__bridge IOHIDDeviceRef)obj;
        NSNumber *vendor=(__bridge NSNumber *)IOHIDDeviceGetProperty(d,CFSTR(kIOHIDVendorIDKey));
        NSNumber *product=(__bridge NSNumber *)IOHIDDeviceGetProperty(d,CFSTR(kIOHIDProductIDKey));
        [self record:@"HID vendor=%04x product=%04x",vendor.unsignedShortValue,product.unsignedShortValue];
    }
    CFRelease(manager);
}
- (GCController *)newXbox:(NSArray *)controllers {
    GCController *found=nil;
    for(GCController *c in controllers) {
        if([_before containsObject:c] || !c.extendedGamepad ||
           !(le_xbox(c.productCategory) || [c.extendedGamepad isKindOfClass:GCXboxGamepad.class]))continue;
        if(found) { [self fail:@"More than one new Xbox controller."]; return nil; }
        found=c;
    }
    return found;
}
- (void)input {
    NSArray *all=[self controllers];
    if(_wait==LEOff) {
        if(![all containsObject:_pad]) {
            [self record:@"GC disconnected, observing return without connecting"];
            for(GCController *c in all)if(![_before containsObject:c]) {
                [self fail:@"Another controller arrived."]; return;
            }
            _pad=nil;
            [self wait:LEOn seconds:90];
        }
        return;
    }
    if(_wait==LEOn) {
        for(GCController *other in all)if(![_before containsObject:other] &&
           !(le_xbox(other.productCategory) || [other.extendedGamepad isKindOfClass:GCXboxGamepad.class])) {
            [self fail:@"Another controller arrived."]; return;
        }
    }
    GCController *c=[self newXbox:all];
    if(!c)return;
    if(_wait==LEOn) {
        [self record:@"one Xbox returned after empty interval, identity unavailable"];
        [self finalCount:nil]; return;
    }
    if(_guide && !_guide.testInput) {
        // The guide already tracks buttons, assigns the seat and consumes
        // the waking press. Don't hold up the next player for the probe's A.
        _guideReady=YES; [self finish:LEInputWorks]; return;
    }
    if(!_pad || _wait!=LEPress) {
        [self record:@"new Xbox in GameController, waiting for A"];
        _pad=c; _sawUp=NO; [self wait:LEPress seconds:90];
    }
    if(c!=_pad) { [self fail:@"Controller changed."]; return; }
    BOOL pressed=c.extendedGamepad.buttonA.isPressed;
    if(!pressed)_sawUp=YES;
    if(!_sawUp || !pressed)return;
    _removedEntry=NO; // A later restart test is no longer a failed connection.
    [self record:@"INPUT A step=%ld",(long)_pairedAtStep];
    _state=LEInputWorks;
    [self wait:LEOff seconds:90];
}
- (void)finalCount:(NSString *)failure {
    [self wait:LEFinal seconds:5];
    _reason=failure;
    [self peers:^(NSSet * __unused ids, NSSet * __unused xboxes) {
        if(failure)[self fail:failure]; else [self finish:LEReturned];
    }];
}
- (void)tick {
    if(!_central)return;
    double now=[self now];
    if(_permissionPending && now>=_nextPoll) {
        _nextPoll=now+.5;
        CBManagerAuthorization auth=[self authorization];
        if(auth!=CBManagerAuthorizationNotDetermined &&
           (auth!=CBManagerAuthorizationAllowedAlways || _central.state!=CBManagerStateUnauthorized))
            [self centralManagerDidUpdateState:_central];
    }
    if(!_central)return;
    if(_preparingConnection && now>=_prepareUntil)[self resumeConnection:_connectionSerial ready:NO];
    if(!_central)return;
    if(_chosen && _wait!=LEConfirmRemoval && [self knownInputHandled])return;
    if(_removedEntry && _arrived && ![[self controllers] containsObject:_arrived]) {
        // macOS may reuse its object after a genuine disconnect.
        NSMutableArray *remaining=[_before mutableCopy];
        [remaining removeObjectIdenticalTo:_arrived];
        _before=remaining; _arrived=nil;
    }
    if(_guide && _wait==LEKnownWait && now-_knownSince>=5 && (!_advertised || now-_advertAt>1.5))
        _state=LERefreshSignal;
    if(_wait==LEConfirmRemoval && !_verifying && now>=_nextVerify && now<_deadline)[self verifyRemoval];
    if(!_central)return;
    if((_pairedAtStep || _knownInput) && _wait!=LEPreflight && _wait!=LEFinal)[self input];
    else if([self attempting] && now>=_nextPoll) {
        _nextPoll=now+.5; [self stillUnpaired];
    }
    if(_central && _selected && (_wait==LEScan || (_priorSteps.count && _inStep && _wait!=LETransition)) &&
       !_listPending && now>=_listPoll && now<_deadline) {
        // A late bond need not be followed by another advertisement.
        _listPending=YES; _listPoll=now+2;
        [self peers:^(NSSet *ids, NSSet * __unused xboxes) {
            self->_listPending=NO;
            if(!self->_owned && [ids containsObject:self->_selected])[self inputOnly];
        }];
    }
    if(!_central || now<_deadline)return;
    if(_checking) { [self fail:@"Paired device check timed out."]; return; }
    switch(_wait) {
    case LEKnownWait: [self offer]; break;
    case LEChoice: [self fail:@"No choice made. Controller left unchanged."]; break;
    case LETryOld:
        // A cached discovery from before the connection attempt cannot authorize removal.
        _advertised=nil; _state=LERefreshSignal; [self wait:LEFresh seconds:60];
        [self record:@"no input after 20 s, waiting for fresh pairing signal"]; break;
    case LEFresh: [self fail:@"No fresh pairing signal. Saved entry left alone."]; break;
    case LEConfirmRemoval: [self fail:@"macOS did not confirm removal of the saved entry."]; break;
    case LEConnect: case LEObserve:
        [self conclude:_outcome ?: @"time limit" lost:NO]; break;
    case LETransition: [self fail:@"Paired device check timed out."]; break;
    case LEFinal:
        [self record:@"final count timed out, last observation only"];
        if(_reason)[self fail:_reason]; else [self finish:LEReturned];
        break;
    case LEAwaitPad:
        [self hidSnapshot]; [self record:@"no GC controller, releasing own connection"];
        _state=LEWake; [self wait:LEReleased seconds:10];
        if(_owned && _target.state!=CBPeripheralStateDisconnected)[_central cancelPeripheralConnection:_target];
        break;
    case LEReleased: {
        [self record:@"no spontaneous return"];
        if(!_owned || _target.state!=CBPeripheralStateDisconnected) { [self fail:@"Connection did not release."]; break; }
        [self wait:LEReconnect seconds:5];
        [self peers:^(NSSet *ids, NSSet * __unused xboxes) {
            if(self->_wait!=LEReconnect)return; // GC returned while the list was in flight.
            if(![ids containsObject:self->_target.identifier] && ![self->_agent isPeerPaired:self->_target]) {
                [self fail:@"Pairing no longer confirmed."]; return;
            }
            [self wait:LEReconnect seconds:12];
            [self record:@"one reconnect"]; [self->_central connectPeripheral:self->_target options:nil];
        }];
        break;
    }
    case LEReconnect: [self finalCount:@"No controller in GameController."]; break;
    case LEPress: [self finalCount:@"No A press received."]; break;
    case LEOff: case LEOn: [self finalCount:@"Controller restart timed out."]; break;
    case LEScan:
        if(_guide && !_guide.testInput && !_selected) { [self stop]; break; }
        [self finalCount:@"No Xbox pairing signal."]; break;
    default: [self fail:@"Bluetooth check timed out."]; break;
    }
}
@end
