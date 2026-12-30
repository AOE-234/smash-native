// Validate both bundles directly. No certificate or requirement text ever
// leaves this process. The running client uses the very same leaf check.
#import "channel.h"

static NSData *verified(NSString *path,NSString *identifier) {
    SecStaticCodeRef code=NULL;
    SecRequirementRef rule=NULL,designated=NULL;
    CFStringRef raw=NULL;
    NSData *leaf=nil;
    NSURL *url=[NSURL fileURLWithPath:path];
    NSString *required=[NSString stringWithFormat:@"anchor apple generic and identifier \"%@\"",identifier];
    if(SecStaticCodeCreateWithPath((__bridge CFURLRef)url,0,&code)==errSecSuccess &&
       SecRequirementCreateWithString((__bridge CFStringRef)required,0,&rule)==errSecSuccess &&
       SecStaticCodeCheckValidity(code,kSecCSStrictValidate|kSecCSCheckNestedCode|kSecCSCheckAllArchitectures,rule)==errSecSuccess &&
       SecCodeCopyDesignatedRequirement(code,0,&designated)==errSecSuccess &&
       SecRequirementCopyString(designated,0,&raw)==errSecSuccess) {
        NSString *dr=(__bridge NSString *)raw;
        if([dr containsString:[NSString stringWithFormat:@"identifier \"%@\"",identifier]] &&
           [dr containsString:@"certificate"] && ![dr containsString:@"cdhash"])leaf=ct_leaf(code);
    }
    if(raw)CFRelease(raw);
    if(designated)CFRelease(designated);
    if(rule)CFRelease(rule);
    if(code)CFRelease(code);
    return leaf;
}
int main(int argc,const char **argv) {
    @autoreleasepool {
        if(argc!=4)return 2;
        NSData *helper=verified(@(argv[2]),CT_HELPER_ID);
        return helper && [helper isEqual:verified(@(argv[1]),@(argv[3]))]?0:1;
    }
}
