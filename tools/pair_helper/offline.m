// Foundation-only fake windows. No running processes, AX queries or actions.
#import "choice.h"
#import "client.h"
#import "access.h"
static int checks,failures;
#define CHECK(x) do { checks++; if(!(x)) { failures++; fprintf(stderr,"line %d: %s\n",__LINE__,#x); } } while(0)
static CTNode *node(NSString *role,NSString *text) {
    CTNode *n=[CTNode new]; n.role=role; n.text=text; n.enabled=YES; return n;
}
static CTNode *dialog(NSString *title,NSString *name,NSString *yes,NSString *cancel) {
    CTNode *w=node(@"AXWindow",nil),*buttons=node(@"AXGroup",nil);
    w.primary=node(@"AXButton",yes); w.cancel=node(@"AXButton",cancel);
    w.primary.frame=NSMakeRect(200,300,90,30); w.cancel.frame=NSMakeRect(95,300,90,30);
    buttons.children=@[w.cancel,w.primary];
    w.children=@[node(@"AXStaticText",title),node(@"AXStaticText",name),node(@"AXCheckBox",@"Ignore this device"),buttons];
    w.children=[w.children arrayByAddingObject:node(@"AXStaticText",[NSString stringWithFormat:@"%@ %@",title,name])];
    return w;
}
static CTNode *english(void) {
    CTNode *w=dialog(@"Connection Request from:",CT_NAME,@"Connect",@"Cancel");
    w.children=[w.children arrayByAddingObject:node(@"AXStaticText",
        @"To connect to the device, click Connect to complete the\nconnection process.\n\nTo reject the connection with the device, click Cancel.")];
    return w;
}
static NSArray *phrases;
static CTNode *choose(CTNode *w) { return ct_choose(@[w],CT_NAME,YES,YES,YES,YES,1,phrases); }
static void focusChecks(void) {
    CTFocus gate={0};
    CHECK(ct_keepWatching(&gate,20,20,NO,0));
    CHECK(ct_keepWatching(&gate,20,0,NO,2));
    CHECK(ct_keepWatching(&gate,20,90,NO,3));
    CHECK(ct_keepWatching(&gate,20,90,NO,3.99));
    CHECK(ct_keepWatching(&gate,20,42,YES,4));
    CHECK(ct_keepWatching(&gate,20,90,NO,4.1));
    CHECK(ct_keepWatching(&gate,20,0,NO,5));
    CHECK(ct_keepWatching(&gate,20,90,NO,6));
    CHECK(!ct_keepWatching(&gate,20,90,NO,7));
    CHECK(ct_keepWatching(&gate,20,20,NO,8));
}
// No launches or AX calls. Exercise the real caller's ready and final
// confirmation handling against a local socket that cannot perform actions.
static void simulatedWatch(void) {
    int pair[2];
    if(socketpair(AF_UNIX,SOCK_STREAM,0,pair)) { CHECK(NO); return; }
    int client=pair[0], server=pair[1];
    __block BOOL ended=NO, armed=NO, confirmed=NO;
    __block char result=0;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        NSString *report=nil;
        char r=ct_exchange(client,'X',^BOOL(char phase) {
            if(phase=='X')return !armed;
            if(phase=='R') { armed=YES; return YES; }
            if(phase=='?')confirmed=armed;
            return armed;
        },&report);
        close(client);
        dispatch_async(dispatch_get_main_queue(),^{ result=r; ended=YES; });
    });
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        if(ct_read(server,1500)=='X' && ct_send(server,'R') && ct_read(server,750)=='+' &&
           ct_send(server,'?') && ct_read(server,350)=='+')ct_send(server,'P');
        close(server);
    });
    double start=NSProcessInfo.processInfo.systemUptime;
    while(!ended && NSProcessInfo.processInfo.systemUptime-start<3)
        [NSRunLoop.currentRunLoop runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:.005]];
    CHECK(armed && confirmed && ended && result=='P');
}
// Exercise the same local transport in this single offline process. The
// unsigned development fixture must never be accepted as either endpoint.
static void accessChecks(void) {
    // Resolve the key on this SDK/OS, without calling AX.
    if(ct_scopedAccess())CHECK(ct_targetKey().length>0 && ct_allApplications().length>0);
    __block int waits=0;
    BOOL (^wait)(void)=^BOOL{ return ++waits<2; };
    NSMutableArray *calls=[NSMutableArray new];
    __block BOOL grant=NO;
    CTAccessCheck check=^BOOL(NSDictionary *options){ [calls addObject:options]; return grant; };
    NSDictionary *scope=@{@"target":@"com.apple.BluetoothUIServer"};
    NSDictionary *prompt=@{@"target":@"com.apple.BluetoothUIServer",@"prompt":@YES};
    CHECK(ct_access('A',YES,nil,@"prompt",check,wait)=='!' && calls.count==0);
    CHECK(ct_access('A',YES,@"target",@"prompt",check,wait)=='G');
    CHECK(calls.count==2 && [calls[0] isEqual:scope] && [calls[1] isEqual:prompt] && waits==0);
    [calls removeAllObjects];
    CHECK(ct_access('Q',YES,@"target",@"prompt",check,wait)=='N');
    CHECK(ct_access('X',YES,@"target",@"prompt",check,wait)=='N');
    grant=YES;
    NSString *all=ct_allApplications();
    CHECK(ct_access('A',YES,@"target",@"prompt",check,wait)==(all?'H':'Y'));
    CHECK(ct_access('X',YES,@"target",@"prompt",check,wait)=='Y');
    if(all) {
        CHECK(calls.count==5 && [calls[3] isEqual:@{@"target":all}]);
        [calls removeObjectAtIndex:3];
        for(int full=0;full<2;full++) {
            __block int n=0;
            CTAccessCheck silent=^BOOL(NSDictionary *options) {
                n++;
                CHECK(options.count==1 && !options[@"prompt"]);
                CHECK([options[@"target"] isEqual:n==1?BT_ID:all]);
                return n==1 || full;
            };
            char result=ct_access('Q',YES,@"target",@"prompt",silent,wait);
            CHECK(n==2 && result==(full?'H':'B') && ct_granted(result));
            CHECK([ct_status(result) containsString:full?@"all applications":@"limited access"]);
        }
    }
    CHECK(ct_granted('Y') && !ct_granted('N') && !ct_granted('!'));
    CHECK(calls.count==4 && waits==0);
    for(id options in calls)CHECK([options isEqual:scope]);
    [calls removeAllObjects]; grant=NO;
    CHECK(ct_access('Q',NO,nil,@"prompt",check,wait)=='N' && calls.count==1 && !waits);
    CHECK(ct_access('A',NO,nil,@"prompt",check,wait)=='N' && waits==2);
    CHECK(calls.count==4 && [calls[0] isEqual:@{}] && [calls[1] isEqual:@{}] &&
          [calls[2] isEqual:@{@"prompt":@YES}] && [calls[3] isEqual:@{}]);
}
static void channel(void) {
    char dir[]=CT_SOCKET;
    if(!mkdtemp(dir)) { CHECK(NO); return; }
    struct sockaddr_un addr={.sun_len=sizeof(addr),.sun_family=AF_UNIX};
    snprintf(addr.sun_path,sizeof(addr.sun_path),"%s/request",dir);
    int a=socket(AF_UNIX,SOCK_STREAM,0), b=socket(AF_UNIX,SOCK_STREAM,0);
    BOOL bound=bind(a,(struct sockaddr *)&addr,sizeof(addr))==0;
    BOOL linked=bound && !listen(a,1) && !connect(b,(struct sockaddr *)&addr,sizeof(addr));
    int notice[2];
    if(socketpair(AF_UNIX,SOCK_STREAM,0,notice)) { CHECK(NO); return; }
    CHECK(ct_send(notice[1],'!'));
    double start=NSProcessInfo.processInfo.systemUptime;
    CHECK(ct_accept(a,notice[0],1000)==-1 && NSProcessInfo.processInfo.systemUptime-start<.25);
    CHECK(ct_send(notice[1],'S'));
    int c=linked?ct_accept(a,notice[0],1000):-1;
    close(notice[0]); close(notice[1]);
    CHECK(c>=0 && ct_send(b,'X') && ct_read(c,100)=='X' && ct_send(c,'?') && ct_read(b,100)=='?');
    CHECK(ct_send(c,'R') && ct_read(b,100)=='R' && ct_send(b,'+') && ct_read(c,100)=='+');
    CHECK(!ct_canConfirm('X','?',NO,NO));
    CHECK(ct_canConfirm('X','R',NO,NO));
    CHECK(!ct_canConfirm('X','R',YES,NO));
    CHECK(ct_canConfirm('X','?',YES,NO));
    CHECK(!ct_canConfirm('X','?',YES,YES));
    CHECK(!ct_canConfirm('A','?',YES,NO) && !ct_canConfirm('Q','R',NO,NO));
    CHECK(CTSetupSeconds==300 && ct_shouldPrompt('A',NO));
    CHECK(!ct_shouldPrompt('A',YES) && !ct_shouldPrompt('Q',NO) && !ct_shouldPrompt('X',NO));
    NSString *report=@"AXButton enabled=1 text=connect";
    CHECK(ct_writeReport(c,report) && ct_read(b,100)=='L' && [ct_readReport(b) isEqual:report]);
    CHECK(!ct_ownLeaf());
    for(NSNumber *entry in @[@(b),@(c)]) {
        int fd=entry.intValue;
        audit_token_t token={0}; socklen_t n=sizeof(token);
        CHECK(!getsockopt(fd,SOL_LOCAL,LOCAL_PEERTOKEN,&token,&n) && n==sizeof(token));
        NSData *data=[NSData dataWithBytes:&token length:n];
        CHECK(ct_valid(@{(__bridge NSString *)kSecGuestAttributeAudit:data},@"always"));
        CHECK(ct_peer(fd,CT_CALLERS,[NSData data])<0);
    }
    close(a); close(b); if(c>=0)close(c);
    if(bound)unlink(addr.sun_path);
    rmdir(dir);
}
static void placement(void) {
    NSFileManager *fm=NSFileManager.defaultManager;
    NSURL *root=[NSURL fileURLWithPath:[NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString]];
    NSURL *folder=[root URLByAppendingPathComponent:@"Controller Helper"];
    NSURL *source=[root URLByAppendingPathComponent:@"Shipped.app"];
    NSURL *to=[folder URLByAppendingPathComponent:@"Controller Helper.app"];
    NSURL *file=[source URLByAppendingPathComponent:@"fixture"];
    NSURL *copied=[to URLByAppendingPathComponent:@"fixture"];
    BOOL (^valid)(NSURL *)=^BOOL(NSURL *app){
        return [[NSString stringWithContentsOfURL:[app URLByAppendingPathComponent:@"fixture"]
            encoding:NSUTF8StringEncoding error:nil] hasPrefix:@"signed"];
    };
    CHECK([fm createDirectoryAtURL:source withIntermediateDirectories:YES attributes:nil error:nil]);
    CHECK(!ct_place(source,folder,valid));
    CHECK([@"signed 1" writeToURL:file atomically:YES encoding:NSUTF8StringEncoding error:nil]);
    CHECK(ct_place(source,folder,valid) && valid(to));
    struct stat before,after;
    CHECK(!stat(to.fileSystemRepresentation,&before));
    CHECK([@"signed 2" writeToURL:file atomically:YES encoding:NSUTF8StringEncoding error:nil]);
    CHECK(ct_place(source,folder,valid) && !stat(to.fileSystemRepresentation,&after) && before.st_ino==after.st_ino);
    CHECK([[NSString stringWithContentsOfURL:copied encoding:NSUTF8StringEncoding error:nil] isEqual:@"signed 1"]);
    CHECK([fm removeItemAtURL:copied error:nil]);
    CHECK(ct_place(source,folder,valid) && [fm contentsEqualAtPath:file.path andPath:copied.path]);
    CHECK([fm removeItemAtURL:to error:nil] && [fm createSymbolicLinkAtURL:to withDestinationURL:source error:nil]);
    CHECK(!ct_place(source,folder,valid) && valid(source));
    CHECK([fm removeItemAtURL:root error:nil]);
}
int main(void) {
    @autoreleasepool {
        accessChecks(); placement(); (void)ct_launch;
        CHECK(ct_status('F').length);
        focusChecks(); simulatedWatch();
        channel();
        phrases=ct_phrases();
        CTNode *w=english();
        CHECK(choose(w)==w.primary);
        CHECK(!ct_choose(@[],CT_NAME,YES,YES,YES,YES,1,phrases));
        CHECK(!ct_choose((@[w,english()]),CT_NAME,YES,YES,YES,YES,1,phrases));
        CHECK(!ct_choose(@[w],CT_NAME,NO,YES,YES,YES,1,phrases));
        CHECK(!ct_choose(@[w],CT_NAME,YES,NO,YES,YES,1,phrases));
        CHECK(!ct_choose(@[w],CT_NAME,YES,YES,NO,YES,1,phrases));
        CHECK(!ct_choose(@[w],CT_NAME,YES,YES,YES,NO,1,phrases));
        CHECK(!ct_choose(@[w],CT_NAME,YES,YES,YES,YES,60,phrases));
        CHECK(!ct_choose(@[w],@"Another name",YES,YES,YES,YES,1,phrases));
        w.primary=nil; CHECK(!choose(w));
        w=english(); w.cancel=nil; CHECK(choose(w)==w.primary);
        w.children[3].children[0].text=@"Deny"; CHECK(!choose(w));
        w=english(); w.cancel=node(@"AXButton",@"Cancel"); CHECK(!choose(w));
        w=english(); w.children[4].text=@" Connection Request\nfrom:\t Xbox   Wireless Controller "; CHECK(choose(w)==w.primary);
        w.children[1].text=@" Xbox\nWireless\tController "; CHECK(choose(w)==w.primary);
        w.children[1].text=@"private-device-123";
        NSString *summary=ct_report(w,phrases);
        CHECK(!choose(w) && ![summary containsString:@"private"] && ![summary containsString:@"Xbox"] &&
            [summary containsString:@"other,18 characters"] && [summary containsString:@"heading+name"] &&
            [summary containsString:@"text=body"] && [summary containsString:@"enabled=1 size=90x30"]);
        w=english(); w.children[4].text=@"Connection Request from: Other controller"; CHECK(!choose(w));
        w=english(); w.primary.enabled=NO; CHECK(!choose(w));
        w=english(); w.children[2].checked=YES; CHECK(!choose(w));
        w=english(); w.children[1].text=@"Xbox Wireless Controller 2"; CHECK(!choose(w));
        w=english(); w.children[1].text=@"Mouse"; CHECK(!choose(w));
        w=english(); w.children[0].text=@"Unsecured Bluetooth Pairing Request"; CHECK(!choose(w));
        w=english(); w.primary.role=@"AXCheckBox"; CHECK(!choose(w));
        w=english(); w.primary.frame=NSMakeRect(200,240,90,30); CHECK(!choose(w));
        w=english(); w.primary.frame=w.cancel.frame; CHECK(!choose(w));
        w=english(); w.primary.text=@"Cancel"; w.cancel.text=@"Connect"; CHECK(!choose(w));
        w=english(); w.children=[w.children arrayByAddingObject:node(@"AXButton",@"Other")]; CHECK(!choose(w));
        w=english(); w.children=[w.children arrayByAddingObject:node(@"AXStaticText",@"123456")]; CHECK(!choose(w));
        w=english(); w.children=[w.children arrayByAddingObject:node(@"AXTextField",@"")]; CHECK(!choose(w));
        w=dialog(@"Verbindungsanfrage von:",CT_NAME,@"Verbinden",@"Abbrechen"); CHECK(choose(w)==w.primary);
        w.cancel.text=@"Cancel"; w.cancel=nil; CHECK(!choose(w));
        w=dialog(@"接続要求元:",CT_NAME,@"接続",@"キャンセル"); CHECK(choose(w)==w.primary);
        CTWatch state={0};
        CHECK(!ct_step(&state,CTUnavailable,0,NO));
        CHECK(ct_step(&state,CTEmpty,.1,NO)=='R');
        CHECK(!ct_step(&state,CTEmpty,.2,NO));
        CHECK(!ct_step(&state,CTUnavailable,.4,NO));
        CHECK(!ct_step(&state,CTWrongOwner,.6,NO));
        CHECK(!ct_step(&state,CTPartial,1.2,NO));
        w=english(); w.children[0].incomplete=YES; CHECK(!choose(w));
        CHECK(!ct_step(&state,CTPartial,12.5,NO));
        CHECK(!ct_step(&state,CTComplete,13,NO));
        CHECK(!ct_step(&state,CTUnavailable,13.2,NO));
        CHECK(!ct_step(&state,CTComplete,13.3,YES));
        CTNode *a=english(),*b=english();
        b.primary.frame=NSMakeRect(202,300,90,30);
        CHECK(!ct_same(a,b) && !ct_step(&state,CTComplete,13.4,ct_same(a,b)));
        CHECK(ct_same(a,english()) && ct_step(&state,CTComplete,13.5,YES)=='?');
        state=(CTWatch){0}; CHECK(!ct_step(&state,CTComplete,0,YES) && !state.armed);
        CHECK(ct_step(&state,CTEmpty,.4,NO)=='R');
        CHECK(!ct_step(&state,CTComplete,58.6,NO));
        CHECK(ct_step(&state,CTComplete,58.8,YES)=='?');
        CHECK(ct_step(&state,CTComplete,60,YES)!='?');
        CHECK(ct_step(&state,CTMultiple,1,NO)=='M');
        state=(CTWatch){0}; CHECK(!ct_step(&state,CTWrongOwner,0,NO));
        CHECK(!ct_step(&state,CTWrongOwner,1.99,NO));
        CHECK(ct_step(&state,CTWrongOwner,2.01,NO)=='S');
        printf("Offline window checks %d, failed %d\n",checks,failures);
    }
    return failures?1:0;
}
