// The in-between pictures' pairing and blending (nvn_inbetween.inc) on the CPU, through nvn_ib_blend itself: command streams with their uniform snapshots go in, and what each draw would read halfway comes out.
//   t_inbetween                     made-up screens whose every piece is known: a menu standing still with more pieces than one row used to hold, a fighter select sliding open, name tags, a selection that leaps
//                                   above a panel; made-up figures whose joints and whose club must hold together; a frame in two submissions, the first of them gone by the second; and a crowd whose things in
//                                   hands are found as the plain search over every bone of every figure finds them, to the last bit, only faster
//   t_inbetween <dump> [<new dump>] a recording (DM_IB_DUMP) judged again by this code: nothing that stood still may be drawn elsewhere. The new dump is the recording with this code's verdicts, for tools that read them
// Another version of the file under test: -DIB_INC='"/path/nvn_inbetween.inc"'. The version before 22 Dec 2026, 12:00 must fail, and the one before 8:30 pm behind a lens
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "../nvn/nvn_obj.h"
#include "../nvn/nvn_mtl.h"
#define MLOG(...) (fprintf(stderr, __VA_ARGS__), fputc('\n', stderr))
#pragma clang diagnostic ignored "-Wunused-function"
// ---- what nvn_mtl.m gives it, without a graphics chip
typedef struct ubq_slab { uint8_t *cpu; uint64_t gpu; void *buf; size_t len, used; } ubq_slab;
typedef struct { uint64_t addr, gpu; uint8_t *cpu; void *buf; uint32_t len, copy_len, gen; uint8_t state; uint16_t note; } ubq_slot;
struct mtl_ubq { uint64_t done; uint32_t gen, cap, n; ubq_slot *slot; ubq_slab *cur_slab; uint8_t **mem; int nmem, cmem; };
uint64_t now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
static uint32_t ubq_hash(uint64_t a, uint32_t mask) { return (uint32_t)(((a >> 4) * 0x9E3779B97F4A7C15ull) >> 32) & mask; }
mtl_ubq *mtl_ubq_begin(void) { mtl_ubq *t = calloc(1, sizeof *t); t->gen = 1; t->cap = 512; t->slot = calloc(t->cap, sizeof *t->slot); return t; }
static uint8_t *room(mtl_ubq *t, size_t n) { if (t->nmem == t->cmem) t->mem = realloc(t->mem, (size_t)(t->cmem = t->cmem ? 2 * t->cmem : 64) * sizeof *t->mem); return t->mem[t->nmem++] = malloc(n); }
static ubq_slab *ubq_slab_take(mtl_ubq *t, size_t need) { size_t n = need > 1u << 20 ? need : 1u << 20; ubq_slab *s = (ubq_slab *)(void *)room(t, sizeof *s); *s = (ubq_slab){room(t, n), 0, NULL, n, 0}; return t->cur_slab = s; }
static int ubq_grow(mtl_ubq *t) {
    uint32_t nc = t->cap * 2; ubq_slot *ns = calloc(nc, sizeof *ns);
    for (uint32_t i = 0; i < t->cap; i++) if (t->slot[i].gen == t->gen) { uint32_t h = ubq_hash(t->slot[i].addr, nc - 1); while (ns[h].gen == t->gen) h = (h + 1) & (nc - 1); ns[h] = t->slot[i]; }
    free(t->slot); t->slot = ns; t->cap = nc; return 1;
}
void mtl_ubq_seal(mtl_ubq *t) { (void)t; }
void mtl_ubq_release(mtl_ubq *t, uint64_t f) { (void)f; if (!t) return; for (int i = 0; i < t->nmem; i++) free(t->mem[i]); free(t->mem); free(t->slot); free(t); }
static void put(mtl_ubq *t, uint64_t addr, const void *p, uint32_t len) {
    if (t->n * 2 >= t->cap) ubq_grow(t);
    uint32_t h = ubq_hash(addr, t->cap - 1); while (t->slot[h].gen == t->gen) h = (h + 1) & (t->cap - 1);
    uint8_t *m = room(t, len); memcpy(m, p, len); t->n++; t->slot[h] = (ubq_slot){addr, 0, m, NULL, len, len, t->gen, 0, 0};
}
static inline void bh_fresh(const p_bind_handles *b) { (void)b; }
#ifndef IB_INC
#define IB_INC "../nvn/nvn_inbetween.inc"
#endif
#include IB_INC
enum { PROGS = 1 << 16 };
static uint32_t g_reach[PROGS][3][16];   // how far each made-up program reads into each uniform slot
static void ib_reach_of(uint64_t serial, int st, uint32_t *reach) { memcpy(reach, g_reach[serial % PROGS][st == 5 ? 2 : st], sizeof g_reach[0][0]); }
static uint64_t ib_tex_slots(uint64_t serial) { (void)serial; return 1; }   // every pixel program reads texture slot 0

// ---- a frame's commands
static struct { uint8_t *p; size_t n, cap; uint64_t vs, ps, cs, target; } B;
static void op(uint32_t code, const void *a, size_t n) {
    size_t all = 8 + ((n + 7) & ~(size_t)7); if (B.n + all > B.cap) B.p = realloc(B.p, B.cap = 2 * (B.n + all) + 65536);
    op_hdr h = {code, (uint32_t)all}; memset(B.p + B.n, 0, all); memcpy(B.p + B.n, &h, 8); if (n) memcpy(B.p + B.n + 8, a, n); B.n += all;
}
static prog_t g_prog[PROGS]; static tex_t g_tex[256]; static uint64_t g_texh[256];
static void program(uint64_t s, int stages) { prog_t *p = &g_prog[s % PROGS]; p->serial = s; p_bind_program b = {p, stages}; op(OP_BIND_PROGRAM, &b, sizeof b); }
static void target(uint64_t h) {
    int i = 0; while (g_texh[i] && g_texh[i] != h) i++; g_texh[i] = h; g_tex[i].d.width = i + 1; g_tex[i].d.height = 1;
    p_set_rt r; memset(&r, 0, sizeof r); r.n = 1; r.color[0] = &g_tex[i]; op(OP_SET_RT, &r, sizeof r); B.target = h;
}
static void ubo(int st, int sl, uint64_t addr, uint32_t len) { p_bind_ubo_small u = {(uint16_t)st, (uint16_t)sl, len, addr}; op(OP_BIND_UBO_SMALL, &u, sizeof u); }
static void draw(uint64_t mesh, uint32_t count, uint32_t base) { p_draw_idx d; memset(&d, 0, sizeof d); d.ibuf = mesh; d.count = (int32_t)count; d.base_vertex = (int32_t)base; op(OP_DRAW_IDX, &d, offsetof(p_draw_idx, ind)); }
static mtl_ubq *g_t, *g_out;
static void frame_open(void) { B.n = 0; g_t = mtl_ubq_begin(); }
static void frame_run(void) { op(OP_END, NULL, 0); g_out = nvn_ib_blend(B.p, g_t); }
static void frame_next(void) { mtl_ubq_release(g_out, 0); mtl_ubq_release(g_t, 0); g_out = g_t = NULL; B.n = 0; }
static const float *half(uint64_t addr) {
    ubq_slot *s = ibq_slot(g_out ? g_out : g_t, addr);
    if (!s || !s->cpu) {
        fprintf(stderr, "FAIL: missing snapshot at %#llx\n", (unsigned long long)addr);
        exit(1);
    }
    return (const float *)(const void *)s->cpu;
}

// ---- where a flat piece is on the screen: its four corners. A pane has its size in row 33, a line of letters only its place. Many menus lay both out in space behind a lens (the last row 0 0 -1, not 0 0 0 1)
static int pane(const float *f, uint32_t len) { return len >= 34 * 16 && (f[14] == -1 || (f[24] == 0 && f[25] == 0 && f[132] != 0)) && isfinite(f[132]) && isfinite(f[133]); }
static int piece_like(const float *f, uint32_t len) {
    if (!(f[2] == 0 && f[6] == 0 && f[8] == 0 && f[9] == 0 && f[12] == 0 && f[13] == 0)) return 0;
    if (f[14] == -1) return len < 34 * 16 ? len <= 256 && f[15] > 0 : f[15] == 0 && f[1] == 0 && f[3] == 0 && f[4] == 0 && f[7] == 0 && f[132] >= 0 && f[133] >= 0 && f[132] < 1e5f && f[133] < 1e5f && !(f[28] == 0 && f[29] == 0 && f[30] == 0 && f[31] == 1);
    return f[14] == 0 && f[15] == 1 && fabsf(f[0]) + fabsf(f[1]) + fabsf(f[4]) + fabsf(f[5]) < 0.05f && fabsf(f[3]) < 4 && fabsf(f[7]) < 4;
}
static void onto(const float *clip, float *c) { for (int i = 0; i < 4; i++) { float w = clip[3 * i + 2] > 1e-3f ? clip[3 * i + 2] : 1e-3f; c[2 * i] = clip[3 * i] / w; c[2 * i + 1] = clip[3 * i + 1] / w; } }   // four corners before and after the division by their depth
static void corners(const float *f, uint32_t len, float c[8]) {
    int pn = pane(f, len); float x0 = 0, y0 = 0, x1 = 1, y1 = 1, clip[12]; if (pn) { x0 = f[134]; y0 = f[135]; x1 = x0 + f[132]; y1 = y0 - f[133]; }
    for (int i = 0; i < 4; i++) { float v[4] = {i & 1 ? x1 : x0, i & 2 ? y1 : y0, 0, 1}, q[4] = {v[0], v[1], 0, 1};
        if (pn) for (int r = 0; r < 3; r++) q[r] = f[16 + 4 * r] * v[0] + f[17 + 4 * r] * v[1] + f[19 + 4 * r];
        for (int r = 0; r < 3; r++) { const float *m = f + 4 * (r == 2 ? 3 : r); clip[3 * i + r] = m[0] * q[0] + m[1] * q[1] + m[2] * q[2] + m[3]; } }
    onto(clip, c);
}
// fmaxf leaves a NaN out, and a NaN is not over any limit: what is no number counts as endlessly far here, and every limit is asked as !(x <= limit)
static float most(float d, float v) { return isnan(v) ? INFINITY : fmaxf(d, v); }
static int numbers(const float *f, size_t n) { for (size_t i = 0; i < n; i++) if (!isfinite(f[i])) return 0; return 1; }
static int bn_numbers(const bn_m *m) { return numbers(m->m[0], 12); }
static float apart(const float *a, const float *b) { float d = 0; for (int i = 0; i < 8; i++) d = most(d, fabsf(a[i] - b[i])); return d; }   // the screen is 2 wide
static float gap(const bn_m *a, const bn_m *b) { float d = 0; for (int r = 0; r < 4; r++) for (int c = 0; c < 3; c++) d = most(d, fabsf(a->m[r][c] - b->m[r][c])); return d; }   // as bn_off, which leaves a NaN out

// ---- made-up screens
static int g_bad, g_n; static uint32_t g_seed = 1;
static float rnd(void) { g_seed = g_seed * 1664525u + 1013904223u; return (float)(g_seed >> 8) / (float)(1 << 24); }
typedef struct { int id, words, prog; uint32_t tex, count; float x, y, w, h, alpha; int tint; float deep, turn; } piece;   // words: a line of letters, not a pane; deep: how far behind the lens (0: no lens), turn: how far it is turned round its upright axis
enum { MAXP = 4096 }; static const float LX = 1.35803f, LY = 2.41421f, PAGE = 1303.6753f;   // the game's lens: a page of 1920x1080 this far away fills the screen
static struct { piece p[2][MAXP]; uint64_t addr[MAXP], mate[MAXP]; int n[2], cur; uint64_t next; } G;
static void put_piece(const piece *p, int i) {
    float f[192]; memset(f, 0, sizeof f); uint32_t len; float tint[3]; for (int k = 0; k < 3; k++) tint[k] = p->tint ? (float)(p->tint * (k + 3) % 8) / 7 : 1;
    for (int k = 0; k < 192; k++) f[k] = rnd() < 0.3f ? 0 : 1000 * (rnd() - 0.5f);   // what the shader has no use for is whatever the memory held before
    if (p->words && p->deep) { len = 256; float v[32] = {LX, 0, 0, LX * p->x, 0, -LY, 0, LY * p->y, 0, 0, -1.00005f, PAGE - 1, 0, 0, -1, PAGE, tint[0], tint[1], tint[2], p->alpha, 0, 0, 0, 0, tint[0], tint[1], tint[2], p->alpha, 0, 0, 0, 0}; memcpy(f, v, sizeof v); }
    else if (p->words) { len = 256; float v[32] = {1 / 960.f, 0, 0, p->x / 960, 0, -1 / 540.f, 0, p->y / 540, 0, 0, -1 / 300.f, 1 / 300.f, 0, 0, 0, 1, tint[0], tint[1], tint[2], p->alpha, 0, 0, 0, 0, tint[0], tint[1], tint[2], p->alpha, 0, 0, 0, 0}; memcpy(f, v, sizeof v); }
    else { len = 768; float v[28] = {1 / 960.f, 0, 0, 0, 0, 1 / 540.f, 0, 0, 0, 0, -1 / 300.f, 0, 0, 0, 0, 1, 1, 0, 0, p->x, 0, 1, 0, p->y, 0, 0, 1, -1}; memcpy(f, v, sizeof v);
        if (p->deep) { float k = p->deep / PAGE, s = sinf(p->turn), c = cosf(p->turn), l[32] = {LX, 0, 0, 0, 0, LY, 0, 0, 0, 0, -1.00005f, -1.00005f, 0, 0, -1, 0, k * c, 0, s, k * p->x, 0, k, 0, k * p->y, -k * s, 0, c, -p->deep, 1, -0.f, 0, 0}; memcpy(f, l, sizeof l); }
        for (int k = 0; k < 4; k++) f[52 + k] = k == 3 ? p->alpha / 255 : tint[k] / 255; f[112] = 1 / 256.f; f[113] = 1 / 256.f; f[114] = f[115] = 0; for (int k = 116; k < 132; k++) f[k] = 255;
        f[132] = p->w; f[133] = p->h; f[134] = -p->w / 2; f[135] = p->h / 2; }
    uint64_t a = G.addr[i] = G.next += 0x1000, b = G.mate[i] = G.next += 0x1000; put(g_t, a, f, len);
    float col[64] = {0}; col[0] = (float)(p->tex % 97) / 97; col[1] = (float)(p->tex % 89) / 89; col[2] = 0.5f; col[3] = 1; put(g_t, b, col, 256);
    program((uint64_t)p->prog, 3); p_bind_tex1 t = {1, 0, p->words ? 7 : p->tex}; op(OP_BIND_TEX1, &t, sizeof t); ubo(0, 0, a, len); ubo(1, 0, b, 256); draw(p->words ? 0xbeef : 0xcafe, p->words ? p->count : 6, 0);
}
static void begin(void) { memset(&G, 0, sizeof G); G.next = 1ull << 32; memset(g_ib, 0, sizeof g_ib); g_ib_cur = 0; g_ib_sub = 0; memset(&IB, 0, sizeof IB); }
static int g_lens;   // the same screens laid out behind a lens
static void add(piece p) { if (g_lens && !p.deep) p.deep = PAGE; G.p[G.cur][G.n[G.cur]++] = p; }
static void screen(const piece *p, float clip[12]) {   // its corners before the division by the depth
    float x0 = p->words ? 0 : -p->w / 2, y0 = p->words ? 0 : p->h / 2, w = p->words ? 1 : p->w, h = p->words ? 1 : p->h, k = p->words ? 1 : p->deep / PAGE;
    for (int i = 0; i < 4; i++) { float x = x0 + (i & 1 ? w : 0), y = y0 - (i & 2 ? h : 0), *c = clip + 3 * i;
        if (!p->deep) { c[0] = (p->x + x) / 960; c[1] = (p->y + y) / 540; c[2] = 1; } else { c[0] = LX * k * (p->x + cosf(p->turn) * x); c[1] = LY * k * (p->y + y); c[2] = (p->words ? PAGE : p->deep) + k * sinf(p->turn) * x; } }
}
// Draws the frame of the pieces added and judges its halfway picture. A piece that stood still must be where it is; one that moved must be where it is or exactly halfway; the pieces of one group (id / 16) all the one or all the other
static struct { int still, still_off, moved, wild, half, split, colour, broken; float worst; } J;   // broken: buffers with something in them that is no number
static void step(int judge) {
    int cur = G.cur; frame_open(); target(1); for (int i = 0; i < G.n[cur]; i++) put_piece(&G.p[cur][i], i); frame_run();
    static int group[1 << 16]; memset(group, 0, sizeof group);
    if (judge) for (int i = 0; i < G.n[cur]; i++) {
        const piece *p = &G.p[cur][i], *q = NULL; for (int k = 0; k < G.n[!cur]; k++) if (G.p[!cur][k].id == p->id) { q = &G.p[!cur][k]; break; }
        float is[8], now[8], was[8], mid[8], cn[12], cw[12]; corners(half(G.addr[i]), p->words ? 256 : 768, is); screen(p, cn); onto(cn, now); if (q) { screen(q, cw); onto(cw, was); }
        const float *mc = half(G.mate[i]); if (!(fabsf(mc[0] - (float)(p->tex % 97) / 97) <= 1e-4f) || !(fabsf(mc[1] - (float)(p->tex % 89) / 89) <= 1e-4f)) J.colour++;
        J.broken += !numbers(half(G.addr[i]), p->words ? 64 : 192) || !numbers(mc, 64);   // every number put in was one
        if (!q || apart(now, was) < 1e-6f) { J.still++; float d = apart(is, now); if (!(d <= 1e-5f)) { J.still_off++; J.worst = most(J.worst, d); } continue; }
        for (int k = 0; k < 12; k++) cw[k] = 0.5f * (cn[k] + cw[k]); onto(cw, mid);
        if (getenv("T_SAY") && !(apart(is, mid) < 1e-4f)) printf("   id %d.%d: was %.0f now %.0f, drawn at %.0f; %.0f %.0f %.0f\n", p->id / 16, p->id % 16, was[0] * 960, now[0] * 960, is[0] * 960, was[1] * 540, now[1] * 540, is[1] * 540);
        J.moved++; int what = apart(is, mid) < 1e-4f ? 1 : apart(is, now) < 1e-4f ? 2 : 4; J.wild += what == 4; J.half += what == 1;
        int g = p->id / 16, had = group[g]; group[g] |= what; if (had && group[g] != had) J.split++;
    }
    frame_next(); nvn_ib_frame(); G.cur = !cur; G.n[G.cur] = 0;
}
static void verdict(const char *name, float least) {   // least: the share of the moving pieces that must have gone halfway: a picture that never moves anything is no in-between picture
    if (g_lens) printf("behind a lens: ");
    int bad = J.still_off || J.wild || J.split || J.colour || J.broken || (float)J.half < least * (float)J.moved; g_bad += bad; g_n++;
    printf("%s: %s: %d still pieces, %d of them drawn elsewhere (at most %.0f of 1920 pixels off); %d moving, %d halfway, %d astray; %d things came apart; %d in another's colour; %d not numbers\n",
        bad ? "FAIL" : "ok  ", name, J.still, J.still_off, J.worst * 960, J.moved, J.half, J.wild, J.split, J.colour, J.broken); memset(&J, 0, sizeof J);
}
static void menu(int pieces, int f, int n) {   // Games & More: circles drift behind the panels and come and go; panels, words and frames stand still; the frame around what is chosen glows
    for (int i = 0; i < 7; i++) { int born = i * 11 % 40, age = (f + born) % 40; if (age < 33 - i % 3) add((piece){60000 + 16 * i + 16 * 8 * ((f + born) / 40 % 50), 0, 10, 5, 0, -700 + 200.f * i + 3.f * age, -300 + 9.f * age, 40 + 2.f * age, 40 + 2.f * age, 40 + age, 0, g_lens ? 10065.676f : 0, g_lens ? 0.02f * age * (i % 3 - 1) : 0}); }   // behind a lens some of them turn
    for (int i = 0; i < pieces; i++) { float x = -860 + 60.f * (i % 29), y = 480 - 26.f * (i / 29);
        if (i % 5 == 4) add((piece){16 * i, 1, 20, 0, 6 * (3 + i % 4), x, y, 0, 0, 1}); else add((piece){16 * i, 0, 10 + i % 3, 100 + i % 60, 0, x, y, 30 + i % 7 * 9, 20 + i % 4 * 8, i % 50 == 3 ? 60 + 6 * fabsf((float)(f % 60) - 30) : 255}); }
    (void)n;
}
static void reaches(void) { for (int k = 0; k < PROGS; k++) { g_reach[k][0][0] = k >= 20 && k < 30 ? 128 : 768; g_reach[k][1][0] = 16; } }
static void screens(void) {
    static const int sizes[] = {120, 450, 983, 1500};
    for (int s = 0; s < 4; s++) { begin(); for (int f = 0; f < 130; f++) { menu(sizes[s], f, 0); step(f > 0); } char t[80]; snprintf(t, sizeof t, "a menu of %d pieces that stands still", sizes[s]); verdict(t, 0.5f); }
    // The fighter select slides open: 86 portraits, each with a shadow, its picture, the outline and the letters of its name, come in from the right one column after another, slower and slower
    for (int extra = 0; extra < 2; extra++) { begin(); for (int f = 0; f < 90; f++) {
        for (int i = 0; i < (extra ? 700 : 0) + (extra && f % 2 ? 1 : 0); i++) add((piece){40000 + 16 * i, 0, 10, 9, 0, -900 + 2.5f * i, -500, 20, 20, 255});
        for (int i = 0; i < 86; i++) { float to = -890 + 140.f * (i % 13), y = 500 - 80.f * (i / 13), away = 1900 - 60.f * (i % 13), t = fminf(1, fmaxf(0, ((float)f - 2.f * (i % 7) - 1.f * (i / 13)) / 24)), x = to + away * (1 - t) * (1 - t); int id = 1000 + i;
            if (x > 1100) continue;   // not drawn before it is on the screen
            add((piece){16 * id, 0, 10, 30, 0, x + 4, y - 4, 136, 76, 128}); add((piece){16 * id + 1, 0, 10, 200 + i, 0, x, y, 132, 72, 255});
            add((piece){16 * id + 2, 1, 20, 0, 6 * (4 + i % 5), x - 30, y - 24, 0, 0, 1}); add((piece){16 * id + 3, 1, 21, 0, 6 * (4 + i % 5), x - 30, y - 24, 0, 0, 1}); }
        step(f > 0); } verdict(extra ? "the fighter select sliding open over 700 more pieces" : "the fighter select sliding open", 0.8f); }
    // Eight name tags over fighters that run and are thrown, one of them off and on the screen
    begin(); for (int f = 0; f < 300; f++) { for (int i = 0; i < 8; i++) { if (i == 3 && f / 37 % 2) continue; float x = 700 * sinf(0.03f * (f + 40 * i) * (1 + i % 3)), y = 300 * cosf(0.05f * (f + 23 * i)) + (f / 50 % 8 == i ? 150 * sinf(0.6f * f) : 0);
            add((piece){16 * i, 0, 10, 40, 0, x, y - 20, 32, 16, 255, i + 1}); add((piece){16 * i + 1, 1, 20, 0, 12, x - 9, y, 0, 0, 1, 0}); add((piece){16 * i + 2, 1, 21, 0, 12, x - 9, y, 0, 0, 1, i + 1}); }
        step(f > 0); } verdict("eight name tags", 0.9f);
    // The choice goes from one of six words to the next: the chosen one is drawn last, on a panel of another colour and with an outline; all stand still. Each has a label drawn before its panel, so after another word's, and after whose changes with the order. In the middle rings around one point, and now and then one more
    begin(); for (int f = 0; f < 240; f++) { int on = f / 20 % 6; for (int k = 0; k < 7; k++) { int i = k < 6 ? k : on, chosen = k == 6; if (k == on) continue; float x = -300 + 200.f * (i % 3), y = i < 3 ? 60 : -60;
            add((piece){16 * (30 + i), 1, 20, 0, 12, x - 80, y + 50, 0, 0, 1}); add((piece){16 * i, 0, 10, 100 + i + (chosen ? 97 * 89 : 0), 0, x, y, 180, 110, 255}); if (chosen) add((piece){16 * i + 2, 1, 21, 0, 6, x - 50, y + 10, 0, 0, 1}); add((piece){16 * i + 1, 1, 20, 0, 6, x - 50, y + 10, 0, 0, 1}); }
        for (int i = 0; i < 4 + (f / 30 % 2); i++) add((piece){16 * (20 + i), 0, 10, 50, 0, 9, 29, 452 + 46.f * i, 452 + 46.f * i, 255});
        step(f > 0); } verdict("the choice going from word to word", 0);
    // Two fighters' tiles, alike, slide in and brake: 274 pixels, then 130, then 48. Each comes to lie about where the other one was a step ago
    begin(); { static const float by[] = {60, 160, 274, 130, 48}; for (int f = 0; f < 170; f++) { float left = 672; for (int k = 0; k < 5 && k < f % 10 - 2; k++) left -= by[k];
        for (int i = 0; i < 2; i++) { float x = -500 + (90.f + 6 * (f / 10)) * i + left; add((piece){16 * (2 * (f / 10) + i), 0, 10, 30, 0, x, 100, 110, 72, 255}); add((piece){16 * (2 * (f / 10) + i) + 1, 0, 11, 31, 0, x, 100, 104, 66, 255}); }
        step(f % 10 > 0); } } verdict("two tiles that slide in and brake", 0.5f);
    // The clock: five digits side by side, each a picture of its own, the last ones changing all the time; two of them often change places
    begin(); for (int f = 0; f < 600; f++) { int v = 41999 - f * 5 / 3, d[5] = {v / 10000, v / 1000 % 10, v / 100 % 10, v / 10 % 10, v % 10}; for (int i = 0; i < 5; i++) add((piece){16 * i, 0, 10, 100 + 97 * 89 * d[i], 0, 760 + 27.f * i, 458, 40, 40, 255}); step(f > 0); } verdict("the clock", 0);
    // The frame around what is chosen, in nine pieces of one picture, goes from panel to panel, growing and shrinking, among 600 others
    begin(); static const float at[5][4] = {{-600, 200, 300, 120}, {-150, 200, 420, 120}, {300, 220, 260, 160}, {300, -100, 260, 90}, {-600, -100, 300, 120}}; for (int f = 0; f < 200; f++) { float t = fminf(1, (f % 40) / 5.f); const float *a = at[(f / 40 + 4) % 5], *b = at[f / 40 % 5]; float r[4]; for (int k = 0; k < 4; k++) r[k] = a[k] + (b[k] - a[k]) * t;
        for (int i = 0; i < 600; i++) add((piece){40000 + 16 * i, 0, 10, 9, 0, -900 + 3.f * i, -500, 20, 20, 255});
        for (int i = 0; i < 9; i++) { int cx = i % 3 - 1, cy = i / 3 - 1; add((piece){16 * 5 + i, 0, 12, 77, 0, r[0] + cx * (r[2] / 2 + 8), r[1] + cy * (r[3] / 2 + 8), cx ? 16 : r[2], cy ? 16 : r[3], 255}); }
        step(f > 0); } verdict("the frame of the choice in nine pieces", 0.7f);
}
// ---- a recording judged again
typedef struct { uint64_t q[6]; uint32_t d[6]; const uint8_t *data; uint64_t addr; size_t at; } rec;   // q: frame, vs, ps, cs, mesh, target; d: stage, slot, count, base, len, what | reach << 8
static int cmp_u64(const void *a, const void *b) { return memcmp(a, b, 5 * 8 + 32); }
typedef struct { uint64_t k[5]; float c[8], far, is[2]; } where;   // far: how far from there the halfway picture drew it, at is
static int replay(const char *path, const char *to) {
    FILE *f = fopen(path, "rb"); if (!f) { perror(path); return 1; }
    fseek(f, 0, SEEK_END); size_t size = (size_t)ftell(f); rewind(f); uint8_t *all = malloc(size); if (fread(all, 1, size, f) != size) return 1; fclose(f);
    rec *r = NULL; size_t n = 0, cap = 0, wrong = 0; int old = 1;
    for (size_t at = 0; at + 72 <= size; ) { rec x; memcpy(x.q, all + at, 48); memcpy(x.d, all + at + 48, 24); x.at = at; x.data = all + at + 72; if (at + 72 + x.d[4] > size) break; at += 72 + x.d[4];
        if (x.d[0] >= IB_STAGES || x.d[1] >= IB_SLOTS) { wrong++; continue; } if ((x.d[5] & 255) >= 4 || x.d[0] > 5) continue; if (x.d[5] >> 8) old = 0; x.addr = (1ull << 32) + (uint64_t)n * 0x20000; if (n == cap) r = realloc(r, (cap = cap ? 2 * cap : 1 << 16) * sizeof *r); r[n++] = x; }
    long frames = 0, pieces = 0, still = 0, off = 0, halfway = 0, torn = 0; float worst = 0; uint64_t worst_at = 0; where *was = NULL, *now = NULL; size_t nw = 0, nn = 0, cw = 0;
    if (to && (g_ibd = fopen(to, "wb"))) { g_ibd_from = 0; g_ibd_n = ~0ull >> 1; g_ibs.frames = n ? r[0].q[0] : 0; }
    for (size_t i = 0; i < n; ) {
        size_t e = i; while (e < n && r[e].q[0] == r[i].q[0]) e++;
        if (e - i > cw) { cw = 2 * (e - i); was = realloc(was, cw * sizeof *was); now = realloc(now, cw * sizeof *now); } nn = 0;
        for (size_t s = i; s < e; ) {   // one submission: its dispatches' buffers come first in the recording
            size_t z = s; while (z < e && r[z].d[0] == 5) z++; while (z < e && r[z].d[0] != 5) z++;
            frame_open(); const rec *l = NULL; uint64_t rt = 0;
            for (size_t k = s; k <= z; k++) { const rec *x = k < z ? &r[k] : NULL;
                int fresh = !x || !l || memcmp(l->q + 1, x->q + 1, 40) || l->d[2] != x->d[2] || l->d[3] != x->d[3] || x->d[0] < l->d[0] || (x->d[0] == l->d[0] && x->d[1] <= l->d[1]);
                if (l && fresh) { if (l->d[0] == 5) { p_dispatch d; memset(&d, 0, sizeof d); d.x = (int32_t)l->d[2]; d.y = (int32_t)l->d[3]; d.z = 1; op(OP_DISPATCH, &d, sizeof d); } else draw(l->q[4], l->d[2], l->d[3]); }
                if (!x) break;
                uint32_t use = x->d[5] >> 8; if (old) { const float *g = (const float *)(const void *)x->data; use = !x->d[0] && !x->d[1] && x->d[4] == 256 && piece_like(g, 256) ? 128 : x->d[4]; }
                uint64_t prog = x->d[0] == 5 ? x->q[3] : x->d[0] == 1 ? x->q[2] : x->q[1]; if (x->d[0] <= 1 || x->d[0] == 5) { uint32_t *reach = &g_reach[prog % PROGS][x->d[0] == 5 ? 2 : x->d[0]][x->d[1]]; if (use > *reach) *reach = use; }   // of the others (tessellation, geometry) the engine knows no reach either
                if (fresh) { if (x->q[5] != rt) { target(x->q[5]); rt = x->q[5]; } if (x->d[0] == 5) program(x->q[3], 0x20); else { program(x->q[1], 1); program(x->q[2], 2); } }
                put(g_t, x->addr, x->data, x->d[4]); ubo((int)x->d[0], (int)x->d[1], x->addr, x->d[4]); l = x; }
            frame_run();
            for (size_t k = s; k < z; k++) { rec *x = &r[k]; if (x->d[0] || x->d[4] < 64 || !piece_like((const float *)(const void *)x->data, x->d[4])) continue;
                uint32_t use = g_reach[x->q[1] % PROGS][0][x->d[1]]; if (use > x->d[4]) use = x->d[4]; float fd[192] = {0}; memcpy(fd, x->data, x->d[4] < 768 ? x->d[4] : 768); where *w = &now[nn++]; memset(w, 0, sizeof *w); w->k[0] = x->q[1]; w->k[1] = x->q[2]; w->k[2] = x->q[4]; w->k[3] = x->d[2]; w->k[4] = x->d[1] | (uint64_t)x->d[4] << 32;
                corners(fd, use, w->c); for (int c = 0; c < 8; c++) if (w->c[c] == 0) w->c[c] = 0; float is[8]; corners(half(x->addr), use, is); pieces++; float d = apart(is, w->c); const int sound = numbers(w->c, 8); torn += sound && !numbers(is, 8);
                if (!(d <= 1e-5f)) halfway++;
                w->far = !sound ? -1 : x->d[4] < 544 || (fabsf(w->c[0] - w->c[6]) > 1e-5f && fabsf(w->c[1] - w->c[7]) > 1e-5f) ? d : -1; w->is[0] = is[0]; w->is[1] = is[1]; }   // (a pane of no width or height shows nothing, nor does one recorded at no place)
            frame_next(); s = z;
        }
        nvn_ib_frame(); frames++; qsort(now, nn, sizeof *now, cmp_u64);
        for (size_t a = 0, z, w = 0; a < nn; a = z) {   // as many of a kind as stood at a place a step ago must be drawn there; one more came from somewhere and may be on its way (four bars of a gauge, one of them a step ahead)
            size_t had = 0, there = 0; for (z = a; z < nn && !cmp_u64(&now[a], &now[z]); z++) there += now[z].far <= 1e-5f; while (w < nw && cmp_u64(&was[w], &now[a]) < 0) w++; while (w < nw && !cmp_u64(&was[w], &now[a])) { w++; had++; }
            if (now[a].far < 0) continue; size_t stay = had < z - a ? had : z - a; still += (long)stay; if (there >= stay) continue; off += (long)(stay - there);
            for (size_t q = a; q < z; q++) if (now[q].far > 1e-5f) { if (getenv("T_SAY")) printf("   step %llu: vs %llu ps %llu count %llu at %.1f %.1f, drawn at %.1f %.1f\n", r[i].q[0], now[q].k[0], now[q].k[1], now[q].k[3], now[q].c[0] * 960, now[q].c[1] * 540, now[q].is[0] * 960, now[q].is[1] * 540); if (now[q].far > worst) { worst = now[q].far; worst_at = r[i].q[0]; } } }
        { where *t = was; was = now; now = t; nw = nn; } i = e;
    }
    if (g_ibd) fclose(g_ibd);
    const int bad = off || torn || wrong || !pieces;
    printf("%s: %s: %ld steps, %ld flat pieces, %ld of them drawn halfway; %ld stood still, %ld of those drawn elsewhere (at most %.0f of 1920 pixels, step %llu); %ld drawn at no number\n", bad ? "FAIL" : "ok  ", path, frames, pieces, halfway, still, off, worst * 960, (unsigned long long)worst_at, torn);
    if (wrong) printf("   %zu records of a stage or a slot there is not\n", wrong);
    if (!pieces) printf("   nothing to judge: no flat piece in the recording\n");
    return bad;
}
// ---- made-up figures: a body whose arm bends, a wing on it that comes out of nothing, and a club in the hand, a thousandth of a turn off the bone it rides on
enum { BONES = 5 };   // body, arm, hand, wing, the wing's tip
static const int16_t g_par[BONES] = {-1, 0, 1, 0, 3}; static const uint16_t g_order[BONES] = {0, 1, 2, 3, 4};
static const float g_joint[BONES][3] = {{0, 10, 0}, {2, 12, 0}, {6, 12, 0}, {0, 13, -1}, {0, 16, -4}}; static float g_rest[BONES][12];
static bn_m turned(float ang, float size, float x, float y, float z) { float c = cosf(ang) * size, s = sinf(ang) * size; return (bn_m){{{c, s, 0}, {-s, c, 0}, {0, 0, size}, {x, y, z}}}; }
static float g_hidden[2] = {1, 1};   // the body's size a step ago and now; when the two differ its arms are as small in both
static float g_squeeze[2] = {1, 1};   // the arm's thickness a step ago and now; the hand on it keeps its own size, as Sonic's shin does on his thigh
static void pose(uint32_t *w, bn_m *world, float bend, float wing, float squeeze, float body) {   // the palette; wing: how large it is, every bone of it that much smaller than the one before
    uint32_t N = BONES; memset(w, 0, 4 * (4 + 32 * BONES)); w[0] = N;
    for (int i = 0; i < BONES; i++) { int p = g_par[i]; const float *j = g_joint[i], *o = p < 0 ? (const float[3]){0, 0, 0} : g_joint[p]; bn_m l = turned(i == 1 ? bend : i == 2 ? -0.7f * bend : i > 2 ? 2 * bend : 0, i > 2 ? wing : 1, j[0] - o[0], j[1] - o[1], j[2] - o[2]), r, inv; if (i == 1) for (int k = 0; k < 3; k++) l.m[0][k] *= squeeze;
        if (g_hidden[0] != g_hidden[1] && p <= 0) for (int q = 0; q < 3; q++) for (int k = 0; k < 3; k++) l.m[q][k] *= p < 0 ? body : 0.01f / body;
        world[i] = p < 0 ? l : bn_mul(&l, &world[p]); if (i == 2 && squeeze != 1) { bn_m sum = turned(0.3f * bend, 1, 0, 0, 0); memcpy(world[i].m, sum.m, 36); }
        memcpy(&r, g_rest[i], sizeof r); bn_inv(&r, &inv); bn_m m = bn_mul(&inv, &world[i]); bn_put(w + 4, (uint32_t)i, &m); bn_put(w + 4 + 16 * BONES, (uint32_t)i, &m); w[4 + 16 * i + 15] = w[4 + 16 * (BONES + i) + 15] = 0x3f800000; }
}
static void as_rows(const bn_m *m, uint32_t *w) { float f[16] = {0}; f[15] = 1; for (int r = 0; r < 4; r++) memcpy(f + 4 * r, m->m[r], 12); memcpy(w, f, sizeof f); }
static void figure(const char *name, float bend, float wing0, float wing1, const bn_m *from, const bn_m *to, float off_by) {
    enum { W = 4 + 32 * BONES }; static uint32_t a[W], b[W], o[W]; bn_m wa[BONES], wb[BONES], h[BONES]; pose(a, wa, 0.2f, wing0, g_squeeze[0], g_hidden[0]); pose(b, wb, 0.2f + bend, wing1, g_squeeze[1], g_hidden[1]); b[1] = 0x3f99999a; bn_frame();   // (and the unused words at the head hold what they held)
    ib_blend(a, b, o, W);
    float worst = 0; for (int i = 0; i < BONES; i++) { bn_m r, m = bn_at(o + 4, (uint32_t)i); memcpy(&r, g_rest[i], sizeof r); h[i] = bn_mul(&r, &m); }
    for (int i = 1; i < BONES; i++) { const float *j = g_joint[i]; bn_m m = bn_at(o + 4, (uint32_t)g_par[i]); for (int k = 0; k < 3; k++) worst = most(worst, fabsf(j[0] * m.m[0][k] + j[1] * m.m[1][k] + j[2] * m.m[2][k] + m.m[3][k] - h[i].m[3][k])); }
    float size = 0; for (int k = 0; k < 3; k++) size = most(size, fabsf(sqrtf(bn_dot(h[2].m[k], h[2].m[k])) - sqrtf(bn_dot(wa[2].m[k], wa[2].m[k]))));   // the hand is as large in both steps
    // the arm is between its two angles, nearer to neither; joints and club also hold together in a picture that shows the figure as it was, or as it is
    const float turn = atan2f(h[1].m[0][1], h[1].m[0][0]) - atan2f(wa[1].m[0][1], wa[1].m[0][0]); const int halfway = g_hidden[0] < 1 ? fabsf(turn - bend) < 0.02f * bend : turn > 0.35f * bend && turn < 0.65f * bend;   // (one that was hidden shows as it is now)
    uint32_t fa[16], fb[16], fo[16], ca[16], cb[16], co[16]; as_rows(from, fa); as_rows(to, fb); bn_note(fa, fb, 4); ib_blend(fa, fb, fo, 16);
    bn_m tilt = turned(off_by, 1, 0, 0, 0), x = bn_mul(&tilt, &wa[2]), y = bn_mul(&tilt, &wb[2]), fh = bn_get(fo, 1); x = bn_mul(&x, from); y = bn_mul(&y, to); as_rows(&x, ca); as_rows(&y, cb); ib_blend(ca, cb, co, 16);
    bn_m want = bn_mul(&tilt, &h[2]), got = bn_get(co, 1); want = bn_mul(&want, &fh); float club = gap(&want, &got); const int broken = !numbers((const float *)(const void *)(o + 4), W - 4) || !numbers((const float *)(const void *)fo, 16) || !numbers((const float *)(const void *)co, 16), bad = broken || !(worst <= 0.02f) || !(club <= 0.004f) || !(size <= 0.02f) || !halfway; g_bad += bad; g_n++;
    printf("%s: %s: joints at most %.3f apart, the club at most %.4f from where the hand holds it, the hand %.0f%% off its size, the arm %.0f%% of its way%s\n", bad ? "FAIL" : "ok  ", name, worst, club, size * 100, turn / bend * 100, broken ? "; NOT ALL NUMBERS" : "");
}
static void second(void) {   // a thing in the hand (a figure of its own, its place is the hand's) with a part that rides on it; and hair: a figure whose first bone is a bone of the body
    enum { W = 4 + 32 * BONES }; static uint32_t a[W], b[W], o[W], a2[W], b2[W], o2[W], a3[W], b3[W], o3[W]; bn_m wa[BONES], wb[BONES], va[BONES], vb[BONES]; pose(a, wa, 0.2f, 1, 1, 1); pose(b, wb, 1.4f, 1, 1, 1); pose(a2, va, 0.1f, 1, 1, 1); pose(b2, vb, 0.9f, 1, 1, 1);
    memcpy(a3, a, sizeof a); memcpy(b3, b, sizeof b); bn_m r0, inv; memcpy(&r0, g_rest[0], sizeof r0); bn_inv(&r0, &inv);   // the hair: every bone as at rest, carried by the hand
    for (int i = 0; i < BONES; i++) for (int half = 0; half < 2; half++) { bn_m m = bn_mul(&inv, &wa[2]), n = bn_mul(&inv, &wb[2]); bn_put(a3 + 4, (uint32_t)(i + half * BONES), &m); bn_put(b3 + 4, (uint32_t)(i + half * BONES), &n); }
    const bn_m here = turned(0, 1, 5, 0.01f, 0), on = turned(0, 1, 7, 0.01f, 0); bn_m ha = bn_mul(&wa[2], &here), hb = bn_mul(&wb[2], &on), pa = bn_mul(&va[2], &ha), pb = bn_mul(&vb[2], &hb); uint32_t f[2][16], h[2][16], p[2][16], fo[16], ho[16], po[16];
    as_rows(&here, f[0]); as_rows(&on, f[1]); as_rows(&ha, h[0]); as_rows(&hb, h[1]); as_rows(&pa, p[0]); as_rows(&pb, p[1]);
    bn_frame(); ib_blend(a3, b3, o3, W); ib_blend(a, b, o, W); ib_blend(a2, b2, o2, W); bn_hang(); bn_note(p[0], p[1], 4); bn_note(h[0], h[1], 4); bn_note(f[0], f[1], 4); ib_blend(p[0], p[1], po, 16); ib_blend(h[0], h[1], ho, 16); ib_blend(f[0], f[1], fo, 16);
    bn_m r2, m = bn_at(o + 4, 2), m2 = bn_at(o2 + 4, 2), m3 = bn_at(o3 + 4, 0), fh = bn_get(fo, 1), hh = bn_get(ho, 1), ph = bn_get(po, 1); memcpy(&r2, g_rest[2], sizeof r2); m = bn_mul(&r2, &m); m2 = bn_mul(&r2, &m2); m3 = bn_mul(&r0, &m3);
    bn_m want = bn_mul(&m, &fh), part = bn_mul(&m2, &hh); float held = gap(&want, &hh), on_it = gap(&part, &ph), hair = gap(&m, &m3); int broken = 0; const uint32_t *all[] = {o, o2, o3}; for (int i = 0; i < 3; i++) broken |= !numbers((const float *)(const void *)(all[i] + 4), W - 4) || !bn_numbers((const bn_m *[]){&fh, &hh, &ph}[i]);
    const int bad = broken || !(held <= 0.004f) || !(on_it <= 0.004f) || !(hair <= 0.004f); g_bad += bad; g_n++;
    printf("%s: a thing in a hand, a part of that thing, and hair on a bone: %.4f, %.4f and %.4f from where they belong%s\n", bad ? "FAIL" : "ok  ", held, on_it, hair, broken ? "; NOT ALL NUMBERS" : "");
}
// ---- a frame in two submissions: hair is drawn with the first, the body it hangs on with the second. By then the first one's bytes belong to the graphics chip, or (gone) to somebody else: they must stay as they were
static void dispatch(uint64_t cs, uint64_t addr, const uint32_t *w, uint32_t words) { g_reach[cs][2][0] = 4 * words; put(g_t, addr, w, 4 * words); program(cs, 0x20); ubo(5, 0, addr, 4 * words); p_dispatch d; memset(&d, 0, sizeof d); d.x = (int32_t)cs; d.y = d.z = 1; op(OP_DISPATCH, &d, sizeof d); }
static void thing(uint64_t mesh, uint64_t addr, const bn_m *at) { uint32_t w[16]; as_rows(at, w); put(g_t, addr, w, 64); program(10, 3); ubo(0, 0, addr, 64); draw(mesh, 6, 0); }
// Projection rows, including the direction of view in the last row. A
// small pan blends every coefficient. A new view must stand on its own.
static void camera(void) {
    const float a[16] = {2,0,0,4, 0,3,0,6, 0,0,-1,-.5f, 0,0,-1,0};
    for (int cut = 0; cut <= 1; ++cut) {
        float angle = cut ? .7f : .08f, c = cosf(angle), s = sinf(angle);
        float b[16] = {2*c,0,2*s,6, 0,3,0,8, s,0,-c,-.5f, s,0,-c,0};
        uint32_t old[16], now[16], out[16];
        memcpy(old, a, sizeof a); memcpy(now, b, sizeof b);
        uint32_t moved = ib_blend(old, now, out, 16);
        float got[16]; memcpy(got, out, sizeof got);
        int bad = cut ? moved || memcmp(out, now, sizeof now) : moved != 16;
        if (!cut) for (int i = 0; i < 16; ++i)
            bad |= !(fabsf(got[i] - (a[i] + b[i]) / 2) < 1e-6f);
        g_bad += bad; ++g_n;
        printf("%s: camera %s\n", bad ? "FAIL" : "ok  ", cut ? "cut keeps the new view" : "turn moves halfway");
    }
    // Column matrices followed by their inverses. Averaging the two
    // inverses would not undo the rotation of the halfway pose.
    uint32_t pair[2][32] = {0}, out[32];
    for (int t = 0; t < 2; ++t) {
        bn_m m = turned(.4f * t, 1, 2 + 2*t, 3, 0), inv;
        bn_inv(&m, &inv);
        pair[t][15] = pair[t][31] = 0x3f800000;
        bn_set(pair[t], pair[t], 0, &m); bn_set(pair[t]+16, pair[t]+16, 0, &inv);
    }
    ib_blend(pair[0], pair[1], out, 32);
    bn_m m = bn_get(out, 0), back = bn_get(out+16, 0), one = bn_mul(&m, &back);
    bn_m mid = turned(.2f, 1, 3, 3, 0), unit = turned(0, 1, 0, 0, 0);
    int bad = !(gap(&m, &mid) < 1e-4f && gap(&one, &unit) < 1e-4f);
    g_bad += bad; ++g_n;
    printf("%s: a halfway place and its inverse\n", bad ? "FAIL" : "ok  ");
}
// Two instances of the same fighter. Reuse addresses by draw order, so
// only the poses can disambiguate them. After the swap, the first leaves.
static void twins(void) {
    enum { W = 4 + 32 * BONES };
    const int order[][2] = {{0,1}, {1,0}, {0,-1}};
    const float bends[][2] = {{.2f,1.2f}, {.24f,1.16f}, {.28f,0}};
    begin(); bn_frame();
    for (int t = 0; t < 3; ++t) {
        int count = t == 2 ? 1 : 2;
        frame_open(); target(1);
        for (int j = 0; j < count; ++j) {
            uint32_t w[W]; bn_m world[BONES];
            pose(w, world, bends[t][order[t][j]], 1, 1, 1);
            dispatch(42, 0x100000 + 0x1000*j, w, W);
        }
        frame_run();
        if (t) {
            int bad = !g_out;
            for (int j = 0; j < count; ++j) {
                int id = order[t][j];
                float angle = (bends[t-1][id] + bends[t][id]) * .5f;
                const uint32_t *p = (const uint32_t *)(const void *)half(0x100000 + 0x1000*j);
                bn_m arm = bn_at(p + 4, 1);
                bad |= !(fabsf(arm.m[0][0] - cosf(angle)) < .0001f &&
                         fabsf(arm.m[0][1] - sinf(angle)) < .0001f);
            }
            g_bad += bad; ++g_n;
            printf("%s: same fighter, %s\n", bad ? "FAIL" : "ok  ", t == 1 ? "drawing order reversed" : "one left");
        }
        frame_next(); nvn_ib_frame();
    }
}


static void two_submissions(int gone) {
    enum { W = 4 + 32 * BONES }; static uint32_t body[2][W], hair[2][W], drawn[W], later[W]; bn_m wb[2][BONES], wh[2][BONES], r0, r1, inv, place[2] = {turned(0, 1, 5, 0.01f, 0), turned(0, 1, 7, 0.01f, 0)}; memcpy(&r0, g_rest[0], sizeof r0); memcpy(&r1, g_rest[1], sizeof r1); bn_inv(&r0, &inv);
    for (int t = 0; t < 2; t++) { pose(body[t], wb[t], t ? 1.4f : 0.2f, 1, 1, 1); memcpy(hair[t], body[t], sizeof hair[t]); bn_m m = bn_mul(&inv, &wb[t][2]); for (int i = 0; i < 2 * BONES; i++) bn_put(hair[t] + 4, (uint32_t)i, &m); wh[t][1] = bn_mul(&r1, &m); }   // the hair hangs from the hand, stiff
    begin(); bn_frame(); mtl_ubq *t0 = NULL, *o0 = NULL; const uint32_t *first = NULL; int missed = 0, broken = 0; float held = 0;
    for (int t = 0; t < 2; t++) {
        frame_open(); target(1); dispatch(40, 0x100000, hair[t], W); frame_run();
        if (!t) missed += g_out != NULL; else { missed += !g_out; first = (const uint32_t *)(const void *)half(0x100000); memcpy(drawn, first, sizeof drawn); }
        if (!t || gone) frame_next(); else { t0 = g_t; o0 = g_out; g_t = g_out = NULL; B.n = 0; }
        bn_m rides = bn_mul(&wh[t][1], &place[t]); frame_open(); target(1); dispatch(41, 0x200000, body[t], W); thing(0xf00, 0x300000, &place[t]); thing(0xf01, 0x400000, &rides); frame_run();
        if (t) { missed += !g_out || BN.figs != 2 || !BN.rides; bn_m r2, m = bn_at((const uint32_t *)(const void *)half(0x200000) + 4, 2), at = bn_get((const uint32_t *)(const void *)half(0x300000), 1), is = bn_get((const uint32_t *)(const void *)half(0x400000), 1); memcpy(&r2, g_rest[2], sizeof r2);
            m = bn_mul(&r2, &m); m = bn_mul(&inv, &m); m = bn_mul(&r1, &m); m = bn_mul(&m, &at); held = gap(&m, &is);
            broken = !numbers((const float *)(const void *)drawn + 4, W - 4) || !numbers(half(0x200000) + 4, W - 4) || !numbers(half(0x300000), 16) || !numbers(half(0x400000), 16); }   // what rides on the hair goes where the body's hand carries it
        frame_next(); if (o0) { memcpy(later, first, sizeof later); mtl_ubq_release(o0, 0); mtl_ubq_release(t0, 0); } else memcpy(later, drawn, sizeof later); nvn_ib_frame();
    }
    int wrote = memcmp(drawn, later, sizeof drawn) != 0, bad = wrote || missed || broken || !(held <= 0.004f); g_bad += bad; g_n++;
    printf("%s: a frame in two submissions, the first %s: its bytes %s by the second, what rides on the hair %.4f from where it belongs%s%s\n", bad ? "FAIL" : "ok  ", gone ? "gone" : "kept", gone ? "not looked for" : wrote ? "WRITTEN ON" : "left alone", held, missed ? "; not the scene it should be" : "", broken ? "; NOT ALL NUMBERS" : "");
}
// ---- a crowd: twelve figures of 120 bones and 200 things, of which some are in their hands and some hang on what is in their hands. The searches as they were before they were made faster, to hold the ones in use against
static const bn_m *plain_drawn(bn_plc *p);
static int plain_ride(const bn_m *a, const bn_m *b, bn_m *h) {
    for (uint32_t k = 0; k < BN.places; k++) { bn_plc *p = &BN.place[k]; float d[3]; for (int i = 0; i < 3; i++) d[i] = p->b.m[3][i] - b->m[3][i];
        if (!p->ok || p->told == 1 || bn_dot(d, d) > BN_FAR * BN_FAR) continue;
        bn_m qb = bn_mul(b, &p->ib), qa; int have = 0; static const bn_m one = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 0}}}; if (bn_off(&qb, &one) < 0.01f) continue;
        for (uint32_t f = 0; f < BN.figs; f++) for (uint32_t i = 1; i < BN.fig[f].n; i++) { const bn_m *w = &BN.fig[f].b[i];
            if (fabsf(w->m[3][0] - qb.m[3][0]) > 0.02f || fabsf(w->m[3][1] - qb.m[3][1]) > 0.02f || fabsf(w->m[3][2] - qb.m[3][2]) > 0.02f || bn_off(w, &qb) > 0.02f) continue;
            if (!have) { qa = bn_mul(a, &p->ia); have = 1; } if (bn_off(&BN.fig[f].a[i], &qa) > 0.02f) continue;
            bn_m q = BN.fig[f].h[i]; const bn_m *v = &BN.fig[f].a[i]; for (int r = 0; r < 4; r++) for (int c = 0; c < 3; c++) q.m[r][c] += 0.5f * (qa.m[r][c] - v->m[r][c] + qb.m[r][c] - w->m[r][c]);
            *h = bn_mul(&q, plain_drawn(p)); return 1; } }
    return 0;
}
static const bn_m *plain_drawn(bn_plc *p) { if (!p->told) { bn_m h; p->told = 1; if (BN.figs && plain_ride(&p->a, &p->b, &h)) p->h = h; p->told = 2; } return &p->h; }
static int plain_deep(const bn_skel *s, uint32_t i) { int n = 0; for (int p = s->parent[i]; p >= 0; p = s->parent[p]) n++; return n; }
static void plain_hang(void) {
    for (uint32_t f = 0; f < BN.figs; f++) { bn_fig *x = &BN.fig[f]; int done = 0; for (uint32_t i = 0; i < x->n && !done; i++) { int deep = plain_deep(x->s, i); if (deep > 1) continue;
        for (uint32_t g = 0; g < BN.figs && !done; g++) { const bn_fig *y = &BN.fig[g]; if (g == f) continue; for (uint32_t j = 0; j < y->n; j++) {
            if (fabsf(y->b[j].m[3][0] - x->b[i].m[3][0]) > 1e-3f || fabsf(y->a[j].m[3][0] - x->a[i].m[3][0]) > 1e-3f || bn_off(&y->b[j], &x->b[i]) > 1e-3f || bn_off(&y->a[j], &x->a[i]) > 1e-3f || plain_deep(y->s, j) <= deep) continue;
            bn_m back; if (bn_off(&y->h[j], &x->h[i]) < 1e-3f || !bn_inv(&x->h[i], &back)) break; bn_m by = bn_mul(&back, &y->h[j]); done = 1;
            for (uint32_t k = 0; k < x->n; k++) { int p = (int)k; while (p >= 0 && p != (int)i) p = x->s->parent[p]; if (p < 0) continue;
                x->h[k] = bn_mul(&x->h[k], &by); for (uint32_t half = 0; half < 2; half++) { bn_m m = bn_at(x->o, k + half * x->n); m = bn_mul(&m, &by); bn_put(x->o, k + half * x->n, &m); } }
            break; } } } }
}
enum { CROWD = 12, MANY = 120, THINGS = 200 };
// Keep every correctness comparison, but time only the plain build.
#if __has_feature(address_sanitizer) || __has_feature(undefined_behavior_sanitizer)
enum { timed = 0 };
#else
enum { timed = 1 };
#endif
static double crowd_time(bn_m (*obj)[THINGS], int *hit, bn_m *h, int plain, const bn_plc *fresh) {   // every thing asked for once, from places not asked for yet: the best of some
    double best = 1e9; for (int again = 0; again < (timed ? 15 : 1); again++) { memcpy(BN.place, fresh, sizeof BN.place); uint64_t t0 = timed ? now_ns() : 0; for (int i = 0; i < THINGS; i++) hit[i] = plain ? plain_ride(&obj[0][i], &obj[1][i], &h[i]) : bn_ride(&obj[0][i], &obj[1][i], &h[i]); if (!timed) return 0; double ms = (double)(now_ns() - t0) / 1e6; if (ms < best) best = ms; }
    return best;
}
static void crowd(uint32_t seed, int torn, int time) {   // torn: a bone that is no number at all, and a figure very far off
    static int16_t par[MANY]; static uint16_t order[MANY]; static float rest[MANY][12]; static bn_skel s; g_seed = seed; memset(&s, 0, sizeof s); s = (bn_skel){MANY, par, order, rest[0], NULL};
    for (int i = 0; i < MANY; i++) { par[i] = (int16_t)(i ? (int)(rnd() * (float)i) : -1); order[i] = (uint16_t)i; bn_m r = turned(0, 1, 12 * (rnd() - 0.5f), 15 * rnd(), 6 * (rnd() - 0.5f)); memcpy(rest[i], &r, sizeof r); }
    enum { W = 4 + 32 * MANY }; static uint32_t pal[2][CROWD][W], out[CROWD][W], out2[CROWD][W]; static bn_m world[2][CROWD][MANY]; bn_skel *had = BN.s; uint32_t hadn = BN.n; memset(BN.recent, 0, sizeof BN.recent); BN.s = &s; BN.n = 1; bn_frame();
    float sway[CROWD][MANY]; for (int f = 0; f < CROWD; f++) for (int i = 0; i < MANY; i++) sway[f][i] = rnd() - 0.5f;
    for (int t = 0; t < 2; t++) for (int f = 0; f < CROWD; f++) { uint32_t *w = pal[t][f]; memset(w, 0, sizeof pal[t][f]); w[0] = MANY;
        for (int i = 0; i < MANY; i++) { bn_m r, inv, m; memcpy(&r, rest[i], sizeof r); const float *o = i ? rest[par[i]] + 9 : (const float[3]){0, 0, 0}; bn_m l = turned((t ? 0.5f : 0.2f) * sway[f][i], 1, r.m[3][0] - o[0], r.m[3][1] - o[1], r.m[3][2] - o[2]); world[t][f][i] = i ? bn_mul(&l, &world[t][f][par[i]]) : l;
            if (f % 4 == 3) { m = bn_mul(&(bn_m){{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {-rest[0][9], -rest[0][10], -rest[0][11]}}}, &world[t][f - 1][60]); world[t][f][i] = bn_mul(&r, &m); }   // every fourth is hair on the one before it
            if (torn && f == 5 && i == 77) for (int k = 0; k < 3; k++) world[t][f][i].m[3][k] = NAN; if (torn && f == 6 && !i) world[t][f][i].m[3][0] += 3e6f;
            bn_inv(&r, &inv); m = bn_mul(&inv, &world[t][f][i]); bn_put(w + 4, (uint32_t)i, &m); bn_put(w + 4 + 16 * MANY, (uint32_t)i, &m); w[4 + 16 * i + 15] = w[4 + 16 * (MANY + i) + 15] = 0x3f800000; } }
    static bn_m obj[2][THINGS], h1[THINGS], h2[THINGS]; static int hit1[THINGS], hit2[THINGS]; static bn_plc fresh[BN_PLACES];
    for (int i = 0; i < THINGS; i++) { int on = i < CROWD ? -1 : (int)(rnd() * (float)i), kind = (int)(rnd() * 4), f = (int)(rnd() * CROWD), b = 1 + (int)(rnd() * (MANY - 1)); float x = 160 * (rnd() - 0.5f), y = 60 * rnd(), g = rnd() - 0.5f;
        for (int t = 0; t < 2; t++) { bn_m free_ = turned(g + (float)t * 0.1f, 1, x + (float)t * (g + 1), y, 10 * g); obj[t][i] = on < 0 || !kind ? free_ : bn_mul(&world[t][f][b], &obj[t][on]); if (on >= 0 && kind == 3) obj[t][i].m[3][1] += 0.015f; } }   // a figure's own place, or nothing's; in a hand; a little beside it
    for (int f = 0; f < CROWD; f++) ib_blend(pal[0][f], pal[1][f], out[f], W);
    static bn_m keep[CROWD][MANY], h_plain[CROWD][MANY]; int bad = BN.figs != CROWD; for (int f = 0; f < CROWD && !bad; f++) memcpy(keep[f], BN.fig[f].h, sizeof keep[f]); memcpy(out2, out, sizeof out);
    if (!bad) { plain_hang(); for (int f = 0; f < CROWD; f++) { memcpy(h_plain[f], BN.fig[f].h, sizeof keep[f]); memcpy(BN.fig[f].h, keep[f], sizeof keep[f]); BN.fig[f].o = out2[f] + 4; } bn_hang(); }
    int hung = 0, unlike = 0; for (int f = 0; f < CROWD && !bad; f++) { hung += memcmp(keep[f], h_plain[f], sizeof keep[f]) != 0; unlike += memcmp(h_plain[f], BN.fig[f].h, sizeof keep[f]) != 0 || memcmp(out[f], out2[f], sizeof out[f]) != 0; }
    for (int i = 0; i < THINGS; i++) { uint32_t a[16], b[16]; as_rows(&obj[0][i], a); as_rows(&obj[1][i], b); bn_note(a, b, 4); } memcpy(fresh, BN.place, sizeof fresh);
    memset(h1, 0, sizeof h1); memset(h2, 0, sizeof h2); double was = crowd_time(obj, hit1, h1, 1, fresh), is = crowd_time(obj, hit2, h2, 0, fresh); int found = 0; for (int i = 0; i < THINGS; i++) { found += hit1[i]; unlike += hit1[i] != hit2[i] || memcmp(&h1[i], &h2[i], sizeof h1[i]); }
    int broken = 0; if (!torn) { for (int f = 0; f < CROWD; f++) broken += !numbers((const float *)(const void *)(out2[f] + 4), W - 4); for (int i = 0; i < THINGS; i++) broken += hit2[i] && !bn_numbers(&h2[i]); }   // (alike is not enough: both searches could go wrong the same way)
    bad |= unlike || broken || !hung || found < 20 || (timed && time && !(is <= 0.5 * was)); g_bad += bad; g_n++; BN.s = had; BN.n = hadn; memset(BN.recent, 0, sizeof BN.recent); bn_frame();
    printf("%s: a crowd of %d figures and %d things%s: %d hung, %d riding, %d unlike the plain search, %d not numbers", bad ? "FAIL" : "ok  ", CROWD, THINGS, torn ? ", one torn and one far off" : "", hung, found, unlike, broken);
    if (timed) printf("; %.3f ms to look, the plain search %.3f", is, was);
    putchar('\n');
}
static void figures(void) {
    static bn_skel s = {BONES, g_par, g_order, g_rest[0], NULL}; bn_load(); BN.s = &s; BN.n = 1; for (int i = 0; i < BONES; i++) { bn_m r = turned(0, 1, g_joint[i][0], g_joint[i][1], g_joint[i][2]); memcpy(g_rest[i], &r, sizeof r); }
    const bn_m nowhere = turned(0, 1, 0, 0, 0), left = turned(0, 1, -61, 0.01f, 0), high = turned(0, 1, 0, 47, 0), here = turned(0, 1, 5, 0.01f, 0), on = turned(0, 1, 7, 0.01f, 0);
    figure("a figure that walks and bends its arm", 0.6f, 1, 1, &here, &on, 0); figure("a wing out of nothing", 0.6f, 0.0005f, 1, &here, &on, 0); figure("a wing that goes", 0.6f, 1, 0.0005f, &here, &on, 0);
    figure("figures set down, far from where they were made", 0.1f, 1, 1, &nowhere, &left, 0); figure("figures set down, nearer", 0.1f, 1, 1, &nowhere, &high, 0); figure("a club held a little askew", 0.001f, 1, 1, &here, &here, 0.015f);
    g_squeeze[0] = 0.9f; g_squeeze[1] = 0.3f; figure("a hand on an arm that is squeezed", 1.5f, 1, 1, &here, &on, 0); g_squeeze[0] = g_squeeze[1] = 1;
    g_hidden[0] = 0.01f; figure("a hidden figure whose body comes first", 0.6f, 1, 1, &here, &here, 0); g_hidden[0] = 1; second(); camera(); twins(); two_submissions(0); two_submissions(1); for (uint32_t i = 1; i < 6; i++) crowd(i, i > 3, i < 4);
}
int main(int argc, char **argv) {
    if (argc > 1) return replay(argv[1], argc > 2 ? argv[2] : NULL);
    reaches(); for (g_lens = 0; g_lens < 2; g_lens++) screens(); figures();
    printf("%s: %d of %d screens\n", g_bad ? "FAIL" : "PASS", g_n - g_bad, g_n); return g_bad > 0;
}
