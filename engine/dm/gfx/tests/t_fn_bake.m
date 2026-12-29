// A finished shader function that many preparing threads ask for at once (nvn_final.inc fn_bake): they share its descriptor, and every one must get the same object, the one the descriptor keeps. Before
// 1e86562d3 each stored its own in place of the one before, which freed it under a thread that had just read it: a crash at launch, about one in a hundred. Nothing here goes on with an object that a
// fault could have freed: each thread holds what it got, and only the addresses are compared.
// The baked file is made here, each entry the app's own present library. Real Metal, no window, no game files. t_fn_bake_tsan: the same with the thread checker
#include "../nvn/nvn_mtl.m"
void *front_metal_layer(void) { return NULL; }
module_t *module_of(const void *p) { (void)p; return NULL; }
module_t *g_mod; int g_nmod;
void svc_thread_dump(void) {}
uint64_t now_ns(void) { return bp_now(); }
static int checks, failed;
#define CHECK(ok, ...) do { int pass = !!(ok); checks++; failed += !pass; printf("%s: ", pass ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); } while (0)
enum { THREADS = 12, ROUNDS = 240 };
static MTL4FunctionDescriptor *g_ask; static __strong MTL4FunctionDescriptor *g_got[THREADS], *g_again_got[THREADS]; static uint64_t g_from[THREADS], g_to[THREADS];
static _Atomic int g_round, g_waiting, g_answered;
static void *asker(void *arg) {
    int me = (int)(intptr_t)arg;
    for (int r = 1; r <= 2 * ROUNDS; r++) @autoreleasepool {
        atomic_fetch_add(&g_waiting, 1); while (atomic_load(&g_round) < r) ;   // all at the same moment
        g_from[me] = bp_now(); MTL4FunctionDescriptor *d = fn_bake(g_ask); g_to[me] = bp_now();
        g_got[me] = d; g_again_got[me] = fn_bake(g_ask); atomic_fetch_add(&g_answered, 1);
    }
    return NULL;
}
static MTL4SpecializedFunctionDescriptor *ask(id<MTLLibrary> lib, uint32_t v) {   // as the shader loader makes one: a function and its constants
    MTL4LibraryFunctionDescriptor *l = [MTL4LibraryFunctionDescriptor new]; l.library = lib; l.name = @"fs"; MTLFunctionConstantValues *cv = [MTLFunctionConstantValues new]; fc_set_uint(cv, 7, v); return fn4_spec_desc(l, cv);
}
static int by_hash(const void *a, const void *b) { uint64_t x = ((const baked_ent *)a)->hash, y = ((const baked_ent *)b)->hash; return x < y ? -1 : x > y; }
int main(void) { @autoreleasepool {
    setenv("DM_PSO_ARCHIVE", "off", 1); mtl_init(); NSError *e = nil;
    size_t len = 0; const void *bytes = host_msl_bytes("present", &len); id<MTLLibrary> lib = host_lib("present", &e); CHECK(lib && bytes && len, "the shader library"); if (!lib || !bytes || !len) return 1;
    lib_mark_file(lib, @"present_b.metallib"); NSString *tag = objc_getAssociatedObject(lib, &g_lib_tag); CHECK(tag != nil, "it has a name"); if (!tag) return 1;
    char path[PATH_MAX]; snprintf(path, sizeof path, "%s/t_fn_bake.XXXXXX", getenv("TMPDIR") ?: "/tmp"); int fd = mkstemp(path); if (fd < 0) return 2;
    static baked_ent ent[ROUNDS]; uint64_t n = ROUNDS, at = (16 + sizeof ent + 4095) & ~4095ull;
    for (uint32_t i = 0; i < ROUNDS; i++) ent[i] = (baked_ent){baked_hash([NSString stringWithFormat:@"%@.fs.7=u%u", tag, i].UTF8String), at, len};
    qsort(ent, ROUNDS, sizeof *ent, by_hash);
    int wrote = pwrite(fd, "DMBAKED1", 8, 0) == 8 && pwrite(fd, &n, 8, 8) == 8 && pwrite(fd, ent, sizeof ent, 16) == sizeof ent && pwrite(fd, bytes, len, (off_t)at) == (ssize_t)len; close(fd);
    setenv("DM_BAKED", path, 1); baked_open(); unlink(path); CHECK(wrote && g_baked.n == ROUNDS, "the baked file is open");
    pthread_t t[THREADS]; for (int i = 0; i < THREADS; i++) if (pthread_create(&t[i], NULL, asker, (void *)(intptr_t)i)) return 2;
    int none = 0, many = 0, other = 0, wrong = 0, together[2] = {0};
    for (int r = 0; r < 2 * ROUNDS; r++) @autoreleasepool {   // first each function's library is still to be loaded, then it is there and only the descriptor is new
        while (atomic_load(&g_waiting) < THREADS * (r + 1)) ;
        g_ask = ask(lib, (uint32_t)r % ROUNDS); atomic_store(&g_round, r + 1); while (atomic_load(&g_answered) < THREADS * (r + 1)) ;
        uint64_t first = UINT64_MAX; int before = 0, bad = 0, moved = 0; for (int i = 0; i < THREADS; i++) if (g_to[i] < first) first = g_to[i];
        for (int i = 0; i < THREADS; i++) { before += g_from[i] < first; bad += g_got[i] != g_got[0]; moved += g_again_got[i] != g_got[i]; }
        together[r / ROUNDS] += before > 1; many += bad != 0; other += moved != 0;
        MTL4LibraryFunctionDescriptor *d = (MTL4LibraryFunctionDescriptor *)g_got[0];
        if (!d) none++; else if (![d isKindOfClass:MTL4LibraryFunctionDescriptor.class] || ![d.name isEqualToString:@"fs"] || d.library != g_baked.libs[[NSString stringWithFormat:@"%@.fs.7=u%d", tag, r % ROUNDS]] || (id)d == (id)g_ask) wrong++;
        for (int i = 0; i < THREADS; i++) g_got[i] = g_again_got[i] = nil;
    }
    for (int i = 0; i < THREADS; i++) pthread_join(t[i], NULL);
    CHECK(together[0] >= 10 && together[1] >= 10,   // (a quiet Mac: nearly every time; on a busy one a few are enough, as each of them looks)
        "threads asked before the first had its answer: %d and %d of %d times", together[0], together[1], ROUNDS);
    CHECK(!none, "every one is found (%d not)", none); CHECK(!many, "all %d threads get the same object (%d times not)", THREADS, many);
    CHECK(!other, "and the same when they ask again (%d times not)", other); CHECK(!wrong, "it names the baked function (%d times not)", wrong);
    printf("t_fn_bake: %d checks, %d failed\n", checks, failed);
} return failed != 0; }
