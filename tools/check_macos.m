// tools/check_macos.m: does macOS, as it is now, still take the app's finished graphics? (tools/check_macos.sh compiles and runs it.) No game, no window; nothing is drawn or changed.
// 1. every pipeline archive in the folder opens (macOS refuses one made for another big version, or another chip, here); 2. from player.bin, which opens even when macOS no longer takes what is in it, every one of
// the player's own kernels is fetched, with "not there" as a failure and never a compile; 3. so is the pipeline that draws to the screen; 4. a thread's own slots are where the game's rewritten code reads them
// Exit code: 0 all of it; 1 macOS refuses the graphics; 2 it could not be looked at (no chip, files missing or not to be read); 3 the graphics are well, the slots are not (loader.c would stop the game as it starts)
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <mach/mach_vm.h>
#import <pthread.h>
#import <stdatomic.h>
#import "host_msl.h"
static pthread_key_t g_key; static atomic_int g_here, g_bad;   // four threads at once are on four processors: up to macOS 11 the low three bits held the processor's number, which is 0 on some
static void *slots(void *a) {
    pthread_setspecific(g_key, (void *)0x1234); atomic_fetch_add(&g_here, 1); for (CFAbsoluteTime t = CFAbsoluteTimeGetCurrent(); atomic_load(&g_here) < 4 && CFAbsoluteTimeGetCurrent() - t < 0.005;) {}
    uint64_t base, v = 0; __asm__ volatile("mrs %0, tpidrro_el0" : "=r"(base)); mach_vm_size_t n = 0;   // (read by the kernel: a place that is no longer there is an answer, not a crash)
    if ((base & 7) || mach_vm_read_overwrite(mach_task_self(), base + 8 * g_key, 8, (mach_vm_address_t)&v, &n) != KERN_SUCCESS || v != 0x1234) atomic_store(&g_bad, 1);
    return NULL;
}
int main(int argc, char **argv) { @autoreleasepool {
    if (argc != 2) return 2;
    NSString *dir = @(argv[1]); id<MTLDevice> dev = MTLCreateSystemDefaultDevice(); if (!dev) { puts("no graphics chip answers"); return 2; }
    NSError *why = nil; NSArray<NSString *> *in = [NSFileManager.defaultManager contentsOfDirectoryAtPath:dir error:&why]; if (!in) { printf("the graphics cannot be read: %s\n", why.localizedDescription.UTF8String); return 2; }
    NSArray<NSString *> *all = [[in filteredArrayUsingPredicate:[NSPredicate predicateWithFormat:@"SELF ENDSWITH '.mtl4a'"]] sortedArrayUsingSelector:@selector(compare:)];
    if (all.count != 83) { printf("%lu pipeline archives in %s, not 83: this app is not whole\n", (unsigned long)all.count, argv[1]); return 2; }
    for (NSString *f in [all arrayByAddingObject:@"player.bin"]) if (![NSFileManager.defaultManager isReadableFileAtPath:[dir stringByAppendingPathComponent:f]]) { printf("%s is missing or cannot be read\n", f.UTF8String); return 2; }
    unsigned long open = 0; for (NSString *f in all) @autoreleasepool { NSError *e = nil; id<MTL4Archive> a = [dev newArchiveWithURL:[NSURL fileURLWithPath:[dir stringByAppendingPathComponent:f]] error:&e];
        if (a) open++; else printf("refused: %s: %s\n", f.UTF8String, e.localizedDescription.UTF8String ?: "no reason given"); }
    printf("pipeline archives macOS takes: %lu of %lu\n", open, (unsigned long)all.count);
    NSError *e = nil; MTLBinaryArchiveDescriptor *bd = [MTLBinaryArchiveDescriptor new]; bd.url = [NSURL fileURLWithPath:[dir stringByAppendingPathComponent:@"player.bin"]]; int asked = 0, got = 0;
    id<MTLBinaryArchive> own = [NSFileManager.defaultManager fileExistsAtPath:bd.url.path] ? [dev newBinaryArchiveWithDescriptor:bd error:&e] : nil; if (!own) printf("player.bin does not open: %s\n", e.localizedDescription.UTF8String ?: "it is not there");
    for (int i = 0; own && i < host_msl_count(); i++) { const char *nm = host_msl_name(i); if (!strncmp(nm, "gl_", 3) || !strncmp(nm, "vk_", 3)) continue; id<MTLLibrary> lib = host_msl_lib(dev, nil, nm, &e);   // as hp_all in nvn_mtl.m
        for (NSString *f in lib.functionNames) { id<MTLFunction> fn = [lib newFunctionWithName:f]; if (!fn || fn.functionType != MTLFunctionTypeKernel || fn.functionConstantsDictionary.count) continue;
            MTLComputePipelineDescriptor *d = [MTLComputePipelineDescriptor new]; d.computeFunction = fn; d.binaryArchives = @[own]; asked++;
            if ([dev newComputePipelineStateWithDescriptor:d options:MTLPipelineOptionFailOnBinaryArchiveMiss reflection:nil error:&e]) got++; else if (asked - got < 4) printf("not in player.bin for this macOS: %s: %s\n", f.UTF8String, e.localizedDescription.UTF8String); } }
    printf("the player's own kernels macOS takes from player.bin: %d of %d\n", got, asked);
    e = nil; id<MTLLibrary> lib = host_msl_lib(dev, nil, "present", &e); MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];   // the very one final_check in nvn_mtl.m asks for before the game starts (present_try, plain copy)
    d.vertexFunction = [lib newFunctionWithName:@"vs"]; d.fragmentFunction = [lib newFunctionWithName:@"fs"]; d.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm; if (own) d.binaryArchives = @[own];
    int screen = own && d.vertexFunction && d.fragmentFunction && [dev newRenderPipelineStateWithDescriptor:d options:MTLPipelineOptionFailOnBinaryArchiveMiss reflection:nil error:&e];
    printf("the pipeline that draws to the screen: %s\n", screen ? "macOS takes it" : e.localizedDescription.UTF8String ?: "not there");
    if (open != all.count || !asked || got != asked || !screen) return 1;
    pthread_key_create(&g_key, NULL); pthread_t t[4]; int n = 0; while (n < 4 && !pthread_create(&t[n], NULL, slots, NULL)) n++; if (n < 4) { puts("no threads"); return 2; }
    while (n) pthread_join(t[--n], NULL); printf("a thread's own slots: %s\n", atomic_load(&g_bad) ? "NOT where the game's code looks for them" : "where the game's code looks for them"); return atomic_load(&g_bad) ? 3 : 0;
} }
