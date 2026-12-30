// One owner per open controller screen. The helper is optional. Its client
// does the signed copy, peer validation and readiness exchange off the UI.
#pragma once
#import "ctrl_pair.h"
#import "ctrl_pair_le_mac.h"
#if defined(CT_QUERY_FIXTURE) || defined(CT_LIVE_CHECK)
#error The game cannot use helper test modes.
#endif
#import "../../../tools/pair_helper/client.h"

static const BOOL XboxReplaceSaved = YES;

@interface ControllerXbox : NSObject
- (void)advance:(double)now classic:(BOOL)classic;
- (void)setup;
- (void)suspend;
- (BOOL)busy;
- (void)display:(pair_display *)v at:(double)now;
@end
@implementation ControllerXbox {
    LEGuidePolicy *_policy;
    ControllerPairLE *_session;
    CTSetupGuide *_steps;
    BOOL _active, _checking, _missing, _asking, _manual, _retryRemoved;
    NSUInteger _epoch, _query;
    int _result;
    double _until, _next;
}
- (BOOL)foreground { return NSApp.active; }
- (void)launch:(char)request live:(CTProgress)live done:(CTResult)done {
    ct_sharedLaunch(request,live,done);
}
- (instancetype)init {
    if((self=[super init])) {
        _policy=[LEGuidePolicy new]; _policy.allowReplacement=XboxReplaceSaved;
        __weak ControllerXbox *weak=self;
        _policy.foreground=^BOOL{ return ct_scopedAccess()?[weak canConnect]:[weak foreground]; };
    }
    return self;
}
- (BOOL)canConnect { return !_asking && [self foreground]; }
- (void)suspend {
    [_steps cancel]; _steps=nil;
    ++_epoch; ++_query; _checking=_asking=_active=_manual=NO; _result=0; _next=0;
    [_session stop]; _session=nil;
}
- (void)check {
    if(_checking || (_asking && ct_scopedAccess()) || ![self foreground])return;
    _checking=YES;
    NSUInteger ticket=++_query;
    [self launch:'Q' live:^BOOL(char __unused phase) {
        return ticket==self->_query && [self foreground];
    } done:^(char result,NSString * __unused report) {
        if(ticket!=self->_query)return;
        self->_checking=NO;
#ifdef LOG
        LOG("Controller Helper permission check: %s",ct_status(result).UTF8String);
#endif
        if(ct_granted(result))self->_missing=self->_asking=NO;
        else if(result=='N')self->_missing=YES;
        else if(![self foreground])self->_active=NO;
    }];
}
- (CTSetupGuide *)makeSteps { return [CTSetupGuide new]; }
- (void)setup {
    if(!_missing || self.busy || ![self canConnect])return;
    _asking=YES; _checking=NO; ++_query;
    NSUInteger epoch=_epoch;
    [self launch:'A' live:^BOOL(char __unused phase) {
        return epoch==self->_epoch && self->_asking;
    } done:^(char result,NSString * __unused report) {
        if(epoch!=self->_epoch || !self->_asking)return;
        if(result=='G') {
            self->_steps=[self makeSteps];
            __weak ControllerXbox *weak=self;
            [self->_steps present:^{
                ControllerXbox *owner=weak;
                if(!owner || epoch!=owner->_epoch)return;
                owner->_asking=NO; owner->_steps=nil;
                owner->_active=[owner foreground];
                [owner check];
            }];
            return;
        }
        self->_asking=NO;
        if(ct_granted(result)) {
            self->_missing=self->_checking=NO; ++self->_query;
        } else [self check];
    }];
}
- (void)watch:(NSString *)name serial:(NSUInteger)serial {
    ControllerPairLE *session=_session;
    _manual=NO;
    if(![name isEqual:@"Xbox Wireless Controller"] || ![self foreground]) {
        _manual=YES; [session resumeConnection:serial ready:NO]; return;
    }
    __block CTFocus focus={0};
    [self launch:'X' live:^BOOL(char __unused phase) {
        if(session!=self->_session || session.connectionSerial!=serial)return NO;
        if(phase=='X')return session.preparingConnection && [self foreground];
        if(phase=='R') {
            if(![self foreground] || ![session resumeConnection:serial ready:YES])return NO;
            self->_missing=NO; return YES;
        }
        if(!session.helperReady || ![session.connectingName isEqual:name])return NO;
        NSRunningApplication *front=NSWorkspace.sharedWorkspace.frontmostApplication;
        BOOL bluetooth=[front.bundleIdentifier isEqual:@"com.apple.BluetoothUIServer"];
        if(phase=='W')return ct_keepWatching(&focus,getpid(),front.processIdentifier,bluetooth,
                                            NSProcessInfo.processInfo.systemUptime);
        return [self foreground] || bluetooth;
    } done:^(char result,NSString * __unused report) {
        if(session!=self->_session || session.connectionSerial!=serial || result=='P')return;
        if(result=='N')self->_missing=YES;
        self->_manual=YES;
        [session resumeConnection:serial ready:NO];
    }];
}
- (ControllerPairLE *)makeSession { return [ControllerPairLE new]; }
- (BOOL)busy { return _session.guideBusy; }
- (void)advance:(double)now classic:(BOOL)classic {
    BOOL active=[self foreground];
    if(active && !_active)[self check];
    _active=active;
    if(_session && (_session.state==LEFailed || _session.guideReady || _session.state==LEIdle)) {
        if(_session.state!=LEIdle) {
            _result=_session.guideReady?PAIR_READY:PAIR_FAILED;
            _retryRemoved=_session.removedEntry && !_session.guideReady;
            _until=now+6;
            _next=now+(_retryRemoved?0:_session.guideReady?.5:2);
        }
        [_session stop]; _session=nil;
    }
    if(classic) {
        if(!self.busy) { [_session stop]; _session=nil; _result=0; }
        return;
    }
    if(_session || !active || now<_next)return;
    _session=[self makeSession]; _session.guide=_policy;
    __weak ControllerXbox *weak=self;
    _session.prepareConnection=^(NSString *name,NSUInteger serial){ [weak watch:name serial:serial]; };
    _manual=NO; [_session start];
}
- (void)display:(pair_display *)v at:(double)now {
    v->settingUp=_asking;
    v->setup=_missing && !_asking && !self.busy;
    if(self.busy) {
        v->state=_session.state==LEPaired || _session.state==LEWake?PAIR_WAIT_INPUT:PAIR_TRYING;
        v->kind=PAD_XBOX; v->failed=0;
        if(v->count<8)v->pending[v->count++]=PAD_XBOX;
        v->manual=(_manual || (_session.connectingName && !_session.helperReady)) &&
                  (_session.state==LEConnecting || _session.state==LEPairing);
        v->refresh=_session.state==LERefreshSignal || _session.state==LESearchAgain;
    } else if(_result && (_retryRemoved || now<_until) && !v->count) {
        v->kind=PAD_XBOX; v->state=_result; v->failed=_result==PAIR_FAILED;
        v->refresh=_retryRemoved;
        if(_result==PAIR_READY)v->connected|=1u<<pair_column(PAD_XBOX);
    }
}
@end
