// Finished pipelines only (DM_PSO_FINAL=1): every pipeline the game can use was compiled when the app was built, with its whole state (functions, vertex layout, formats, blending), into Metal 4
// archives, and is taken from there as it is. Nothing is compiled or specialized while the game runs and no Metal compiler is made.
//
// Two things stood between the archives above and that:
//  · A pipeline was a base with open colour state plus a specialization through MTL4Compiler. Here the archive holds the whole pipeline (pso_desc4 with unspec 0).
//  · The fragment shaders declare function constants (border corrections, blending's zero rule, rounding to the target's bits), and giving a function its constants is a compile of its own
//    (newFunctionWithName:constantValues:, also inside an archive lookup). Here each set of constants a pipeline uses is a library of its own, made from the shader's Metal source with the
//    constants written in (tools/bake_shaders.py outside this tree), and the pipelines name that library's plain function: fn_bake.
// The baked libraries are one file, DM_BAKED: "DMBAKED1", u64 count, count x {u64 name hash, u64 offset, u64 size} sorted by hash, then the libraries. A name is <digest of the shader's
// library>.<function>.<constants>: by content, since Metal hands out one function for two libraries with the same bytes, whichever of them was loaded first.
// DM_BAKE_LIST=<file> writes the names asked for and not there, one a line with the constants spelled out: the list bake_shaders.py works from.
// Included by nvn_mtl.m after fn4_of_b.
int g_final = -1;
static int g_pso_hold = -1;
static int pso_hold_on(void) { if (g_pso_hold < 0) { const char *e = getenv("DM_PSO_HOLD"); g_pso_hold = e && !strcmp(e, "1"); } return g_pso_hold; }   // every pipeline of the lists kept from the start (nvn_mtl.m, the prewarm)
static int final_on(void) { if (g_final < 0) { const char *e = getenv("DM_PSO_FINAL"); g_final = e && !strcmp(e, "1"); if (g_final) MLOG("finished pipelines only (DM_PSO_FINAL=1)"); } return g_final; }
typedef struct { uint64_t hash, off, size; } baked_ent;
static struct { const uint8_t *base; size_t len; const baked_ent *e; uint64_t n; dispatch_data_t data; FILE *list; NSMutableSet *listed; NSMutableDictionary *libs; } g_baked;
static os_unfair_lock g_baked_lock = OS_UNFAIR_LOCK_INIT;
static _Atomic uint64_t g_final_miss, g_final_hit, g_final_stood, g_final_left;
static uint64_t baked_hash(const char *s) { uint64_t h = 0xcbf29ce484222325ull; for (; *s; s++) h = (h ^ (uint8_t)*s) * 0x100000001b3ull; return h; }
static void baked_open(void) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        g_baked.libs = [NSMutableDictionary dictionary];
        const char *l = getenv("DM_BAKE_LIST"); if (l && *l) { g_baked.list = fopen(l, "w"); g_baked.listed = [NSMutableSet set]; }
        const char *p = getenv("DM_BAKED"); if (!p || !*p) return;
        int fd = open(p, O_RDONLY); struct stat st; if (fd < 0 || fstat(fd, &st) || st.st_size < 16) { MLOG("[RED] baked shaders: cannot open %s", p); if (fd >= 0) close(fd); return; }
        void *m = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0); close(fd);
        if (m == MAP_FAILED || memcmp(m, "DMBAKED1", 8)) { MLOG("[RED] baked shaders: %s is not such a file", p); return; }
        g_baked.base = m; g_baked.len = (size_t)st.st_size; memcpy(&g_baked.n, g_baked.base + 8, 8); g_baked.e = (const baked_ent *)(const void *)(g_baked.base + 16);
        g_baked.data = dispatch_data_create(m, (size_t)st.st_size, dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{ });   // for the life of the process
        MLOG("baked shaders: %llu in %s", (unsigned long long)g_baked.n, p);
    });
}
// The constants as text, by index: "216=b1,217=u0,221=u2"
static NSString *baked_consts(MTLFunctionConstantValues *cv) {
    NSDictionary<NSNumber *, NSArray *> *m = fc_lookup(cv); if (!m) return nil;
    NSMutableArray *a = [NSMutableArray array];
    for (NSNumber *i in [m.allKeys sortedArrayUsingSelector:@selector(compare:)]) { NSArray *v = m[i]; NSString *t = v[0];
        [a addObject:[NSString stringWithFormat:@"%@=%@%lld", i, [t isEqualToString:@"ConstantBool"] ? @"b" : [t isEqualToString:@"ConstantInt"] ? @"i" : @"u", [v[1] longLongValue]]]; }
    return [a componentsJoinedByString:@","];
}
static id<MTLLibrary> baked_lib(NSString *name) {
    baked_open();
    os_unfair_lock_lock(&g_baked_lock); id<MTLLibrary> lib = g_baked.libs[name]; os_unfair_lock_unlock(&g_baked_lock);
    if (!lib && g_baked.n) {
        uint64_t h = baked_hash(name.UTF8String), lo = 0, hi = g_baked.n; while (lo < hi) { uint64_t mid = (lo + hi) / 2; if (g_baked.e[mid].hash < h) lo = mid + 1; else hi = mid; }
        if (lo < g_baked.n && g_baked.e[lo].hash == h) {
            NSError *e = nil; lib = lib_from_slice(g_baked.data, g_baked.base + g_baked.e[lo].off, (size_t)g_baked.e[lo].off, (size_t)g_baked.e[lo].size, &e);
            if (!lib) MLOG("[RED] baked shaders: %s: %s", name.UTF8String, e.localizedDescription.UTF8String);
            else { lib_mark_file(lib, [name stringByAppendingString:@".metallib"]); os_unfair_lock_lock(&g_baked_lock); if (g_baked.libs[name]) lib = g_baked.libs[name]; else g_baked.libs[name] = lib; os_unfair_lock_unlock(&g_baked_lock); }
        }
    }
    return lib;
}
static void baked_want(NSString *name, const char *file) {   // the name, and a file with that shader's source
    os_unfair_lock_lock(&g_baked_lock); if (![g_baked.listed containsObject:name]) { [g_baked.listed addObject:name]; fprintf(g_baked.list, "%s\t%s\n", name.UTF8String, file); fflush(g_baked.list); } os_unfair_lock_unlock(&g_baked_lock);
}
// A depth-only pipeline: Metal 4 asks for a fragment function wherever something is rasterized
static MTL4FunctionDescriptor *final_nop(void) {
    static MTL4LibraryFunctionDescriptor *d; static dispatch_once_t once;
    dispatch_once(&once, ^{ id<MTLLibrary> l = baked_lib(@"dm_nop.dm_nop.-"); if (l) { d = [MTL4LibraryFunctionDescriptor new]; d.library = l; d.name = @"dm_nop"; } else if (g_baked.list) baked_want(@"dm_nop.dm_nop.-", "dm_nop.metallib"); });
    return d;
}
static char g_baked_tag;
static MTL4FunctionDescriptor *fn_bake(MTL4FunctionDescriptor *fd) {   // fd's function with its constants written in; fd itself when it has none, nil when it is not baked (outside the export)
    if (![fd isKindOfClass:MTL4SpecializedFunctionDescriptor.class]) return fd;
    MTL4FunctionDescriptor *done = objc_getAssociatedObject(fd, &g_baked_tag); if (done) return done;
    baked_open();
    MTL4SpecializedFunctionDescriptor *sd = (MTL4SpecializedFunctionDescriptor *)fd; MTL4LibraryFunctionDescriptor *ld = (MTL4LibraryFunctionDescriptor *)sd.functionDescriptor;
    NSString *file = [ld isKindOfClass:MTL4LibraryFunctionDescriptor.class] && ld.library ? objc_getAssociatedObject(ld.library, &g_lib_file) : nil, *tag = file ? objc_getAssociatedObject(ld.library, &g_lib_tag) : nil, *cs = tag ? baked_consts(sd.constantValues) : nil;
    if (!cs) { static _Atomic int said; if (atomic_fetch_add(&said, 1) < 8) MLOG("[RED] baked shaders: a function with constants has no name (%s)", ld.name.UTF8String); return g_baked.list ? fd : nil; }
    NSString *name = [NSString stringWithFormat:@"%@.%@.%@", tag, ld.name, cs];
    id<MTLLibrary> lib = baked_lib(name);
    if (!lib) {
        if (g_baked.list) { baked_want(name, file.UTF8String); return fd; }
        static _Atomic int said; if (atomic_fetch_add(&said, 1) < 64) MLOG("[RED] baked shaders: %s is not there", name.UTF8String);
        return nil;
    }
    MTL4LibraryFunctionDescriptor *n = [MTL4LibraryFunctionDescriptor new]; n.library = lib; n.name = ld.name;
    // The preparing threads share the descriptors: the first answer stays for good (a second one in its place would free it under a thread that has just read it: a crash at launch, about one in a hundred), and reading it keeps it
    os_unfair_lock_lock(&g_baked_lock); done = objc_getAssociatedObject(fd, &g_baked_tag); if (!done) objc_setAssociatedObject(fd, &g_baked_tag, done = n, OBJC_ASSOCIATION_RETAIN); os_unfair_lock_unlock(&g_baked_lock);
    return done;
}
// Where a Metal compiler would be (g_comp4): with DM_PSO_FINAL=1 none is made. This stands in for it, refuses every request, and says which: a request is a fault to find
@interface NoCompiler : NSObject @end
static _Atomic uint64_t g_final_refused;
@implementation NoCompiler
- (NSMethodSignature *)methodSignatureForSelector:(SEL)s {
    struct objc_method_description m = protocol_getMethodDescription(@protocol(MTL4Compiler), s, YES, YES); if (!m.types) m = protocol_getMethodDescription(@protocol(MTL4Compiler), s, NO, YES);
    return m.types ? [NSMethodSignature signatureWithObjCTypes:m.types] : [super methodSignatureForSelector:s];
}
- (void)forwardInvocation:(NSInvocation *)v {
    uint64_t n = ++g_final_refused; NSString *sel = NSStringFromSelector(v.selector); if (n <= 64) MLOG("[RED] a compile was asked for and refused (%llu): %s", (unsigned long long)n, sel.UTF8String);
    if ([sel hasSuffix:@"error:"]) { NSError *__autoreleasing *e = NULL; [v getArgument:&e atIndex:(NSInteger)v.methodSignature.numberOfArguments - 1];
        if (e) *e = [NSError errorWithDomain:@"nxnative.NVN.Pipeline" code:4 userInfo:@{NSLocalizedDescriptionKey: @"finished pipelines only: nothing is compiled"}]; }
    if (v.methodSignature.methodReturnLength == sizeof(void *)) { void *none = NULL; [v setReturnValue:&none]; }
}
@end
static void final_say(const char *when) {   // the count a judge reads
    if (g_final > 0) MLOG("finished pipelines %s: %llu taken from the archives, %llu not there; missing at a draw: %llu (a stand-in drew %llu, %llu left out); %llu compiles refused; the player's own: %d taken, %d not there", when, (unsigned long long)g_final_hit, (unsigned long long)g_final_miss,
        (unsigned long long)(g_final_stood + g_final_left), (unsigned long long)g_final_stood, (unsigned long long)g_final_left, (unsigned long long)g_final_refused, atomic_load(&g_hp_hit), atomic_load(&g_hp_miss));
}

// DM_COMPILE_SPY=1 (test runs): every request that reaches Metal's compiler (its own class MTLCompiler, which every way of making a function, a library or a pipeline goes through) is counted and logged
// with the calls that led to it. Only the test switch touches that class
#include <execinfo.h>
#include <objc/runtime.h>
static _Atomic int g_spy_n;
static __thread char t_copy[420];   // the copy being encoded on this thread, for the helper it may need
static int tex_say(char *o, size_t n, id<MTLTexture> t, NSUInteger level) { return snprintf(o, n, "fmt %lu type %lu %lux%lux%lu mips %lu level %lu layers %lu samples %lu usage %lu storage %lu", (unsigned long)t.pixelFormat, (unsigned long)t.textureType,
    (unsigned long)t.width, (unsigned long)t.height, (unsigned long)t.depth, (unsigned long)t.mipmapLevelCount, (unsigned long)level, (unsigned long)t.arrayLength, (unsigned long)t.sampleCount, (unsigned long)t.usage, (unsigned long)t.storageMode); }
static void spy_say(const char *what) {
    int n = atomic_fetch_add(&g_spy_n, 1) + 1; if (n > 400 && !atomic_load(&g_cur_frame)) return;
    void *a[40]; int k = backtrace(a, 40); char **s = backtrace_symbols(a, k), line[1800]; int at = 0;
    for (int i = 2; s && i < k && at < 1500; i++) {   // the first call of ours and what lies between, by name
        char *q = s[i]; for (int c = 0; *q && c < 3; ) { while (*q == ' ') q++; while (*q && *q != ' ') q++; c++; } while (*q == ' ') q++;
        at += snprintf(line + at, sizeof line - (size_t)at, " < %.70s", q);
    }
    free(s); line[at] = 0;
    MLOG("[compiler] request %d (%s) at %.2f s, frame %llu:%s", n, what, (double)(now_ns() - g_bp_t0) / 1e9, (unsigned long long)atomic_load(&g_cur_frame), line);
    if (t_copy[0] && (strstr(line, "Blit") || strstr(line, "EndOfTile") || strstr(line, "BackgroundObj") || strstr(line, "RenderContext"))) MLOG("[compiler] for the copy %s", t_copy);
}
typedef void (*b2t_f)(id, SEL, id, NSUInteger, NSUInteger, NSUInteger, MTLSize, id, NSUInteger, NSUInteger, MTLOrigin); typedef void (*b2to_f)(id, SEL, id, NSUInteger, NSUInteger, NSUInteger, MTLSize, id, NSUInteger, NSUInteger, MTLOrigin, NSUInteger);
typedef void (*t2b_f)(id, SEL, id, NSUInteger, NSUInteger, MTLOrigin, MTLSize, id, NSUInteger, NSUInteger, NSUInteger); typedef void (*t2bo_f)(id, SEL, id, NSUInteger, NSUInteger, MTLOrigin, MTLSize, id, NSUInteger, NSUInteger, NSUInteger, NSUInteger);
typedef void (*t2t_f)(id, SEL, id, NSUInteger, NSUInteger, MTLOrigin, MTLSize, id, NSUInteger, NSUInteger, MTLOrigin); typedef void (*t2ts_f)(id, SEL, id, NSUInteger, NSUInteger, id, NSUInteger, NSUInteger, NSUInteger, NSUInteger);
static b2t_f b2t_was[2]; static b2to_f b2to_was[2]; static t2b_f t2b_was[2]; static t2bo_f t2bo_was[2]; static t2t_f t2t_was[2]; static t2ts_f t2ts_was[2]; static Class g_enc_cls[2];
#define ENC (g_enc_cls[1] && [o isKindOfClass:g_enc_cls[1]])
static void b2t_say(id<MTLTexture> t, NSUInteger level, MTLSize z, NSUInteger bpr, NSUInteger off, NSUInteger opt) { int n = snprintf(t_copy, sizeof t_copy, "b2t size %lux%lux%lu bpr %lu off %lu opt %lu dst ", z.width, z.height, z.depth, bpr, off & 255, opt); tex_say(t_copy + n, sizeof t_copy - (size_t)n, t, level); }
static void t2b_say(id<MTLTexture> t, NSUInteger level, MTLSize z, NSUInteger bpr, NSUInteger off, NSUInteger opt) { int n = snprintf(t_copy, sizeof t_copy, "t2b size %lux%lux%lu bpr %lu off %lu opt %lu src ", z.width, z.height, z.depth, bpr, off & 255, opt); tex_say(t_copy + n, sizeof t_copy - (size_t)n, t, level); }
static void t2t_say(id<MTLTexture> a, NSUInteger la, id<MTLTexture> b, NSUInteger lb, MTLSize z, const char *k) { int n = snprintf(t_copy, sizeof t_copy, "%s size %lux%lux%lu src ", k, z.width, z.height, z.depth); n += tex_say(t_copy + n, sizeof t_copy - (size_t)n, a, la); n += snprintf(t_copy + n, sizeof t_copy - (size_t)n, " dst "); tex_say(t_copy + n, sizeof t_copy - (size_t)n, b, lb); }
static void s_b2t(id o, SEL c, id b, NSUInteger off, NSUInteger r, NSUInteger im, MTLSize z, id t, NSUInteger sl, NSUInteger lv, MTLOrigin g) { b2t_say(t, lv, z, r, off, 0); b2t_was[ENC](o, c, b, off, r, im, z, t, sl, lv, g); t_copy[0] = 0; }
static void s_b2to(id o, SEL c, id b, NSUInteger off, NSUInteger r, NSUInteger im, MTLSize z, id t, NSUInteger sl, NSUInteger lv, MTLOrigin g, NSUInteger p) { b2t_say(t, lv, z, r, off, p); b2to_was[ENC](o, c, b, off, r, im, z, t, sl, lv, g, p); t_copy[0] = 0; }
static void s_t2b(id o, SEL c, id t, NSUInteger sl, NSUInteger lv, MTLOrigin g, MTLSize z, id b, NSUInteger off, NSUInteger r, NSUInteger im) { t2b_say(t, lv, z, r, off, 0); t2b_was[ENC](o, c, t, sl, lv, g, z, b, off, r, im); t_copy[0] = 0; }
static void s_t2bo(id o, SEL c, id t, NSUInteger sl, NSUInteger lv, MTLOrigin g, MTLSize z, id b, NSUInteger off, NSUInteger r, NSUInteger im, NSUInteger p) { t2b_say(t, lv, z, r, off, p); t2bo_was[ENC](o, c, t, sl, lv, g, z, b, off, r, im, p); t_copy[0] = 0; }
static void s_t2t(id o, SEL c, id t, NSUInteger sl, NSUInteger lv, MTLOrigin g, MTLSize z, id u, NSUInteger s2, NSUInteger l2, MTLOrigin g2) { t2t_say(t, lv, u, l2, z, "t2t"); t2t_was[ENC](o, c, t, sl, lv, g, z, u, s2, l2, g2); t_copy[0] = 0; }
static void s_t2ts(id o, SEL c, id t, NSUInteger sl, NSUInteger lv, id u, NSUInteger s2, NSUInteger l2, NSUInteger ns, NSUInteger nl) { t2t_say(t, lv, u, l2, MTLSizeMake(ns, nl, 0), "t2tslices"); t2ts_was[ENC](o, c, t, sl, lv, u, s2, l2, ns, nl); t_copy[0] = 0; }
// every way of making a library, once the first picture is out
typedef uintptr_t (*lib_f)(id, SEL, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);
static lib_f lib_was[12]; static const char *lib_sel[12] = {"newLibraryWithSource:options:error:", "newLibraryWithSource:options:completionHandler:", "newLibraryWithData:error:", "newLibraryWithFile:error:", "newLibraryWithURL:error:", "newLibraryWithDAG:functions:error:",
    "newLibraryWithDescriptor:error:", "newLibraryWithStitchedDescriptor:error:", "newLibraryWithFunctionArray:error:", "newDefaultLibrary", "newDefaultLibraryWithBundle:error:", "newLibraryWithSource:options:compilerTask:error:"};
static __thread int t_lib;
static uintptr_t lib_any(int i, id o, SEL c, uintptr_t x, uintptr_t y, uintptr_t z, uintptr_t u, uintptr_t v) {
    if (!lib_was[i]) return 0;
    uint64_t t = now_ns(); t_lib++; uintptr_t r = lib_was[i](o, c, x, y, z, u, v); t_lib--; if (t_lib || !atomic_load(&g_cur_frame)) return r;
    MLOG("[compiler] a library was made while the game runs, %s, %.2f ms:", lib_sel[i], (now_ns() - t) / 1e6); spy_say("library made"); return r;
}
static uintptr_t lib_0(id o, SEL c, uintptr_t x, uintptr_t y, uintptr_t z, uintptr_t u, uintptr_t v) { return lib_any(0, o, c, x, y, z, u, v); }
static uintptr_t lib_1(id o, SEL c, uintptr_t x, uintptr_t y, uintptr_t z, uintptr_t u, uintptr_t v) { return lib_any(1, o, c, x, y, z, u, v); }
static uintptr_t lib_2(id o, SEL c, uintptr_t x, uintptr_t y, uintptr_t z, uintptr_t u, uintptr_t v) { return lib_any(2, o, c, x, y, z, u, v); }
static uintptr_t lib_3(id o, SEL c, uintptr_t x, uintptr_t y, uintptr_t z, uintptr_t u, uintptr_t v) { return lib_any(3, o, c, x, y, z, u, v); }
static uintptr_t lib_4(id o, SEL c, uintptr_t x, uintptr_t y, uintptr_t z, uintptr_t u, uintptr_t v) { return lib_any(4, o, c, x, y, z, u, v); }
static uintptr_t lib_5(id o, SEL c, uintptr_t x, uintptr_t y, uintptr_t z, uintptr_t u, uintptr_t v) { return lib_any(5, o, c, x, y, z, u, v); }
static uintptr_t lib_6(id o, SEL c, uintptr_t x, uintptr_t y, uintptr_t z, uintptr_t u, uintptr_t v) { return lib_any(6, o, c, x, y, z, u, v); }
static uintptr_t lib_7(id o, SEL c, uintptr_t x, uintptr_t y, uintptr_t z, uintptr_t u, uintptr_t v) { return lib_any(7, o, c, x, y, z, u, v); }
static uintptr_t lib_8(id o, SEL c, uintptr_t x, uintptr_t y, uintptr_t z, uintptr_t u, uintptr_t v) { return lib_any(8, o, c, x, y, z, u, v); }
static uintptr_t lib_9(id o, SEL c, uintptr_t x, uintptr_t y, uintptr_t z, uintptr_t u, uintptr_t v) { return lib_any(9, o, c, x, y, z, u, v); }
static uintptr_t lib_10(id o, SEL c, uintptr_t x, uintptr_t y, uintptr_t z, uintptr_t u, uintptr_t v) { return lib_any(10, o, c, x, y, z, u, v); }
static uintptr_t lib_11(id o, SEL c, uintptr_t x, uintptr_t y, uintptr_t z, uintptr_t u, uintptr_t v) { return lib_any(11, o, c, x, y, z, u, v); }
// every kind of drawing pass, said once: what macOS's helpers for its beginning and end can depend on
static uintptr_t (*pass_was)(id, SEL, uintptr_t, uintptr_t); static uintptr_t (*pass3_was)(id, SEL, uintptr_t, uintptr_t);
static NSMutableSet *g_pass_kinds; static os_unfair_lock g_pass_lock = OS_UNFAIR_LOCK_INIT;
// After n characters of t_copy; what does not fit is left off (snprintf counts it all the same, and the next one would then have written past the end)
__attribute__((format(printf, 2, 3))) static int pass_add(int n, const char *f, ...) {
    const int cap = sizeof t_copy; if (n >= cap - 1) return cap - 1;
    va_list a; va_start(a, f); int w = vsnprintf(t_copy + n, (size_t)(cap - n), f, a); va_end(a); return w < 0 ? n : n + w >= cap ? cap - 1 : n + w;
}
static void pass_say(id dd) {
    MTL4RenderPassDescriptor *d = dd; int n = 0; t_copy[0] = 0;
    for (int i = 0; i < 8; i++) { MTLRenderPassColorAttachmentDescriptor *c = d.colorAttachments[i]; if (c.texture) n = pass_add(n, "c%d fmt %lu l%lu s%lu%s u%lu; ", i, (unsigned long)c.texture.pixelFormat, (unsigned long)c.loadAction, (unsigned long)c.storeAction, c.resolveTexture ? " resolve" : "", (unsigned long)c.texture.usage); }
    if (d.depthAttachment.texture) n = pass_add(n, "z fmt %lu l%lu s%lu; ", (unsigned long)d.depthAttachment.texture.pixelFormat, (unsigned long)d.depthAttachment.loadAction, (unsigned long)d.depthAttachment.storeAction);
    if (d.stencilAttachment.texture) n = pass_add(n, "s fmt %lu l%lu s%lu; ", (unsigned long)d.stencilAttachment.texture.pixelFormat, (unsigned long)d.stencilAttachment.loadAction, (unsigned long)d.stencilAttachment.storeAction);
    id<MTLTexture> t = d.colorAttachments[0].texture ?: d.depthAttachment.texture;
    pass_add(n, "samples %lu array %lu", (unsigned long)t.sampleCount, (unsigned long)d.renderTargetArrayLength);
    NSString *k = @(t_copy); os_unfair_lock_lock(&g_pass_lock); if (!g_pass_kinds) g_pass_kinds = [NSMutableSet set]; int fresh = ![g_pass_kinds containsObject:k]; if (fresh) [g_pass_kinds addObject:k]; os_unfair_lock_unlock(&g_pass_lock);
    if (fresh) MLOG("[compiler] a new kind of pass, frame %llu, %lux%lu: %s", (unsigned long long)atomic_load(&g_cur_frame), (unsigned long)t.width, (unsigned long)t.height, t_copy);
}
static uintptr_t s_pass(id o, SEL c, uintptr_t d, uintptr_t x) { pass_say((__bridge id)(void *)d); return pass_was(o, c, d, x); }
static uintptr_t s_pass3(id o, SEL c, uintptr_t d, uintptr_t x) { pass_say((__bridge id)(void *)d); return pass3_was(o, c, d, x); }
static void pass_spy(void) {
    id<MTL4CommandBuffer> cb = [g_dev newCommandBuffer]; Class k = object_getClass(cb); Method m = class_getInstanceMethod(k, @selector(renderCommandEncoderWithDescriptor:)); int n = 0;
    if (m) { pass_was = (void *)method_getImplementation(m); class_replaceMethod(k, @selector(renderCommandEncoderWithDescriptor:), (IMP)s_pass, method_getTypeEncoding(m)); n++; }
    m = class_getInstanceMethod(k, @selector(renderCommandEncoderWithDescriptor:options:));
    if (m) { pass3_was = (void *)method_getImplementation(m); class_replaceMethod(k, @selector(renderCommandEncoderWithDescriptor:options:), (IMP)s_pass3, method_getTypeEncoding(m)); n++; }
    MLOG("[compiler] watching passes of %s (%d)", class_getName(k), n);
}
static void lib_spy(void) {
    IMP f[12] = {(IMP)lib_0, (IMP)lib_1, (IMP)lib_2, (IMP)lib_3, (IMP)lib_4, (IMP)lib_5, (IMP)lib_6, (IMP)lib_7, (IMP)lib_8, (IMP)lib_9, (IMP)lib_10, (IMP)lib_11}; int n = 0; Class k = object_getClass(g_dev);
    for (int i = 0; i < 12; i++) { SEL q = sel_registerName(lib_sel[i]); Method m = class_getInstanceMethod(k, q); if (!m) continue; lib_was[i] = (lib_f)method_getImplementation(m); class_replaceMethod(k, q, f[i], method_getTypeEncoding(m)); n++; }
    MLOG("[compiler] watching %d ways of making a library", n);
}
static void copy_spy(void) {
    const char *cls[2] = {"AGXG17XFamilyComputeContext_mtlnext", "AGXG17XFamilyBlitContext"}; int n = 0;   // the names of one GPU family: on another nothing is watched
    for (int i = 0; i < 2; i++) { Class k = objc_getClass(cls[i]); if (!k) continue; g_enc_cls[i] = k;
        struct { const char *sel; IMP imp; void *was; } h[] = {
            {"copyFromBuffer:sourceOffset:sourceBytesPerRow:sourceBytesPerImage:sourceSize:toTexture:destinationSlice:destinationLevel:destinationOrigin:", (IMP)s_b2t, &b2t_was[i]},
            {"copyFromBuffer:sourceOffset:sourceBytesPerRow:sourceBytesPerImage:sourceSize:toTexture:destinationSlice:destinationLevel:destinationOrigin:options:", (IMP)s_b2to, &b2to_was[i]},
            {"copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:toBuffer:destinationOffset:destinationBytesPerRow:destinationBytesPerImage:", (IMP)s_t2b, &t2b_was[i]},
            {"copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:toBuffer:destinationOffset:destinationBytesPerRow:destinationBytesPerImage:options:", (IMP)s_t2bo, &t2bo_was[i]},
            {"copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:toTexture:destinationSlice:destinationLevel:destinationOrigin:", (IMP)s_t2t, &t2t_was[i]},
            {"copyFromTexture:sourceSlice:sourceLevel:toTexture:destinationSlice:destinationLevel:sliceCount:levelCount:", (IMP)s_t2ts, &t2ts_was[i]}};
        for (unsigned j = 0; j < sizeof h / sizeof *h; j++) { Method m = class_getInstanceMethod(k, sel_registerName(h[j].sel)); if (!m) continue; *(IMP *)h[j].was = method_getImplementation(m); class_replaceMethod(k, sel_registerName(h[j].sel), h[j].imp, method_getTypeEncoding(m)); n++; } }
    MLOG("[compiler] watching %d kinds of copies", n);
}
// the time from a request until its answer: the handler, whatever its arguments, is wrapped
extern const char *_Block_signature(void *);
static uintptr_t spy_answer(uintptr_t h, const char *what) {
    if (!h) return h; static _Atomic int said; if (atomic_fetch_add(&said, 1) < 3) MLOG("[compiler] the answer comes to %s", _Block_signature((void *)h));
    uint64_t t = now_ns(); uint64_t from = pthread_mach_thread_np(pthread_self()); __strong id keep = [(__bridge id)(void *)h copy];
    void (^w)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t) = ^(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d, uintptr_t e, uintptr_t f) {
        MLOG("[compiler] answered after %.2f ms on %s, frame %llu: %s, %llu bytes?", (now_ns() - t) / 1e6, pthread_mach_thread_np(pthread_self()) == from ? "the same thread" : "another thread", (unsigned long long)atomic_load(&g_cur_frame), what, (unsigned long long)b);
        ((void (^)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))keep)(a, b, c, d, e, f); };
    return (uintptr_t)(__bridge_retained void *)[w copy];
}
#define SPY(name, what, HANDLER) static uintptr_t (*name##_was)(id, SEL, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t); \
    static uintptr_t name(id o, SEL c, uintptr_t x, uintptr_t y, uintptr_t z, uintptr_t u, uintptr_t v, uintptr_t w) { spy_say(what); if (HANDLER) HANDLER = spy_answer(HANDLER, what); uint64_t t = now_ns(); uintptr_t r = name##_was(o, c, x, y, z, u, v, w); if (now_ns() - t > 1000000) MLOG("[compiler] that request held its caller up for %.2f ms", (now_ns() - t) / 1e6); return r; }
SPY(spy_fn, "function", w) SPY(spy_lib, "library", z) SPY(spy_builtin, "macOS's own helper", z) SPY(spy_stateless, "back end", w) SPY(spy_stateless2, "function, new way", u)
static void compile_spy(void) {
    const char *e = getenv("DM_COMPILE_SPY"); if (!e || !atoi(e)) return;
    Class k = NSClassFromString(@"MTLCompiler"); int n = 0;
    struct { const char *sel; IMP imp; void *was; } h[] = {
        {"compileFunctionRequestInternal:frameworkLinking:linkDataSize:reflectionOnly:compilerTask:completionHandler:", (IMP)spy_fn, &spy_fn_was}, {"compileLibraryRequest:compilerTask:completionHandler:", (IMP)spy_lib, &spy_lib_was},
        {"compileBuiltinRequestInternal:compilerTask:completionHandler:", (IMP)spy_builtin, &spy_builtin_was}, {"statelessBackendCompileRequestInternal:sync:compilerHash:reflectionOnly:compilerTask:completionHandler:", (IMP)spy_stateless, &spy_stateless_was},
        {"compileStatelessFunctionRequest:reflectionOnly:compilerTask:completionHandler:", (IMP)spy_stateless2, &spy_stateless2_was}};
    for (unsigned i = 0; i < sizeof h / sizeof *h; i++) { Method m = class_getInstanceMethod(k, sel_registerName(h[i].sel)); if (!m) continue; *(IMP *)h[i].was = method_getImplementation(m); method_setImplementation(m, h[i].imp); n++; }
    MLOG("[compiler] watching %d of %d ways into Metal's compiler", n, (int)(sizeof h / sizeof *h)); copy_spy(); lib_spy(); pass_spy();
}
