// Halfway between two steps, for what turns: the poses, places and cameras of the in-between pictures (nvn_inbetween.inc, which includes this).
//
// A matrix goes halfway as a whole or not at all. Its numbers one by one are no measure: in a fast swing some of a bone's twelve numbers move far and some a little, and a bone with half of
// them halfway is torn. So:
//  · a figure (the palette a skinning dispatch reads: u32 bones, three words of no meaning, then every bone's resting-to-posed matrix, then the same again without stretch, for the normals) is posed as
//    an animation would pose it: from the root outwards, every bone's turn, stretch and place against the bone that carries it set halfway, so joints stay joined and limbs keep their length.
//    Which bone carries which and where it rests is not in the palette. The game's skeleton files say so (tools/skeletons.py, DM_SKELETONS); a figure is known by its joints holding together.
//    A figure no skeleton fits is blended number by number, all of them: its joints hold too, only a limb that turns far is a little short.
//  · an object's place (a matrix of its own, written either way round) turns halfway and moves halfway, and the way back that follows it is made from it;
//  · what rides on a bone (a crown, a club in a hand: parts that are not skinned have a place of their own, which is the bone's, moved with the figure's place) goes where that bone is halfway;
//  · a buffer that holds a camera is blended whole, or, at a cut, not at all.
// Vectors are rows here, as in the palettes: p' = p * M; an object's place, written the other way round, is turned over first.
typedef struct { float m[4][3]; } bn_m;   // turn and stretch, then position
typedef struct { uint32_t n; const int16_t *parent; const uint16_t *order; const float *rest; bn_m *inv; uint16_t *deep; } bn_skel;   // inv: the way back from each bone's resting place; deep: how many bones carry it (both made when a figure first needs them: bn_ready)
enum { BN_MAX = 512, BN_FIGS = 48, BN_PLACES = 512 };
typedef struct { uint32_t n; bn_m *a, *b, *h; const bn_skel *s; uint32_t *o; float lo[3], hi[3], *x; } bn_fig;   // a figure of this frame: its bones a step ago, now and halfway, in the figure's own space; its skeleton, and the palette it is drawn with (NULL once its submission is handed on: that memory is the graphics chip's then, and soon another's); lo, hi: the box its bones are in now; x: how far right each of them is now, by itself, to be looked through
typedef struct { uint64_t hash; bn_m a, b, h, ia, ib; int ok, told; } bn_plc;   // h: as it is drawn halfway; told: 0 where that is when it rides on nothing, 1 being asked, 2 for good
typedef struct { const uint8_t *const *ma, *const *mb; uint32_t a, b, rows; } bn_later;   // two buffers by the memory that holds them (it may move as it grows) and their offsets in it
static struct { bn_skel *s; uint32_t n; uint16_t recent[512][4]; uint64_t known, unknown, bones, snaps, rides; bn_fig fig[BN_FIGS]; uint32_t figs; bn_plc place[BN_PLACES]; uint32_t places; uint16_t slot[2 * BN_PLACES]; bn_later *later; uint32_t nlater, clater; float lo[3], hi[3]; } BN;   // slot: the places by their hash (+ 1); later: places not looked at yet (bn_note_later); lo, hi: the box all figures are in
static const float BN_TURN = 0.5f;    // cos of half of 120 degrees: a bone that turns further in one step has turned round, not swung
static const float BN_FAR = 60.0f;    // in the game's units (a fighter is about 15 tall): further in one step is somewhere else, not on the way

static bn_m bn_mul(const bn_m *a, const bn_m *b) {
    bn_m o; for (int i = 0; i < 4; i++) for (int k = 0; k < 3; k++) o.m[i][k] = a->m[i][0] * b->m[0][k] + a->m[i][1] * b->m[1][k] + a->m[i][2] * b->m[2][k] + (i == 3 ? b->m[3][k] : 0);
    return o;
}
static int bn_inv(const bn_m *a, bn_m *o) {
    const float (*m)[3] = a->m; float c0 = m[1][1] * m[2][2] - m[1][2] * m[2][1], c1 = m[1][2] * m[2][0] - m[1][0] * m[2][2], c2 = m[1][0] * m[2][1] - m[1][1] * m[2][0];
    float d = m[0][0] * c0 + m[0][1] * c1 + m[0][2] * c2; if (!(fabsf(d) > 1e-9f)) return 0; d = 1 / d;
    o->m[0][0] = c0 * d; o->m[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * d; o->m[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * d;
    o->m[1][0] = c1 * d; o->m[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * d; o->m[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * d;
    o->m[2][0] = c2 * d; o->m[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * d; o->m[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * d;
    for (int k = 0; k < 3; k++) o->m[3][k] = -(m[3][0] * o->m[0][k] + m[3][1] * o->m[1][k] + m[3][2] * o->m[2][k]);
    return 1;
}
static inline float bn_dot(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
// The turn in a matrix, as a quaternion, and what is left of it, the stretch (k * turn = the matrix): 0 when it is flat
static int bn_split(const float l[3][3], float q[4], float k[3][3]) {
    float r[3][3], s = sqrtf(bn_dot(l[0], l[0])); if (!(s > 1e-5f && s < 1e5f)) return 0;
    for (int i = 0; i < 3; i++) r[0][i] = l[0][i] / s;
    float d = bn_dot(l[1], r[0]); for (int i = 0; i < 3; i++) r[1][i] = l[1][i] - d * r[0][i];
    s = sqrtf(bn_dot(r[1], r[1])); if (!(s > 1e-5f && s < 1e5f)) return 0;
    for (int i = 0; i < 3; i++) r[1][i] /= s;
    r[2][0] = r[0][1] * r[1][2] - r[0][2] * r[1][1]; r[2][1] = r[0][2] * r[1][0] - r[0][0] * r[1][2]; r[2][2] = r[0][0] * r[1][1] - r[0][1] * r[1][0];
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) k[i][j] = bn_dot(l[i], r[j]);
    if (!(fabsf(k[2][2]) > 1e-5f)) return 0;
    float t = r[0][0] + r[1][1] + r[2][2];
    if (t > 0) { float f = sqrtf(t + 1) * 2; q[3] = f / 4; q[0] = (r[1][2] - r[2][1]) / f; q[1] = (r[2][0] - r[0][2]) / f; q[2] = (r[0][1] - r[1][0]) / f; }
    else { int i = r[0][0] > r[1][1] ? 0 : 1; if (r[2][2] > r[i][i]) i = 2; int j = (i + 1) % 3, h = (i + 2) % 3; float f = sqrtf(1 + r[i][i] - r[j][j] - r[h][h]) * 2;
        q[i] = f / 4; q[j] = (r[i][j] + r[j][i]) / f; q[h] = (r[i][h] + r[h][i]) / f; q[3] = (r[j][h] - r[h][j]) / f; }
    return 1;
}
// Halfway from a to b: the turn by the shorter way round, the stretch and the place in a straight line. A turn too far to be a swing is taken as made; so is a place too far away.
static int bn_half(const bn_m *a, const bn_m *b, bn_m *o) {
    float qa[4], qb[4], ka[3][3], kb[3][3], k[3][3], r[3][3]; int snap = 0;
    float dx[3]; for (int i = 0; i < 3; i++) dx[i] = b->m[3][i] - a->m[3][i];
    int far = !(bn_dot(dx, dx) < BN_FAR * BN_FAR); for (int i = 0; i < 3; i++) o->m[3][i] = far ? b->m[3][i] : a->m[3][i] + 0.5f * dx[i];
    if (!bn_split(a->m, qa, ka) || !bn_split(b->m, qb, kb) || ka[2][2] * kb[2][2] < 0) snap = 1;
    float d = snap ? 0 : qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2] + qa[3] * qb[3], s = d < 0 ? -1 : 1;
    if (snap || d * s < BN_TURN) { memcpy(o->m, b->m, sizeof b->m[0] * 3); return 1 + far; }
    float q[4], l = 0; for (int i = 0; i < 4; i++) { q[i] = qa[i] * s + qb[i]; l += q[i] * q[i]; } l = 1 / sqrtf(l); for (int i = 0; i < 4; i++) q[i] *= l;
    float x = q[0], y = q[1], z = q[2], w = q[3];
    r[0][0] = 1 - 2 * (y * y + z * z); r[0][1] = 2 * (x * y + z * w); r[0][2] = 2 * (x * z - y * w);
    r[1][0] = 2 * (x * y - z * w); r[1][1] = 1 - 2 * (x * x + z * z); r[1][2] = 2 * (y * z + x * w);
    r[2][0] = 2 * (x * z + y * w); r[2][1] = 2 * (y * z - x * w); r[2][2] = 1 - 2 * (x * x + y * y);
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) k[i][j] = 0.5f * (ka[i][j] + kb[i][j]);
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) o->m[i][j] = k[i][0] * r[0][j] + k[i][1] * r[1][j] + k[i][2] * r[2][j];
    return far;
}
static void bn_load(void) {
    static int once; if (once++) return; const char *e = getenv("DM_SKELETONS"); if (!e || !*e) return;
    FILE *f = fopen(e, "rb"); if (!f) { MLOG("no skeleton table at %s: figures are blended number by number", e); return; }
    fseek(f, 0, SEEK_END); long size = ftell(f); rewind(f); uint8_t *p = size > 16 ? malloc((size_t)size) : NULL; uint32_t n = 0, all = 0;
    if (p && fread(p, 1, (size_t)size, f) == (size_t)size && !memcmp(p, "SKELETN1", 8)) { memcpy(&n, p + 8, 4); memcpy(&all, p + 12, 4); }
    fclose(f);
    if (!n || (uint64_t)size != 16 + 8ull * n + 52ull * all || !(BN.s = calloc(n, sizeof *BN.s))) { MLOG("the skeleton table %s is not whole: figures are blended number by number", e); free(p); return; }
    const uint8_t *body = p + 16 + 8ull * n;
    for (uint32_t i = 0; i < n; i++) { uint32_t w[2]; memcpy(w, p + 16 + 8ull * i, 8); if (!w[0] || w[0] > BN_MAX || w[1] + w[0] > all) continue;
        BN.s[BN.n++] = (bn_skel){w[0], (const int16_t *)(const void *)body + w[1], (const uint16_t *)(const void *)(body + 2ull * all) + w[1], (const float *)(const void *)(body + 4ull * all) + 12ull * w[1], NULL, NULL}; }
    MLOG("in-between pictures: %u skeletons to pose figures with", BN.n);
}
static bn_m bn_at(const uint32_t *w, uint32_t i) { const float *f = (const float *)(const void *)w + 16 * i; bn_m o; for (int r = 0; r < 4; r++) memcpy(o.m[r], f + 4 * r, 12); return o; }
static void bn_put(uint32_t *w, uint32_t i, const bn_m *m) { float *f = (float *)(void *)w + 16 * i; for (int r = 0; r < 4; r++) memcpy(f + 4 * r, m->m[r], 12); }
static uint32_t bn_palette(const uint32_t *a, const uint32_t *b, uint32_t n) {   // the bones in a figure's palette, 0 for any other buffer. (The three words after their number are mostly zero, but the smallest figures have there what the memory held before)
    uint32_t N = b[0]; if (n < 36 || !N || N > BN_MAX || a[0] != N || 4 + 32 * N > n) return 0;
    for (uint32_t i = 0; i < N; i += N > 8 ? N / 4 : 1) for (int s = 0; s < 2; s++) { float m[16]; memcpy(m, (s ? a : b) + 4 + 16 * i, sizeof m); if (!(fabsf(m[3]) + fabsf(m[7]) + fabsf(m[11]) + fabsf(m[15] - 1) < 1e-4f)) return 0; }   // (0 0 0 1, but for rounding)
    return N;
}
// How many of a figure's joints hold when it is taken for this skeleton: a joint's resting place, moved with the bone and with the one that carries it, comes to the same point
static float bn_fit(const bn_skel *s, const uint32_t *w) {
    uint32_t joints = 0, held = 0;
    for (uint32_t i = 0; i < s->n; i++) { int p = s->parent[i]; if (p < 0) continue; const float *r = s->rest + 12 * i + 9, *x = (const float *)(const void *)w + 16 * i, *y = (const float *)(const void *)w + 16 * p; float e = 0;
        for (int k = 0; k < 3; k++) { float d = r[0] * (x[k] - y[k]) + r[1] * (x[4 + k] - y[4 + k]) + r[2] * (x[8 + k] - y[8 + k]) + x[12 + k] - y[12 + k]; e += d * d; }
        joints++; held += e < 0.02f * 0.02f; }
    return joints ? (float)held / (float)joints : 1;
}
static bn_skel *bn_find(uint32_t N, const uint32_t *a, const uint32_t *b) {
    uint32_t best = 0; float bf = 0; uint16_t *rec = BN.recent[N - 1];
    for (int i = 0; i < 4 && rec[i]; i++) { bn_skel *s = &BN.s[rec[i] - 1]; float f = bn_fit(s, b); if (f < 0.9f) f = fmaxf(f, bn_fit(s, a)); if (f >= 0.9f) return s; if (f > bf) { bf = f; best = rec[i]; } }
    uint32_t lo = 0, hi = BN.n; while (lo < hi) { uint32_t m = (lo + hi) / 2; if (BN.s[m].n < N) lo = m + 1; else hi = m; }
    if (bf < 0.6f) for (uint32_t i = lo; i < BN.n && BN.s[i].n == N; i++) { float f = fmaxf(bn_fit(&BN.s[i], b), bn_fit(&BN.s[i], a)); if (f > bf) { bf = f; best = i + 1; } }
    if (bf < 0.4f) return NULL;
    int at = 0; while (at < 3 && rec[at] && rec[at] != best) at++;
    memmove(rec + 1, rec, (size_t)at * sizeof *rec); rec[0] = (uint16_t)best; return &BN.s[best - 1];
}
// How far from square its axes stand on one another (0: square, whatever their lengths)
static float bn_askew(const bn_m *m) {
    float a = bn_dot(m->m[0], m->m[0]), b = bn_dot(m->m[1], m->m[1]), c = bn_dot(m->m[2], m->m[2]), d = bn_dot(m->m[0], m->m[1]), e = bn_dot(m->m[0], m->m[2]), g = bn_dot(m->m[1], m->m[2]), k = a * b * c;
    return k > 0 ? (d * d * c + e * e * b + g * g * a) / k : 1;
}
static int bn_turn(const bn_m *m, bn_m *o) {   // its turn alone, its size and place left out
    *o = *m; o->m[3][0] = o->m[3][1] = o->m[3][2] = 0; float (*r)[3] = o->m, l = sqrtf(bn_dot(r[0], r[0])); if (!(l > 1e-5f)) return 0; for (int k = 0; k < 3; k++) r[0][k] /= l;
    float d = bn_dot(r[1], r[0]); for (int k = 0; k < 3; k++) r[1][k] -= d * r[0][k]; if (!((l = sqrtf(bn_dot(r[1], r[1]))) > 1e-5f)) return 0; for (int k = 0; k < 3; k++) r[1][k] /= l;
    r[2][0] = r[0][1] * r[1][2] - r[0][2] * r[1][1]; r[2][1] = r[0][2] * r[1][0] - r[0][0] * r[1][2]; r[2][2] = r[0][0] * r[1][1] - r[0][1] * r[1][0]; return 1;
}
static bn_m bn_back(const bn_m *t) { bn_m o = {{{0}}}; for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) o.m[r][c] = t->m[c][r]; return o; }
// A bone whose size is its own: Sonic's thigh is squeezed to a third as he curls up, and the shin on it is not. Measured against the squeezed thigh the shin is askew and three times too long, in another way each
// step, and halfway between those it was four times its length. So its turn goes halfway against the thigh's turn alone. 0: it takes its carrier's size, as most do (then it is square against the whole of it)
static int bn_own_size(const bn_m *a, const bn_m *b, const bn_m *pa, const bn_m *pb, const bn_m *ph, float askew, bn_m *o) {   // o: the bone halfway; its place is there already
    bn_m ta, tb, th; if (!bn_turn(pa, &ta) || !bn_turn(pb, &tb) || !bn_turn(ph, &th)) return 0;
    ta = bn_back(&ta); tb = bn_back(&tb); bn_m la = bn_mul(a, &ta), lb = bn_mul(b, &tb), lh; if (!(bn_askew(&la) + bn_askew(&lb) < 0.5f * askew)) return 0;
    memset(la.m[3], 0, sizeof la.m[3]); memset(lb.m[3], 0, sizeof lb.m[3]); bn_half(&la, &lb, &lh); lh = bn_mul(&lh, &th); memcpy(o->m, lh.m, 3 * sizeof lh.m[0]); return 1;
}
static int bn_none(const bn_m *m, bn_m *inv, float *size) {   // no size to speak of (under a fiftieth: the game hides a fighter by making it a hundredth): what hangs on it can not be measured against it, a thousandth off would be a hand's width
    *size = 0; if (!bn_inv(m, inv)) return 1; float x[3][3]; memcpy(x, m->m, sizeof x);
    float d = x[0][0] * (x[1][1] * x[2][2] - x[1][2] * x[2][1]) - x[0][1] * (x[1][0] * x[2][2] - x[1][2] * x[2][0]) + x[0][2] * (x[1][0] * x[2][1] - x[1][1] * x[2][0]); *size = fabsf(d); return *size < 8e-6f;
}
static int bn_ready(bn_skel *s) {   // what is worked out once for a skeleton; 0: no memory for it
    if (s->inv) return 1; uint32_t N = s->n; bn_m *inv = malloc(N * (sizeof *inv + sizeof *s->deep)); if (!inv) return 0; s->deep = (uint16_t *)(void *)(inv + N);
    for (uint32_t i = 0; i < N; i++) { bn_m r; memcpy(&r, s->rest + 12 * i, sizeof r); if (!bn_inv(&r, &inv[i])) memset(&inv[i], 0, sizeof inv[i]); uint32_t n = 0; for (int p = s->parent[i]; p >= 0 && n < N; p = s->parent[p]) n++; s->deep[i] = (uint16_t)n; }
    s->inv = inv; return 1;
}
// The box a figure's bones are in now. A bone at no number at all makes it endless: bn_off passes over such numbers, so nothing may be ruled out by them
static void bn_box(bn_fig *f) {
    for (uint32_t i = 0; i < f->n; i++) f->x[i] = f->b[i].m[3][0];
    for (int k = 0; k < 3; k++) { float lo = INFINITY, hi = -INFINITY; for (uint32_t i = 0; i < f->n; i++) { float v = f->b[i].m[3][k]; if (v != v) { lo = -INFINITY; hi = INFINITY; break; } lo = v < lo ? v : lo; hi = v > hi ? v : hi; }
        f->lo[k] = lo; f->hi[k] = hi; int first = f == BN.fig; if (first || lo < BN.lo[k]) BN.lo[k] = lo; if (first || hi > BN.hi[k]) BN.hi[k] = hi; }
}
// The first bone from i on that is not further than by to the left or right of x (sixteen at a time), or how many there are
static inline uint32_t bn_level(const bn_fig *f, uint32_t i, float x, float by) {
    for (; i + 16 <= f->n; i += 16) { uint32_t any = 0; for (int k = 0; k < 16; k++) any |= !(fabsf(f->x[i + k] - x) > by); if (any) break; }
    while (i < f->n && fabsf(f->x[i] - x) > by) i++; return i;
}
// Whether a point is further than that from every bone in a box: then it is, in the same sums, further than that from each of them (rounding keeps the order of differences)
static inline int bn_clear(const float *lo, const float *hi, const float *p, float by) { return (lo[0] - p[0] > by) | (p[0] - hi[0] > by) | (lo[1] - p[1] > by) | (p[1] - hi[1] > by) | (lo[2] - p[2] > by) | (p[2] - hi[2] > by); }
static void bn_pose(bn_skel *s, const uint32_t *a, const uint32_t *b, uint32_t *o, int keep) {
    static bn_m sa[BN_MAX], sb[BN_MAX], sh[BN_MAX], ia[BN_MAX], ib[BN_MAX]; static uint8_t flat[BN_MAX]; uint32_t N = s->n;   // flat: no size in one of the steps or in both: 1 it was larger now, 2 a step ago, 3 too small in both to hang anything on
    bn_m *wa = sa, *wb = sb, *wh = sh; bn_fig *kept = NULL; if (!bn_ready(s)) return;   // (before the figure is listed: one without bones must not be)
    if (keep && BN.figs < BN_FIGS) { bn_fig *f = &BN.fig[BN.figs]; if (!f->a) f->a = malloc(3 * BN_MAX * sizeof(bn_m) + BN_MAX * sizeof *f->x); if (f->a) { wa = f->a; wb = f->b = f->a + BN_MAX; wh = f->h = f->a + 2 * BN_MAX; f->x = (float *)(void *)(f->a + 3 * BN_MAX); f->n = N; f->s = s; f->o = o; kept = f; BN.figs++; } }
    for (uint32_t j = 0; j < N; j++) {
        uint32_t i = s->order[j]; int p = s->parent[i]; bn_m r, x = bn_at(a, i), y = bn_at(b, i); memcpy(&r, s->rest + 12 * i, sizeof r);
        wa[i] = bn_mul(&r, &x); wb[i] = bn_mul(&r, &y); float za, zb; flat[i] = (uint8_t)(bn_none(&wa[i], &ia[i], &za) | bn_none(&wb[i], &ib[i], &zb)); if (flat[i]) flat[i] = za == 0 && zb == 0 ? 3 : zb >= za ? 1 : 2; int snap;
        if (p < 0 || flat[p] == 3) { snap = bn_half(&wa[i], &wb[i], &wh[i]); if (p >= 0) for (int k = 0; k < 3; k++) wh[i].m[3][k] = wh[p].m[3][k] + 0.5f * (wa[i].m[3][k] - wa[p].m[3][k] + wb[i].m[3][k] - wb[p].m[3][k]); }
        else if (flat[p]) {   // wings that grow out of nothing, or go: on a bone without size nothing has a place of its own, so it stays as it hangs on it in the other step, and grows with it
            bn_m l = flat[p] == 1 ? bn_mul(&wb[i], &ib[p]) : bn_mul(&wa[i], &ia[p]); wh[i] = bn_mul(&l, &wh[p]); snap = 1; }
        else { bn_m la = bn_mul(&wa[i], &ia[p]), lb = bn_mul(&wb[i], &ib[p]), lh; snap = bn_half(&la, &lb, &lh); wh[i] = bn_mul(&lh, &wh[p]);
            float askew = bn_askew(&la) + bn_askew(&lb), xa = bn_dot(la.m[0], la.m[0]), xb = bn_dot(lb.m[0], lb.m[0]);
            if ((xa > 2 * xb || xb > 2 * xa) && bn_askew(&wa[i]) + bn_askew(&wb[i]) < 1e-3f) askew = 1;   // a hidden figure whose first bone grows from nothing and whose others stay as small: half the one size times half the other showed it, a quarter as large
            if (askew > 1e-4f) bn_own_size(&wa[i], &wb[i], &wa[p], &wb[p], &wh[p], askew, &wh[i]); }
        BN.snaps += snap > 0; bn_m out = bn_mul(&s->inv[i], &wh[i]); bn_put(o, i, &out);
    }
    if (kept) bn_box(kept); BN.bones += N;
}
// Figures hung on figures (hair on a head, a cape on a neck: skeletons of their own whose first bones are a bone of the body, to the last digit, in both steps). The body's bone goes halfway along its limbs and
// theirs straight, half a unit apart in a quick turn: so they are moved, whole, to where the body's bone is. Once every figure of the frame is posed, for they come in any order.
// A figure of an earlier submission is drawn as it was handed on (its palette is not ours any more); only where its bones are taken to be follows, for what rides on them
static float bn_off(const bn_m *a, const bn_m *b);
static void bn_hang(void) {
    for (uint32_t f = 0; f < BN.figs; f++) { bn_fig *x = &BN.fig[f]; int done = 0; for (uint32_t i = 0; i < x->n && !done; i++) { int deep = x->s->deep[i]; if (deep > 1 || bn_clear(BN.lo, BN.hi, x->b[i].m[3], 1e-3f)) continue;
        for (uint32_t g = 0; g < BN.figs && !done; g++) { const bn_fig *y = &BN.fig[g]; if (g == f || bn_clear(y->lo, y->hi, x->b[i].m[3], 1e-3f)) continue; for (uint32_t j = 0; (j = bn_level(y, j, x->b[i].m[3][0], 1e-3f)) < y->n; j++) {
            if (fabsf(y->a[j].m[3][0] - x->a[i].m[3][0]) > 1e-3f || bn_off(&y->b[j], &x->b[i]) > 1e-3f || bn_off(&y->a[j], &x->a[i]) > 1e-3f || y->s->deep[j] <= deep) continue;
            bn_m back; if (bn_off(&y->h[j], &x->h[i]) < 1e-3f || !bn_inv(&x->h[i], &back)) break; bn_m by = bn_mul(&back, &y->h[j]); done = 1;
            for (uint32_t k = 0; k < x->n; k++) { int p = (int)k; while (p >= 0 && p != (int)i) p = x->s->parent[p]; if (p < 0) continue;
                x->h[k] = bn_mul(&x->h[k], &by); for (uint32_t half = 0; x->o && half < 2; half++) { bn_m m = bn_at(x->o, k + half * x->n); m = bn_mul(&m, &by); bn_put(x->o, k + half * x->n, &m); } }
            break; } } } }
}
// Halfway for a whole palette; o holds b already. The words written.
static uint32_t bn_figure(uint32_t N, const uint32_t *a, const uint32_t *b, uint32_t *o) {
    static int plain = -1; if (plain < 0) { const char *e = getenv("DM_INBETWEEN_BONES"); plain = e && !strcmp(e, "plain"); } bn_load();
    const uint32_t *a1 = a + 4, *b1 = b + 4; uint32_t half = 16 * N; bn_skel *s = plain ? NULL : bn_find(N, a1, b1);
    if (!s) { BN.unknown++; float *f = (float *)(void *)(o + 4); const float *x = (const float *)(const void *)a1, *y = (const float *)(const void *)b1; for (uint32_t i = 0; i < 2 * half; i++) f[i] = 0.5f * (x[i] + y[i]); return 2 * half; }
    BN.known++; bn_pose(s, a1, b1, o + 4, 1);
    if (!memcmp(a1, a1 + half, half * 4) && !memcmp(b1, b1 + half, half * 4)) memcpy(o + 4 + half, o + 4, half * 4); else bn_pose(s, a1 + half, b1 + half, o + 4 + half, 0);
    return 2 * half;
}
static bn_m bn_get(const uint32_t *w, int rows) { float x[16]; bn_m m; memcpy(x, w, sizeof x); for (int r = 0; r < 4; r++) for (int c = 0; c < 3; c++) m.m[r][c] = rows ? x[4 * r + c] : x[4 * c + r]; return m; }
// Four rows at the head of w: 1 an object's place (or a camera's), its axes in columns; 3 a place with its axes in rows; 2 a lens (alone or with the camera's place in it); 0 anything else
static int bn_block(const uint32_t *w, uint32_t left) {   // left: the rows there are from w on
    float f[16]; memcpy(f, w, sizeof f); for (int i = 0; i < 16; i++) if (!(fabsf(f[i]) < 1e7f)) return 0;
    if (fabsf(f[3]) + fabsf(f[7]) + fabsf(f[11]) + fabsf(f[15] - 1) < 1e-4f && (f[12] != 0 || f[13] != 0 || f[14] != 0)) {   // axes that stand square on one another: four rows of colours are not a place
        float a = bn_dot(f, f), b = bn_dot(f + 4, f + 4), c = bn_dot(f + 8, f + 8), d = bn_dot(f, f + 4), e = bn_dot(f, f + 8), g = bn_dot(f + 4, f + 8);
        if (!(a > 1e-9f && b > 1e-9f && c > 1e-9f)) return 0; if (d * d < 0.01f * a * b && e * e < 0.01f * a * c && g * g < 0.01f * b * c) return 3;
        if (left < 8) return 0;   // askew (part of a figure that is squeezed): a place all the same when the way back follows it
        bn_m m = bn_get(w, 1), back = bn_get(w + 16, 1), one = bn_mul(&m, &back); float off = 0; for (int r = 0; r < 4; r++) for (int k = 0; k < 3; k++) off += fabsf(one.m[r][k] - (r == k)); return off < 0.02f ? 3 : 0; }
    float a = bn_dot(f, f), b = bn_dot(f + 4, f + 4), c = bn_dot(f + 8, f + 8), d = bn_dot(f + 12, f + 12); if (!(a > 1e-9f && b > 1e-9f && c > 1e-9f)) return 0;
    if (fabsf(f[12]) + fabsf(f[13]) + fabsf(f[14]) + fabsf(f[15] - 1) < 1e-4f) { float x = f[0] * (f[5] * f[10] - f[6] * f[9]) - f[1] * (f[4] * f[10] - f[6] * f[8]) + f[2] * (f[4] * f[9] - f[5] * f[8]); return x * x > 1e-6f * a * b * c; }
    if (fabsf(d - 1) > 0.02f) return 0;
    float e = bn_dot(f + 8, f + 12); return e * e > 0.9999f * c * d && fabsf(bn_dot(f, f + 12)) < 0.05f * sqrtf(a) && fabsf(bn_dot(f + 4, f + 12)) < 0.05f * sqrtf(b) ? 2 : 0;
}
// A flat piece of the interface begins with its place on the screen (which is 2 wide and 2 high): a line of letters. A pane begins with the way from a 1920x1080 page to the screen, then has its place on the page
// (three rows), and in row 33 its size and the corner it is hung from. The rows between are its pictures and colours; those a pane has no use for hold whatever the memory held before.
// Whole menus (Games & More, all but some 30 of its 750 pieces) are laid out in space instead, before a lens (BN_LENS): a pane then begins with the lens alone, and its three rows place it at some depth and
// perhaps tilted (the ornaments turning behind the panels); a line of letters begins with lens and place in one. A scene's camera is not taken for one: its lens is followed by a whole place, 0 0 0 1 at its end.
// A piece's corners before the division by the depth are sums and products of those numbers, so when all of them go halfway in a straight line, so does every point of it, and what moves together stays together
enum { BN_LINE = 1, BN_PANE = 2, BN_LENS = 4, BN_SIZE = 132 };
static int bn_flat(const uint32_t *w, uint32_t n) {
    float f[16], p[16], z[2]; if (n < 16) return 0; memcpy(f, w, sizeof f); int sized = 0;
    if (!(f[2] == 0 && f[6] == 0 && f[8] == 0 && f[9] == 0 && f[12] == 0 && f[13] == 0)) return 0;
    if (n >= BN_SIZE + 4) { memcpy(p, w + 16, sizeof p); memcpy(z, w + BN_SIZE, sizeof z); sized = z[0] >= 0 && z[1] >= 0 && z[0] < 1e5f && z[1] < 1e5f && fabsf(p[3]) < 1e6f && fabsf(p[7]) < 1e6f; }
    if (f[14] == -1) {
        if (f[15] == 0) return sized && f[0] > 0 && f[5] > 0 && f[1] == 0 && f[3] == 0 && f[4] == 0 && f[7] == 0 && fabsf(p[11]) < 1e6f && !(p[12] == 0 && p[13] == 0 && p[14] == 0 && p[15] == 1) ? BN_PANE | BN_LENS : 0;
        return n <= 64 && f[15] > 0 && f[15] < 1e6f && fabsf(f[3]) < 1e6f && fabsf(f[7]) < 1e6f ? BN_LINE | BN_LENS : 0;   // letters: their shader reads this and four rows of colours (32 numbers; how far it reads is not known yet the first time it draws)
    }
    if (!(f[14] == 0 && f[15] == 1 && fabsf(f[0]) + fabsf(f[1]) + fabsf(f[4]) + fabsf(f[5]) < 0.05f && fabsf(f[3]) < 4 && fabsf(f[7]) < 4)) return 0;
    return sized && p[2] == 0 && p[6] == 0 && p[8] == 0 && p[9] == 0 ? BN_PANE : BN_LINE;
}
static void bn_see(const uint32_t *w, int flat, int n, const float (*at)[2], float (*s)[2]) {   // where n points of a piece, given in its own plane, are on the screen
    float f[16], p[12]; memcpy(f, w, sizeof f); if (flat & BN_PANE) memcpy(p, w + 16, sizeof p);
    for (int i = 0; i < n; i++) { float x = at[i][0], y = at[i][1], q[3] = {x, y, 0}, d = 1; if (flat & BN_PANE) for (int r = 0; r < 3; r++) q[r] = p[4 * r] * x + p[4 * r + 1] * y + p[4 * r + 3];
        if (flat & BN_LENS && !((d = f[14] * q[2] + f[15]) > 1e-3f)) d = 1e-3f;   // (behind the eye: very far off the screen)
        for (int r = 0; r < 2; r++) s[i][r] = (f[4 * r] * q[0] + f[4 * r + 1] * q[1] + f[4 * r + 3]) / d; }
}
static void bn_spot(const uint32_t *w, int flat, float s[2]) { static const float o[1][2]; float at[1][2]; bn_see(w, flat, 1, o, at); s[0] = at[0][0]; s[1] = at[0][1]; }
static void bn_corners(const uint32_t *w, int flat, float s[4][2]) {   // letters: the place alone, four times
    float z[4] = {0}, at[4][2]; if (flat & BN_PANE) memcpy(z, w + BN_SIZE, sizeof z); for (int i = 0; i < 4; i++) { at[i][0] = z[2] + (i & 1 ? z[0] : 0); at[i][1] = z[3] - (i & 2 ? z[1] : 0); } bn_see(w, flat, 4, at, s);
}
static void bn_axis(const uint32_t *w, int flat, int k, float o[3]) {   // which way it lies: on the screen, or, before a lens, in space
    float f[8], p[12]; memcpy(f, w, sizeof f); o[0] = f[k]; o[1] = f[4 + k]; o[2] = 0; if (!(flat & BN_PANE)) return;
    memcpy(p, w + 16, sizeof p); if (flat & BN_LENS) { for (int r = 0; r < 3; r++) o[r] = p[4 * r + k]; return; } for (int r = 0; r < 2; r++) o[r] = f[4 * r] * p[k] + f[4 * r + 1] * p[4 + k];
}
// Elsewhere on the screen, or turned round: another piece in its stead, not the same one a step later. How far is told on the screen alone, never against the numbers themselves: a step of so many pixels
// was a small one near the edge, where the numbers are large, and a leap near the middle, and a name and its portrait went different ways
static int bn_leap(const uint32_t *wa, const uint32_t *wb, int flat) {
    float a[3], b[3]; bn_spot(wa, flat, a); bn_spot(wb, flat, b); if (!(fabsf(a[0] - b[0]) <= 0.5f && fabsf(a[1] - b[1]) <= 0.5f)) return 1;
    for (int k = 0; k < 2; k++) { bn_axis(wa, flat, k, a); bn_axis(wb, flat, k, b); float d = bn_dot(a, b), l = bn_dot(a, a) * bn_dot(b, b); if (d < 0 || d * d < 0.25f * l) return 1; }   // further than 60 degrees
    return 0;
}
static float bn_tint(const uint32_t *wa, const uint32_t *wb, int flat) {   // how unlike their colours are, 0 to 1: a red player's name is not a blue one's
    int pane = flat & BN_PANE; float s = 0, a[4], b[4]; for (int r = pane ? 13 : 4, i = 0; i < 2; i++, r = pane ? 29 : 6) { float one = !pane ? 1 : i ? 1 / 255.f : 255; memcpy(a, wa + 4 * r, sizeof a); memcpy(b, wb + 4 * r, sizeof b);
        for (int k = 0; k < 3; k++) { float d = (a[k] - b[k]) * one; s += d * d < 1 ? d * d : 1; } }   // (what is no number counts as another colour)
    return s / 6;
}
static float bn_gap(const uint32_t *wa, const uint32_t *wb, int flat, const float *go) {   // how unlike b is to a gone on by go: how far their corners are apart (the mean of the squares)
    float a[4][2], b[4][2], s = 0; bn_corners(wa, flat, a); bn_corners(wb, flat, b);
    for (int i = 0; i < 4; i++) for (int r = 0; r < 2; r++) { float e = a[i][r] + go[r] - b[i][r]; s += 0.25f * e * e; }
    return s < 1e30f ? s : 1e30f;
}
static uint64_t bn_at_hash(const uint32_t *w, int flat) {   // its place and size, to the last bit: only the numbers that say where it is seen. A piece is flat, so its third axis is not one of them, nor is the row that makes its depth for the depth buffer
    static const uint8_t at[] = {0, 1, 3, 4, 5, 7, 12, 13, 14, 15, 16, 17, 19, 20, 21, 23, 24, 25, 27, 0, BN_SIZE, BN_SIZE + 1, BN_SIZE + 2, BN_SIZE + 3};
    int n = flat & BN_PANE ? 24 : 10; uint64_t h = (uint64_t)n; for (int i = 0; i < n; i += 2) { float f[2]; memcpy(f, w + at[i], 4); memcpy(f + 1, w + at[i + 1], 4); f[0] += 0.0f; f[1] += 0.0f; uint64_t v; memcpy(&v, f, 8); h = (h ^ v) * 0x9E3779B97F4A7C15ull; h ^= h >> 29; } return h;
}
static int bn_cut(const uint32_t *wa, const uint32_t *wb) {   // two lenses that are not one camera a step apart: they look elsewhere, from elsewhere, or much closer
    float a[16], b[16], ca[3] = {0}, cb[3] = {0}, d[3]; memcpy(a, wa, sizeof a); memcpy(b, wb, sizeof b); if (bn_dot(a + 12, b + 12) < 0.94f) return 1;
    float za = bn_dot(a, a), zb = bn_dot(b, b); if (za > 1.8f * zb || zb > 1.8f * za) return 1;
    for (int r = 0; r < 4; r++) { if (r == 2) continue; float na = bn_dot(a + 4 * r, a + 4 * r), nb = bn_dot(b + 4 * r, b + 4 * r); for (int k = 0; k < 3; k++) { ca[k] -= a[4 * r + 3] * a[4 * r + k] / na; cb[k] -= b[4 * r + 3] * b[4 * r + k] / nb; } }
    for (int k = 0; k < 3; k++) d[k] = ca[k] - cb[k];
    return !(bn_dot(d, d) < BN_FAR * BN_FAR);
}
// What of a buffer is places and cameras. kind[r] for each row: 0 numbers, 1 and 3 a place, 2 a camera (the first row of its four; the others 9). -1: a cut
static int bn_rows(const uint32_t *a, const uint32_t *b, uint32_t rows, uint8_t *kind) {
    int any = 0, lens = 0; memset(kind, 0, rows);
    for (uint32_t r = 0; r + 4 <= rows; ) { int k = bn_block(b + 4 * r, rows - r); if (!k || bn_block(a + 4 * r, rows - r) != k) { r++; continue; }
        if (k == 2) { lens = 1; if (bn_cut(a + 4 * r, b + 4 * r)) return -1; }
        kind[r] = (uint8_t)k; kind[r + 1] = kind[r + 2] = kind[r + 3] = 9; r += 4; any = 1; }
    if (lens) for (uint32_t r = 0; r < rows; r++) if (kind[r] == 1 || kind[r] == 3) kind[r] = 2;
    return any;
}
static void bn_set(const uint32_t *w, uint32_t *o, int rows, const bn_m *m) { float x[16]; memcpy(x, w, sizeof x); for (int r = 0; r < 4; r++) for (int c = 0; c < 3; c++) x[rows ? 4 * r + c : 4 * c + r] = m->m[r][c]; memcpy(o, x, sizeof x); }
static void bn_frame(void) { BN.figs = BN.nlater = 0; if (BN.places) { BN.places = 0; memset(BN.slot, 0, sizeof BN.slot); } }
static uint64_t bn_hash(const uint32_t *w) { uint64_t h = 0; for (int i = 0; i < 16; i += 2) { uint64_t v; memcpy(&v, w + i, 8); h = (h ^ v) * 0x9E3779B97F4A7C15ull; h ^= h >> 29; } return h; }
static uint32_t ib_blend_row(const uint32_t *a, const uint32_t *b, uint32_t *o);
static int bn_unset(const uint32_t *w) {   // the place of something that stands nowhere yet: a match sets its figures down a step after it has made them, all of them at 0 0 0
    float f[16]; memcpy(f, w, sizeof f); return f[3] == 0 && f[7] == 0 && f[11] == 0 && f[12] == 0 && f[13] == 0 && f[14] == 0 && f[15] == 1;
}
static bn_plc *bn_known(uint64_t h, uint32_t *at) {   // the place with that hash, or NULL; at: where it is listed, or would be
    uint32_t i = (uint32_t)(h ^ h >> 32) & (2 * BN_PLACES - 1); while (BN.slot[i] && BN.place[BN.slot[i] - 1].hash != h) i = (i + 1) & (2 * BN_PLACES - 1); if (at) *at = i; return BN.slot[i] ? &BN.place[BN.slot[i] - 1] : NULL;
}
static void bn_note(const uint32_t *a, const uint32_t *b, uint32_t rows) {   // a place of this frame, moved or not: it may be a figure's
    if (BN.places == BN_PLACES || bn_block(b, rows) != 3) return; int set = bn_block(a, rows) == 3; if (!set && !bn_unset(a)) return;
    uint64_t h = bn_hash(b) * 31 + bn_hash(a); uint32_t at; if (bn_known(h, &at)) return;
    bn_plc *p = &BN.place[BN.places++]; BN.slot[at] = (uint16_t)BN.places; p->hash = h; p->told = set ? 0 : 2; p->a = bn_get(a, 1); p->b = bn_get(b, 1); p->ok = bn_inv(&p->a, &p->ia) && bn_inv(&p->b, &p->ib);
    if (set) bn_half(&p->a, &p->b, &p->h); else { uint32_t o[16]; memcpy(o, b, sizeof o); for (int r = 0; r < 16; r += 4) ib_blend_row(a + r, b + r, o + r); p->h = bn_get(o, 1); }   // (0 0 0 is no place to bn_rows: its numbers go one by one, as ib_blend does)
}
// The same, put off until the frame has a figure that could stand there: menus have hundreds of places and no figure. In the order they came, so what is found is the same
static void bn_note_all(void) { for (uint32_t i = 0; i < BN.nlater; i++) { const bn_later *l = &BN.later[i]; bn_note((const uint32_t *)(const void *)(*l->ma + l->a), (const uint32_t *)(const void *)(*l->mb + l->b), l->rows); } BN.nlater = 0; }
static void bn_note_later(const uint8_t *const *ma, uint32_t a, const uint8_t *const *mb, uint32_t b, uint32_t rows) {
    if (BN.nlater == BN.clater) { uint32_t c = BN.clater ? 2 * BN.clater : 1024; bn_later *l = realloc(BN.later, c * sizeof *l); if (!l) { bn_note_all(); bn_note((const uint32_t *)(const void *)(*ma + a), (const uint32_t *)(const void *)(*mb + b), rows); return; } BN.later = l; BN.clater = c; }
    BN.later[BN.nlater++] = (bn_later){ma, mb, a, b, rows};
}
static float bn_off(const bn_m *a, const bn_m *b) { float e = 0; for (int r = 0; r < 4; r++) for (int c = 0; c < 3; c++) e = fmaxf(e, fabsf(a->m[r][c] - b->m[r][c])); return e; }
// The place of what rides on a bone: a bone and a figure's place that together make it in both steps, so also halfway. The little it is off the bone in both it stays off it: set on the bone to the
// last digit it turned by a degree and back at every step, in a hand that held still. 0: it rides on none
static const bn_m *bn_drawn(bn_plc *p);
static int bn_ride(const bn_m *a, const bn_m *b, bn_m *h) {
    for (uint32_t k = 0; k < BN.places; k++) { bn_plc *p = &BN.place[k]; float d[3]; for (int i = 0; i < 3; i++) d[i] = p->b.m[3][i] - b->m[3][i];
        if (!p->ok || p->told == 1 || bn_dot(d, d) > BN_FAR * BN_FAR) continue;
        float at[3]; for (int i = 0; i < 3; i++) at[i] = b->m[3][0] * p->ib.m[0][i] + b->m[3][1] * p->ib.m[1][i] + b->m[3][2] * p->ib.m[2][i] + p->ib.m[3][i];   // where it is in that figure's space: most often nowhere near a bone of any (0.05: more room than the 0.02 below, should the same sum come out a hair otherwise there)
        if (bn_clear(BN.lo, BN.hi, at, 0.05f)) continue;
        bn_m qb = bn_mul(b, &p->ib), qa; int have = 0; static const bn_m one = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 0}}}; if (bn_off(&qb, &one) < 0.01f) continue;   // its own place, or a bone that is where the figure is: nothing to learn from it
        for (uint32_t f = 0; f < BN.figs; f++) if (!bn_clear(BN.fig[f].lo, BN.fig[f].hi, qb.m[3], 0.02f)) for (uint32_t i = 0; (i = bn_level(&BN.fig[f], i + 1, qb.m[3][0], 0.02f)) < BN.fig[f].n; ) { const bn_m *w = &BN.fig[f].b[i];
            if (fabsf(w->m[3][1] - qb.m[3][1]) > 0.02f || fabsf(w->m[3][2] - qb.m[3][2]) > 0.02f || bn_off(w, &qb) > 0.02f) continue;
            if (!have) { qa = bn_mul(a, &p->ia); have = 1; } if (bn_off(&BN.fig[f].a[i], &qa) > 0.02f) continue;
            bn_m q = BN.fig[f].h[i]; const bn_m *v = &BN.fig[f].a[i]; for (int r = 0; r < 4; r++) for (int c = 0; c < 3; c++) q.m[r][c] += 0.5f * (qa.m[r][c] - v->m[r][c] + qb.m[r][c] - w->m[r][c]);
            *h = bn_mul(&q, bn_drawn(p)); BN.rides++; return 1; } }
    return 0;
}
// Where a place is drawn: what is in a hand rides on the hand, and a part of it that moves by itself rides on it there, not on the straight way between its two places
static const bn_m *bn_drawn(bn_plc *p) { if (!p->told) { bn_m h; p->told = 1; if (BN.figs && bn_ride(&p->a, &p->b, &h)) p->h = h; p->told = 2; } return &p->h; }
static bn_plc *bn_noted(const uint32_t *a, const uint32_t *b) { return bn_known(bn_hash(b) * 31 + bn_hash(a), NULL); }
// An object's place, halfway, and when the four rows after it are the way back (from the world to the object) those too: the rows set
static uint32_t bn_place(const uint32_t *a, const uint32_t *b, uint32_t *o, int kind, int more) {
    int rows = kind == 3; bn_m ma = bn_get(a, rows), mb = bn_get(b, rows), h, back; bn_plc *q = rows && BN.figs ? bn_noted(a, b) : NULL; if (q) h = *bn_drawn(q); else if (!rows || !BN.figs || !bn_ride(&ma, &mb, &h)) BN.snaps += bn_half(&ma, &mb, &h) > 0; bn_set(b, o, rows, &h);
    if (!more || !bn_inv(&h, &back)) return 4;
    bn_m x = bn_get(b + 16, rows), one = bn_mul(&mb, &x); float e = 0; for (int r = 0; r < 4; r++) for (int c = 0; c < 3; c++) e += fabsf(one.m[r][c] - (r == c));
    if (!(e < 0.02f)) return 4;
    bn_set(b + 16, o + 16, rows, &back); return 8;
}
