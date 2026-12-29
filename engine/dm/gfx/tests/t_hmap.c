// Hash table unit tests: random insert / insert if absent / reserve / overwrite / delete / clear checked against a naive array model; small key space, key lengths 8 and 20 (including a tail that is not a multiple of 8), to force long probe chains and backward-shift deletion.
#include "../nvn/nvn_hmap.h"
#include <stdio.h>

#define KS 3000
static uint64_t rng = 88172645463325252ull;
static uint64_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }
// at: where in the key its number stands; the rest is the same in all keys, so at the end a comparison that stops too early takes them all for one
static int run(uint32_t klen, uint32_t at, int ops) {
    static void *ref[KS]; memset(ref, 0, sizeof ref);
    nvn_hmap m; nvn_hm_init(&m, klen);
    uint8_t k[32]; int bad = 0, live = 0;
    for (int t = 0; t < ops && !bad; t++) {
        uint32_t x = (uint32_t)(rnd() % KS); memset(k, 0xab, sizeof k); memcpy(k + at, &x, 4);
        int op = (int)(rnd() % 12);
        if (op == 10) { void *v = (void *)(uintptr_t)(t + 1), *had = nvn_hm_add(&m, k, v); bad |= had != ref[x]; live += !ref[x]; if (!ref[x]) ref[x] = v; }   // the first value stays
        else if (op == 11) { if (t % 64 == 0) { uint64_t add = rnd() % 200; nvn_hm_reserve(&m, add); bad |= (m.n + add) * 4 > (uint64_t)m.cap * 3 && add; } }
        else if (op < 5) { void *v = (void *)(uintptr_t)(t + 1), *old = nvn_hm_put(&m, k, v); bad |= old != ref[x]; live += !ref[x]; ref[x] = v; }
        else if (op < 8) { void *old = nvn_hm_del(&m, k); bad |= old != ref[x]; live -= !!ref[x]; ref[x] = NULL; }
        else bad |= nvn_hm_get(&m, k) != ref[x];
        if (t % 50000 == 49999) { nvn_hm_clear(&m, NULL); memset(ref, 0, sizeof ref); live = 0; }
        bad |= (int)m.n != live;
    }
    for (uint32_t x = 0; x < KS && !bad; x++) { memset(k, 0xab, sizeof k); memcpy(k + at, &x, 4); bad |= nvn_hm_get(&m, k) != ref[x]; }   // full comparison of the final state
    printf("key length %2u, number at %2u: %d random operations + full comparison of %d keys at the end, expected identical → got %s (%u entries at the end, capacity %u)\n", klen, at, ops, KS, bad ? "different ✗" : "identical ✓", m.n, m.cap);
    free(m.keys); free(m.vals);
    return bad;
}
// The archive index (nvn_mtl.m arch_ix_add): files of keys, some in several files. Room made for all of them first and one walk a key, against a get and a put a key: the same answers
static int index_run(void) {
    enum { FILES = 81, PER = 1010 };
    nvn_hmap a, b; nvn_hm_init(&a, 8); nvn_hm_init(&b, 8); int bad = 0; uint32_t na = 0, nb = 0;
    static uint64_t key[FILES * PER]; for (int i = 0; i < FILES * PER; i++) key[i] = i > PER && rnd() % 8 == 0 ? key[rnd() % (uint64_t)i] : rnd();
    nvn_hm_reserve(&b, 0); bad |= b.cap != 0;   // nothing to come: nothing is made
    nvn_hm_reserve(&b, FILES * PER); uint32_t cap = b.cap;
    for (int i = 0; i < FILES * PER; i++) {
        void *v = (void *)(uintptr_t)(i / PER + 1);
        if (!nvn_hm_get(&a, &key[i])) { nvn_hm_put(&a, &key[i], v); na++; }
        nb += !nvn_hm_add(&b, &key[i], v);
    }
    bad |= na != nb || a.n != b.n || b.cap != cap || a.cap != b.cap;   // it never grew again, and is no larger than it would have become
    for (int i = 0; i < FILES * PER; i++) bad |= !nvn_hm_get(&a, &key[i]) || nvn_hm_get(&a, &key[i]) != nvn_hm_get(&b, &key[i]);
    printf("archive index: %d keys in %d files, %u different: room first and one walk a key, against a get and a put → got %s (capacity %u)\n", FILES * PER, FILES, nb, bad ? "different ✗" : "identical ✓", b.cap);
    free(a.keys); free(a.vals); free(b.keys); free(b.vals);
    return bad;
}
int main(void) {
    int fail = run(8, 0, 190000) + run(20, 0, 190000) + run(8, 4, 20000) + run(20, 16, 20000) + index_run();
    printf("== 5 checks, %d failed ==\n", fail);
    return fail != 0;
}
