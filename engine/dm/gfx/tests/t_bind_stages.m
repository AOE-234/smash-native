// Per-stage program binding (bind_stages / prog_stage_mask): single-stage graphics programs bound with all graphics bits (0x1f) keep the vertex stage intact,
// while fragment, geometry, tessellation, compute, unmapped and NULL binds still update or unbind their stages without eager shader_get loading.
// CPU only: no Metal device is needed, so CI runs it.
#define nvn_game_fps nvn_game_fps_mtl_default
#include "../nvn/nvn_mtl.m"
#undef nvn_game_fps
#define g_ft g_ft_hle
#include "../nvn/hle_nvn.c"
#undef g_ft
void *front_metal_layer(void) { return NULL; }
module_t *module_of(const void *p) { (void)p; return NULL; }
module_t *g_mod; int g_nmod;
void svc_thread_dump(void) {}
uint64_t now_ns(void) { return bp_now(); }
static int checks, failed;
#define CHECK(c, label) do { checks++; if (!(c)) { failed++; fprintf(stderr, "FAIL: %s\n", label); } } while (0)

static NvShader *mk_shader(int stage) {
    NvShader *s = [NvShader new];
    s->stage = stage;
    return s;
}
static prog_t mk_prog(NvShader *vs, NvShader *fs, NvShader *gs, NvShader *tcs, NvShader *tes_or_ms, NvShader *cs) {
    prog_t p = {.magic = MAGIC('P', 'R', 'O', 'G'), .serial = nvn_new_serial()};
    NvProg *o = [NvProg new];
    o->sh[0] = vs; o->sh[1] = fs; o->sh[2] = gs; o->sh[3] = tcs; o->sh[4] = tes_or_ms; o->sh[5] = cs;
    serial_put(p.serial, o);
    return p;
}
static void bind_op(const prog_t *p, int stages) {
    p_bind_program bp = {.prog = p, .stages = stages};
    state_op(OP_BIND_PROGRAM, &bp);
}
static NvProg *checked_program(void) {
    NvProg *p = S.prog ? prog_get(S.prog) : nil;
    if (!p) { fprintf(stderr, "FAIL: bound program missing from the registry\n"); exit(1); }
    return p;
}
static void install_key(uint64_t serial, unsigned slot, const uint8_t key[8]) {
    prog_keys_t *pk = pk_get(serial);
    memcpy(pk->key[slot], key, 8);
    pk->ok |= (uint8_t)(1u << slot);
}

// An exception ends the test with an exit code, not with macOS's crash window
static void thrown(NSException *e) { fprintf(stderr, "FAIL: exception: %s\n", e.description.UTF8String); _exit(1); }
// The memory pools' index is mended, not sorted anew (pidx_mend): after 2,000 changes it has to be what a full sort gives, each pool once. Equal starts and equal pools are among them
static int pool_order_ref(const void *a, const void *b) {
    const uintptr_t *x = a, *y = b; return x[0] != y[0] ? (x[0] < y[0] ? -1 : 1) : x[1] != y[1] ? (x[1] > y[1] ? -1 : 1) : 0;   // by start, the wider one first
}
static uint32_t rnd(void) { static uint32_t x = 27122026; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; }
static void pool_index_cases(void) {
    enum { MOST = 3000 }; static uintptr_t ref[MOST][2]; static uint8_t seen[MOST];
    pool_ent *was = g_pools; const int was_n = g_npool; g_pools = calloc(MOST, sizeof *g_pools); g_npool = 0; g_pidx_ok = 0;
    int wrong = 0, twice = 0, reach = 0;
    for (int round = 0; round < 2000 && !wrong && !twice && !reach; round++) {
        int many = round % 400 == 399, n = many ? 900 : 1 + (int)(rnd() % 6);   // mostly a few, now and then so many that it is sorted anew
        for (int i = 0; i < n; i++) {
            if (g_npool && (rnd() % 100 < (round / 500 % 2 ? 60u : 40u) || g_npool == MOST)) g_pools[rnd() % (uint32_t)g_npool] = g_pools[g_npool - 1], g_npool--;   // as pools leave: the last one takes the place
            else { uintptr_t lo = (1 + rnd() % 700) * 0x10000ul; g_pools[g_npool++] = (pool_ent){.lo = lo, .hi = lo + (1 + rnd() % 3) * 0x8000ul}; }
        }
        if (round == 1200) g_npool = 0;   // all of them gone at once
        g_pidx_ok = 0; pidx_sort();
        for (int i = 0; i < g_npool; i++) ref[i][0] = g_pools[i].lo, ref[i][1] = g_pools[i].hi;
        qsort(ref, (size_t)g_npool, sizeof ref[0], pool_order_ref); memset(seen, 0, sizeof seen); uintptr_t top = 0;
        for (int i = 0; i < g_npool; i++) {
            const int k = g_pidx[i]; if (k < 0 || k >= g_npool || seen[k]++) { twice++; break; }
            wrong += g_pools[k].lo != ref[i][0] || g_pools[k].hi != ref[i][1]; if (ref[i][1] > top) top = ref[i][1]; reach += g_pidx_maxhi[i] != top;
        }
    }
    CHECK(!twice, "each memory pool is in the index once"); CHECK(!wrong, "the mended index has the order of a full sort"); CHECK(!reach, "and the furthest end up to each place");
    free(g_pools); g_pools = was; g_npool = was_n; g_pidx_ok = 0;
}

// The virtual queues of the halfway pictures start again as copies of the real ones (mtl_ib_turned: another screen, Low Power Mode). What is not copied draws every other picture wrongly until a restart
static void halfway_queue_cases(const prog_t *a, const prog_t *b) {
    enum { Q = 880001 }; const uint64_t V = Q | NVN_IB_QUEUE;
    const blend_st one = {0, NVN_BLEND_FUNC_SRC_ALPHA, NVN_BLEND_FUNC_ONE, NVN_BLEND_FUNC_ONE, NVN_BLEND_FUNC_ZERO, NVN_BLEND_EQUATION_ADD, NVN_BLEND_EQUATION_ADD};
    const blend_st two = {0, NVN_BLEND_FUNC_ONE, NVN_BLEND_FUNC_SRC_ALPHA, NVN_BLEND_FUNC_ONE, NVN_BLEND_FUNC_ZERO, NVN_BLEND_EQUATION_ADD, NVN_BLEND_EQUATION_ADD};
    mtl_queue_activate(V); S.blend[0] = one; bind_op(a, 0x1f);   // as it stood before halfway pictures stopped
    mtl_queue_activate(Q); S.blend[0] = one;
    mtl_ib_turned(0);
    int left = 0; for (queue_state *q = g_queue_states; q; q = q->next) left += (q->serial & NVN_IB_QUEUE) != 0;
    CHECK(!left && g_active_queue && g_active_queue->serial == Q, "halfway pictures stop: their queues' state is gone and the real queue is the active one");
    S.blend[0] = two; bind_op(b, 0x1f); g_rc_skip = 1; const p_scissor sc = {11, 22, 33, 44}; state_op(OP_SCISSOR, &sc);   // the game goes on meanwhile
    mtl_ib_turned(1);
    CHECK(g_active_queue->serial == Q && g_rc_skip == 1 && !memcmp(&S.blend[0], &two, sizeof two), "halfway pictures start: the real queue goes on as it was");
    mtl_queue_activate(V);
    CHECK(!memcmp(&S.blend[0], &two, sizeof two), "the halfway pictures' queue has the blending set while it was off");
    CHECK(S.prog && S.prog->serial == b->serial, "and the program bound while it was off");
    CHECK(R.has_sc && !memcmp(&R.sc, &sc, sizeof sc), "and the scissor");
    CHECK(g_rc_skip == 1, "and leaves out the draws of a block switched off by the game, as the real queue does");
    mtl_queue_activate(Q); mtl_queue_forget(V); mtl_queue_forget(Q); g_rc_skip = 0;
}

int main(void) { @autoreleasepool {
    NSSetUncaughtExceptionHandler(&thrown);
    state_reset();
    NvShader *vs1 = mk_shader(0), *vs2 = mk_shader(0);
    NvShader *fs1 = mk_shader(1), *fs2 = mk_shader(1);
    NvShader *gs1 = mk_shader(2), *ds1 = mk_shader(4), *cs1 = mk_shader(5);

    prog_t p_vs = mk_prog(vs1, nil, nil, nil, nil, nil);
    prog_t p_ps = mk_prog(nil, fs1, nil, nil, nil, nil);
    prog_t p_vs_fs = mk_prog(vs2, fs2, nil, nil, nil, nil);
    prog_t p_vs_gs_fs = mk_prog(vs1, fs1, gs1, nil, nil, nil);
    prog_t p_domain = mk_prog(nil, nil, nil, nil, ds1, nil);
    prog_t p_cs = mk_prog(nil, nil, nil, nil, nil, cs1);

    // 1. Little Busters! pattern: single-stage VS then PS, each bound with 0x1f
    bind_op(&p_vs, 0x1f);
    CHECK(S.bst[0] == &p_vs && S.bst[1] == &p_vs && S.prog == &p_vs, "single-stage VS bound with 0x1f binds VS directly");
    bind_op(&p_ps, 0x1f);
    CHECK(S.bst[0] == &p_vs && S.bst[1] == &p_ps && S.bst[2] == &p_ps, "single-stage PS bound with 0x1f preserves vertex slot");
    CHECK(S.prog && S.prog != &p_vs && S.prog != &p_ps && checked_program()->sh[0] == vs1 && checked_program()->sh[1] == fs1,
          "single-stage VS then PS with 0x1f yields composite with both stages");

    // 2. Xenoblade Chronicles 2 pattern: VS+FS then VS-only bound with 0x1f must unbind fragment
    bind_op(&p_vs_fs, 0x1f);
    CHECK(S.prog == &p_vs_fs && S.bst[0] == &p_vs_fs && S.bst[1] == &p_vs_fs, "VS+FS bound with 0x1f replaces all graphics stages");
    bind_op(&p_vs, 0x1f);
    CHECK(S.bst[0] == &p_vs && S.bst[1] == &p_vs && S.prog == &p_vs && !checked_program()->sh[1],
          "VS-only bound with 0x1f after VS+FS unbinds fragment (no stale FS)");

    // 3. Geometry unbind: VS+GS+FS then VS+FS with 0x1f unbinds GS
    bind_op(&p_vs_gs_fs, 0x1f);
    CHECK(S.prog == &p_vs_gs_fs && checked_program()->sh[2] == gs1, "VS+GS+FS binds geometry stage");
    bind_op(&p_vs_fs, 0x1f);
    CHECK(S.prog == &p_vs_fs && !checked_program()->sh[2], "VS+FS bound with 0x1f unbinds geometry stage");

    // 6. NVN1 domain-only (TES, slot 4) bound with 0x1f still preserves vertex slot
    bind_op(&p_vs, 0x1f);
    bind_op(&p_domain, 0x1f);
    CHECK(S.bst[0] == &p_vs && S.bst[4] == &p_domain && S.prog && checked_program()->sh[0] == vs1 && checked_program()->sh[4] == ds1,
          "NVN1 domain-only program bound with 0x1f preserves vertex slot");

    // 7. NVN2 compute-only program bound with 0xff after VS+FS does not fabricate a composite with old VS
    bind_op(&p_vs_fs, 0xff);
    bind_op(&p_cs, 0xff);
    CHECK(S.cprog == &p_cs && S.bst[0] == &p_cs && S.prog == &p_cs,
          "compute-only program bound with 0xff updates compute and does not keep stale VS");

    // 8. Explicit NULL unbinds still clear every bit they name (Metroid Dread / Scarlet)
    bind_op(NULL, 0x1f);
    bind_op(&p_vs_fs, 0x3);
    bind_op(NULL, 0x2);
    CHECK(S.bst[0] == &p_vs_fs && !S.bst[1] && S.prog && checked_program()->sh[0] == vs2 && !checked_program()->sh[1],
          "NULL with fragment bit unbinds only fragment");
    bind_op(NULL, 0x7);
    CHECK(!S.bst[0] && !S.bst[1] && !S.bst[2] && !S.prog, "NULL with 0x7 unbinds vertex, fragment and geometry");
    bind_op(&p_vs_fs, 0x1f);
    bind_op(NULL, 0x1f);
    CHECK(!S.bst[0] && !S.bst[1] && !S.bst[4] && !S.prog, "NULL with 0x1f unbinds all graphics stages");

    // 9. Shader-map-only stage resolution: works without calling prog_get/shader_get, handles unloaded stages, and refuses to guess on unmapped stages
    g_shmap = [NSMutableDictionary dictionary];
    g_shmap[@"0102030405060708"] = @"vertex";
    g_shmap[@"1112131415161718"] = @"pixel";
    g_shmap[@"2122232425262728"] = @"mesh";
    const uint8_t k_vs[8] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08};
    const uint8_t k_ps[8] = {0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18};
    const uint8_t k_ms[8] = {0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28};
    const uint8_t k_unk[8] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff, 0x00, 0x11};

    prog_t p_lazy_vs = {.magic = MAGIC('P', 'R', 'O', 'G'), .nstage = 1, .serial = nvn_new_serial()};
    install_key(p_lazy_vs.serial, 0, k_vs);
    bind_op(&p_lazy_vs, 0x1f);
    CHECK(S.bst[0] == &p_lazy_vs && S.prog == &p_lazy_vs && serial_get(p_lazy_vs.serial) == nil,
          "unresolved VS program bound with 0x1f reads shader map without triggering prog_get");

    prog_t p_lazy_ms = {.magic = MAGIC('P', 'R', 'O', 'G'), .nstage = 2, .serial = nvn_new_serial()};
    install_key(p_lazy_ms.serial, 0, k_ms);
    install_key(p_lazy_ms.serial, 1, k_ps);
    bind_op(&p_lazy_ms, 0xff);
    CHECK(S.bst[0] == &p_lazy_ms && S.prog == &p_lazy_ms && serial_get(p_lazy_ms.serial) == nil,
          "unresolved NVN2 mesh+PS program bound with 0xff replaces vertex slot without prog_get");

    // Partially unmapped 2-stage program (unknown stage + mapped pixel): must not inherit stale VS
    prog_t p_partial = {.magic = MAGIC('P', 'R', 'O', 'G'), .nstage = 2, .serial = nvn_new_serial()};
    install_key(p_partial.serial, 0, k_unk);
    install_key(p_partial.serial, 1, k_ps);
    bind_op(&p_vs_fs, 0x1f);
    bind_op(&p_partial, 0x1f);
    CHECK(S.bst[0] == &p_partial && S.prog == &p_partial && serial_get(p_partial.serial) == nil,
          "partially unmapped program with pixel stage does not inherit stale vertex slot");

    // Unloaded pixel-only program whose NvProg.stages was recorded by prog_get (o->stages = 0x2, o->sh[1] = nil): still preserves vertex slot
    prog_t p_unloaded_ps = {.magic = MAGIC('P', 'R', 'O', 'G'), .serial = nvn_new_serial()};
    NvProg *up = [NvProg new]; up->stages = 0x2; serial_put(p_unloaded_ps.serial, up);
    bind_op(&p_vs, 0x1f);
    bind_op(&p_unloaded_ps, 0x1f);
    CHECK(S.bst[0] == &p_vs && S.bst[1] == &p_unloaded_ps,
          "pixel-only program with recorded stages bit but unloaded shader still preserves vertex slot");

    // A combination is known by its programs' serials: the same programs give the same one wherever the game keeps them, another program at an address known already gives another one
    bind_op(&p_vs, 0x1f); bind_op(&p_ps, 0x1f); const prog_t *combined = S.prog;
    prog_t moved = p_ps; bind_op(&moved, 0x1f);
    CHECK(combined != &p_vs && S.prog == combined, "a program copied to another address keeps its combination");
    moved = mk_prog(nil, fs2, nil, nil, nil, nil); bind_op(&moved, 0x1f);
    CHECK(S.prog != combined && checked_program()->sh[1] == fs2, "a new program at the same address gives a new combination");
    bind_op(&p_ps, 0x1f); CHECK(S.prog == combined && checked_program()->sh[1] == fs1, "and the first is found again");

    pool_index_cases();
    halfway_queue_cases(&p_vs, &p_vs_fs);
    printf("t_bind_stages: %d checks, %d failed\n", checks, failed);
    return failed != 0;
} }
