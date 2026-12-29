// Finished pipelines that macOS refuses, as a new major version does with those made for the one before (nvn_mtl.m final_check): before the game's first picture the front end is told (here its weak
// default, exit status 70) instead of the FATAL line and the abort that the first present ended in. A few missing pipelines, one damaged file and a quit under way stop nothing.
// The files are made here, for this Mac: an archive with one pipeline and the player's own (the window's). A refused one is a copy that names an older GPU compiler, as macOS 26's files do on macOS 27.
// Each case is a run of its own (this program again), as the archives are opened once a process. Real Metal, no window, no game files.
// ./t_final_refused real <folder of finished pipelines> <player.bin>: opens those, asks as the app's start does and says what it took
#include "../nvn/nvn_mtl.m"
#include <spawn.h>
#include <sys/wait.h>
void *front_metal_layer(void) { return NULL; }
module_t *module_of(const void *p) { (void)p; return NULL; }
module_t *g_mod; int g_nmod;
void svc_thread_dump(void) {}
uint64_t now_ns(void) { return bp_now(); }
extern char **environ;
static int checks, failed;
#define CHECK(ok, ...) do { int pass = !!(ok); checks++; failed += !pass; printf("%s: ", pass ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); } while (0)
enum { WENT_ON = 3, TOLD = 70, BROKEN = 9 };

// The GPU compiler's number in every image for this GPU (LC_BUILD_VERSION, tool 0x403): 2.0.1, macOS 26's. How many were changed
static int refuse(NSString *path) {
    NSMutableData *d = [NSMutableData dataWithContentsOfFile:path]; uint8_t *b = d.mutableBytes; uint32_t n = 1, at[16] = {0}; int changed = 0; if (d.length < 64) return 0;
    if (OSReadBigInt32(b, 0) == 0xcbfebabe) { n = 0; uint32_t all = OSReadBigInt32(b, 4); for (uint32_t i = 0; i < all && i < 16; i++) if (OSReadBigInt32(b, 8 + 20 * i) == 0x01000013) at[n++] = OSReadBigInt32(b, 16 + 20 * i); }
    for (uint32_t i = 0; i < n; i++) {
        if (at[i] + 32ull > d.length || OSReadLittleInt32(b, at[i]) != MH_MAGIC_64) return 0;
        uint64_t o = at[i] + 32ull, end = o + OSReadLittleInt32(b, at[i] + 20); if (end > d.length) return 0;
        while (o + 8 <= end) {
            uint32_t cmd = OSReadLittleInt32(b, o), size = OSReadLittleInt32(b, o + 4); if (size < 8 || o + size > end) return 0;
            if (cmd == LC_BUILD_VERSION) for (uint64_t t = o + 24; t + 8 <= o + size; t += 8) if (OSReadLittleInt32(b, t) == 0x403) { OSWriteLittleInt32(b, t + 4, 0x20001); changed++; }
            o += size;
        }
    }
    return changed && [d writeToFile:path atomically:YES] ? changed : 0;
}
static int run(NSString *what, NSDictionary<NSString *, NSString *> *with, NSString **said) {   // the exit status; said: what it logged
    NSMutableDictionary<NSString *, NSString *> *env = [NSProcessInfo.processInfo.environment mutableCopy]; [env addEntriesFromDictionary:with];
    char exe[4096]; uint32_t n = sizeof exe; if (_NSGetExecutablePath(exe, &n)) return -1;
    NSString *log = [NSTemporaryDirectory() stringByAppendingPathComponent:[NSString stringWithFormat:@"t_final_refused.%d.log", getpid()]];
    char **e = calloc(env.count + 1, sizeof *e); int k = 0; for (NSString *key in env) e[k++] = strdup([NSString stringWithFormat:@"%@=%@", key, env[key]].UTF8String);
    posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa); posix_spawn_file_actions_addopen(&fa, 2, log.fileSystemRepresentation, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    char *argv[] = {exe, "one", (char *)what.UTF8String, NULL}; pid_t p; int st = -1; if (posix_spawn(&p, exe, &fa, NULL, argv, e)) return -1;
    for (int i = 0; i < 600; i++) { if (waitpid(p, &st, WNOHANG) == p) { p = 0; break; } usleep(100000); }   // a run that stands still ends after a minute, and fails
    if (p) { kill(p, SIGKILL); waitpid(p, &st, 0); }
    posix_spawn_file_actions_destroy(&fa); for (int i = 0; i < k; i++) free(e[i]); free(e);
    *said = [NSString stringWithContentsOfFile:log encoding:NSUTF8StringEncoding error:nil] ?: @""; unlink(log.fileSystemRepresentation);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}
static int one(const char *what) {   // a run
    mtl_init();
    if (!strcmp(what, "make")) {   // the files
        NSString *dir = @(getenv("MAKE_IN")); NSError *e = nil; if (!present_try(MTLPixelFormatBGRA8Unorm, ROUTE_COPY, &e)) return BROKEN;   // DM_HOST_PSO_OUT keeps it
        MTL4PipelineDataSetSerializerDescriptor *sd = [MTL4PipelineDataSetSerializerDescriptor new]; sd.configuration = MTL4PipelineDataSetSerializerConfigurationCaptureBinaries;
        id<MTL4PipelineDataSetSerializer> ser = [g_dev newPipelineDataSetSerializerWithDescriptor:sd]; MTL4CompilerDescriptor *cd = [MTL4CompilerDescriptor new]; cd.pipelineDataSetSerializer = ser;
        id<MTL4Compiler> c = [g_dev newCompilerWithDescriptor:cd error:&e]; id<MTLLibrary> lib = host_lib("present", &e); if (!c || !lib) return BROKEN;
        MTL4LibraryFunctionDescriptor *v = [MTL4LibraryFunctionDescriptor new], *f = [MTL4LibraryFunctionDescriptor new]; v.library = f.library = lib; v.name = @"vs"; f.name = @"fs";
        MTL4RenderPipelineDescriptor *d = [MTL4RenderPipelineDescriptor new]; d.vertexFunctionDescriptor = v; d.fragmentFunctionDescriptor = f; d.colorAttachments[0].pixelFormat = MTLPixelFormatRGBA8Unorm;
        if (![c newRenderPipelineStateWithDescriptor:d compilerTaskOptions:nil error:&e]) { fprintf(stderr, "%s\n", e.localizedDescription.UTF8String); return BROKEN; }
        NSString *to = [dir stringByAppendingFormat:@"/%@-prewarm-00.mtl4a", g_dev.architecture.name];
        return [ser serializeAsArchiveAndFlushToURL:[NSURL fileURLWithPath:to] error:&e] ? 0 : BROKEN;
    }
    if (!strcmp(what, "quitting")) atomic_store(&g_warm_stop, 1);
    pso4_init();
    if (!strcmp(what, "real")) {
        uint64_t t0 = bp_now(); final_check(0);
        printf("files %lu of %lu opened, %u pipelines in them; the player's own %d taken, %d not there; the question took %.2f ms\n", (unsigned long)g_prewarm_files, (unsigned long)g_prewarm_there, g_arch_ix.n, atomic_load(&g_hp_hit), atomic_load(&g_hp_miss), (bp_now() - t0) / 1e6);
        return 0;
    }
    final_check(0);
    if (!strcmp(what, "counts")) { g_final_hit = strtoull(getenv("TOOK"), NULL, 10); g_final_miss = strtoull(getenv("MISSED"), NULL, 10); final_check(1); }
    uint64_t before = g_present_pso_made; (void)present_pipeline(MTLPixelFormatBGRA8Unorm, ROUTE_COPY);   // the first present finds the window's pipeline made
    return atomic_load(&g_warm_stop) || g_present_pso_made == before ? WENT_ON : BROKEN;
}
int main(int argc, char **argv) { @autoreleasepool {
    if (argc == 3 && !strcmp(argv[1], "one")) return one(argv[2]);
    if (argc == 4 && !strcmp(argv[1], "real")) { setenv("DM_PSO_FINAL", "1", 1); setenv("DM_PSO_ARCHIVE", "off", 1); setenv("DM_PSO_BUNDLE", argv[2], 1); setenv("DM_HOST_PSO", argv[3], 1); return one("real"); }
    char tmp[PATH_MAX]; snprintf(tmp, sizeof tmp, "%s/t_final_refused.XXXXXX", getenv("TMPDIR") ?: "/tmp"); if (!mkdtemp(tmp)) return 2;
    NSFileManager *fm = NSFileManager.defaultManager; NSString *root = @(tmp), *said = nil; NSString *(^in)(NSString *) = ^(NSString *n) { return [root stringByAppendingPathComponent:n]; };
    for (NSString *d in @[@"good", @"refused", @"empty", @"half"]) [fm createDirectoryAtPath:in(d) withIntermediateDirectories:YES attributes:nil error:nil];
    int st = run(@"make", @{@"MAKE_IN": in(@"good"), @"DM_HOST_PSO_OUT": in(@"player.bin"), @"DM_PSO_ARCHIVE": @"off"}, &said); NSString *a = [[fm contentsOfDirectoryAtPath:in(@"good") error:nil] firstObject];
    CHECK(!st && a && [fm fileExistsAtPath:in(@"player.bin")], "an archive and the player's own pipelines are made"); if (st || !a) { fprintf(stderr, "%s\n", said.UTF8String); return 1; }
    CHECK(![said containsString:@"finished pipelines only"], "a run that may make pipelines does not say so");
    NSString *(^path)(NSString *, NSString *) = ^(NSString *d, NSString *n) { return [in(d) stringByAppendingPathComponent:n]; }; NSString *second = [a stringByReplacingOccurrencesOfString:@"-00" withString:@"-01"];
    [fm copyItemAtPath:path(@"good", a) toPath:path(@"refused", a) error:nil]; [fm copyItemAtPath:path(@"good", a) toPath:path(@"refused", second) error:nil]; [fm copyItemAtPath:in(@"player.bin") toPath:in(@"refused.bin") error:nil];
    [fm copyItemAtPath:path(@"good", a) toPath:path(@"half", a) error:nil]; [@"not an archive" writeToFile:path(@"half", second) atomically:YES encoding:NSUTF8StringEncoding error:nil];
    CHECK(refuse(path(@"refused", a)) && refuse(path(@"refused", second)) && refuse(in(@"refused.bin")), "the copies name an older GPU compiler");
    NSDictionary *(^with)(NSString *, NSString *, NSDictionary *) = ^(NSString *dir, NSString *player, NSDictionary *more) {
        NSMutableDictionary *m = [@{@"DM_PSO_FINAL": @"1", @"DM_PSO_ARCHIVE": @"off", @"DM_PSO_BUNDLE": in(dir), @"DM_HOST_PSO": in(player)} mutableCopy]; [m addEntriesFromDictionary:more ?: @{}]; return m; };
#define RUN(want, words, name, what, dir, player, ...) do { st = run(what, with(dir, player, __VA_ARGS__), &said); NSString *w = (words); int ok = st == (want) && (!w || [said containsString:w]); CHECK(ok, "%s", name); if (!ok) printf("  exit status %d; it said:\n%s\n", st, said.UTF8String); } while (0)
    RUN(WENT_ON, @"prewarm archive bundled with the app: 1 of 1 files", "files macOS takes: the game goes on, with the window's pipeline made", @"start", @"good", @"player.bin", nil);
    CHECK([said componentsSeparatedByString:@"finished pipelines only (DM_PSO_FINAL=1)"].count == 2, "the log says once that only finished pipelines are used");
    RUN(TOLD, @"files 0 of 2;", "macOS refuses every file: told", @"start", @"refused", @"player.bin", nil);
    RUN(TOLD, @"files 0 of 0;", "no file for this GPU: told", @"start", @"empty", @"player.bin", nil);
    RUN(TOLD, @"the player's own pipelines are not there", "macOS refuses the player's own: told, no abort", @"start", @"good", @"refused.bin", nil);
    RUN(WENT_ON, @"1 of 2 files", "one damaged file among the others: the game goes on", @"start", @"half", @"player.bin", nil);
    RUN(WENT_ON, nil, "a quit under way: nothing is told", @"quitting", @"refused", @"player.bin", nil);
    RUN(WENT_ON, nil, "nothing missing: the game goes on", @"counts", @"good", @"player.bin", @{@"TOOK": @"100868", @"MISSED": @"0"});
    RUN(WENT_ON, nil, "the prepare step stopped early (memory pressure), nothing missing: the game goes on", @"counts", @"good", @"player.bin", @{@"TOOK": @"500", @"MISSED": @"0"});
    RUN(WENT_ON, nil, "one file's pipelines missing: the game goes on", @"counts", @"good", @"player.bin", @{@"TOOK": @"99608", @"MISSED": @"1260"});
    RUN(TOLD, @"too many pipelines", "files that open and give nothing: told", @"counts", @"good", @"player.bin", @{@"TOOK": @"0", @"MISSED": @"100868"});
    RUN(TOLD, @"too many pipelines", "more than 1 in 10 missing: told", @"counts", @"good", @"player.bin", @{@"TOOK": @"899", @"MISSED": @"101"});
    [fm removeItemAtPath:root error:nil];
    printf("t_final_refused: %d checks, %d failed\n", checks, failed);
} return failed != 0; }
