// nn::ssl certificate contexts (ssl_backend.h): Create, the ID getter, certificate and client identity imports, Destroy. The game sets these up at start even offline;
// nothing here connects anywhere, reaches the keychain or changes the system's trust settings.
#import <Foundation/Foundation.h>
#import <Security/Security.h>
#include "ssl_backend.h"
#include "hle.h"
#include <pthread.h>


@interface DmTlsContext : NSObject {
@public
    pthread_mutex_t lock;
}
@property(nonatomic) uint64_t identifier;
@property(nonatomic) unsigned version;
@property(nonatomic) NSMutableDictionary<NSNumber *, NSArray *> *anchors;
@property(nonatomic) id clientIdentity;
@property(nonatomic) uint64_t clientIdentifier;
@end
@implementation DmTlsContext
- (instancetype)init {
    self = [super init];
    if (self) { pthread_mutex_init(&lock, NULL); _anchors = [NSMutableDictionary new]; }
    return self;
}
- (void)dealloc { pthread_mutex_destroy(&lock); }
@end

static NSMutableDictionary<NSValue *, DmTlsContext *> *contexts;
static pthread_mutex_t registry = PTHREAD_MUTEX_INITIALIZER;
static pthread_once_t once = PTHREAD_ONCE_INIT;
static uint64_t nextIdentifier;
static void initialize_registry(void) { contexts = [NSMutableDictionary new]; }
static NSValue *key(void *object) { return [NSValue valueWithPointer:object]; }

static DmTlsContext *get_context(void *object) {
    pthread_once(&once, initialize_registry);
    dm_host_mutex_lock(&registry);
    DmTlsContext *c = contexts[key(object)];
    pthread_mutex_unlock(&registry);
    return c;
}
uint32_t dm_ssl_finalize(void) { @autoreleasepool {
    pthread_once(&once, initialize_registry);
    dm_host_mutex_lock(&registry);
    [contexts removeAllObjects];
    pthread_mutex_unlock(&registry);
    return 0;
} }

uint32_t dm_ssl_context_create(void *object, unsigned version) { @autoreleasepool {
    if (!object) return DM_SSL_BAD_POINTER;
    // Horizon SslVersion flags: Auto (1), TlsV10 (8), TlsV11 (16), TlsV12 (32), TlsV13 (64) in the low 16 bits; bits 16..31 carry the SDK API version tag
    // (major in 24..31 on SDK 11+, e.g. 0x02000001..0x05000001, plus minor in 16..23 on SDK 20.5+, e.g. 0x05010001). Reject unknown protocol bits and TLS 1.3-only.
    unsigned flags = version & 0xffffu;
    if ((flags & ~(1u | 8u | 16u | 32u | 64u)) || !(flags & (1u | 8u | 16u | 32u))) return DM_SSL_FAIL;
    DmTlsContext *c = [DmTlsContext new];
    if (!c) return DM_SSL_FAIL;
    c.version = flags;
    pthread_once(&once, initialize_registry);
    dm_host_mutex_lock(&registry);
    if (contexts[key(object)] || contexts.count >= 64) { pthread_mutex_unlock(&registry); return DM_SSL_FAIL; }
    c.identifier = ++nextIdentifier;
    contexts[key(object)] = c;
    pthread_mutex_unlock(&registry);
    return 0;
} }

uint32_t dm_ssl_context_destroy(void *object) { @autoreleasepool {
    if (!object) return DM_SSL_BAD_POINTER;
    pthread_once(&once, initialize_registry);
    dm_host_mutex_lock(&registry);
    DmTlsContext *c = contexts[key(object)];
    if (!c) { pthread_mutex_unlock(&registry); return DM_SSL_FAIL; }
    [contexts removeObjectForKey:key(object)];
    pthread_mutex_unlock(&registry);
    return 0;
} }

uint32_t dm_ssl_context_id(void *object, uint64_t *out) { @autoreleasepool {
    if (!out || !object) return DM_SSL_BAD_POINTER;
    // The SDK getter succeeds before Create and after Destroy, with ID 0, without allocating a context.
    DmTlsContext *c = get_context(object);
    *out = c ? c.identifier : 0;
    return 0;
} }

static NSArray *parse_certificates(const void *bytes, unsigned size, int format) {
    if (!bytes || !size || size > 4 * 1024 * 1024 || (format != 1 && format != 2)) return nil;
    NSMutableArray *certificates = [NSMutableArray new];
    if (format == 2) {
        CFDataRef data = CFDataCreate(kCFAllocatorDefault, bytes, size);
        if (!data) return nil;
        SecCertificateRef certificate = SecCertificateCreateWithData(kCFAllocatorDefault, data);
        CFRelease(data);
        if (!certificate) return nil;
        [certificates addObject:CFBridgingRelease(certificate)];
    } else {
        // ISO-8859-1 maps every byte 1:1 so UTF-8 comments outside PEM blocks do not fail parsing.
        NSString *text = [[NSString alloc] initWithBytes:bytes length:size encoding:NSISOLatin1StringEncoding];
        if (!text) return nil;
        NSRange remainder = NSMakeRange(0, text.length);
        while (remainder.length) {
            NSRange start = [text rangeOfString:@"-----BEGIN CERTIFICATE-----" options:0 range:remainder];
            if (start.location == NSNotFound) break;
            NSUInteger p = NSMaxRange(start);
            NSRange end = [text rangeOfString:@"-----END CERTIFICATE-----" options:0 range:NSMakeRange(p, text.length - p)];
            if (end.location == NSNotFound) return nil;
            NSData *data = [[NSData alloc] initWithBase64EncodedString:[text substringWithRange:NSMakeRange(p, end.location - p)]
                                                               options:NSDataBase64DecodingIgnoreUnknownCharacters];
            SecCertificateRef certificate = data ? SecCertificateCreateWithData(kCFAllocatorDefault, (__bridge CFDataRef)data) : NULL;
            if (!certificate) return nil;
            [certificates addObject:CFBridgingRelease(certificate)];
            remainder = NSMakeRange(NSMaxRange(end), text.length - NSMaxRange(end));
        }
    }
    return certificates.count ? certificates : nil;
}

uint32_t dm_ssl_import_server(void *object, uint64_t *id, const void *bytes, unsigned size, int format) { @autoreleasepool {
    if (!object || !id || !bytes) return DM_SSL_BAD_POINTER;
    *id = 0;
    DmTlsContext *c = get_context(object);
    if (!c) return DM_SSL_FAIL;
    NSArray *certificates = parse_certificates(bytes, size, format);
    if (!certificates) return DM_SSL_FAIL;
    dm_host_mutex_lock(&registry);
    uint64_t identifier = ++nextIdentifier;
    pthread_mutex_unlock(&registry);
    dm_host_mutex_lock(&c->lock);
    if (c.anchors.count >= 71) { pthread_mutex_unlock(&c->lock); return DM_SSL_FAIL; }
    c.anchors[@(identifier)] = certificates;
    pthread_mutex_unlock(&c->lock);
    *id = identifier;
    return 0;
} }

uint32_t dm_ssl_remove_pki(void *object, uint64_t identifier) { @autoreleasepool {
    if (!object) return DM_SSL_BAD_POINTER;
    DmTlsContext *c = get_context(object);
    if (!c) return DM_SSL_FAIL;
    dm_host_mutex_lock(&c->lock);
    BOOL found;
    if (c.clientIdentity && c.clientIdentifier == identifier) {
        c.clientIdentity = nil;
        c.clientIdentifier = 0;
        found = YES;
    } else {
        found = c.anchors[@(identifier)] != nil;
        [c.anchors removeObjectForKey:@(identifier)];
    }
    pthread_mutex_unlock(&c->lock);
    return found ? 0 : DM_SSL_FAIL;
} }

uint32_t dm_ssl_import_client(void *object, uint64_t *out, const void *bytes, unsigned size, const char *password, unsigned password_size) { @autoreleasepool {
    if (out) *out = 0;
    if (!object || !bytes || (!password && password_size)) return DM_SSL_BAD_POINTER;
    if (!size || size > 4 * 1024 * 1024 || password_size > 4096) return DM_SSL_FAIL;
    DmTlsContext *c = get_context(object);
    if (!c) return DM_SSL_FAIL;
    NSString *passphrase = password_size ? [[NSString alloc] initWithBytes:password length:password_size encoding:NSASCIIStringEncoding] : @"";
    if (!passphrase) return DM_SSL_FAIL;
    NSData *data = [NSData dataWithBytes:bytes length:size];
    NSDictionary *options = @{(__bridge NSString *)kSecImportExportPassphrase: passphrase,
                              (__bridge NSString *)kSecImportToMemoryOnly: @YES};
    CFArrayRef imported = NULL;
    OSStatus status = SecPKCS12Import((__bridge CFDataRef)data, (__bridge CFDictionaryRef)options, &imported);
    NSArray<NSDictionary *> *items = CFBridgingRelease(imported);
    id identity = nil;
    if (!status) {
        for (NSDictionary *item in items) {
            identity = item[(__bridge NSString *)kSecImportItemIdentity];
            if (identity) break;
        }
    }
    if (!identity) return DM_SSL_FAIL;
    dm_host_mutex_lock(&registry);
    uint64_t identifier = ++nextIdentifier;
    pthread_mutex_unlock(&registry);
    dm_host_mutex_lock(&c->lock);
    if (c.clientIdentity) { pthread_mutex_unlock(&c->lock); return DM_SSL_FAIL; }
    c.clientIdentity = identity;
    c.clientIdentifier = identifier;
    pthread_mutex_unlock(&c->lock);
    if (out) *out = identifier;
    return 0;
} }
