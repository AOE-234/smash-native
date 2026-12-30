// Launch Services starts this independent background app. A launch argument
// can only locate the caller's socket. It cannot authorize a prompt or press.
#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#import "channel.h"
#ifdef CT_QUERY_FIXTURE
// A separate, temporary, Q-only binary. It has no window reader or action.
__attribute__((used)) static const char fixtureMarker[]="CT_SILENT_QUERY_FIXTURE_ONLY";
#else
#import "choice.h"
#import "access.h"

static double now(void) { return NSProcessInfo.processInfo.systemUptime; }
static char accessFor(char request,int fd) {
    BOOL scoped=ct_scopedAccess();
    double end=now()+CTSetupSeconds;
    return ct_access(request,scoped,scoped?ct_targetKey():nil,(__bridge NSString *)kAXTrustedCheckOptionPrompt,
        ^BOOL(NSDictionary *options) {
            return AXIsProcessTrustedWithOptions((__bridge CFDictionaryRef)options);
        },^BOOL{ return now()<end && !ct_ready(fd,250); });
}
static id attr(AXUIElementRef el,CFStringRef key) {
    CFTypeRef result=NULL;
    if(AXUIElementCopyAttributeValue(el,key,&result)!=kAXErrorSuccess)return nil;
    return CFBridgingRelease(result);
}
static BOOL owned(id object,pid_t pid) {
    pid_t owner=0;
    return object && CFGetTypeID((__bridge CFTypeRef)object)==AXUIElementGetTypeID() &&
        AXUIElementGetPid((__bridge AXUIElementRef)object,&owner)==kAXErrorSuccess && owner==pid;
}
static BOOL value(id object,AXValueType type,void *out) {
    return object && CFGetTypeID((__bridge CFTypeRef)object)==AXValueGetTypeID() &&
        AXValueGetValue((__bridge AXValueRef)object,type,out);
}
static NSString *stringAttr(AXUIElementRef e,CFStringRef key) {
    id s=attr(e,key);
    return [s isKindOfClass:NSString.class]?s:nil;
}
static CTNode *tree(id object,pid_t pid,id primary,id cancel,NSMutableDictionary *index,int depth,int *budget) {
    if(depth>9 || --*budget<0 || !owned(object,pid))return nil;
    AXUIElementRef e=(__bridge AXUIElementRef)object;
    CTNode *node=[CTNode new]; node.element=object;
    node.role=stringAttr(e,kAXRoleAttribute);
    node.subrole=stringAttr(e,kAXSubroleAttribute);
    node.enabled=[attr(e,kAXEnabledAttribute) isEqual:@YES];
    CGPoint at=CGPointZero; CGSize size=CGSizeZero;
    BOOL sized=value(attr(e,kAXSizeAttribute),kAXValueCGSizeType,&size);
    BOOL placed=value(attr(e,kAXPositionAttribute),kAXValueCGPointType,&at);
    node.frame=NSMakeRect(at.x,at.y,size.width,size.height);
    node.text=stringAttr(e,[node.role isEqual:@"AXStaticText"]?kAXValueAttribute:kAXTitleAttribute);
    if(!node.role)node.incomplete=YES;
    if([node.role isEqual:@"AXButton"]) {
        if(primary && CFEqual(e,(__bridge CFTypeRef)primary))index[@"primary"]=node;
        if(cancel && CFEqual(e,(__bridge CFTypeRef)cancel))index[@"cancel"]=node;
        if(!sized || !placed || !node.text.length)node.incomplete=YES;
    } else if([node.role isEqual:@"AXCheckBox"]) {
        node.checked=![attr(e,kAXValueAttribute) isEqual:@0];
    } else if([node.role isEqual:@"AXWindow"] || [node.role isEqual:@"AXGroup"]) {
        NSArray *children=attr(e,kAXChildrenAttribute);
        if(![children isKindOfClass:NSArray.class] || children.count>96) { node.incomplete=YES; return node; }
        NSMutableArray *nodes=[NSMutableArray array];
        for(id child in children) {
            CTNode *n=tree(child,pid,primary,cancel,index,depth+1,budget);
            if(n)[nodes addObject:n]; else node.incomplete=YES;
        }
        node.children=nodes;
    }
    return node;
}
static CTNode *capture(id object,pid_t pid) {
    if(!owned(object,pid))return nil;
    AXUIElementRef w=(__bridge AXUIElementRef)object;
    id ok=attr(w,kAXDefaultButtonAttribute);
    CFTypeRef raw=NULL;
    AXError result=AXUIElementCopyAttributeValue(w,kAXCancelButtonAttribute,&raw);
    id no=CFBridgingRelease(raw);
    int budget=96;
    NSMutableDictionary *index=[NSMutableDictionary dictionary];
    CTNode *window=tree(object,pid,ok,no,index,0,&budget);
    window.primary=index[@"primary"]; window.cancel=index[@"cancel"];
    if(!owned(ok,pid) || (no && (!owned(no,pid) || !window.cancel)) ||
       (result!=kAXErrorSuccess && result!=kAXErrorNoValue && result!=kAXErrorAttributeUnsupported))
        window.incomplete=YES;
    return window;
}
static BOOL serverOK(NSRunningApplication *server) {
    return server && !server.terminated && [server.bundleIdentifier isEqual:BT_ID] &&
        [server.executableURL.path isEqual:BT_EXE] &&
        ct_valid(@{(__bridge NSString *)kSecGuestAttributePid:@(server.processIdentifier)},
                 @"anchor apple and identifier \"com.apple.BluetoothUIServer\"") && !server.terminated;
}
static CTSample sample(NSRunningApplication **owner,CTNode **window,CTNode **button,
                       double age,NSArray *phrases,NSString **report) {
    NSArray *apps=[NSRunningApplication runningApplicationsWithBundleIdentifier:BT_ID];
    if(!apps.count)return CTEmpty;
    if(apps.count!=1)return CTMultiple;
    NSRunningApplication *server=apps.firstObject;
    *owner=server;
    if(!server.executableURL || server.terminated)return CTUnavailable;
    if(![server.executableURL.path isEqual:BT_EXE])return CTWrongOwner;
    OSStatus signature=ct_validation(@{(__bridge NSString *)kSecGuestAttributePid:@(server.processIdentifier)},
                                    @"anchor apple and identifier \"com.apple.BluetoothUIServer\"");
    if(signature==errSecCSReqFailed || signature==errSecCSUnsigned || signature==errSecCSSignatureFailed ||
       signature==errSecCSSignatureInvalid)return CTWrongOwner;
    if(signature || server.terminated)return CTUnavailable;
    AXUIElementRef app=AXUIElementCreateApplication(server.processIdentifier);
    if(!app)return CTUnavailable;
    AXUIElementSetMessagingTimeout(app,.25);
    NSArray *list=attr(app,kAXWindowsAttribute);
    CFRelease(app);
    if(![list isKindOfClass:NSArray.class])return CTUnavailable;
    if(!list.count)return CTEmpty;
    *window=capture(list.firstObject,server.processIdentifier);
    if(*window)*report=ct_report(*window,phrases);
    if(list.count>1) {
        CTNode *other=capture(list[1],server.processIdentifier);
        *report=[NSString stringWithFormat:@"windows=%lu %@ | %@",(unsigned long)list.count,
                ct_report(*window,phrases),ct_report(other,phrases)];
        return CTMultiple;
    }
    if(!*window)return CTPartial;
    *button=ct_choose(@[*window],CT_NAME,YES,YES,YES,YES,age,phrases);
    return *button?CTComplete:CTPartial;
}
static BOOL front(pid_t caller,NSRunningApplication *server) {
    NSRunningApplication *app=NSWorkspace.sharedWorkspace.frontmostApplication;
    return app && (app.processIdentifier==caller ||
        (server && app.processIdentifier==server.processIdentifier && serverOK(server)));
}
static char watch(int fd,pid_t caller,NSData *cert,NSString *__strong *report) {
    if(accessFor('X',fd)!='Y')return 'N';
    NSArray *phrases=ct_phrases();
    CTWatch state={0};
    CTFocus focus={0};
    double start=now();
    CTNode *previous=nil;
    NSRunningApplication *previousOwner=nil;
    while(now()-start<60) @autoreleasepool {
        if(ct_ready(fd,0)) {
            ct_read(fd,0);
            return state.reason && state.reason!='T'?state.reason:'C';
        }
        NSRunningApplication *server=nil;
        CTNode *window=nil,*button=nil;
        NSString *details=nil;
        CTSample status=sample(&server,&window,&button,now()-start,phrases,&details);
        if(details)*report=details;
        NSRunningApplication *active=NSWorkspace.sharedWorkspace.frontmostApplication;
        if(!ct_keepWatching(&focus,caller,active.processIdentifier,[active.bundleIdentifier isEqual:BT_ID],now()))return 'F';
        if(status!=CTWrongOwner && status!=CTMultiple && !front(caller,server))status=CTUnavailable;
        BOOL equal=status==CTComplete && [server isEqual:previousOwner] &&
            ct_same(previous,window) && [previous.primary.element isEqual:button.element];
        if(![server isEqual:previousOwner])state.badSince=0;
        char action=ct_step(&state,status,now()-start,equal);
        if(action=='R') {
            // The caller dispatches the actual connection only after R. Late
            // readiness cannot authorize a press on the manual fallback.
            if(!ct_send(fd,'R') || ct_read(fd,750)!='+')return 'C';
        } else if(action=='?') {
            if(ct_peer(fd,CT_CALLERS,cert)!=caller || !ct_send(fd,'?') || ct_read(fd,350)!='+')return 'C';
            if(accessFor('X',fd)!='Y')return 'N';
            if(!front(caller,server) || !serverOK(server) || now()-start>=60 || ct_ready(fd,0))return 'F';
            AXError result=AXUIElementPerformAction((__bridge AXUIElementRef)button.element,kAXPressAction);
            return result==kAXErrorSuccess?'P':'E';
        } else if(action)return action;
        previous=window; previousOwner=server;
        ct_ready(fd,80);
    }
    return state.reason ?: 'T';
}
#endif
// Main thread only. Launch registration can take seconds on a cold install.
// A silent query must be able to send its result before that work begins.
static void checkIn(void) {
    static dispatch_once_t once;
    dispatch_once(&once,^{
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        [NSApp finishLaunching];
    });
}
static int run(int argc,const char **argv) {
    NSData *cert=ct_ownLeaf();
    if(!cert) { fputs("Ad hoc build: Controller Helper is disabled.\n",stderr); return 2; }
    if(argc!=3 || strcmp(argv[1],"--request"))return 2;
    NSString *path=[NSString stringWithUTF8String:argv[2]];
    if(![path hasPrefix:@"/private/tmp/ct-"] || ![path.lastPathComponent isEqual:@"request"] ||
       [path containsString:@".."])return 2;
    int fd=socket(AF_UNIX,SOCK_STREAM,0);
    if(fd<0)return 2;
    struct sockaddr_un addr={.sun_family=AF_UNIX,.sun_len=sizeof(addr)};
    if(strlcpy(addr.sun_path,argv[2],sizeof(addr.sun_path))>=sizeof(addr.sun_path) ||
       connect(fd,(struct sockaddr *)&addr,sizeof(addr))!=0)return 2;
    pid_t caller=ct_peer(fd,CT_CALLERS,cert);
    if(caller<=0) { ct_send(fd,'!'); close(fd); return 2; }
    char request=ct_read(fd,4000), answer='C';
#ifdef CT_QUERY_FIXTURE
    if(request=='Q' && [NSBundle.mainBundle.bundleIdentifier isEqual:@"local.player.controller-query-fixture"])
        answer=AXIsProcessTrusted()?'Y':'N';
#else
    // F is sent only after the authenticated caller has submitted a request.
    if(!front(caller,nil)) { ct_send(fd,'F'); close(fd); return 2; }
    if(request=='A' || request=='X')dispatch_async(dispatch_get_main_queue(),^{ checkIn(); });
    if(request=='Q')answer=accessFor(request,fd);
    if(request=='A' && front(caller,nil)) {
        answer=accessFor(request,fd);
    } else if(request=='X') {
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW,61*NSEC_PER_SEC),dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{ _exit(3); });
        NSString *report=nil;
        @try { answer=watch(fd,caller,cert,&report); }
        @catch(NSException *e) { answer='U'; }
        if(answer!='P')ct_writeReport(fd,report ?: @"no readable tree");
    }
#endif
    ct_send(fd,answer); close(fd); return 0;
}
int main(int argc,const char **argv) {
    @autoreleasepool {
        if(argc!=3 || strcmp(argv[1],"--request"))return 2;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW,310*NSEC_PER_SEC),dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{ _exit(3); });
        [NSApplication sharedApplication];
        // AppKit registration may itself wait on Launch Services. The socket
        // and signature checks must make progress during that wait.
        __block int status=-1;
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
            @autoreleasepool {
                int result=2;
                @try { result=run(argc,argv); } @catch(NSException *e) { result=2; }
                dispatch_async(dispatch_get_main_queue(),^{ status=result; });
            }
        });
        while(status<0)[NSRunLoop.currentRunLoop runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:.05]];
        checkIn();
        return status;
    }
}
