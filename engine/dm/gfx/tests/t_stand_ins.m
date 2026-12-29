// The finished app carries one stand-in shader library (<key>_bp), the one of Stage Builder's thick lines, and asks for no other: with DM_PSO_HYBRID on and off, every vertex shader of the app's own library
// is loaded as the start and the prefetch do, and asked for its stand-in in every way the player has. Built with DM_EMBED, as the app is; T_APP: the app's Resources. No window
#include <fcntl.h>
#include <stdarg.h>
static int asking_open(const char *path, int flags, ...);
#define open(...) asking_open(__VA_ARGS__)
#include "../nvn/nvn_mtl.m"
#undef open
#include <spawn.h>
#include <mach-o/dyld.h>
#include <sys/wait.h>
void *front_metal_layer(void) { return NULL; }
module_t *module_of(const void *p) { (void)p; return NULL; }
module_t *g_mod; int g_nmod;
void svc_thread_dump(void) {}
uint64_t now_ns(void) { return bp_now(); }
static _Atomic long g_asked, g_lines;   // stand-ins asked for: all, and the one of the thick lines
static int asking_open(const char *path, int flags, ...) {
    va_list v; va_start(v, flags); int mode = flags & O_CREAT ? va_arg(v, int) : 0; va_end(v);
    const char *n = strrchr(path, '/'); n = n ? n + 1 : path;
    if (strstr(n, "_bp.metallib")) { atomic_fetch_add(&g_asked, 1); if (!strcmp(n, "cc1004d34152d6a1_bp.metallib")) atomic_fetch_add(&g_lines, 1); }
    return open(path, flags, mode);
}
static int one(const char *sw) {
    setenv("DM_PSO_HYBRID", sw, 1); mtl_init(); shmap_load(); atomic_store(&g_depth_zero, 1); pso4_init(); const uint32_t gen = atomic_load(&g_depth_dev_gen);
    NSMutableArray<NSString *> *keys = [NSMutableArray array]; for (NSString *k in g_shmap) if (stage_of(g_shmap[k]) == 0) [keys addObject:[k stringByAppendingString:@"_b"]];
    static _Atomic long with, answers; const int on = hybrid_on();
    dispatch_apply(keys.count, DISPATCH_APPLY_AUTO, ^(size_t i) { @autoreleasepool { NvShader *s = warm_shader_z(keys[i], 0, 1, gen); if (!s || !s->has_pull || s->layer_out) return;
        atomic_fetch_add(&with, 1); if (on && !s->pfn_state) printf("FAIL: %s was not looked at by the start\n", s->key);
        id<MTLFunction> f = pull_fn(s); if (f || s->wlfn || s->pfn_state != 2) atomic_fetch_add(&answers, 1); } });
    int drawn = 0, sample = 0;   // the ways of the draws: a layout Metal cannot read, a stand-in while a pipeline is made, a thick line by a shader that is not the known one
    for (NSString *key in keys) { if (sample >= 200) break; NvShader *s = warm_shader_z(key, 0, 1, gen); if (!s || !s->has_pull || s->layer_out || !strcmp(s->key, LINES_SHADER)) continue; sample++; s->pfn_state = 0;
        pso_key k = {0}; k.vs = (__bridge void *)s; k.cfmt[0] = MTLPixelFormatRGBA8Unorm; k.samples = 1; k.chmask = 15; NvProg *p = [NvProg new]; p->sh[0] = s; p_draw d = {0}; d.prim = 1; d.count = 2; d.instances = 1;
        if (pull_pso(&k, s, nil)) drawn++; s->pfn_state = 0; if (hybrid_get(&k, s, nil)) drawn++; s->pfn_state = 0; if (wl_desc(&k, s, nil, nil, 0)) drawn++; s->pfn_state = 0; if (wl_draw(p, &d, NULL)) drawn++; }
    const long asked = g_asked, lines = g_lines; const int ok = keys.count > 20000 && with > 20000 && sample == 200 && lines == 1 && asked == 1 && answers == 1 && !drawn && on == atoi(sw);
    printf("%s: DM_PSO_HYBRID=%s (%s): %lu vertex shaders, %ld with a stand-in; %ld asked for, %ld of them the thick lines'; %ld there, %d drawn with\n", ok ? "PASS" : "FAIL", sw, on ? "on" : "off", (unsigned long)keys.count, with, asked, lines, answers, drawn);
    return !ok;
}
int main(void) { @autoreleasepool {
    const char *app = getenv("T_APP"); if (!app) { printf("FAIL: T_APP is not set\n"); return 1; }
    NSString *r = @(app); NSDictionary *e = @{@"DM_PSO_FINAL": @"1", @"DM_PSO_HOLD": @"1", @"DM_PSO_CACHE_CAP": @"0", @"DM_PSO_ARCHIVE": @"off", @"DM_PSO_MANIFEST": @"off",
        @"DM_MSL_DIR": [r stringByAppendingPathComponent:@"shaders"], @"DM_NVN_SHMAP": [r stringByAppendingPathComponent:@"shaders/shader_map.tsv"]};
    for (NSString *k in e) setenv(k.UTF8String, [e[k] UTF8String], 1);
    int bad = 0;
    for (int sw = 0; sw < 2; sw++) { fflush(NULL); char exe[4096]; uint32_t n = sizeof exe; if (_NSGetExecutablePath(exe, &n)) return 2;   // a process each: the player asks for the switch once
        const char *was = getenv("T_SWITCH"); if (was) return one(was);
        setenv("T_SWITCH", sw ? "1" : "0", 1); extern char **environ; char *argv[] = {exe, NULL}; pid_t p; int st = -1; if (posix_spawn(&p, exe, NULL, NULL, argv, environ)) return 2;
        waitpid(p, &st, 0); unsetenv("T_SWITCH"); if (!WIFEXITED(st) || WEXITSTATUS(st)) bad++; }
    printf("t_stand_ins: 2 checks, %d failed\n", bad); return bad;
} }
