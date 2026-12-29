// SPDX-License-Identifier: GPL-3.0-or-later
// Parts of this file are adapted from OpenSmash-Ultimate's runtime/gpu_motion.c and were changed by AOE-234 between 21 and 27 December 2026; the licence is in dm/third_party/opensmash-ultimate/LICENSE. The rest of this repository keeps its own licences.
// In-between pictures (DM_INBETWEEN=1): every frame the game records is drawn twice, first halfway between the frame before and this one, then as the game made it, so a game that steps
// 60 times a second is seen moving 120 times a second. Both are full renders of the game's own 3D scene by its own draws; nothing is made from finished images. The game's code, its
// steps and their timing are not touched: only the uniform data the first of the two draws read is changed, and only in the host's copies of it (the submit-time snapshots, mtl_ubq).
//
// What moves is in uniform buffers: each skeleton's bones (read by the skinning dispatches), each object's and the camera's matrices. A buffer is known by the draw that reads it first
// (its programs, its mesh, its target's size, the stage and slot, and the how-many-th such buffer of the frame it is), since the game writes them at new addresses every frame. The way of
// telling draws apart, and of keeping words that are not small steps of ordinary floats out of the blend, follows OpenSmash-Ultimate's runtime/gpu_motion.c (GPL-3.0-or-later).
//
// The first draws run on a virtual queue of their own (IB_QUEUE), which sees every command the game's queue sees, so the state each of the two carries from one submission to the next is
// its own. nvn_queue.inc (nq_worker) keeps a frame's commands until its present and runs them the second time there.
// Included by nvn_mtl.m, after the submit-time uniform snapshots it works on.
enum { IB_STAGES = NVN_RESOURCE_STAGES, IB_SLOTS = 16, IB_GROUP = 64, IB_TEX = 64 };
typedef struct { uint64_t key, hash, kin, at; uint32_t occ, len, use, off, next, draw; uint16_t sub; uint8_t used, st, sl, flat; uint32_t ord; float at_x, at_y, go[2]; } ib_ent;   // one distinct uniform buffer of a frame; next: the next of the same key + 1; sub: the frame's how-many-th submission it was read in
// draw: the frame's how-many-th draw read it first; flat: a flat piece of the interface (bn_flat): kin is its key without the picture on it, at a hash of its place and size,
// ord: the frame's how-many-th flat piece it is, at_x and at_y: where it is on the screen, go: how far it went in the step that led here
typedef struct { ib_ent *e; uint32_t n, cap; uint8_t *mem; size_t used, size; uint32_t *head, *tail; uint64_t *hkey; uint32_t *hn, hcap; } ib_frame;   // head / tail / hkey / hn: by key
static ib_frame g_ib[2]; static int g_ib_cur; static uint16_t g_ib_sub; static uint32_t g_ib_draw, g_ib_ord;
static struct { uint64_t vs, ps, cs, ibuf, target; uint64_t vb; p_bind_buf ubo[IB_STAGES][IB_SLOTS]; uint16_t dirty[IB_STAGES]; uint32_t reach[IB_STAGES][IB_SLOTS]; uint64_t tex[IB_TEX], slots, pane; } IB;   // tex: the pictures bound for the pixel stage; slots: those its program reads; pane: whose picture the last pane of this submission bore
static struct { uint64_t frames, bufs, same, blended, fresh, jumps, rematch, words, held, ns, big, small, now, most; } g_ibs;   // now: the time of this frame so far; most: that of the slowest one
int nvn_ib_on(void) {
    static int v = -1;
    if (__builtin_expect(v < 0, 0)) { const char *e = getenv("DM_INBETWEEN"); v = e && atoi(e) > 0; if (v) MLOG("in-between pictures on (DM_INBETWEEN=1): each frame is drawn twice, first halfway from the frame before it"); }
    return v;
}
#include <stdatomic.h>
// Whether they are drawn now: link_sync says whether the screen has the refreshes for them, the queue's worker takes it up between two frames
static _Atomic int g_ib_wanted = 1, g_ib_live = 1;
int nvn_ib_now(void) { return nvn_ib_on() && atomic_load_explicit(&g_ib_live, memory_order_relaxed); }
void nvn_ib_want(int on) { atomic_store(&g_ib_wanted, on != 0); }
int nvn_ib_turn(void) {
    int w = atomic_load_explicit(&g_ib_wanted, memory_order_relaxed); if (!nvn_ib_on() || w == atomic_load_explicit(&g_ib_live, memory_order_relaxed)) return 0;
    atomic_store(&g_ib_live, w); if (w) { nvn_ib_frame(); nvn_ib_frame(); }   // nothing to blend from but what comes now: the frames noted before the pause are long gone
    return 1;
}
// DM_IB_DUMP=<first frame>:<frames>:<path>: every uniform buffer those frames' draws read, to tune the matching and the blend on the game's own data (tools outside this tree read it): records of
// {u64 frame, vs, ps, cs, mesh, target; u32 stage, slot, count, base, len, what} and the buffer's bytes; what: 0 new, 1 blended, 2 unchanged, 3 a jump, 4 no snapshot, 5 the one before as it was drawn halfway, and above its 8 bits how far the shaders read (for 4: the length)
static FILE *g_ibd; static uint64_t g_ibd_from = ~0ull, g_ibd_n;
static void ib_dump_open(void) {
    static int once; if (once++) return; const char *e = getenv("DM_IB_DUMP"); int used = 0; unsigned long long a, b;
    if (e && sscanf(e, "%llu:%llu:%n", &a, &b, &used) == 2 && used && (g_ibd = fopen(e + used, "wb"))) { g_ibd_from = a; g_ibd_n = b; }
}
static struct { uint64_t mesh; uint32_t count, base; } g_ibd_draw;
static void ib_dump(int st, int sl, uint32_t len, uint32_t use, uint32_t what, const void *data);
static inline uint64_t ib_mix(uint64_t h, uint64_t v) { h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2); h *= 0xff51afd7ed558ccdull; return h ^ (h >> 32); }
static int ib_hgrow(ib_frame *f) {
    uint32_t nc = f->hcap ? f->hcap * 2 : 4096; uint64_t *k = calloc(nc, sizeof *k); uint32_t *h = calloc(nc, sizeof *h), *t = calloc(nc, sizeof *t), *n = calloc(nc, sizeof *n);
    if (!k || !h || !t || !n) { free(k); free(h); free(t); free(n); return 0; }
    for (uint32_t i = 0; i < f->hcap; i++) if (f->hkey[i]) { uint32_t j = (uint32_t)f->hkey[i] & (nc - 1); while (k[j]) j = (j + 1) & (nc - 1); k[j] = f->hkey[i]; h[j] = f->head[i]; t[j] = f->tail[i]; n[j] = f->hn[i]; }
    free(f->hkey); free(f->head); free(f->tail); free(f->hn); f->hkey = k; f->head = h; f->tail = t; f->hn = n; f->hcap = nc; return 1;
}
static int ib_find(const ib_frame *f, uint64_t key) {
    if (!f->hcap) return -1;
    for (uint32_t j = (uint32_t)key & (f->hcap - 1); f->hkey[j]; j = (j + 1) & (f->hcap - 1)) if (f->hkey[j] == key) return (int)j;
    return -1;
}
static ib_ent *ib_add(ib_frame *f, uint64_t key, const uint8_t *data, uint32_t len) {
    if ((f->n + 1) * 2 > f->hcap && !ib_hgrow(f)) return NULL;
    if (f->n == f->cap) { uint32_t c = f->cap ? f->cap * 2 : 4096; ib_ent *e = realloc(f->e, c * sizeof *e); if (!e) return NULL; f->e = e; f->cap = c; }
    size_t need = (len + 15u) & ~15u;
    if (f->used + need > f->size) { size_t s = f->size ? f->size * 2 : 4u << 20; while (s < f->used + need) s *= 2; uint8_t *m = realloc(f->mem, s); if (!m) return NULL; f->mem = m; f->size = s; }
    uint32_t j = (uint32_t)key & (f->hcap - 1); while (f->hkey[j] && f->hkey[j] != key) j = (j + 1) & (f->hcap - 1);
    ib_ent *e = &f->e[f->n++]; *e = (ib_ent){.key = key, .occ = f->hkey[j] ? f->hn[j] : 0, .len = len, .off = (uint32_t)f->used, .draw = g_ib_draw, .sub = g_ib_sub};
    memcpy(f->mem + f->used, data, len); f->used += need;
    if (!f->hkey[j]) { f->hkey[j] = key; f->head[j] = f->n; f->hn[j] = 1; } else { f->e[f->tail[j] - 1].next = f->n; f->hn[j]++; }
    f->tail[j] = f->n; return e;
}
// A word that may blend: an ordinary float (or zero) both times. Integers, texture handles and flags read as floats are denormal or far below anything a game computes.
static inline int ib_float(uint32_t a) { uint32_t x = a & 0x7fffffffu; return !x || (x > 0x2b8cbcccu /* 1e-12 */ && x < 0x4e6e6b28u /* 1e9 */); }
// How far b is from a: the words that changed, and of them those no small step explains, measured against their row of four (a matrix row, a vector), so that a component passing through
// zero is a step like the rest of its row
static void ib_measure(const uint32_t *a, const uint32_t *b, uint32_t n, uint32_t *changed, uint32_t *jumps, float *dist) {
    uint32_t c = 0, jn = 0; float ds = 0;
    for (uint32_t i = 0; i < n; i += 4) {
        if (a[i] == b[i] && a[i + 1] == b[i + 1] && a[i + 2] == b[i + 2] && a[i + 3] == b[i + 3]) continue;
        float m = 0;
        for (uint32_t k = i; k < i + 4; k++) if (ib_float(a[k]) && ib_float(b[k])) { float x, y; memcpy(&x, &a[k], 4); memcpy(&y, &b[k], 4); x = fabsf(x); y = fabsf(y); if (x > m) m = x; if (y > m) m = y; }
        for (uint32_t k = i; k < i + 4; k++) if (a[k] != b[k]) {
            c++; if (!ib_float(a[k]) || !ib_float(b[k])) { jn++; ds += 1; continue; }
            float x, y; memcpy(&x, &a[k], 4); memcpy(&y, &b[k], 4); float d = fabsf(x - y); jn += d > 0.35f * m && d > 1e-3f; ds += m > 0 ? d / m : 0;
        }
    }
    *changed = c; *jumps = jn; *dist = ds;
}
#include "nvn_bones.inc"
static uint32_t ib_blend_row(const uint32_t *a, const uint32_t *b, uint32_t *o) {   // four numbers of a kind of their own: those that moved a small step go halfway
    if (a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && a[3] == b[3]) return 0;
    float m = 0; uint32_t w = 0;
    for (int k = 0; k < 4; k++) if (ib_float(a[k]) && ib_float(b[k])) { float x, y; memcpy(&x, &a[k], 4); memcpy(&y, &b[k], 4); x = fabsf(x); y = fabsf(y); if (x > m) m = x; if (y > m) m = y; }
    for (int k = 0; k < 4; k++) if (a[k] != b[k] && ib_float(a[k]) && ib_float(b[k])) {
        float x, y; memcpy(&x, &a[k], 4); memcpy(&y, &b[k], 4); float d = fabsf(x - y);
        if (d > 0.35f * m && d > 1e-3f) continue;
        float v = x + (y - x) * 0.5f; memcpy(&o[k], &v, 4); w++;
    }
    return w;
}
static uint32_t bn_piece(const uint32_t *a, const uint32_t *b, uint32_t *o, uint32_t n, int flat) {   // a flat piece halfway: its place and size whole, its pictures and colours as far as they moved a small step
    uint32_t w = 0, at = flat & BN_PANE ? 7 : 4;
    for (uint32_t r = 0; r < n / 4; r++) {
        if (r >= at && !(flat & BN_PANE && r == BN_SIZE / 4)) { w += ib_blend_row(a + 4 * r, b + 4 * r, o + 4 * r); continue; }
        for (uint32_t k = 4 * r; k < 4 * r + 4; k++) if (a[k] != b[k]) { float x, y; memcpy(&x, a + k, 4); memcpy(&y, b + k, 4); x = 0.5f * (x + y); memcpy(o + k, &x, 4); w++; }
    }
    return w;
}
// What two buffers of one kind are: a figure's palette, a flat piece of the interface, or rows (kind: bn_rows). Asked when they are matched and again when they are blended, so the answer is kept (ib_want)
enum { IB_ROWS = 1 << 14 };
typedef struct { uint32_t bones; int flat, was_flat, rows; } ib_sort;
static ib_sort ib_sorted(const uint32_t *a, const uint32_t *b, uint32_t n, uint8_t *kind) {
    ib_sort s = {0}; if ((s.bones = bn_palette(a, b, n))) return s; if ((s.flat = bn_flat(b, n))) { s.was_flat = bn_flat(a, n); return s; } s.rows = n / 4 <= IB_ROWS ? bn_rows(a, b, n / 4, kind) : 0; return s;
}
static uint32_t ib_blend_as(const uint32_t *a, const uint32_t *b, uint32_t *o, uint32_t n, const ib_sort *is, uint8_t *kind) {   // is: what they are, or NULL to look; kind is written on
    uint32_t w = 0; ib_sort s; memcpy(o, b, n * 4ull);
    static int rows = -1; if (rows < 0) { const char *e = getenv("DM_INBETWEEN_BONES"); rows = e && !strcmp(e, "rows"); }   // =rows: every number by itself, the first way, which tears hands: a broken copy the checks must catch
    if (rows) { for (uint32_t i = 0; i < n; i += 4) w += ib_blend_row(a + i, b + i, o + i); return w; }
    if (is) s = *is; else { static uint8_t mine[IB_ROWS]; kind = mine; s = ib_sorted(a, b, n, kind); }
    if (s.bones) return bn_figure(s.bones, a, b, o); if (s.flat) return s.flat == s.was_flat ? bn_piece(a, b, o, n, s.flat) : 0; int k = s.rows; if (k < 0) return 0;
    for (uint32_t r = 0; r < n / 4; r++) {
        const uint32_t *x = a + 4 * r, *y = b + 4 * r;
        if (k && kind[r] == 9) continue;
        if (k && kind[r]) {
            if (!memcmp(x, y, 64)) continue;
            if (kind[r] == 2) { for (int i = 0; i < 16; i++) { float p, q; memcpy(&p, x + i, 4); memcpy(&q, y + i, 4); p = 0.5f * (p + q); memcpy(o + 4 * r + i, &p, 4); } w += 16; }
            else { uint32_t did = bn_place(x, y, o + 4 * r, kind[r], r + 8 <= n / 4 && kind[r + 4] == kind[r]); if (did == 8) kind[r + 4] = 9; w += did * 4; }
            continue;
        }
        w += ib_blend_row(x, y, o + 4 * r);
    }
    return w;
}
static uint32_t ib_blend(const uint32_t *a, const uint32_t *b, uint32_t *o, uint32_t n) { return ib_blend_as(a, b, o, n, NULL, NULL); }
// Whether two buffers of one kind are too far apart to be the same thing a step later. Figures and places never are: they are set halfway or taken as they are, whole
static int ib_far(const uint32_t *a, const uint32_t *b, uint32_t n, ib_sort *is, uint8_t *kind) {   // is, kind: what they are, for ib_blend_as
    uint32_t c = 0, j = 0; float d; *is = ib_sorted(a, b, n, kind); if (is->bones) return 0;
    if (is->flat) return is->flat != is->was_flat || bn_leap(a, b, is->flat); int k = is->rows; if (k < 0) return 1;
    if (!k) { ib_measure(a, b, n, &c, &j, &d); return j * 3 > c; }
    for (uint32_t r = 0; r < n / 4; r++) { uint32_t c1 = 0, j1 = 0; if (!kind[r]) ib_measure(a + 4 * r, b + 4 * r, 4, &c1, &j1, &d); else if (kind[r] != 9 && memcmp(a + 4 * r, b + 4 * r, 64)) c1 = 16; c += c1; j += j1; }
    return j * 3 > c;
}
static ubq_slot *ibq_slot(mtl_ubq *t, uint64_t addr) {
    uint32_t mask = t->cap - 1;
    for (uint32_t h = ubq_hash(addr, mask); t->slot[h].gen == t->gen; h = (h + 1) & mask) if (t->slot[h].addr == addr) return &t->slot[h];
    return NULL;
}
// A table of the same snapshots as t, which must outlive it: a slot is given bytes of its own only when its buffer is blended
static mtl_ubq *ibq_clone(const mtl_ubq *t) {
    mtl_ubq *b = mtl_ubq_begin(); if (!b) return NULL;
    while (b->cap < t->cap) if (!ubq_grow(b)) { mtl_ubq_release(b, 0); return NULL; }
    b->done = t->done; b->n = t->n;
    uint32_t mask = b->cap - 1;
    for (uint32_t i = 0; i < t->cap; i++) if (t->slot[i].gen == t->gen) {
        uint32_t h = ubq_hash(t->slot[i].addr, mask); while (b->slot[h].gen == b->gen) h = (h + 1) & mask;
        b->slot[h] = t->slot[i]; b->slot[h].gen = b->gen; b->slot[h].state = 0;
    }
    return b;
}
static uint8_t *ibq_own(mtl_ubq *b, ubq_slot *s) {
    ubq_slab *sl = b->cur_slab;
    if (!sl || sl->used + s->len > sl->len) { sl = ubq_slab_take(b, s->len); if (!sl) return NULL; }
    size_t off = sl->used; sl->used += s->len; s->cpu = sl->cpu + off; s->gpu = sl->gpu + off; s->buf = sl->buf; return s->cpu;
}
static void ib_dump(int st, int sl, uint32_t len, uint32_t use, uint32_t what, const void *data) {
    uint64_t f = g_ibs.frames; if (!g_ibd || f < g_ibd_from) return;
    if (f >= g_ibd_from + g_ibd_n) { fclose(g_ibd); g_ibd = NULL; MLOG("DM_IB_DUMP: written"); return; }
    struct { uint64_t q[6]; uint32_t d[6]; } r = {{f, IB.vs, IB.ps, IB.cs, g_ibd_draw.mesh, IB.target}, {(uint32_t)st, (uint32_t)sl, g_ibd_draw.count, g_ibd_draw.base, data ? len : 0, what | (data ? use : len) << 8}};
    fwrite(&r, sizeof r, 1, g_ibd); if (data) fwrite(data, len, 1, g_ibd);
}
// How far the shaders of a program read into each uniform slot. The game binds 256 bytes for the 128 a flat piece of the interface fills; what lies behind is whatever the memory held before, and it must
// not decide anything: with it, one of the two layers of a fighter's name went halfway and the other, read as a jump, did not. 0: not known to be read
static void ib_reach_of(uint64_t serial, int st, uint32_t *reach);   // nvn_mtl.m, after cb_len
static uint64_t ib_tex_slots(uint64_t serial);   // the same place: which of the first 64 texture slots the program's pixel shader reads
static inline void bh_fresh(const p_bind_handles *b);
static void ib_program(const p_bind_program *b) {
    static const int stage[3] = {0, 1, 5}; if (!b->prog) return;
    for (int i = 0; i < 3; i++) { int st = stage[i]; if (!(b->stages >> st & 1)) continue; uint32_t *r = IB.reach[st]; memset(r, 0, sizeof IB.reach[st]); ib_reach_of(b->prog->serial, st, r);
        if (st == 1) IB.slots = ib_tex_slots(b->prog->serial);
        for (int sl = 0; sl < IB_SLOTS; sl++) if (r[sl] && IB.ubo[st][sl].addr) IB.dirty[st] |= (uint16_t)(1u << sl); }   // still bound from the draws before: this program may read further
}
// A submission's buffers are listed in the order its draws read them, then matched all at once: many small pieces (the flat pieces of the interface, an effect's sprites) share one mesh and
// one pair of shaders, and one more or less of them early in the frame moves every later one's place
typedef struct { uint32_t e; uint64_t addr, hash; int st, sl; int32_t pair, like; uint32_t seen; int64_t lo, hi; struct { uint64_t mesh, vs, ps, cs, target; uint32_t count, base; } d; ib_sort is; int32_t with; uint32_t kind; } ib_want;   // is: what it and the entry with - 1 of the frame before are (with 0: not looked at), their rows' kinds at g_ibk.p + kind; e: its entry of this frame; pair: the entry of the frame before, or -1; like: that entry also when the step is a jump
static struct { ib_want *w; uint32_t n, cap; } g_ibw; static struct { uint8_t *p; uint32_t n, cap; } g_ibk;
static uint64_t ib_hash(const uint8_t *p, uint32_t len) { uint64_t h = len; for (uint32_t i = 0; i + 8 <= len; i += 8) { uint64_t v; memcpy(&v, p + i, 8); h = (h ^ v) * 0x9E3779B97F4A7C15ull; h ^= h >> 29; } return h; }
static uint64_t ib_picture(void) { uint64_t h = 0; for (uint64_t m = IB.slots; m; m &= m - 1) { int i = __builtin_ctzll(m); h = ib_mix(h, IB.tex[i] ^ (uint64_t)(uint32_t)i << 48); } return h; }
static int ib_nearly(void);
static void ib_note(mtl_ubq *t, uint64_t draw) {
    ib_frame *cf = &g_ib[g_ib_cur]; g_ib_draw++;
    for (int st = 0; st < IB_STAGES; st++) for (uint32_t m = IB.dirty[st]; m; m &= m - 1) {
        int sl = __builtin_ctz(m); const p_bind_buf *u = &IB.ubo[st][sl]; if (!u->addr) continue;
        ubq_slot *q = t ? ibq_slot(t, u->addr) : NULL; if (!q) { g_ibs.big++; if (g_ibd) ib_dump(st, sl, (uint32_t)u->size, 0, 4, NULL); continue; }
        uint32_t len = q->len & ~15u, use = IB.reach[st][sl]; use = use < len ? (use + 15) & ~15u : len;
        if (q->state & 0x80) { if (q->note < g_ibw.n) { ib_ent *e = &cf->e[g_ibw.w[q->note].e]; if (use > e->use) e->use = use; } continue; }   // read by a draw before this one: known by that draw
        q->state |= 0x80; q->note = UINT16_MAX; g_ibs.bufs++;
        uint64_t key = ib_mix(ib_mix(draw, (uint64_t)(st << 8 | sl)), len); if (!key) key = 1;
        if (g_ibw.n == g_ibw.cap) { uint32_t c = g_ibw.cap ? g_ibw.cap * 2 : 1024; ib_want *w = realloc(g_ibw.w, c * sizeof *w); if (!w) continue; g_ibw.w = w; g_ibw.cap = c; }
        // A flat piece is known by the picture on it as well, letters (whose picture is the whole alphabet) by the pane they were drawn over: a fighter's portrait and name are no other fighter's
        const uint32_t *w = (const uint32_t *)(const void *)q->cpu; uint32_t n = (use ? use : len) / 4; int flat = st ? 0 : bn_flat(w, n); uint64_t kin = key;
        if (flat && !ib_nearly()) { if (flat & BN_LENS) kin = ib_mix(key, BN_LENS); uint64_t pic = ib_picture(); if (flat & BN_PANE) IB.pane = ib_mix(ib_mix(draw, pic), 1); else pic = ib_mix(pic, IB.pane); key = ib_mix(kin, pic); if (!key) key = 1; }
        ib_ent *ce = ib_add(cf, key, q->cpu, len); if (!ce) continue;
        ce->st = (uint8_t)st; ce->sl = (uint8_t)sl; ce->kin = kin; if (flat) { float o[2]; bn_spot(w, flat, o); ce->flat = (uint8_t)flat; ce->at = bn_at_hash(w, flat); ce->ord = g_ib_ord++; ce->at_x = o[0]; ce->at_y = o[1]; }
        ce->use = use; if (g_ibw.n < UINT16_MAX) q->note = (uint16_t)g_ibw.n; else ce->use = len;
        g_ibw.w[g_ibw.n++] = (ib_want){(uint32_t)(ce - cf->e), u->addr, 0, st, sl, -1, -1, 0, -1, INT64_MAX, {g_ibd_draw.mesh, IB.vs, IB.ps, IB.cs, IB.target, g_ibd_draw.count, g_ibd_draw.base}};
    }
    memset(IB.dirty, 0, sizeof IB.dirty);
}
static void ib_match_near(void) {   // the first way, a broken copy to try a check against by hand (DM_INBETWEEN_MATCH=near): names of equal length on the fighter select changed places while they slid
    ib_frame *cf = &g_ib[g_ib_cur], *pf = &g_ib[!g_ib_cur];
    // What did not change is what it was: its own place first, then any place
    for (uint32_t i = 0; i < g_ibw.n; i++) { ib_want *w = &g_ibw.w[i]; ib_ent *ce = &cf->e[w->e]; int h = ib_find(pf, ce->key); if (h < 0) { w->pair = -2; continue; }
        for (uint32_t k = pf->head[h]; k; k = pf->e[k - 1].next) { ib_ent *x = &pf->e[k - 1]; if (x->occ != ce->occ) continue; if (!x->used && x->hash == ce->hash) { x->used = 1; w->pair = (int32_t)(k - 1); } break; } }
    for (uint32_t i = 0; i < g_ibw.n; i++) { ib_want *w = &g_ibw.w[i]; if (w->pair != -1) continue; ib_ent *ce = &cf->e[w->e]; int h = ib_find(pf, ce->key);
        for (uint32_t k = pf->head[h]; k; k = pf->e[k - 1].next) { ib_ent *x = &pf->e[k - 1]; if (!x->used && x->hash == ce->hash) { x->used = 1; w->pair = (int32_t)(k - 1); break; } } }
    // What moved: of those of its kind left over, the nearest one, unless even that is a jump
    for (uint32_t i = 0; i < g_ibw.n; i++) { ib_want *w = &g_ibw.w[i]; if (w->pair != -1) continue; ib_ent *ce = &cf->e[w->e]; int h = ib_find(pf, ce->key);
        const uint32_t *now = (const uint32_t *)(void *)(cf->mem + ce->off); uint32_t tried = 0; int32_t best = -1; float bd = 0;
        for (uint32_t k = pf->head[h]; k && tried < IB_GROUP; k = pf->e[k - 1].next) { ib_ent *x = &pf->e[k - 1]; if (x->used) continue; tried++;
            uint32_t c, j; float d; ib_measure((const uint32_t *)(void *)(pf->mem + x->off), now, ce->use / 4, &c, &j, &d);
            if (j * 3 <= c && (best < 0 || d < bd)) { best = (int32_t)(k - 1); bd = d; } }
        if (best >= 0) { pf->e[best].used = 1; w->pair = best; if (pf->e[best].occ != ce->occ) g_ibs.rematch++; } }
}
// What each buffer was a frame ago. The buffers of one key are one row of like pieces, in the order they were drawn, in both frames.
// Flat pieces of the interface are told first, by what they are and where. As many of a kind as before proves nothing: on a menu one drifting circle goes as another comes, in the same step, and every panel
// drawn between them was taken for its neighbour and drawn halfway to it. So, in turn (the key of a flat piece holds its picture):
//  · one at the very place where one of its key was, or else one of its kind with another picture, stood still: when the last two digits of the clock change places, neither went anywhere (so only when the place its
//    own picture was at is filled again as well);
//  · the only one of its key in both frames is the same one. Letters say little of themselves (one picture, the whole alphabet, and the pane drawn before them, which is another when the menu's chosen
//    item goes to the end of the order): here and in all that follows a line is the same one only when it is close by or goes with what it was drawn next to;
//  · before that and after it, one drawn next to a piece that is known, that went the way that piece went, and was drawn next to it before, is the same one (a portrait's shadow, its name);
//  · the others are lined up between the known ones (ib_order), as below, by where each was going;
//  · what is left (another picture, another pane under the letters) is lined up without regard to the picture, and is the same thing only when it is close by;
//  · pieces drawn side by side in both frames that went exactly the same way go halfway together or not at all, and so do the layers that lie on one another in both; so do letters with their outline and with the pane under them, when one of these is new (an item that is chosen);
//  · the other buffers of a flat piece's draw (its colours) are those of the draw it was: they say nothing of where they belong.
// All others:
//  · as many as before: each is the one in its place. The pieces of a sliding menu lie as close to a neighbour's old place as to their own, so nearness says nothing there, and order does.
//  · more or fewer: the row that keeps the order, leaves out exactly the difference, and moves its pieces the least in all (squared distances: many small steps, not a few leaps).
//  · then two that changed places (a scene's objects are drawn by their distance) are told by the exchange making both steps far smaller.
// A piece whose step is still a jump is drawn where it now is.
enum { IB_GAPS = 16, IB_GAPS_FLAT = 96, IB_SWAP = 48, IB_WORK = 1 << 16 };
static float ib_step(const uint32_t *a, const uint32_t *b, uint32_t n) {   // how far apart two buffers are: squared, a changed handle or flag counting as very far
    float s = 0;
    for (uint32_t i = 0; i < n; i++) if (a[i] != b[i]) { if (!ib_float(a[i]) || !ib_float(b[i])) { s += 1e8f; continue; } float x, y; memcpy(&x, &a[i], 4); memcpy(&y, &b[i], 4); s += (x - y) * (x - y); }
    return s < 1e30f ? s : 1e30f;
}
static const uint32_t *ib_data(const ib_frame *f, const ib_ent *e) { return (const uint32_t *)(const void *)(f->mem + e->off); }
static float ib_way(const ib_frame *pf, const ib_ent *x, const ib_frame *cf, const ib_ent *ce) {   // of two flat pieces: how far apart, from where it was going; near where it was, for what turns back or stops; and less far when it is on its way there, for what slides in and brakes (a fighter's tile goes 274 pixels, then 130, then 48: held to its last step alone it took the next one's place)
    if (ce->at == x->at) return 0; static const float stay[2]; const uint32_t *a = ib_data(pf, x), *b = ib_data(cf, ce); float on = bn_gap(a, b, ce->flat, x->go), d = fminf(on, 2 * bn_gap(a, b, ce->flat, stay) + 0.002f);
    float gg = x->go[0] * x->go[0] + x->go[1] * x->go[1], t = gg > 0 ? ((ce->at_x - x->at_x) * x->go[0] + (ce->at_y - x->at_y) * x->go[1]) / gg : 0; if (!(t > 0 && t < 1)) return d;
    float part[2] = {t * x->go[0], t * x->go[1]}; return fminf(d, bn_gap(a, b, ce->flat, part) + on / 16);
}
static float ib_cost(const ib_frame *pf, uint32_t k, const ib_frame *cf, const ib_ent *ce) {
    const ib_ent *x = &pf->e[k]; if (!ce->flat || ce->flat != x->flat) return x->hash == ce->hash ? 0 : ib_step(ib_data(pf, x), ib_data(cf, ce), ce->use / 4);
    if (ce->at == x->at) return 0; return ib_way(pf, x, cf, ce) + (ce->use >= 128 ? 0.1f * bn_tint(ib_data(pf, x), ib_data(cf, ce), ce->flat) : 0);
}
static float ib_off(const ib_frame *pf, uint32_t k, const ib_frame *cf, const ib_ent *ce) { const ib_ent *x = &pf->e[k]; return ce->flat && ce->flat == x->flat && ce->key == x->key ? ib_way(pf, x, cf, ce) : ib_cost(pf, k, cf, ce); }   // held against a limit: the colour counts only for what has another picture (letters fade in)
// One buffer is the other a step later. Drawn where it now is all the same when the step is a jump: too far, or, for a flat piece, far both from where it was and from where it was going (one gone and another of its kind come elsewhere look like that)
static void ib_pair(ib_frame *pf, uint32_t k, ib_frame *cf, ib_want *w) {
    ib_ent *x = &pf->e[k], *ce = &cf->e[w->e]; x->used = 1; w->pair = w->like = (int32_t)k; if (x->hash == ce->hash) return;
    if (ce->flat) { ce->go[0] = ce->at_x - x->at_x; ce->go[1] = ce->at_y - x->at_y; if (ce->at == x->at) return; if ((fabsf(ce->go[0]) > 0.25f || fabsf(ce->go[1]) > 0.25f) && (fabsf(ce->go[0] - x->go[0]) > 0.25f || fabsf(ce->go[1] - x->go[1]) > 0.25f)) { w->pair = -7; return; } }
    static uint8_t kind[IB_ROWS]; if (ib_far(ib_data(pf, x), ib_data(cf, ce), ce->use / 4, &w->is, kind)) { w->pair = -7; return; }   // -7: known, and a jump
    uint32_t rows = w->is.rows > 0 ? ce->use / 16 : 0; w->with = 0;   // kept for the blend
    if (g_ibk.n + rows > g_ibk.cap) { uint32_t c = 2 * (g_ibk.n + rows) + 65536; uint8_t *p = realloc(g_ibk.p, c); if (!p) return; g_ibk.p = p; g_ibk.cap = c; }
    if (rows) memcpy(g_ibk.p + g_ibk.n, kind, rows); w->kind = g_ibk.n; g_ibk.n += rows; w->with = (int32_t)k + 1;
}
static void *ib_room(int which, size_t need) {   // working memory that grows and stays
    static struct { void *p; size_t n; } m[11]; if (need > m[which].n) { free(m[which].p); m[which].n = need * 2; if (!(m[which].p = malloc(m[which].n))) m[which].n = 0; } return m[which].p;
}
// A row of flat pieces where some went as others came: the way to line it up that leaves out any number on both sides, each at the price of a step of 70 pixels of 1920. The total
static float ib_row_free(const ib_frame *pf, const ib_frame *cf, const uint32_t *was, uint32_t np, ib_want *const *now, uint32_t nc, int32_t *to) {
    const float out = 0.005f; uint32_t w = nc + 1; float *best = ib_room(1, (size_t)(np + 1) * w * sizeof *best); uint8_t *took = ib_room(2, (size_t)(np + 1) * w); if (!best || !took) return 1e38f;
    for (uint32_t p = 0; p <= np; p++) for (uint32_t c = 0; c <= nc; c++) { float b = p || c ? 1e38f : 0; uint8_t t = 0;
        if (p && c) { b = best[(p - 1) * w + c - 1] + ib_cost(pf, was[p - 1], cf, &cf->e[now[c - 1]->e]); t = 1; }
        if (p && best[(p - 1) * w + c] + out < b) { b = best[(p - 1) * w + c] + out; t = 2; }
        if (c && best[p * w + c - 1] + out < b) { b = best[p * w + c - 1] + out; t = 3; }
        best[p * w + c] = b; took[p * w + c] = t; }
    for (uint32_t c = 0; c < nc; c++) to[c] = -5;
    for (uint32_t p = np, c = nc; p || c; ) { uint8_t t = took[p * w + c]; if (t == 1) to[c - 1] = (int32_t)was[p - 1]; p -= t != 3; c -= t != 2; }
    return best[np * w + nc];
}
// Lines up np buffers of the frame before with nc of this one, both in the order they were drawn. near: they are the same thing only when they are close by (squared, on the screen); 0: when it is no jump
static void ib_row(ib_frame *pf, ib_frame *cf, const uint32_t *was, uint32_t np, ib_want *const *now, uint32_t nc, float near) {
    if (!nc) return; int flat = cf->e[now[0]->e].flat; uint32_t gaps = np > nc ? np - nc : nc - np, both = np < nc ? np : nc, most = flat ? IB_GAPS_FLAT : IB_GAPS;
    float *cost = ib_room(0, nc * sizeof *cost), *best = NULL, total = 0; uint8_t *took = NULL; for (uint32_t i = 0; i < nc; i++) now[i]->pair = -5; if (!cost || !np) return;   // -5: looked at, and new or a jump
    if (gaps && gaps <= most && (uint64_t)gaps * both <= IB_WORK) { best = ib_room(1, (size_t)(gaps + 1) * (both + 1) * sizeof *best); took = ib_room(2, (size_t)(gaps + 1) * (both + 1)); }
    if (!gaps) for (uint32_t i = 0; i < both; i++) now[i]->pair = (int32_t)was[i];
    else if (!best || !took) {   // too many new or gone to line up: what is the same from the front and from the back is the same, the rest is drawn where it now is
        uint32_t a = 0; while (a < both && pf->e[was[a]].hash == cf->e[now[a]->e].hash) { now[a]->pair = (int32_t)was[a]; a++; }
        for (uint32_t b = 0; b < both - a && pf->e[was[np - 1 - b]].hash == cf->e[now[nc - 1 - b]->e].hash; b++) now[nc - 1 - b]->pair = (int32_t)was[np - 1 - b];
    } else {   // best[g][i]: the least total with the first i of the shorter row placed and g of the longer one left out so far
        int longer_was = np > nc; uint32_t w = both + 1;
        for (uint32_t g = 0; g <= gaps; g++) for (uint32_t i = 0; i <= both; i++) {
            float keep = 1e38f, skip = g ? best[(g - 1) * w + i] : 1e38f;
            if (i) { uint32_t l = i - 1 + g; float c = longer_was ? ib_cost(pf, was[l], cf, &cf->e[now[i - 1]->e]) : ib_cost(pf, was[i - 1], cf, &cf->e[now[l]->e]); keep = best[g * w + i - 1] + c; } else if (!g) keep = 0;
            took[g * w + i] = keep <= skip; best[g * w + i] = keep <= skip ? keep : skip;
        }
        uint32_t g = gaps, i = both; while (i || g) if (i && took[g * w + i]) { uint32_t l = i - 1 + g; if (longer_was) now[i - 1]->pair = (int32_t)was[l]; else now[l]->pair = (int32_t)was[i - 1]; i--; } else g--;
    }
    uint32_t mv[IB_SWAP], n = 0, many = 0;
    for (uint32_t i = 0; i < nc; i++) { cost[i] = 0; if (now[i]->pair >= 0 && (cost[i] = ib_cost(pf, (uint32_t)now[i]->pair, cf, &cf->e[now[i]->e])) > 0) { total += cost[i]; if (n < IB_SWAP) mv[n++] = i; else many = 1; } }
    if (flat && total > 0.01f && (uint64_t)np * nc <= IB_WORK) { int32_t *to = ib_room(7, nc * sizeof *to);
        if (to && ib_row_free(pf, cf, was, np, now, nc, to) - 0.005f * gaps < 0.25f * total) { for (uint32_t i = 0; i < nc; i++) now[i]->pair = to[i]; many = 1; } }
    if (!many) for (int again = 1, turn = 0; again && turn < 8; turn++) { again = 0;
        for (uint32_t a = 0; a < n; a++) for (uint32_t b = a + 1; b < n; b++) { ib_want *x = now[mv[a]], *y = now[mv[b]]; float had = cost[mv[a]] + cost[mv[b]]; if (had <= 0) continue;
            float cx = ib_cost(pf, (uint32_t)y->pair, cf, &cf->e[x->e]); if (cx >= 0.25f * had) continue;
            float cy = ib_cost(pf, (uint32_t)x->pair, cf, &cf->e[y->e]); if (cx + cy >= 0.25f * had) continue;
            int32_t t = x->pair; x->pair = y->pair; y->pair = t; cost[mv[a]] = cx; cost[mv[b]] = cy; g_ibs.rematch++; again = 1; } }
    for (uint32_t i = 0; i < nc; i++) { ib_want *w = now[i]; if (w->pair < 0) continue; uint32_t k = (uint32_t)w->pair; if (near > 0 && ib_off(pf, k, cf, &cf->e[w->e]) > near) w->pair = -5; else ib_pair(pf, k, cf, w); }
}
// Which flat pieces of a row stood still
static void ib_still(ib_frame *pf, const uint32_t *was, uint32_t np, ib_frame *cf, ib_want *const *now, uint32_t nc) {
    for (uint32_t i = 0, to = 0; i < nc && np; i++) { if (now[i]->pair >= 0) continue; uint64_t at = cf->e[now[i]->e].at;
        for (uint32_t n = 0, j = to; n < np; n++, j = j + 1 < np ? j + 1 : 0) if (pf->e[was[j]].at == at && !pf->e[was[j]].used) { ib_pair(pf, was[j], cf, now[i]); to = j + 1 < np ? j + 1 : 0; break; } }
}
// The interface is drawn in one order, step after step. The known pieces that keep it (the longest run of them that does) say between which two of the frame before each piece of this one was drawn:
// lo and hi, by the numbers of the flat pieces there. A known piece that moved and does not keep the order did not move: the light on one portrait goes out and that on another comes on
static void ib_order(ib_frame *pf, ib_frame *cf, ib_want *const *f, uint32_t n) {
    uint32_t *tail = ib_room(3, 3 * (n + 1) * sizeof *tail), *back = tail + n + 1, *keep = back + n + 1, len = 0; if (!tail) return;
    for (uint32_t i = 0; i < n; i++) { keep[i] = 0; if (f[i]->pair < 0) continue; uint32_t o = pf->e[f[i]->pair].ord, a = 0, z = len;
        while (a < z) { uint32_t m = (a + z) / 2; if (pf->e[f[tail[m]]->pair].ord < o) a = m + 1; else z = m; }
        back[i] = a ? tail[a - 1] : UINT32_MAX; tail[a] = i; if (a == len) len++; }
    for (uint32_t i = len ? tail[len - 1] : UINT32_MAX; i != UINT32_MAX; i = back[i]) keep[i] = 1;
    int64_t lo = -1, hi = INT64_MAX;
    for (uint32_t i = 0; i < n; i++) { ib_ent *ce = &cf->e[f[i]->e]; if (keep[i]) { lo = pf->e[f[i]->pair].ord; continue; } f[i]->lo = lo; if (f[i]->pair >= 0 && ce->at != pf->e[f[i]->pair].at) { f[i]->pair = -7; ce->go[0] = ce->go[1] = 0; } }
    for (uint32_t i = n; i-- > 0; ) { if (keep[i]) hi = pf->e[f[i]->pair].ord; else f[i]->hi = hi; }
}
// The flat pieces of a row that are not known yet, those between the same two known ones at a time
static void ib_row_flat(ib_frame *pf, ib_frame *cf, const uint32_t *was, uint32_t np, ib_want *const *now, uint32_t nc, float near) {
    uint32_t *lw = ib_room(3, (np + 1) * sizeof *lw); ib_want **ln = ib_room(4, (nc + 1) * sizeof *ln); if (!lw || !ln) return;
    for (uint32_t i = 0, k; i < nc; i = k) { uint32_t n = 0, m = 0; int64_t lo = now[i]->lo, hi = now[i]->hi; k = i + 1; if (now[i]->pair >= 0 || now[i]->pair == -7) continue; ln[n++] = now[i];
        for (; k < nc && (now[k]->pair >= 0 || now[k]->pair == -7 || now[k]->lo == lo); k++) if (now[k]->pair < 0 && now[k]->pair != -7) ln[n++] = now[k];
        for (uint32_t j = 0; j < np; j++) if (!pf->e[was[j]].used && pf->e[was[j]].ord > lo && pf->e[was[j]].ord < hi) lw[m++] = was[j];
        ib_row(pf, cf, lw, m, ln, n, near); }
}
static int ib_nearly(void) { static int near = -1; if (near < 0) { const char *e = getenv("DM_INBETWEEN_MATCH"); near = e && !strcmp(e, "near"); } return near; }
// The row a want belongs to, in both frames: of this submission, and of the one with the same number a frame ago, or, when that had none, of that whole frame. The number of a want's turn keeps a row from being taken twice
static uint32_t ib_gather(const ib_frame *pf, const ib_frame *cf, const ib_want *w, uint32_t turn, ib_want **now, uint32_t *was, uint32_t *np) {
    int h = ib_find(pf, cf->e[w->e].key); uint32_t e0 = g_ibw.w[0].e, nc = 0, n = 0;
    for (uint32_t k = w->e + 1; k; k = cf->e[k - 1].next) if (k - 1 - e0 < g_ibw.n) { now[nc] = &g_ibw.w[k - 1 - e0]; now[nc++]->seen = turn; }
    if (h >= 0) { for (uint32_t k = pf->head[h]; k; k = pf->e[k - 1].next) if (pf->e[k - 1].sub == g_ib_sub) was[n++] = k - 1; if (!n) for (uint32_t k = pf->head[h]; k; k = pf->e[k - 1].next) was[n++] = k - 1; }
    *np = n; return nc;
}
// A flat piece drawn next to a known one, now and before, that went the same way. last: whatever was said of it so far, one goes with the other, also over a step that alone would be a jump
static void ib_beside(ib_frame *pf, uint32_t *const list, uint32_t n, ib_frame *cf, const ib_want *known, ib_want *w, int32_t by, float slack, int last) {
    if (known->pair < 0 || (last ? w->pair >= 0 : w->pair != -1)) return; const ib_ent *x = &pf->e[known->pair], *kn = &cf->e[known->e]; ib_ent *ce = &cf->e[w->e]; int64_t o = (int64_t)x->ord + by; if (o < 0 || o >= n) return;
    ib_ent *y = &pf->e[list[o]]; if ((y->used && w->like != (int32_t)list[o]) || (last ? y->kin != ce->kin : y->key != ce->key)) return;
    float dx = kn->at_x - x->at_x, dy = kn->at_y - x->at_y, mx = ce->at_x - y->at_x, my = ce->at_y - y->at_y, off = slack * (0.05f + fabsf(dx) + fabsf(dy)); if (!(fabsf(mx - dx) < off && fabsf(my - dy) < off)) return;
    float by_it[2] = {mx, my}; if (y->flat != ce->flat || bn_gap(ib_data(pf, y), ib_data(cf, ce), ce->flat, by_it) > slack * slack) return;   // and is the same shape: rings around one middle all go the same way
    if (!last) ib_pair(pf, list[o], cf, w); else { y->used = 1; w->pair = w->like = (int32_t)list[o]; ce->go[0] = mx; ce->go[1] = my; }
}
static void ib_beside_all(ib_frame *pf, uint32_t *const list, uint32_t nl, ib_frame *cf, ib_want *const *f, uint32_t n, float slack, int last) {
    for (uint32_t i = 1; i < n; i++) ib_beside(pf, list, nl, cf, f[i - 1], f[i], 1, slack, last);
    for (uint32_t i = n; i-- > 1; ) ib_beside(pf, list, nl, cf, f[i], f[i - 1], -1, slack, last);
}
static float ib_near(const ib_frame *cf, const ib_want *w) { return cf->e[w->e].flat & BN_LINE ? 0.02f : 0; }   // letters: some 130 pixels of 1920; 0: any step that is no jump
static int ib_close(const ib_frame *pf, uint32_t k, const ib_frame *cf, const ib_want *w) { float near = ib_near(cf, w); return !near || ib_off(pf, k, cf, &cf->e[w->e]) <= near; }
static void ib_match_flat(ib_frame *pf, ib_frame *cf, ib_want **now, uint32_t *was) {
    ib_want **f = ib_room(8, 2 * (g_ibw.n + 1) * sizeof *f), **l = f + g_ibw.n + 1; uint32_t *list = ib_room(9, (pf->n + 1) * sizeof *list), n = 0, nl = 0, np, left = 0; if (!f || !list) return;
    for (uint32_t i = 0; i < g_ibw.n; i++) if (cf->e[g_ibw.w[i].e].flat) f[n++] = &g_ibw.w[i];
    for (uint32_t k = 0; k < pf->n; k++) if (pf->e[k].flat) list[nl++] = k;
    uint32_t cap = 1024; while (cap < 2 * nl) cap *= 2; uint32_t *hd = ib_room(10, (2 * cap + nl + n) * sizeof *hd), *nx = hd + cap, *hn = nx + nl, *nn = hn + cap; if (!hd) return;   // the pieces of a step ago by their places, in the order they were drawn; hn, nn: those of now
    memset(hd, 0xff, cap * sizeof *hd); for (uint32_t k = nl; k-- > 0; ) { uint32_t b = (uint32_t)pf->e[list[k]].at & (cap - 1); nx[k] = hd[b]; hd[b] = k; }
    memset(hn, 0xff, cap * sizeof *hn); for (uint32_t k = n; k-- > 0; ) { uint32_t b = (uint32_t)cf->e[f[k]->e].at & (cap - 1); nn[k] = hn[b]; hn[b] = k; }
    for (int any = 0; any < 2; any++) for (uint32_t i = 0; i < n; i++) { const ib_ent *ce = &cf->e[f[i]->e]; int line = ce->flat & BN_LINE; if (f[i]->pair != -1 || (!any && !line)) continue;   // (panels with one picture between them: below, once their neighbours are known)
        if (any) { int h = ib_find(pf, ce->key), kept = h < 0 && line;   // another picture (or other letters) than what was here: only when the place its own was at is taken too. Else it slid here, onto its neighbour's old place
            for (uint32_t k = h < 0 ? 0 : pf->head[h]; k; k = pf->e[k - 1].next) { uint64_t at = pf->e[k - 1].at; if (at == ce->at) { kept = 0; break; }
                if (!kept && !pf->e[k - 1].used) for (uint32_t m = hn[(uint32_t)at & (cap - 1)]; m != UINT32_MAX && !kept; m = nn[m]) { const ib_ent *y = &cf->e[f[m]->e]; kept = y->at == at && y->kin == ce->kin; } }
            if (!kept) continue; }
        for (uint32_t k = hd[(uint32_t)ce->at & (cap - 1)]; k != UINT32_MAX; k = nx[k]) { const ib_ent *x = &pf->e[list[k]]; if (x->at != ce->at || (any ? x->kin != ce->kin : x->key != ce->key) || x->used || x->sub != ce->sub) continue;
            int own = 0; if (any) for (uint32_t m = hn[(uint32_t)x->at & (cap - 1)]; m != UINT32_MAX && !own; m = nn[m]) own = cf->e[f[m]->e].at == x->at && cf->e[f[m]->e].key == x->key;   // its own picture is still here: another layer
            if (!own) { ib_pair(pf, list[k], cf, f[i]); break; } } }
    for (uint32_t i = 0; i < n; i++) if (f[i]->seen != 1) { uint32_t nc = ib_gather(pf, cf, f[i], 1, now, was, &np); if (nc == 1 && np == 1 && now[0]->pair == -1 && !pf->e[was[0]].used && ib_close(pf, was[0], cf, now[0])) ib_pair(pf, was[0], cf, now[0]); }
    ib_beside_all(pf, list, nl, cf, f, n, 0.002f, 0);   // as good as exactly: what lies a pixel or two beside it may be another
    for (uint32_t i = 0; i < n; i++) if (f[i]->seen != 2 && f[i]->pair == -1) { uint32_t nc = ib_gather(pf, cf, f[i], 2, now, was, &np); ib_still(pf, was, np, cf, now, nc); }
    ib_order(pf, cf, f, n); ib_beside_all(pf, list, nl, cf, f, n, 0.02f, 0);
    for (uint32_t i = 0; i < n; i++) if (f[i]->seen != 3 && f[i]->pair == -1) { uint32_t nc = ib_gather(pf, cf, f[i], 3, now, was, &np); if (np) { ib_row_flat(pf, cf, was, np, now, nc, ib_near(cf, f[i])); ib_beside_all(pf, list, nl, cf, f, n, 0.02f, 0); } }
    for (uint32_t i = 0; i < n; i++) if (f[i]->pair < 0 && f[i]->pair != -7) l[left++] = f[i];
    for (uint32_t i = 0; i < left; i++) if (l[i]->seen != 4) { uint64_t kin = cf->e[l[i]->e].kin; uint32_t nc = 0; np = 0;   // no piece with their picture was there a step ago
        for (uint32_t k = i; k < left; k++) if (cf->e[l[k]->e].kin == kin) { now[nc++] = l[k]; l[k]->seen = 4; }
        for (uint32_t k = 0; k < nl; k++) if (!pf->e[list[k]].used && pf->e[list[k]].kin == kin && pf->e[list[k]].sub == g_ib_sub) was[np++] = list[k];
        if (np) { ib_still(pf, was, np, cf, now, nc); ib_row_flat(pf, cf, was, np, now, nc, 0.02f); } }   // 0.02: some 130 pixels of 1920
    ib_beside_all(pf, list, nl, cf, f, n, 0.02f, 1);
    // One layer of a panel that flies past was held for a leap, or left out, and another layer of it is known: they lay on one another a step ago and do now, whatever was drawn between them
    for (uint32_t i = 0; i < n; i++) { ib_want *w = f[i]; ib_ent *ce = &cf->e[w->e]; if (w->pair >= 0) continue;
        for (uint32_t j = 0; j < n && w->pair < 0; j++) { const ib_ent *y = &cf->e[f[j]->e]; if (y->at != ce->at || f[j]->pair < 0) continue; const ib_ent *x = &pf->e[f[j]->pair]; if (x->at == ce->at) continue;
            for (uint32_t k = hd[(uint32_t)x->at & (cap - 1)]; k != UINT32_MAX; k = nx[k]) { ib_ent *z = &pf->e[list[k]]; if (z->at != x->at || z->key != ce->key || z->flat != ce->flat) continue;
                if (z->used && w->like != (int32_t)list[k]) { ib_want *o = NULL; for (uint32_t m = 0; m < n && !o; m++) if (f[m]->like == (int32_t)list[k]) o = f[m]; if (o && o->pair >= 0) continue; if (o) o->like = -1; }   // taken by one whose step was a leap, or that has found its own since: that one is not it
                z->used = 1; w->pair = w->like = (int32_t)list[k]; ce->go[0] = y->go[0]; ce->go[1] = y->go[1]; break; } } }
    const ib_want *on = NULL;   // letters stay where they now are when the pane they were drawn on, or the line drawn at the same place, does and they moved
    for (uint32_t i = 0; i < n; i++) { ib_want *w = f[i], *o = i ? f[i - 1] : NULL; const ib_ent *ce = &cf->e[w->e]; if (!(ce->flat & BN_LINE)) { on = w; continue; }
        if (on && on->pair < 0 && w->pair >= 0 && pf->e[w->pair].at != ce->at) w->pair = -7;
        if (!o || cf->e[o->e].flat != ce->flat || cf->e[o->e].at != ce->at || (o->pair < 0) == (w->pair < 0)) continue;
        if (w->pair < 0) w = o; if (pf->e[w->pair].at != ce->at) w->pair = -7; }
    // The other buffers of their draws. Those of one draw follow one another in both frames
    for (uint32_t i = 0; i < g_ibw.n; i++) { const ib_want *w = &g_ibw.w[i]; const ib_ent *ce = &cf->e[w->e]; if (!ce->flat) continue;
        uint32_t a = i, z = i; while (a && cf->e[g_ibw.w[a - 1].e].draw == ce->draw) a--; while (z + 1 < g_ibw.n && cf->e[g_ibw.w[z + 1].e].draw == ce->draw) z++;
        for (uint32_t m = a; m <= z; m++) { ib_want *o = &g_ibw.w[m]; const ib_ent *oe = &cf->e[o->e]; if (oe->flat || o->pair != -1) continue; if (w->pair < 0) { o->pair = -5; continue; }
            uint32_t p = (uint32_t)w->pair, d = pf->e[p].draw; while (p && pf->e[p - 1].draw == d) p--;
            for (; p < pf->n && pf->e[p].draw == d; p++) { const ib_ent *x = &pf->e[p]; if (!x->used && x->st == oe->st && x->sl == oe->sl && x->key == oe->key) { ib_pair(pf, p, cf, o); break; } } } }
}
static void ib_match(void) {
    for (uint32_t i = 0; i < g_ibw.n; i++) { ib_ent *ce = &g_ib[g_ib_cur].e[g_ibw.w[i].e]; if (!ce->use) ce->use = ce->len; g_ibw.w[i].hash = ce->hash = ib_hash(g_ib[g_ib_cur].mem + ce->off, ce->use); }
    if (ib_nearly()) { ib_match_near(); return; }
    ib_frame *cf = &g_ib[g_ib_cur], *pf = &g_ib[!g_ib_cur]; if (!g_ibw.n) return;
    uint32_t *was = ib_room(5, (pf->n + 1) * sizeof *was), np; ib_want **now = ib_room(6, (g_ibw.n + 1) * sizeof *now); if (!was || !now) { for (uint32_t i = 0; i < g_ibw.n; i++) g_ibw.w[i].pair = -5; return; }
    ib_match_flat(pf, cf, now, was);
    for (uint32_t i = 0; i < g_ibw.n; i++) { ib_want *w = &g_ibw.w[i]; if (cf->e[w->e].flat) { if (w->pair == -1) w->pair = -2; continue; } if (w->pair != -1 || w->seen == 5) continue; int new = ib_find(pf, cf->e[w->e].key) < 0;
        uint32_t nc = ib_gather(pf, cf, w, 5, now, was, &np), n = 0, m = 0; for (uint32_t k = 0; k < nc; k++) if (now[k]->pair == -1) { now[n] = now[k]; now[n++]->pair = new ? -2 : -5; } for (uint32_t k = 0; k < np; k++) if (!pf->e[was[k]].used) was[m++] = was[k];
        if (m) ib_row(pf, cf, was, m, now, n, 0); }
}
static void ib_dump_want(const ib_want *w, const ib_ent *ce, uint32_t what, const void *data) {
    uint64_t vs = IB.vs, ps = IB.ps, cs = IB.cs, target = IB.target; IB.vs = w->d.vs; IB.ps = w->d.ps; IB.cs = w->d.cs; IB.target = w->d.target; g_ibd_draw.mesh = w->d.mesh; g_ibd_draw.count = w->d.count; g_ibd_draw.base = w->d.base;
    ib_dump(w->st, w->sl, ce->len, ce->use, what, data); IB.vs = vs; IB.ps = ps; IB.cs = cs; IB.target = target;
}
static void ib_apply(mtl_ubq *t, mtl_ubq **out) {
    ib_frame *cf = &g_ib[g_ib_cur], *pf = &g_ib[!g_ib_cur]; uint32_t figs = BN.figs; const uint8_t *const *ma = (const uint8_t *const *)&pf->mem, *const *mb = (const uint8_t *const *)&cf->mem;
    for (uint32_t i = 0; i < g_ibw.n; i++) { ib_want *w = &g_ibw.w[i]; const ib_ent *ce = &cf->e[w->e]; if (w->pair >= 0 && !w->st && !ce->flat && ce->use >= 64) bn_note_later(ma, pf->e[w->pair].off, mb, ce->off, ce->use / 16); }
    for (int turn = 0; turn < 2; turn++) { if (turn && BN.figs > figs) bn_hang(); for (uint32_t i = 0; i < g_ibw.n; i++) { if (BN.nlater && BN.figs) bn_note_all(); ib_want *w = &g_ibw.w[i]; ib_ent *ce = &cf->e[w->e]; const uint8_t *now = cf->mem + ce->off; if ((w->st == 5) == turn) continue;   // the figures' bones first: things ride on them
        uint32_t what = w->pair == -2 ? 0 : w->pair < 0 ? 3 : pf->e[w->pair].hash == ce->hash ? 2 : 1;
        if (g_ibd) ib_dump_want(w, ce, what, now);
        if (what != 1) { if (!what) g_ibs.fresh++; else if (what == 3) g_ibs.jumps++; else g_ibs.same++; continue; }
        if (!*out && !(*out = ibq_clone(t))) goto done;   // (no memory: drawn as it now is)
        ubq_slot *bq = ibq_slot(*out, w->addr); uint8_t *d; if (!bq || !(d = ibq_own(*out, bq))) continue;
        ubq_slot *q = ibq_slot(t, w->addr); if (ce->use < q->len) memcpy(d + ce->use, q->cpu + ce->use, q->len - ce->use);
        int known = w->with == w->pair + 1; g_ibs.words += ib_blend_as((const uint32_t *)(void *)(pf->mem + pf->e[w->pair].off), (const uint32_t *)(void *)now, (uint32_t *)(void *)d, ce->use / 4, known ? &w->is : NULL, known ? g_ibk.p + w->kind : NULL); g_ibs.blended++; if (g_ibd) ib_dump_want(w, ce, 5, d);   // (a recording has a hung figure as it was before it was hung)
    } }
done: for (uint32_t f = figs; f < BN.figs; f++) BN.fig[f].o = NULL;   // the bytes they are drawn with go with this submission
    g_ibw.n = g_ibk.n = 0;
}
static uint64_t ib_target(const p_set_rt *r) {
    const tex_t *t = r->n > 0 && r->color[0] ? r->color[0] : r->depth; if (!t) return 0;
    return ib_mix(ib_mix((uint64_t)t->d.width << 32 | t->d.height, (uint64_t)(uint32_t)t->d.format), (uint64_t)(uint32_t)r->n << 1 | (r->depth != NULL));
}
// The uniform snapshots to draw one submission's commands with the first time: those of t with what moved since the frame before set halfway, or NULL when nothing did (t is then used as it is)
mtl_ubq *nvn_ib_blend(const uint8_t *p, mtl_ubq *t) {
    uint64_t t0 = now_ns(); mtl_ubq *out = NULL; ib_dump_open();
    memset(IB.dirty, 0, sizeof IB.dirty);
    IB.pane = 0; for (int st = 0; st < IB_STAGES; st++) for (int sl = 0; sl < IB_SLOTS; sl++) if (IB.ubo[st][sl].addr) IB.dirty[st] |= (uint16_t)(1u << sl);   // bound by an earlier submission: this one may have a new snapshot
    for (;;) {
        op_hdr h; memcpy(&h, p, sizeof h); const void *a = p + 8;
        if (h.op == OP_END) break;
        switch (h.op) {
            case OP_BIND_PROGRAM: { const p_bind_program *b = a; uint64_t s = b->prog ? b->prog->serial : 0; if (b->stages & 1) IB.vs = s; if (b->stages & 2) IB.ps = s; if (b->stages & 0x20) IB.cs = s; ib_program(b); break; }
            case OP_SET_RT: IB.target = ib_target(a); break;
            case OP_BIND_VBUF1: { const p_bind_vbuf1 *b = a; if (!b->index) IB.vb = b->addr; break; }
            case OP_BIND_VBUF: { const p_bind_vbuf *b = a; if (!b->first && b->n > 0) IB.vb = (uint64_t)b->r[0].address; break; }
            case OP_BIND_UBO: case OP_BIND_UBO_SMALL: { p_bind_buf tmp; const p_bind_buf *b = bind_buf_rec(h.op, a, &tmp);
                if ((unsigned)b->stage < IB_STAGES && (unsigned)b->index < IB_SLOTS) { IB.ubo[b->stage][b->index] = *b; IB.dirty[b->stage] |= (uint16_t)(1u << b->index); } break; }
            case OP_BIND_TEX: case OP_BIND_TEX1: { p_bind_handles tmp; const p_bind_handles *b = bind_rec(h.op, a, &tmp); if (b->stage != 1 || b->n < 0 || b->n > 32) break;
                bh_fresh(b); for (int i = 0; i < b->n; i++) if ((unsigned)(b->first + i) < IB_TEX) IB.tex[b->first + i] = b->h[i]; break; }
            case OP_DRAW: { p_draw tmp; const p_draw *d = draw_rec(a, h.size, &tmp);
                uint16_t cd = IB.dirty[5]; IB.dirty[5] = 0; { g_ibd_draw.mesh = IB.vb; g_ibd_draw.count = (uint32_t)d->count; g_ibd_draw.base = (uint32_t)d->first; }
                ib_note(t, ib_mix(ib_mix(ib_mix(IB.vs, IB.ps), IB.target), (uint64_t)(uint32_t)d->count << 32 | (uint32_t)d->prim)); IB.dirty[5] = cd; break; }
            case OP_DRAW_IDX: { p_draw_idx tmp; const p_draw_idx *d = draw_idx_rec(a, h.size, &tmp);
                uint16_t cd = IB.dirty[5]; IB.dirty[5] = 0; { g_ibd_draw.mesh = d->ibuf; g_ibd_draw.count = (uint32_t)d->count; g_ibd_draw.base = (uint32_t)d->base_vertex; }
                ib_note(t, ib_mix(ib_mix(ib_mix(ib_mix(IB.vs, IB.ps), IB.target), d->ibuf), (uint64_t)(uint32_t)d->count << 32 | (uint32_t)d->base_vertex)); IB.dirty[5] = cd; break; }
            case OP_DISPATCH: { const p_dispatch *d = a; uint16_t keep[IB_STAGES]; memcpy(keep, IB.dirty, sizeof keep); for (int s = 0; s < IB_STAGES; s++) if (s != 5) IB.dirty[s] = 0;
                { g_ibd_draw.mesh = 0; g_ibd_draw.count = (uint32_t)d->x; g_ibd_draw.base = (uint32_t)d->y; }
                ib_note(t, ib_mix(ib_mix(IB.cs, 0xc0c0), (uint64_t)(uint32_t)d->x << 32 | (uint32_t)d->y)); keep[5] = 0; memcpy(IB.dirty, keep, sizeof keep); break; }
            default: break;
        }
        p += h.size;
    }
    if (t) for (uint32_t i = 0; i < t->cap; i++) if (t->slot[i].gen == t->gen) t->slot[i].state &= 0x7f;
    static int twice = -1; if (twice < 0) { const char *e = getenv("DM_INBETWEEN"); twice = e && atoi(e) == 2; }   // =2: both pictures the same, a broken copy to try a check against by hand
    ib_match(); if (!twice) ib_apply(t, &out); else g_ibw.n = g_ibk.n = 0; g_ib_sub++;
    if (out) mtl_ubq_seal(out);
    g_ibs.now += now_ns() - t0; return out;
}
// Before a submission's commands run again: what the first run found out about its snapshots no longer holds
void nvn_ib_again(mtl_ubq *t) { if (t) for (uint32_t i = 0; i < t->cap; i++) if (t->slot[i].gen == t->gen) t->slot[i].state = 0; }
// The frame is presented: what it read is what the next one blends from
void nvn_ib_frame(void) {
    bn_frame(); g_ib_sub = 0; g_ib_draw = g_ib_ord = 0; g_ib_cur = !g_ib_cur; ib_frame *f = &g_ib[g_ib_cur]; f->n = 0; f->used = 0; if (f->hcap) memset(f->hkey, 0, f->hcap * sizeof *f->hkey);
    g_ibs.ns += g_ibs.now; if (g_ibs.now > g_ibs.most) g_ibs.most = g_ibs.now; g_ibs.now = 0;
    if (!(++g_ibs.frames % 300)) MLOG("in-between pictures: over 300 frames, a frame has %.0f uniform buffers: %.0f blended (%.0f words), %.0f unchanged, %.1f new, %.1f jumps, %.1f matched out of order, %.1f without a snapshot; %.1f figures posed by their skeletons, %.1f whose skeleton is not known, %.1f things riding on a bone, %.1f bones or things turned round; %.2f ms to blend, %.2f in the slowest frame",
        g_ibs.bufs / 300.0, g_ibs.blended / 300.0, g_ibs.words / 300.0, g_ibs.same / 300.0, g_ibs.fresh / 300.0, g_ibs.jumps / 300.0, g_ibs.rematch / 300.0, g_ibs.big / 300.0, BN.known / 300.0, BN.unknown / 300.0, BN.rides / 300.0, BN.snaps / 300.0, g_ibs.ns / 300.0 / 1e6, g_ibs.most / 1e6), g_ibs = (typeof(g_ibs)){.frames = g_ibs.frames}, BN.known = BN.unknown = BN.rides = BN.snaps = BN.bones = 0;
}
