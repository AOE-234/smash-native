#import <Cocoa/Cocoa.h>
#import "ctrl_pair_le_mac.h"
#import "../pair_helper/client.h"

// Own solid colors. The system's bezels are nearly invisible on black.
static void paint(NSButton *button,BOOL primary) {
    button.bordered=NO; button.wantsLayer=YES;
    button.layer.cornerRadius=14;
    button.layer.backgroundColor=(primary?[NSColor colorWithSRGBRed:0 green:.42 blue:.95 alpha:1]:
        [NSColor colorWithSRGBRed:.28 green:.28 blue:.30 alpha:1]).CGColor;
    button.attributedTitle=[[NSAttributedString alloc] initWithString:button.title attributes:@{
        NSFontAttributeName:[NSFont systemFontOfSize:24 weight:NSFontWeightSemibold],
        NSForegroundColorAttributeName:NSColor.whiteColor}];
}

@interface TestWindow : NSWindow
@end
@implementation TestWindow
- (void)cancelOperation:(id)sender {
    if(self.styleMask & NSWindowStyleMaskFullScreen)[self toggleFullScreen:nil];
    else [self performClose:nil];
}
@end

@interface TestApp : NSObject <NSApplicationDelegate, NSWindowDelegate>
@end
@implementation TestApp {
    NSWindow *_window;
    NSTextField *_label;
    NSButton *_retry;
    ControllerPairLE *_session;
    CTSetupGuide *_steps;
    NSTimer *_display;
    NSFileHandle *_log;
    LEPairState _shown;
    BOOL _logFailed, _waitingForFullScreen, _closed;
    NSUInteger _losses, _gains, _watched;
    BOOL _configured, _settingUp, _checkingTrust, _resume, _watching, _rechecked, _pendingCheck;
    NSUInteger _setupTicket;
    NSButton *_setup, *_manual;
    double _start, _transition, _setupTime;
    BOOL _retryRemoved;
}
- (BOOL)openLog {
    NSFileManager *fm=NSFileManager.defaultManager;
    NSURL *library=[fm URLsForDirectory:NSLibraryDirectory inDomains:NSUserDomainMask].firstObject;
    NSURL *dir=[library URLByAppendingPathComponent:@"Logs/Controller Test" isDirectory:YES];
    if(![fm createDirectoryAtURL:dir withIntermediateDirectories:YES attributes:@{NSFilePosixPermissions:@0700} error:nil])return NO;
    NSString *file=[NSString stringWithFormat:@"test-%.0f-%d.log",NSDate.date.timeIntervalSince1970,getpid()];
    NSURL *url=[dir URLByAppendingPathComponent:file];
    if(![fm createFileAtPath:url.path contents:nil attributes:@{NSFilePosixPermissions:@0600}])return NO;
    _log=[NSFileHandle fileHandleForWritingToURL:url error:nil];
    return _log!=nil;
}
- (double)elapsed { return NSProcessInfo.processInfo.systemUptime-_start; }
- (void)write:(NSString *)line {
    if(!_log || _closed)return;
    NSString *entry=[NSString stringWithFormat:@"app+%.3f %@\n",[self elapsed],line];
    if(![_log writeData:[entry dataUsingEncoding:NSUTF8StringEncoding] error:nil])_logFailed=YES;
}
- (void)screen:(NSString *)event {
    NSScreen *screen=_window.screen;
    NSUInteger index=[NSScreen.screens indexOfObjectIdenticalTo:screen];
    NSSize size=screen.frame.size;
    [self write:[NSString stringWithFormat:@"%@ screen=%ld builtin=%d points=%.0fx%.0f scale=%.1f fullscreen=%d active=%d lost=%lu gained=%lu",
        event,index==NSNotFound?-1L:(long)index,
        screen?(int)CGDisplayIsBuiltin([screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue]):0,
        size.width,size.height,screen.backingScaleFactor,(_window.styleMask&NSWindowStyleMaskFullScreen)!=0,
        NSApp.active,(unsigned long)_losses,(unsigned long)_gains]];
}
- (void)applicationDidResignActive:(NSNotification *)note { _losses++; [self screen:@"inactive"]; }
- (void)applicationDidBecomeActive:(NSNotification *)note {
    _gains++; [self screen:@"active"];
    if(_pendingCheck && !_closed) { _pendingCheck=NO; [self checkTrust]; }
    if(_settingUp && !ct_scopedAccess() && !_rechecked && !_closed) {
        _rechecked=YES; [self checkTrust];
    }
}
- (void)windowDidChangeScreen:(NSNotification *)note { [self screen:@"screen changed"]; }
- (void)windowDidExitFullScreen:(NSNotification *)note { [self screen:@"left full screen"]; }
- (void)windowDidEnterFullScreen:(NSNotification *)note {
    [self screen:@"entered full screen"];
    if(_waitingForFullScreen && !_closed) {
        _waitingForFullScreen=NO;
        if(!_logFailed)[self beginStage];
        [self refresh];
    }
}
- (void)windowDidFailToEnterFullScreen:(NSWindow *)window {
    if(!_waitingForFullScreen)return;
    _waitingForFullScreen=NO; [self screen:@"full screen failed"];
    _label.stringValue=@"Could not enter full screen."; _retry.hidden=NO;
}
- (NSURL *)helperURL {
    return [NSBundle.mainBundle.bundleURL.URLByDeletingLastPathComponent URLByAppendingPathComponent:@"Controller Helper.app"];
}
- (void)permissionGranted {
    _settingUp=NO; _checkingTrust=NO; _configured=YES; _resume=YES;
    _setup.hidden=_manual.hidden=YES;
    __weak TestApp *weak=self;
    _session.prepareConnection=^(NSString *name,NSUInteger serial) {
        [weak watchName:name request:serial];
    };
}
- (void)checkTrust {
    if(_configured || _checkingTrust || _closed)return;
    if(!NSApp.active) { _pendingCheck=YES; return; }
    _checkingTrust=YES;
    NSUInteger ticket=_setupTicket;
    ct_launch([self helperURL],'Q',^BOOL(char __unused phase){
        return !self->_closed && self->_checkingTrust && ticket==self->_setupTicket && NSApp.active;
    },^(char result,NSString * __unused report) {
        if(self->_closed || self->_configured || ticket!=self->_setupTicket)return;
        self->_checkingTrust=NO;
        [self write:[@"permission check: " stringByAppendingString:ct_status(result)]];
        if(ct_granted(result)) { [self permissionGranted]; return; }
        if(self->_settingUp)return; // The original permission request can still finish.
        self->_label.stringValue=result=='N'?@"One-time setup: Controller Helper will press Connect for you.":
            result=='D'?@"This build is signed ad hoc. Hands-free is disabled.":
            @"Controller Helper didn't answer. Please tell me: helper 1";
        self->_setup.hidden=result!='N'; self->_manual.hidden=NO;
        self->_retry.hidden=result=='N' || result=='D';
    });
}
- (void)beginStage {
    if(_configured) { [_session start]; return; }
    _setup.hidden=_manual.hidden=YES;
    _label.stringValue=@"Checking Controller Helper…";
    [self checkTrust];
}
- (void)configure:(NSButton *)sender {
    if(_closed || _configured || _settingUp || sender.hidden)return;
    _setup.hidden=_manual.hidden=YES; _checkingTrust=NO;
    NSUInteger ticket=++_setupTicket;
    if(sender==_manual) {
        _configured=YES; [self write:@"manual selected"]; [_session start]; [self refresh]; return;
    }
    _settingUp=YES; _rechecked=NO; _setupTime=[self elapsed];
    _label.stringValue=ct_scopedAccess()?@"Opening System Settings…":
        @"The Mac will ask once for permission. Switch on Controller Helper, then come back here.";
    [self write:@"hands-free setup requested"];
    ct_launch([self helperURL],'A',^BOOL(char __unused phase){
        return !self->_closed && self->_settingUp && ticket==self->_setupTicket;
    },^(char result,NSString * __unused report) {
        if(self->_closed || !self->_settingUp || ticket!=self->_setupTicket)return;
        [self write:[@"setup: " stringByAppendingString:ct_status(result)]];
        if(ct_granted(result)) { [self permissionGranted]; return; }
        if(result=='G') {
            self->_label.stringValue=@"Choose Always for BluetoothUIServer, then come back here.";
            self->_steps=[CTSetupGuide new];
            __weak TestApp *weak=self;
            [self->_steps present:^{
                TestApp *owner=weak;
                if(!owner || owner->_closed || ticket!=owner->_setupTicket)return;
                owner->_settingUp=NO; owner->_steps=nil;
                [owner beginStage];
            }];
            return;
        }
        self->_settingUp=NO;
        if(!self->_rechecked) { self->_rechecked=YES; [self checkTrust]; }
        else if(!self->_checkingTrust) {
            self->_label.stringValue=@"You can try setup again or click Connect yourself.";
            self->_setup.hidden=self->_manual.hidden=NO;
        }
    });
}
- (void)watchName:(NSString *)name request:(NSUInteger)request {
    _watched=request;
    if(!NSApp.active || ![name isEqual:@"Xbox Wireless Controller"]) {
        [self write:@"helper skipped, name or focus mismatch, no readable tree"];
        [_session resumeConnection:request ready:NO]; _watching=NO; _shown=LEIdle; return;
    }
    double began=[self elapsed];
    __block CTFocus focus={0};
    _watching=YES; _shown=LEIdle;
    [self screen:@"helper requested before connecting"];
    ct_launch([self helperURL],'X',^BOOL(char phase) {
        if(self->_closed || self->_logFailed || self->_session.connectionSerial!=request)return NO;
        if(phase=='X')return self->_session.preparingConnection && NSApp.active;
        if(phase=='R') {
            if(!NSApp.active)return NO;
            BOOL ready=[self->_session resumeConnection:request ready:YES];
            if(ready)[self write:@"helper ready, no existing window"];
            return ready;
        }
        if(!self->_session.helperReady || ![self->_session.connectingName isEqual:name])return NO;
        NSRunningApplication *active=NSWorkspace.sharedWorkspace.frontmostApplication;
        BOOL bluetooth=[active.bundleIdentifier isEqual:@"com.apple.BluetoothUIServer"];
        if(phase=='W')return ct_keepWatching(&focus,getpid(),active.processIdentifier,bluetooth,[self elapsed]);
        return NSApp.active || bluetooth;
    },^(char result,NSString *report) {
        [self write:[NSString stringWithFormat:@"helper %@ after %.3f s",ct_status(result),[self elapsed]-began]];
        if(result!='P')[self write:[@"helper tree: " stringByAppendingString:report ?: @"no readable tree"]];
        if(request==self->_watched && result!='P') {
            self->_watching=NO; self->_shown=LEIdle;
            [self->_session resumeConnection:request ready:NO];
        }
    });
}
- (void)refresh {
    if(_closed)return;
    if(_logFailed) {
        [_session stop]; _waitingForFullScreen=NO;
        _label.stringValue=@"Could not write the test log.";
        _setup.hidden=_manual.hidden=YES; _retry.hidden=NO; return;
    }
    if(_waitingForFullScreen) {
        if([self elapsed]-_transition>12)[self windowDidFailToEnterFullScreen:_window];
        return;
    }
    if(_settingUp && !_steps && [self elapsed]-_setupTime>(ct_scopedAccess()?15:CTSetupSeconds+5)) {
        _settingUp=NO; _setup.hidden=_manual.hidden=NO;
        _label.stringValue=@"Controller Helper didn't answer. Please tell me: helper 1";
    }
    if(!_configured)return;
    if(_resume) {
        if(!NSApp.active)return;
        _resume=NO; [self screen:@"ready after setup"]; [_session start];
    }
    if(_watching && !_session.preparingConnection && !_session.helperReady) {
        _watching=NO; _shown=LEIdle;
    }
    LEPairState state=_session.state;
    if(state==LEFailed && _session.removedEntry && NSApp.active) {
        _retryRemoved=YES;
        [_session retry]; state=_session.state;
    }
    if(_shown==state)return;
    _shown=state;
    _retry.hidden=state!=LEFailed;
    if(_retryRemoved && (state==LEChecking || state==LESearching)) {
        _label.stringValue=@"Couldn’t connect. Hold the pairing button again until the light blinks fast.";
        return;
    }
    _retryRemoved=NO;
    switch(state) {
    case LEChecking: _label.stringValue=@"Checking Bluetooth…"; break;
    case LESearching: _label.stringValue=@"Ready. Hold the pairing button of one Xbox controller until its light blinks fast."; break;
    case LEKnown: case LEOffer: _label.stringValue=@"Press a button if connected. Otherwise, keep the light blinking fast."; break;
    case LERefreshSignal: _label.stringValue=@"Hold its pairing button again until the light blinks fast."; break;
    case LESearchAgain: _label.stringValue=@"One more try. Keep the light blinking fast; hold the pairing button again if it stopped."; break;
    case LEFound: case LEConnecting: case LEPairing:
        _label.stringValue=_watching || !_session.connectingName?@"Connecting your Xbox controller…":@"If the Mac asks, click Connect."; break;
    case LEPaired: _label.stringValue=@"Paired. Press A."; break;
    case LEWake: _label.stringValue=@"Paired. Press the Xbox button once, then A."; break;
    case LEInputWorks: _label.stringValue=@"It works. Now hold the Xbox button until its light goes off, then press it once."; break;
    case LEReturned: _label.stringValue=@"It came back by itself. Finished."; break;
    case LEFailed: _label.stringValue=_session.reason; break;
    case LEIdle: break;
    }
}
- (void)retry:(id)sender {
    if(_closed || _waitingForFullScreen)return;
    _shown=LEIdle; _watching=NO; _retry.hidden=YES;
    if(!_log || _logFailed) {
        [_log closeAndReturnError:nil]; _log=nil;
        _logFailed=![self openLog];
    }
    if(!_logFailed) {
        [self screen:@"start"];
        if(_window.styleMask&NSWindowStyleMaskFullScreen)[self beginStage];
        else {
            _waitingForFullScreen=YES; _transition=[self elapsed];
            [_window toggleFullScreen:nil];
        }
    }
    [self refresh];
}
- (void)applicationDidFinishLaunching:(NSNotification *)note {
    _start=NSProcessInfo.processInfo.systemUptime;
    NSMenu *menu=[NSMenu new];
    NSMenuItem *root=[menu addItemWithTitle:@"Controller Test" action:nil keyEquivalent:@""];
    root.submenu=[NSMenu new];
    [root.submenu addItemWithTitle:@"Quit Controller Test" action:@selector(terminate:) keyEquivalent:@"q"];
    NSApp.mainMenu=menu;
    _window=[[TestWindow alloc] initWithContentRect:NSMakeRect(0,0,1280,720)
        styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskMiniaturizable|NSWindowStyleMaskResizable
        backing:NSBackingStoreBuffered defer:NO];
    _window.backgroundColor=NSColor.blackColor;
    // Black page: without this, light mode draws the buttons black on black.
    _window.appearance=[NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    _window.collectionBehavior=NSWindowCollectionBehaviorFullScreenPrimary;
    _window.title=@"Controller Test"; _window.releasedWhenClosed=NO; _window.delegate=self;
    _label=[NSTextField wrappingLabelWithString:@""];
    _label.font=[NSFont systemFontOfSize:40 weight:NSFontWeightMedium]; _label.textColor=NSColor.whiteColor;
    _label.alignment=NSTextAlignmentCenter; _label.preferredMaxLayoutWidth=920;
    _retry=[NSButton buttonWithTitle:@"Try again" target:self action:@selector(retry:)];
    _setup=[NSButton buttonWithTitle:@"Set up hands-free" target:self action:@selector(configure:)];
    _manual=[NSButton buttonWithTitle:@"Continue manually" target:self action:@selector(configure:)];
    for(NSButton *button in @[_retry,_setup,_manual]) {
        button.controlSize=NSControlSizeLarge; button.hidden=YES;
        paint(button,button!=_manual);
        [button.widthAnchor constraintGreaterThanOrEqualToConstant:270].active=YES;
        [button.heightAnchor constraintEqualToConstant:56].active=YES;
    }
    NSStackView *row=[NSStackView stackViewWithViews:@[_retry,_setup,_manual]];
    row.spacing=24;
    NSStackView *stack=[NSStackView stackViewWithViews:@[_label,row]];
    stack.orientation=NSUserInterfaceLayoutOrientationVertical; stack.spacing=36;
    stack.translatesAutoresizingMaskIntoConstraints=NO;
    NSView *content=_window.contentView;
    [content addSubview:stack];
    NSLayoutConstraint *width=[_label.widthAnchor constraintEqualToConstant:920]; width.priority=NSLayoutPriorityDefaultHigh;
    [NSLayoutConstraint activateConstraints:@[
        [stack.centerXAnchor constraintEqualToAnchor:content.centerXAnchor],
        [stack.centerYAnchor constraintEqualToAnchor:content.centerYAnchor],
        [_label.widthAnchor constraintLessThanOrEqualToAnchor:content.widthAnchor constant:-60],width]];
    [_window center]; [_window makeKeyAndOrderFront:nil]; [NSApp activate];
    _session=[ControllerPairLE new];
    _session.guide=[LEGuidePolicy new];
    _session.guide.allowReplacement=YES;
    _session.guide.testInput=YES;
    _session.guide.foreground=^BOOL{ return NSApp.active; };
    __weak TestApp *weak=self;
    _session.log=^(NSString *line) { [weak write:line]; };
    _display=[NSTimer scheduledTimerWithTimeInterval:.1 repeats:YES block:^(NSTimer * __unused timer) { [weak refresh]; }];
    [self retry:nil];
}
- (void)closeSession {
    if(_closed)return;
    [_steps cancel]; _steps=nil;
    [_display invalidate]; [_session stop]; [self screen:@"closing"]; _closed=YES;
    [_log closeAndReturnError:nil]; _log=nil;
}
- (void)windowWillClose:(NSNotification *)note { [self closeSession]; }
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app { return YES; }
- (void)applicationWillTerminate:(NSNotification *)note { [self closeSession]; }
@end

int main(void) {
    @autoreleasepool {
        if(![NSBundle.mainBundle.bundleIdentifier isEqual:@"local.player.controller-test"] ||
           ![NSBundle.mainBundle objectForInfoDictionaryKey:@"NSBluetoothAlwaysUsageDescription"])return 2;
        NSApplication *app=NSApplication.sharedApplication;
        __attribute__((objc_precise_lifetime)) TestApp *delegate=[TestApp new]; app.delegate=delegate;
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        [app run];
    }
    return 0;
}
