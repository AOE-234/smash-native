// Public macOS APIs only. The guide owns discovery. No remembered device is
// paired, opened, or disconnected here. No addresses or names go into logs.
#pragma once
#import <IOBluetooth/IOBluetooth.h>
#import <CoreBluetooth/CoreBluetooth.h>
#import <GameController/GameController.h>
#import "ctrl_pair.h"

static uint64_t pair_address(NSString *address) {
    if(![address isKindOfClass:NSString.class])return 0;
    NSString *digits=[[address stringByReplacingOccurrencesOfString:@"-" withString:@""] stringByReplacingOccurrencesOfString:@":" withString:@""];
    if(digits.length!=12)return 0;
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
@interface ControllerPairing : NSObject <IOBluetoothDeviceInquiryDelegate,IOBluetoothDevicePairDelegate>
- (pair_display)step:(double)now air:(int)air;
- (void)end;
- (void)openXboxSettings;
@end
@implementation ControllerPairing {
    pair_queue _queue;
    NSMutableDictionary<NSNumber *,IOBluetoothDevice *> *_devices;
    IOBluetoothDeviceInquiry *_inquiry;
    IOBluetoothDevicePair *_pair;
    uint64_t _active;
    BOOL _discovery, _asleep, _poweredOff;
    double _nextScan,_nextCheck,_settingsUntil;
    NSArray<GCController *> *_known,*_beforeSettings;
}
- (instancetype)init {
    if((self=[super init])) {
        _devices=[NSMutableDictionary new];
        NSNotificationCenter *workspace=NSWorkspace.sharedWorkspace.notificationCenter;
        for (NSString *name in @[NSWorkspaceWillSleepNotification,NSWorkspaceDidWakeNotification])
            [workspace addObserver:self selector:@selector(powerChanged:) name:name object:nil];
        for (NSString *name in @[IOBluetoothHostControllerPoweredOffNotification,IOBluetoothHostControllerPoweredOnNotification])
            [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(powerChanged:) name:name object:nil];
    }
    return self;
}
- (void)powerChanged:(NSNotification *)note {
    if(!NSThread.isMainThread) { dispatch_async(dispatch_get_main_queue(),^{ [self powerChanged:note]; }); return; }
    if([note.name isEqual:NSWorkspaceWillSleepNotification])_asleep=YES;
    if([note.name isEqual:NSWorkspaceDidWakeNotification])_asleep=NO;
    if([note.name isEqual:IOBluetoothHostControllerPoweredOffNotification])_poweredOff=YES;
    if([note.name isEqual:IOBluetoothHostControllerPoweredOnNotification])_poweredOff=NO;
    if(_asleep || _poweredOff)[self end];
}
- (BOOL)hasInput:(pair_device *)d {
    if(pair_hid(d->id))return YES;
    for(GCController *c in GCController.controllers)
        if(![_known containsObject:c] && c.extendedGamepad && pad_dev_may_be(d->kind,pad_kind_of_category(c.productCategory.UTF8String)))return YES;
    return NO;
}
- (void)dropAttempt {
    // A baseband link alone is still an attempt. Invalidate callbacks first,
    // then stop before detaching the delegate. Never stop a bond or a live pad.
    IOBluetoothDevicePair *old=_pair; _pair=nil;
    pair_device *d=_active?pair_find(&_queue,_active):NULL;
    if(old && !(old.device.isConnected && d && [self hasInput:d]) && !old.device.isPaired)[old stop];
    old.delegate=nil; _active=0; _known=nil;
}
- (void)stopSearch {
    if(_discovery) { _discovery=NO; [GCController stopWirelessControllerDiscovery]; }
    IOBluetoothDeviceInquiry *old=_inquiry;_inquiry=nil;[old stop];old.delegate=nil;
    [self dropAttempt]; [_devices removeAllObjects];
}
- (void)end {
    pair_enable(&_queue,0,0); [self stopSearch]; _beforeSettings=nil; _nextScan=0;
}
- (void)openXboxSettings {
    if(!_queue.open || _beforeSettings)return;
    _beforeSettings=[GCController.controllers copy]; _settingsUntil=CACurrentMediaTime()+90;
    if(![NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@"x-apple.systempreferences:com.apple.BluetoothSettings"]])_beforeSettings=nil;
}
- (void)deviceInquiryDeviceFound:(IOBluetoothDeviceInquiry *)sender device:(IOBluetoothDevice *)device {
    if(sender!=_inquiry || !pair_allowed(&_queue))return;
    if(device.deviceClassMajor!=kBluetoothDeviceClassMajorPeripheral ||
        (device.deviceClassMinor!=kBluetoothDeviceClassMinorPeripheral2Joystick &&
         device.deviceClassMinor!=kBluetoothDeviceClassMinorPeripheral2Gamepad))return;
    uint64_t ident=pair_address(device.addressString);
    // name reads only the cached value. Never issue a remote name request in an inquiry.
    const char *name=device.name.UTF8String;
    pad_kind kind=pad_kind_of_usb(0,name,0);
    if(pad_name_has(name,"Joy-Con"))kind=pad_kind_of_category(name);
    if(pad_name_has(name,"Pro Controller"))kind=PAD_PRO;
    if(name && !strcasecmp(name,"Wireless Controller"))kind=PAD_PS4;
    pair_device *d=pair_found(&_queue,ident,device.deviceClassMajor,device.deviceClassMinor,device.isPaired,device.isConnected,kind,CACurrentMediaTime());
    if(d && d->state==PAIR_QUEUED)_devices[@(ident)]=device;
}
- (void)deviceInquiryComplete:(IOBluetoothDeviceInquiry *)sender error:(IOReturn)error aborted:(BOOL)aborted {
    if(sender!=_inquiry)return;
    _inquiry.delegate=nil; _inquiry=nil;
    pair_scan_done(&_queue,!error && !aborted);
    for(NSNumber *key in _devices.allKeys)if(!pair_find(&_queue,key.unsignedLongLongValue))[_devices removeObjectForKey:key];
    _nextScan=CACurrentMediaTime()+(error?5:1);
}
- (void)devicePairingUserConfirmationRequest:(id)sender numericValue:(BluetoothNumericValue)value {
    (void)value;
    if(sender==_pair && pair_allowed(&_queue) && !_pair.device.isPaired)[_pair replyUserConfirmation:YES];
}
- (void)devicePairingPINCodeRequest:(id)sender {
    // Never guess a PIN. Let the user finish that controller in Settings.
    if(sender==_pair)pair_finished(&_queue,_active,0);
}
- (void)devicePairingFinished:(id)sender error:(IOReturn)error {
    if(sender!=_pair)return;
    pair_finished(&_queue,_active,error==kIOReturnSuccess);
    _pair.delegate=nil; _pair=nil;
}
- (void)scan:(double)now {
    _queue.scan++;
    _inquiry=[IOBluetoothDeviceInquiry inquiryWithDelegate:self];
    _inquiry.searchType=kIOBluetoothDeviceSearchClassic;
    _inquiry.updateNewDeviceNames=NO; _inquiry.inquiryLength=5;
    [_inquiry setSearchCriteria:kBluetoothServiceClassMajorAny majorDeviceClass:kBluetoothDeviceClassMajorPeripheral minorDeviceClass:kBluetoothDeviceClassMinorAny];
    if(!_inquiry || [_inquiry start]!=kIOReturnSuccess) { _inquiry.delegate=nil; _inquiry=nil; _nextScan=now+5; }
}
- (void)advance:(double)now {
    if(_beforeSettings) {
        if(now>_settingsUntil)_beforeSettings=nil;
        else for(GCController *c in GCController.controllers) if(![_beforeSettings containsObject:c] && c.extendedGamepad && pad_kind_make(pad_kind_of_category(c.productCategory.UTF8String))==PAD_XBOX) {
            _beforeSettings=nil; [NSApp activate]; break;
        }
    }
    pair_tick(&_queue,now);
    if(_active) {
        pair_device *d=pair_find(&_queue,_active); IOBluetoothDevice *device=_devices[@(_active)];
        if(d && device.isPaired && device.isConnected && [self hasInput:d])pair_input(&_queue,_active);
        if(!d || d->state==PAIR_READY || d->state==PAIR_FAILED)[self dropAttempt];
    }
    if(_inquiry || _active)return;
    pair_device *next=pair_next(&_queue);
    if(!next) { if(now>=_nextScan)[self scan:now]; return; }
    IOBluetoothDevice *dev=_devices[@(next->id)];
    if(!pair_begin(&_queue,next,!dev || dev.isPaired || dev.isConnected))return;
    _known=[GCController.controllers copy]; _active=next->id;
    _pair=[IOBluetoothDevicePair pairWithDevice:dev]; _pair.delegate=self;
    if(!_pair || dev.isPaired || dev.isConnected || [_pair start]!=kIOReturnSuccess) {
        pair_finished(&_queue,_active,0); _pair.delegate=nil; _pair=nil;
    }
}
- (pair_display)step:(double)now air:(int)air {
    if(_asleep || _poweredOff)return (pair_display){.air=1};
    CBManagerAuthorization auth=CBManager.authorization;
    if(auth==CBManagerAuthorizationDenied || auth==CBManagerAuthorizationRestricted)air=2;
    pair_enable(&_queue,1,air);
    if(air) { if(_discovery || _inquiry || _active)[self stopSearch]; return (pair_display){.air=air}; }
    if(!_discovery) { _discovery=YES; [GCController startWirelessControllerDiscoveryWithCompletionHandler:nil]; }
    if(auth==CBManagerAuthorizationAllowedAlways && now>=_nextCheck) { _nextCheck=now+.25; [self advance:now]; }
    return pair_display_now(&_queue,now);
}
@end
