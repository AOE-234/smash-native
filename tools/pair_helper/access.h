// Only the helper calls AX. On 27.3 a general trust result can mean access
// to a completely different app. Never fall back to that check on a new OS.
#pragma once
#import "channel.h"
#import "target.h"
#import <dlfcn.h>
static inline NSString *ct_targetKey(void) {
    CFStringRef const *key=dlsym(RTLD_DEFAULT,"kAXTrustedCheckOptionTargetBundleIdentifier");
    return key?(__bridge NSString *)*key:nil;
}
static inline NSString *ct_allApplications(void) {
    CFStringRef const *value=dlsym(RTLD_DEFAULT,"kAXTrustedCheckTargetAllApplications");
    return value?(__bridge NSString *)*value:nil;
}
typedef BOOL (^CTAccessCheck)(NSDictionary *options);
static inline char ct_access(char request,BOOL scoped,NSString *targetKey,NSString *promptKey,
                             CTAccessCheck check,BOOL (^legacyWait)(void)) {
    if(scoped && !targetKey)return '!';
    NSDictionary *silent=scoped?@{targetKey:BT_ID}:@{};
    BOOL allowed=check(silent);
    // Only classify a positive answer. Never add a prompt to this query or
    // use it in place of the BluetoothUIServer check before a press.
    if(allowed && scoped && request!='X') {
        NSString *all=ct_allApplications();
        if(all)return check(@{targetKey:all})?'H':'B';
    }
    if(!ct_shouldPrompt(request,allowed))return allowed?'Y':'N';
    NSMutableDictionary *ask=[silent mutableCopy];
    ask[promptKey]=@YES;
    allowed=check(ask);
    // The request is asynchronous. Even if a short grant comes through,
    // show how to choose Always. Only legacy systems wait for a reply.
    if(scoped)return 'G';
    while(!allowed && legacyWait())allowed=check(silent);
    return allowed?'Y':'N';
}
