// Main-thread entry and live consent check. Only the selected controller's
// current connection attempt can authorize the final, single action.
#pragma once
#import <AppKit/AppKit.h>
#import "channel.h"
#import "setup.h"
static inline BOOL ct_granted(char result) { return result=='Y' || result=='B' || result=='H'; }
static NSString *ct_status(char result) {
    switch(result) {
        case 'G': return @"requested BluetoothUIServer, showing setup steps";
        case 'Y': return @"Accessibility authorized, scope unknown";
        case 'B': return @"Accessibility authorized for BluetoothUIServer, limited access";
        case 'H': return @"Accessibility authorized for all applications";
        case 'N': return @"Accessibility unavailable, manual click";
        case 'D': return @"ad hoc build, helper disabled";
        case 'P': return @"Connect press sent";
        case 'E': return @"press not confirmed, no retry";
        case 'O': return @"window already present or baseline unavailable";
        case 'M': return @"multiple Bluetooth windows or servers";
        case 'I': return @"window server not readable";
        case 'S': return @"unverified system window owner";
        case 'F': return @"caller or focus changed";
        case 'U': return @"ambiguous window or controls";
        case 'T': return @"watch expired";
        case 'C': return @"connection ended";
        default: return @"helper unavailable or signature mismatch";
    }
}
static BOOL ct_signedHelper(NSURL *url,NSData *cert,NSString *identifierRule) {
    SecStaticCodeRef code=NULL; SecRequirementRef rule=NULL;
    NSString *requirement=[@"anchor apple generic and " stringByAppendingString:identifierRule];
    BOOL valid=SecStaticCodeCreateWithPath((__bridge CFURLRef)url,kSecCSDefaultFlags,&code)==errSecSuccess &&
        SecRequirementCreateWithString((__bridge CFStringRef)requirement,0,&rule)==errSecSuccess &&
        SecStaticCodeCheckValidity(code,kSecCSStrictValidate,rule)==errSecSuccess && (cert?[cert isEqual:ct_leaf(code)]:ct_leaf(code)!=nil);
    if(code)CFRelease(code);
    if(rule)CFRelease(rule);
    return valid;
}
typedef BOOL (^CTProgress)(char phase);
typedef void (^CTResult)(char result,NSString *report);
static char ct_exchange(int fd,char request,CTProgress live,NSString **report) {
    __block BOOL allowed=NO;
    dispatch_sync(dispatch_get_main_queue(),^{ allowed=live(request); });
    if(!allowed || !ct_send(fd,request))return 'C';
    BOOL armed=NO, replied=NO, cancelled=NO;
    double start=NSProcessInfo.processInfo.systemUptime;
    double limit=request=='A'?(ct_scopedAccess()?5:CTSetupSeconds+2):request=='Q'?5:61;
    while(NSProcessInfo.processInfo.systemUptime-start<limit) {
        if(!ct_ready(fd,100)) {
            if(!cancelled && !replied) {
                char phase=armed?'W':request;
                dispatch_sync(dispatch_get_main_queue(),^{ allowed=live(phase); });
                if(!allowed) {
                    cancelled=YES; ct_send(fd,'!');
                    limit=MIN(limit,NSProcessInfo.processInfo.systemUptime-start+1);
                }
            }
            continue;
        }
        char c=ct_read(fd,0);
        if(c=='L') {
            *report=ct_readReport(fd);
            return *report?ct_read(fd,500):'!';
        }
        if(c!='R' && c!='?')return c;
        if(cancelled)continue;
        if(!ct_canConfirm(request,c,armed,replied))return 'C';
        dispatch_sync(dispatch_get_main_queue(),^{ allowed=live(c); });
        if(!allowed) {
            cancelled=YES; ct_send(fd,'!');
            limit=MIN(limit,NSProcessInfo.processInfo.systemUptime-start+1);
            continue;
        }
        if(!ct_send(fd,'+'))return 'C';
        if(c=='R')armed=YES; else replied=YES;
    }
    return cancelled?'C':'T';
}
// Launch Services can report success only after the app checks in. The
// socket must already be serviced by then. Its owner alone closes the FDs.
static inline int ct_accept(int listener,int failure,int ms) {
    struct pollfd ready[2]={{listener,POLLIN,0},{failure,POLLIN,0}};
    double end=NSProcessInfo.processInfo.systemUptime+ms/1000.;
    if(fcntl(listener,F_SETFL,O_NONBLOCK)<0)return -1;
    while(ms>0) {
        int n=poll(ready,2,ms);
        if(n==0 || (n<0 && errno!=EINTR))return -1;
        if(n>0 && ready[1].revents) {
            if(ct_read(failure,0)!='S')return -1; // launch failed
            ready[1].fd=-1; // successful completion, keep accepting
        }
        if(n>0 && ready[0].revents) {
            int fd=accept(listener,NULL,NULL);
            if(fd>=0 && fcntl(fd,F_SETFL,0)<0) { close(fd); return -1; }
            return fd;
        }
        ms=(int)ceil((end-NSProcessInfo.processInfo.systemUptime)*1000);
    }
    return -1;
}
static void ct_open(NSURL *url,char request,CTProgress live,CTResult done,NSData *cert,NSString *identifierRule) {
    // Version 1 checks global trust and can ask for broad access. Leave an
    // intact old installation alone, but never ask it to act on 27.3+.
    if(ct_scopedAccess()) {
        NSURL *info=[url URLByAppendingPathComponent:@"Contents/Info.plist"];
        NSDictionary *metadata=[NSDictionary dictionaryWithContentsOfURL:info error:nil];
        if([metadata[@"CFBundleVersion"] integerValue]<2) { done('!',nil); return; }
    }
    if(!live(request)) { done('C',nil); return; }
    char dir[]=CT_SOCKET;
    if(!mkdtemp(dir)) { done('!',nil); return; }
    NSString *directory=[NSString stringWithUTF8String:dir];
    NSString *path=[directory stringByAppendingPathComponent:@"request"];
    struct sockaddr_un address={.sun_family=AF_UNIX,.sun_len=sizeof(address)};
    strlcpy(address.sun_path,path.fileSystemRepresentation,sizeof(address.sun_path));
    int listener=socket(AF_UNIX,SOCK_STREAM,0);
    BOOL bound=listener>=0 && bind(listener,(struct sockaddr *)&address,sizeof(address))==0;
    int notice[2];
    if(!bound || listen(listener,1)!=0 || socketpair(AF_UNIX,SOCK_STREAM,0,notice)!=0) {
        if(listener>=0)close(listener);
        if(bound)unlink(address.sun_path);
        rmdir(dir); done('!',nil); return;
    }
    NSWorkspaceOpenConfiguration *cfg=[NSWorkspaceOpenConfiguration configuration];
    cfg.activates=NO; cfg.promptsUserIfNeeded=NO; cfg.createsNewApplicationInstance=YES; cfg.addsToRecentItems=NO;
    cfg.arguments=@[@"--request",path];
    int reader=notice[0],writer=notice[1];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        int fd=ct_accept(listener,reader,request=='X'?3000:4500);
        close(reader); close(listener); unlink(path.fileSystemRepresentation); rmdir(directory.fileSystemRepresentation);
        NSString *report=nil;
        pid_t peer=fd<0?-1:ct_peer(fd,identifierRule,cert);
#ifdef CT_LIVE_CHECK
        if(peer>0)ct_checkedPeer(peer);
#endif
        char result=peer<=0?'!':ct_exchange(fd,request,live,&report);
        if(fd>=0)close(fd);
        dispatch_async(dispatch_get_main_queue(),^{ done(result,report); });
    });
    [NSWorkspace.sharedWorkspace openApplicationAtURL:url configuration:cfg completionHandler:^(NSRunningApplication * __unused app,NSError *error) {
        ct_send(writer,error?'!':'S');
        close(writer);
    }];
}
static void ct_launch(NSURL *url,char request,CTProgress live,CTResult done) {
    NSString *identifierRule=@"identifier \"local.player.controller-helper\"";
#ifdef CT_LIVE_CHECK
    if(request!='Q') { done('!',nil); return; }
    if([url.lastPathComponent isEqual:@"Query Fixture.app"])
        identifierRule=@"identifier \"local.player.controller-query-fixture\"";
#endif
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        NSData *cert=ct_ownLeaf();
        BOOL valid=cert && ct_signedHelper(url,cert,identifierRule);
        dispatch_async(dispatch_get_main_queue(),^{
            if(!valid)done(cert?'!':'D',nil);
            else ct_open(url,request,live,done,cert,identifierRule);
        });
    });
}

// Both games use the same installed copy. Serialize the final check and
// rename across processes. Never launch a staging copy or follow a link.
#import <sys/file.h>
#import <sys/stat.h>
static inline BOOL ct_place(NSURL *source,NSURL *folder,BOOL (^valid)(NSURL *)) {
    NSFileManager *fm=NSFileManager.defaultManager;
    if(![fm createDirectoryAtURL:folder withIntermediateDirectories:YES
                     attributes:@{NSFilePosixPermissions:@0700} error:nil])return NO;
    int fd=open(folder.fileSystemRepresentation,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    if(fd<0)return NO;
    NSURL *dest=[folder URLByAppendingPathComponent:@"Controller Helper.app"];
    BOOL ok=NO;
    @try {
        if(flock(fd,LOCK_EX))return NO;
        struct stat st;
        BOOL exists=!lstat(dest.fileSystemRepresentation,&st);
        if(exists && !S_ISDIR(st.st_mode))return NO;
        if(!exists && errno!=ENOENT)return NO;
        if(exists && valid(dest))return YES;
        // A different release certificate requires a deliberate migration.
        // Neither game should replace the other game's intact signed helper.
        if(exists && ct_signedHelper(dest,nil,@"identifier \"local.player.controller-helper\""))return NO;
        if(!valid(source))return NO;
        NSURL *stage=[folder URLByAppendingPathComponent:[NSUUID.UUID.UUIDString stringByAppendingString:@".app"]];
        if([fm copyItemAtURL:source toURL:stage error:nil] && valid(stage)) {
            ok=renamex_np(stage.fileSystemRepresentation,dest.fileSystemRepresentation,
                          exists?RENAME_SWAP:RENAME_EXCL)==0;
        }
        // After a swap stage holds only the invalid old bundle.
        [fm removeItemAtURL:stage error:nil];
    } @finally { close(fd); }
    return ok;
}
static inline void ct_sharedLaunch(char request,CTProgress live,CTResult done) {
    NSURL *source=[NSBundle.mainBundle.bundleURL URLByAppendingPathComponent:@"Contents/Helpers/Controller Helper.app"];
    NSURL *root=[NSFileManager.defaultManager URLsForDirectory:NSApplicationSupportDirectory inDomains:NSUserDomainMask].firstObject;
    NSURL *folder=[root URLByAppendingPathComponent:@"Controller Helper" isDirectory:YES];
    NSURL *url=[folder URLByAppendingPathComponent:@"Controller Helper.app"];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        NSData *cert=ct_ownLeaf();
        NSString *rule=@"identifier \"local.player.controller-helper\"";
        BOOL ok=cert && folder && ct_place(source,folder,^BOOL(NSURL *candidate){
            return ct_signedHelper(candidate,cert,rule);
        });
        dispatch_async(dispatch_get_main_queue(),^{
            if(ok)ct_open(url,request,live,done,cert,rule);
            else done(cert?'!':'D',nil);
        });
    });
}
