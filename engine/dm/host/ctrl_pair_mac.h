// A fresh classic inquiry identifies the controller. Xbox LE has its own session.
// No addresses or names go into logs.
#pragma once
#import <IOBluetooth/IOBluetooth.h>
#import <CoreBluetooth/CoreBluetooth.h>
#import <GameController/GameController.h>
#import "ctrl_xbox_mac.h"

static uint64_t pair_address(NSString *address) {
    if(![address isKindOfClass:NSString.class])return 0;
    NSString *digits=[[address stringByReplacingOccurrencesOfString:@"-" withString:@""] stringByReplacingOccurrencesOfString:@":" withString:@""];
    if(digits.length!=12 || [digits rangeOfCharacterFromSet:
       [NSCharacterSet characterSetWithCharactersInString:@"0123456789abcdefABCDEF"].invertedSet].location!=NSNotFound)return 0;
    unsigned long long n=0; NSScanner *s=[NSScanner scannerWithString:digits];
    return [s scanHexLongLong:&n] && s.isAtEnd ? n : 0;
}
// Match the specific device when HID supplies its Bluetooth serial number.
static BOOL pair_hid(uint64_t id_) {
    io_iterator_t it=0;
    if(IOServiceGetMatchingServices(kIOMainPortDefault,IOServiceMatching(kIOHIDDeviceKey),&it)!=KERN_SUCCESS)return NO;
    BOOL found=NO;
    for(io_service_t s;!found && (s=IOIteratorNext(it));IOObjectRelease(s)) {
        NSString *serial=CFBridgingRelease(IORegistryEntryCreateCFProperty(s,CFSTR(kIOHIDSerialNumberKey),kCFAllocatorDefault,0));
        if(pair_address(serial)!=id_)continue;
        NSArray *uses=CFBridgingRelease(IORegistryEntryCreateCFProperty(s,CFSTR(kIOHIDDeviceUsagePairsKey),kCFAllocatorDefault,0));
        for(NSDictionary *u in uses) {
            int usage=[u[@kIOHIDDeviceUsageKey] intValue];
            if([u[@kIOHIDDeviceUsagePageKey] intValue]==kHIDPage_GenericDesktop && (usage==kHIDUsage_GD_GamePad || usage==kHIDUsage_GD_Joystick))found=YES;
        }
    }
    IOObjectRelease(it);return found;
}
#import "ctrl_pair_log_mac.h"
#import <QuartzCore/QuartzCore.h>


@protocol ClassicRemoval <NSObject>
- (void)remove;
@end
typedef NS_ENUM(int,ClassicPhase) { ClassicFirst, ClassicRescan, ClassicVerify, ClassicNew };

static BOOL pair_matches(IOBluetoothDevice *device,const pair_device *d) {
    return d && device && d->id==pair_address(device.addressString) &&
        device.deviceClassMinor==(unsigned)d->minor && pair_gamepad(device.deviceClassMajor,d->minor);
}
static const char *pair_family(pad_kind k) {
    switch(k) {
        case PAD_PS4:return "PS4-compatible";
        case PAD_PLAYSTATION:return "PlayStation";
        case PAD_PRO:return "Pro-compatible";
        case PAD_JOYCON_L:return "Joy-Con-L";
        case PAD_JOYCON_R:return "Joy-Con-R";
        case PAD_JOYCONS:return "Joy-Con";
        case PAD_XBOX:return "Xbox-compatible";
        default:return "gamepad";
    }
}

@interface ControllerPairing : NSObject <IOBluetoothDeviceInquiryDelegate,IOBluetoothDevicePairDelegate>
- (pair_display)step:(double)now air:(int)air;
- (void)end;
- (void)setupXbox;
@end
@implementation ControllerPairing {
    pair_queue _queue;
    NSMutableDictionary<NSNumber *,IOBluetoothDevice *> *_devices;
    IOBluetoothDeviceInquiry *_inquiry;
    IOBluetoothDevicePair *_pair;
    uint64_t _active;
    BOOL _discovery, _asleep, _poweredOff;
    double _nextScan,_nextCheck,_screenStart,_started,_fresh,_verifyUntil;
    NSDate *_inquiryStart;
    ControllerXbox *_xbox;
    NSArray<GCController *> *_known;
    ClassicPhase _phase;
    NSSet<NSNumber *> *_saved;
    NSMutableSet<NSNumber *> *_removed;
    BOOL _rescanComplete, _sawAgain;
    NSMutableSet<NSNumber *> *_eightBit;
}
- (instancetype)init {
    if((self=[super init])) {
        _devices=[NSMutableDictionary new]; _removed=[NSMutableSet new]; _eightBit=[NSMutableSet new];
        [self observePower];
    }
    return self;
}
- (void)observePower {
    NSNotificationCenter *workspace=NSWorkspace.sharedWorkspace.notificationCenter;
    for (NSString *name in @[NSWorkspaceWillSleepNotification,NSWorkspaceDidWakeNotification])
        [workspace addObserver:self selector:@selector(powerChanged:) name:name object:nil];
    for (NSString *name in @[IOBluetoothHostControllerPoweredOffNotification,IOBluetoothHostControllerPoweredOnNotification])
        [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(powerChanged:) name:name object:nil];
}
- (double)now { return CACurrentMediaTime(); }
- (NSDate *)wallClock { return NSDate.date; }
- (BOOL)foreground { return NSApp.active; }
- (CBManagerAuthorization)authorization { return CBManager.authorization; }
- (NSArray *)controllers { return GCController.controllers; }
- (NSArray *)savedDevices { return IOBluetoothDevice.pairedDevices; }
- (IOBluetoothDevicePair *)pairFor:(IOBluetoothDevice *)dev { return [IOBluetoothDevicePair pairWithDevice:dev]; }
- (IOBluetoothDeviceInquiry *)makeInquiry { return [IOBluetoothDeviceInquiry inquiryWithDelegate:self]; }
- (void)discover {
    if(!_discovery) { _discovery=YES; [GCController startWirelessControllerDiscoveryWithCompletionHandler:nil]; }
    if(!_xbox)_xbox=[ControllerXbox new];
}
- (void)writeLine:(NSString *)line { pair_trace(line); }
- (void)note:(const char *)event device:(pair_device *)d error:(IOReturn)error {
    const char *family=d?([_eightBit containsObject:@(d->id)]?"8BitDo":pair_family(d->kind)):"screen";
    [self writeLine:[NSString stringWithFormat:@"+%.3f #%u %s %s %s error=%d\n",
        [self now]-_screenStart,d?d->order:0,family,d?(d->paired?"known":"new"):"-",event,(int)error]];
}
- (BOOL)allowed {
    return pair_allowed(&_queue) && !_poweredOff && !_asleep && !_xbox.busy &&
           [self authorization]==CBManagerAuthorizationAllowedAlways;
}
- (void)powerChanged:(NSNotification *)note {
    if(!NSThread.isMainThread) { dispatch_async(dispatch_get_main_queue(),^{ [self powerChanged:note]; }); return; }
    if([note.name isEqual:NSWorkspaceWillSleepNotification])_asleep=YES;
    if([note.name isEqual:NSWorkspaceDidWakeNotification])_asleep=NO;
    if([note.name isEqual:IOBluetoothHostControllerPoweredOffNotification])_poweredOff=YES;
    if([note.name isEqual:IOBluetoothHostControllerPoweredOnNotification])_poweredOff=NO;
    if(_asleep || _poweredOff) { [self stopSearch]; _queue=(pair_queue){0}; }
}
- (BOOL)hasInput:(pair_device *)d {
    if(pair_hid(d->id))return YES;
    for(GCController *c in [self controllers])
        if(![_known containsObject:c] && (c.extendedGamepad || c.microGamepad) &&
           pad_dev_may_be(d->kind,pad_kind_of_category(c.productCategory.UTF8String)))return YES;
    return NO;
}
- (void)dropAttempt {
    IOBluetoothDevicePair *old=_pair; _pair=nil;
    pair_device *d=_active?pair_find(&_queue,_active):NULL;
    if(d)[self note:d->state==PAIR_READY?"input=yes":"input=no" device:d error:0];
    old.delegate=nil;
    // _pair is set only until the request has finished. An unfinished one is
    // cancelled, also with the link already up (PLAY, sleep, Bluetooth off).
    // stop disconnects, so never for a controller that already sends input.
    if(old && pair_matches(old.device,d) && !(old.device.isConnected && [self hasInput:d]))[old stop];
    _active=0; _known=nil; _saved=nil; _phase=ClassicFirst;
    _sawAgain=_rescanComplete=NO;
}
- (void)stopClassic {
    IOBluetoothDeviceInquiry *old=_inquiry;_inquiry=nil;old.delegate=nil;[old stop];
    [self dropAttempt]; [_devices removeAllObjects]; [_eightBit removeAllObjects];
    _inquiryStart=nil;
}
- (void)stopSearch {
    [_xbox suspend];
    if(_discovery) { _discovery=NO; [GCController stopWirelessControllerDiscovery]; }
    [self stopClassic];
}
- (void)end {
    [self stopSearch]; _xbox=nil; _nextScan=_nextCheck=0;
    [_removed removeAllObjects]; _queue=(pair_queue){0};
}
- (void)setupXbox { if(pair_allowed(&_queue))[_xbox setup]; }

- (void)deviceInquiryStarted:(IOBluetoothDeviceInquiry *)sender {
    if(sender && sender==_inquiry)_inquiryStart=[self wallClock]; // start can be throttled
}
- (void)deviceInquiryDeviceFound:(IOBluetoothDeviceInquiry *)sender device:(IOBluetoothDevice *)device {
    if(sender!=_inquiry || !_inquiryStart || !pair_allowed(&_queue))return;
    if(!pair_gamepad(device.deviceClassMajor,device.deviceClassMinor))return;
    uint64_t ident=pair_address(device.addressString);
    NSDate *seen=[device getLastInquiryUpdate];
    if(!ident || !seen || [seen compare:_inquiryStart]==NSOrderedAscending ||
       [seen compare:[self wallClock]]==NSOrderedDescending) {
        [self note:"no-fresh-identity" device:NULL error:0]; return;
    }
    double now=[self now];
    if(_phase==ClassicRescan) {
        pair_device *d=pair_find(&_queue,_active);
        if(ident==_active && pair_matches(device,d) && device.isPaired && !device.isConnected) {
            _devices[@(ident)]=device; _fresh=now; _sawAgain=YES;
            [self note:"fresh-response" device:d error:0];
        }
        return;
    }
    // Cached name only for display and diagnostics. Never call remoteNameRequest in an inquiry.
    const char *name=device.name.UTF8String;
    pad_kind kind=pad_kind_of_usb(0,name,0);
    if(pad_name_has(name,"Joy-Con"))kind=pad_kind_of_category(name);
    if(pad_name_has(name,"Pro Controller"))kind=PAD_PRO;
    if(name && !strcasecmp(name,"Wireless Controller"))kind=PAD_PS4;
    pair_device *d=pair_found(&_queue,ident,device.deviceClassMajor,device.deviceClassMinor,device.isPaired,device.isConnected,kind,now);
    if(d && d->state==PAIR_QUEUED) {
        if(pad_name_has(name,"8BitDo"))[_eightBit addObject:@(ident)];
        if(!_devices[@(ident)])[self note:"found" device:d error:0];
        _devices[@(ident)]=device;
    }
}
- (void)deviceInquiryComplete:(IOBluetoothDeviceInquiry *)sender error:(IOReturn)error aborted:(BOOL)aborted {
    if(!sender || sender!=_inquiry)return;
    BOOL complete=_inquiryStart && !error && !aborted;
    _inquiry.delegate=nil; _inquiry=nil; _inquiryStart=nil;
    if(!complete)[self note:"inquiry-incomplete" device:NULL error:error];
    else if(_phase!=ClassicRescan && !pair_next(&_queue))[self note:"no-candidate" device:NULL error:0];
    if(_phase==ClassicRescan) {
        _rescanComplete=YES; _sawAgain&=complete;
    } else {
        pair_scan_done(&_queue,complete);
        for(NSNumber *key in _devices.allKeys)if(!pair_find(&_queue,key.unsignedLongLongValue)) {
            [_devices removeObjectForKey:key]; [_eightBit removeObject:key];
        }
    }
    _nextScan=[self now]+(error?5:1);
}
- (void)scan:(double)now {
    _queue.scan++; _inquiryStart=nil;
    _inquiry=[self makeInquiry];
    _inquiry.searchType=kIOBluetoothDeviceSearchClassic;
    _inquiry.updateNewDeviceNames=NO; _inquiry.inquiryLength=5;
    [_inquiry setSearchCriteria:kBluetoothServiceClassMajorAny majorDeviceClass:kBluetoothDeviceClassMajorPeripheral minorDeviceClass:kBluetoothDeviceClassMinorAny];
    IOReturn error=_inquiry?[_inquiry start]:kIOReturnNotReady;
    if(error) {
        [self note:"inquiry-start" device:NULL error:error];
        _inquiry.delegate=nil; _inquiry=nil; _nextScan=now+5;
        if(_phase==ClassicRescan)_rescanComplete=YES;
    }
}

// A private removal is optional. Require agreement between the exact device
// from this inquiry and the whole saved list, both before and after the call.
- (NSSet *)snapshot:(pair_device *)d {
    NSArray *list=[self savedDevices];
    if(!list && _phase==ClassicVerify && !_saved.count)return [NSSet set];
    if(![list isKindOfClass:NSArray.class])return nil;
    NSMutableSet *ids=[NSMutableSet set];
    for(IOBluetoothDevice *entry in list) {
        if(![entry isKindOfClass:IOBluetoothDevice.class])return nil;
        uint64_t ident=pair_address(entry.addressString);
        if(!ident || [ids containsObject:@(ident)])return nil;
        if(ident==d->id && (!pair_matches(entry,d) || entry.isConnected || !entry.isPaired))return nil;
        [ids addObject:@(ident)];
    }
    return [ids copy];
}
- (void)fail:(pair_device *)d reason:(const char *)reason error:(IOReturn)error {
    [self note:reason device:d error:error];
    d->state=PAIR_FAILED; _queue.fallback=1;
}
- (void)recheck:(pair_device *)d {
    _phase=ClassicRescan; _rescanComplete=_sawAgain=NO;
    d->state=PAIR_TRYING; d->found=[self now];
    _nextScan=MAX(_nextScan,d->found+.5);
    [self note:"await-another-inquiry" device:d error:0];
}
- (void)devicePairingConnected:(id)sender {
    if(sender==_pair)[self note:"link" device:pair_find(&_queue,_active) error:0];
}
- (void)devicePairingUserConfirmationRequest:(id)sender numericValue:(BluetoothNumericValue)value {
    (void)value;
    pair_device *d=pair_find(&_queue,_active);
    if(sender!=_pair || ![self allowed] || !pair_matches(_pair.device,d) || d->state!=PAIR_TRYING)return;
    [self note:"confirmation" device:d error:0];
    [_pair replyUserConfirmation:YES];
}
- (void)devicePairingPINCodeRequest:(id)sender {
    if(sender && sender==_pair)[self fail:pair_find(&_queue,_active) reason:"PIN-required" error:0];
}
- (void)devicePairingUserPasskeyNotification:(id)sender passkey:(BluetoothPasskey)passkey {
    (void)passkey;
    if(sender && sender==_pair)[self fail:pair_find(&_queue,_active) reason:"passkey-required" error:0];
}
- (void)devicePairingFinished:(id)sender error:(IOReturn)error {
    if(!sender || sender!=_pair)return;
    pair_device *d=pair_find(&_queue,_active);
    _pair.delegate=nil; _pair=nil;
    if(!d || d->state!=PAIR_TRYING)return;
    [self note:"pair-finished" device:d error:error];
    // Different firmware reports different failures. Only another live
    // response can authorize replacement. Cancelled attempts have no delegate.
    if(error && [self allowed] && _phase==ClassicFirst && d->paired && [_saved containsObject:@(d->id)]) {
        [self recheck:d]; return;
    }
    pair_finished(&_queue,_active,error==kIOReturnSuccess);
    if(!error)_started=[self now];
}
- (void)startPair:(pair_device *)d device:(IOBluetoothDevice *)device {
    BOOL saved=d->paired && _phase==ClassicFirst;
    _pair=[self pairFor:device];
    if(!_pair || ![self allowed] || ![self foreground] || !pair_matches(_pair.device,d) ||
       device.isPaired!=saved || device.isConnected || _pair.device.isConnected) {
        _pair=nil; [self fail:d reason:"start-cancelled" error:0]; return;
    }
    _pair.delegate=self;
    [self note:saved?"try-saved":"pair-new" device:d error:0];
    IOBluetoothDevicePair *current=_pair;
    IOReturn error=[current start];
    if(error && current==_pair)[self devicePairingFinished:current error:error];
}
- (void)replace:(pair_device *)d device:(IOBluetoothDevice *)device {
    @try {
        if(!_sawAgain || ![_saved containsObject:@(d->id)] || [_removed containsObject:@(d->id)] ||
           !le_signature(device,@selector(remove),"v@:") || ![[self snapshot:d] isEqualToSet:_saved] ||
           [self hasInput:d] || ![self allowed] || ![self foreground] || [self now]-_fresh>8 ||
           !pair_matches(device,d) || !device.isPaired || device.isConnected) {
            [self fail:d reason:"saved-entry-preserved" error:0]; return;
        }
        NSMutableSet *expected=[_saved mutableCopy]; [expected removeObject:@(d->id)];
        _saved=[expected copy]; [_removed addObject:@(d->id)];
        _phase=ClassicVerify; _verifyUntil=[self now]+5;
        [(id<ClassicRemoval>)device remove];
        [self note:"remove-requested" device:d error:0];
    } @catch(NSException *e) { [self fail:d reason:"remove-exception" error:0]; }
}
- (void)verify:(pair_device *)d device:(IOBluetoothDevice *)device now:(double)now {
    NSSet *ids=[self snapshot:d];
    if(!ids || now>=_verifyUntil || !pair_matches(device,d) || device.isConnected) {
        [self fail:d reason:"removal-unconfirmed" error:0]; return;
    }
    if([ids containsObject:@(d->id)])return;
    if(![ids isEqualToSet:_saved]) { [self fail:d reason:"saved-list-changed" error:0]; return; }
    if(device.isPaired)return;
    [self note:"one-entry-gone" device:d error:0];
    _phase=ClassicNew; d->found=now;
    [self startPair:d device:device];
}
- (void)advance:(double)now {
    if(_active || _xbox.busy)for(int i=0;i<PAIR_LIMIT;i++)
        if(_queue.list[i].state==PAIR_QUEUED)_queue.list[i].found=now;
    pair_tick(&_queue,now);
    if(_active) {
        pair_device *d=pair_find(&_queue,_active); IOBluetoothDevice *device=_devices[@(_active)];
        if(!d) { [self dropAttempt]; return; }
        if(!pair_matches(device,d))[self fail:d reason:"device-changed" error:0];
        else if(device.isPaired && device.isConnected && [self hasInput:d])pair_input(&_queue,_active);
        else if(d->state==PAIR_FAILED) {
            if(now-d->found>=30) {
                [self note:"timeout" device:d error:0];
                if(_phase==ClassicFirst && d->paired && !device.isConnected && [_saved containsObject:@(d->id)]) {
                    IOBluetoothDevicePair *old=_pair; _pair=nil; old.delegate=nil; [old stop];
                    [self recheck:d];
                }
            }
        } else if(_phase==ClassicRescan) {
            if(_rescanComplete)[self replace:d device:device];
            else if(!_inquiry && now>=_nextScan)[self scan:now];
        } else if(_phase==ClassicVerify)[self verify:d device:device now:now];
        else if(_phase==ClassicFirst && d->paired && d->state==PAIR_WAIT_INPUT && now-_started>=8 &&
                !device.isConnected && [_saved containsObject:@(d->id)]) {
            // The old bond was reported successful but never produced a live link.
            [self recheck:d];
        }
        if(d->state==PAIR_READY || d->state==PAIR_FAILED) {
            if(_phase==ClassicRescan && _inquiry) {
                IOBluetoothDeviceInquiry *old=_inquiry; _inquiry=nil; old.delegate=nil; [old stop];
            }
            [self dropAttempt];
        }
    }
    // Keep Xbox and classic attempts serialized through verification and input.
    [_xbox advance:now classic:_active || (!_inquiry && pair_next(&_queue))];
    if(_inquiry || _active || ![self allowed] || ![self foreground])return;
    pair_device *next=pair_next(&_queue);
    if(!next) { if(now>=_nextScan)[self scan:now]; return; }
    IOBluetoothDevice *dev=_devices[@(next->id)];
    // After waiting behind another player, get another live response.
    if(now-next->observed>8) {
        [self note:"expired" device:next error:0];
        [_devices removeObjectForKey:@(next->id)]; [_eightBit removeObject:@(next->id)];
        *next=(pair_device){0}; return;
    }
    if(!pair_begin(&_queue,next,!pair_matches(dev,next) || dev.isPaired!=next->paired || dev.isConnected)) {
        [self note:"already-connected-or-changed" device:next error:0]; return;
    }
    _known=[[self controllers] copy]; _active=next->id; next->found=now;
    if(next->paired)_saved=[self snapshot:next];
    [self startPair:next device:dev];
}
- (pair_display)step:(double)now air:(int)air {
    if(_asleep || _poweredOff)return (pair_display){.air=1};
    CBManagerAuthorization auth=[self authorization];
    if(auth==CBManagerAuthorizationDenied || auth==CBManagerAuthorizationRestricted)air=2;
    if(air) {
        if(_queue.open)[self stopSearch];
        _queue=(pair_queue){0};
        return (pair_display){.air=air};
    }
    if(!_queue.open) { _screenStart=now; [self note:"open" device:NULL error:0]; }
    pair_enable(&_queue,1,air);
    [self discover];
    if(auth==CBManagerAuthorizationAllowedAlways && now>=_nextCheck) { _nextCheck=now+.25; [self advance:now]; }
    pair_display v=pair_display_now(&_queue,now); [_xbox display:&v at:now]; return v;
}
@end
