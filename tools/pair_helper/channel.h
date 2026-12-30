// One connection over a private, short-lived Unix socket. No network listener,
// command line device name, reusable access token or persistent registration.
#pragma once
#import <Foundation/Foundation.h>
#import <Security/Security.h>
#import <sys/socket.h>
#import <arpa/inet.h>
#import <sys/un.h>
#import <poll.h>
#import <unistd.h>
#import <fcntl.h>
#if defined(CT_PRODUCT_BUILD) && (defined(CT_QUERY_FIXTURE) || defined(CT_LIVE_CHECK))
#error The signed apps cannot include live-check code.
#endif
#define CT_HELPER_ID @"local.player.controller-helper"
#define CT_TEST_ID @"local.player.controller-test"
#define CT_SOCKET "/private/tmp/ct-XXXXXX"
static inline BOOL ct_scopedAccess(void) {
    if(@available(macOS 27.3,*))return YES;
    return NO;
}
// Q is always silent. A is emitted only after the setup button was pressed.
static inline BOOL ct_shouldPrompt(char request,BOOL trusted) {
    return request=='A' && !trusted;
}
static inline BOOL ct_canConfirm(char request,char reply,BOOL armed,BOOL confirmed) {
    return request=='X' && !confirmed && (armed ? reply=='?' : reply=='R');
}
enum { CTSetupSeconds=300 };
// The two process lists can lag the transfer to BluetoothUIServer. This
// grace period is for watching only, never for authorizing a press.
typedef struct { BOOL away; double since; } CTFocus;
static inline BOOL ct_keepWatching(CTFocus *focus,pid_t caller,pid_t front,BOOL bluetooth,double now) {
    if(front<=0 || front==caller || bluetooth) { focus->away=NO; return YES; }
    if(!focus->away) { focus->away=YES; focus->since=now; }
    return now-focus->since<1;
}
static BOOL ct_ready(int fd,int ms) {
    struct pollfd p={fd,POLLIN,0};
    return poll(&p,1,ms)==1 && (p.revents&POLLIN);
}
static BOOL ct_send(int fd,char byte) {
    return send(fd,&byte,1,MSG_NOSIGNAL|MSG_DONTWAIT)==1;
}
static char ct_read(int fd,int ms) {
    char b=0;
    return ct_ready(fd,ms) && recv(fd,&b,1,MSG_DONTWAIT)==1 ? b : 0;
}
static OSStatus ct_validation(NSDictionary *attributes,NSString *requirement) {
    SecRequirementRef rule=NULL;
    SecCodeRef guest=NULL;
    OSStatus result=SecRequirementCreateWithString((__bridge CFStringRef)requirement,kSecCSDefaultFlags,&rule);
    if(!result)result=SecCodeCopyGuestWithAttributes(NULL,(__bridge CFDictionaryRef)attributes,kSecCSDefaultFlags,&guest);
    if(!result)result=SecCodeCheckValidity(guest,kSecCSStrictValidate,rule);
    if(rule)CFRelease(rule);
    if(guest)CFRelease(guest);
    return result;
}
static BOOL ct_valid(NSDictionary *attributes,NSString *requirement) {
    return ct_validation(attributes,requirement)==errSecSuccess;
}
#define CT_CALLERS @"(identifier \"local.player.controller-test\" or identifier \"local.player.smash\" or identifier \"native.halo.app\")"
static NSData *ct_leaf(SecStaticCodeRef code) {
    CFDictionaryRef raw=NULL;
    if(!code || SecCodeCopySigningInformation(code,kSecCSSigningInformation,&raw)!=errSecSuccess)return nil;
    NSDictionary *info=CFBridgingRelease(raw);
    NSArray *chain=info[(__bridge NSString *)kSecCodeInfoCertificates];
    unsigned flags=[info[(__bridge NSString *)kSecCodeInfoFlags] unsignedIntValue];
    if((flags&kSecCodeSignatureAdhoc) || !(flags&kSecCodeSignatureRuntime) || !chain.count)return nil;
    return CFBridgingRelease(SecCertificateCopyData((__bridge SecCertificateRef)chain.firstObject));
}
static NSData *ct_ownLeaf(void) {
    SecCodeRef selfCode=NULL;
    if(SecCodeCopySelf(kSecCSDefaultFlags,&selfCode)!=errSecSuccess)return nil;
    NSData *cert=ct_leaf((SecStaticCodeRef)selfCode);
    CFRelease(selfCode); return cert;
}
static pid_t ct_peer(int fd,NSString *identifierRule,NSData *cert) {
    audit_token_t token={0};
    socklen_t n=sizeof(token);
    if(!cert || getsockopt(fd,SOL_LOCAL,LOCAL_PEERTOKEN,&token,&n) || n!=sizeof(token))return -1;
    NSData *data=[NSData dataWithBytes:&token length:n];
    NSDictionary *attrs=@{(__bridge NSString *)kSecGuestAttributeAudit:data};
    NSString *rule=[@"anchor apple generic and " stringByAppendingString:identifierRule];
    if(!ct_valid(attrs,rule))return -1;
    SecCodeRef code=NULL;
    if(SecCodeCopyGuestWithAttributes(NULL,(__bridge CFDictionaryRef)attrs,kSecCSDefaultFlags,&code)!=errSecSuccess)return -1;
    BOOL same=[cert isEqual:ct_leaf((SecStaticCodeRef)code)];
    CFRelease(code);
    pid_t pid=0; n=sizeof(pid);
    if(!same || getsockopt(fd,SOL_LOCAL,LOCAL_PEERPID,&pid,&n) || n!=sizeof(pid))return -1;
    return pid;
}

// Bounded, length-prefixed redacted diagnostics before the final status byte.
static inline BOOL ct_writeReport(int fd,NSString *report) {
    NSData *bytes=[report dataUsingEncoding:NSUTF8StringEncoding];
    if(!bytes.length || bytes.length>30000)return NO;
    uint16_t n=htons((uint16_t)bytes.length);
    if(!ct_send(fd,'L') || send(fd,&n,sizeof(n),MSG_NOSIGNAL)!=sizeof(n))return NO;
    const char *p=bytes.bytes;
    for(size_t left=bytes.length;left;) {
        ssize_t k=send(fd,p,left,MSG_NOSIGNAL);
        if(k<=0)return NO;
        left-=k; p+=k;
    }
    return YES;
}
static inline NSString *ct_readReport(int fd) {
    uint16_t length=0;
    struct timeval timeout={.tv_sec=1};
    if(setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout)) ||
       recv(fd,&length,sizeof(length),MSG_WAITALL)!=sizeof(length))return nil;
    NSUInteger n=ntohs(length);
    if(!n || n>30000)return nil;
    NSMutableData *bytes=[NSMutableData dataWithLength:n];
    if(recv(fd,bytes.mutableBytes,n,MSG_WAITALL)!=(ssize_t)n)return nil;
    return [[NSString alloc] initWithData:bytes encoding:NSUTF8StringEncoding];
}
