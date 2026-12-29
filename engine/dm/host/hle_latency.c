// The live latency meter (latency.h). Presses that were read and pictures that were shown go into two rings; every ten seconds a quiet thread takes them out, finds each press's pictures by the frame that read
// it, and writes one line to the log and to <DM_ROOT>/latency-logs/session-<date>-<time>.log. The newest 20 sessions are kept, so the numbers of a real evening of play are still there after the next start.
// Times are now_ns's (mach_absolute_time in nanoseconds), which CACurrentMediaTime and the times of HID reports share.
#define DM_LATENCY_OWNER
#include "latency.h"
#include "dm.h"
#include "dm_input.h"
#include <dirent.h>
#include <dispatch/dispatch.h>
#include <os/lock.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

enum { LAT_KEEP = 20, LAT_EVERY_S = 10, READS = 1024, SHOWS = 8192, FRAMES = 1024, WAITING = READS, MANY = 2048, BINS = 1000 };
_Static_assert(WAITING >= READS, "every press read since the last line has to have room, or the line counts too few");
#define BIN_MS 0.25
static int lat_on(void) {
    static _Atomic int on = -1; int v = atomic_load_explicit(&on, memory_order_relaxed);
    if (v < 0) { const char *e = getenv("DM_LATENCY"); v = !(e && *e && !atoi(e)); atomic_store(&on, v); }
    return v;
}
static _Thread_local struct { uint64_t ns; int kind; } t_arrived;
// What became of the time a report came with. One that cannot be right is not used, and is not passed off as now either: until 24 Dec 2026 it was, and every GameController press of an evening read
// "handling 0.0". The press then counts from the moment it was handed over, has no handling of its own, and the line says how many there were and why
enum { AT_TIMED, AT_MISSING, AT_AHEAD, AT_OLD, AT_KINDS, AT_NONE = AT_KINDS };   // believed; the driver had none; later than now; older than 250 ms. AT_NONE: no report brought it (the keyboard, a script)
static _Atomic uint32_t g_at[AT_KINDS]; static _Atomic int64_t g_at_off;   // since the last line, and how far off the last one refused was (nanoseconds before now; less than 0: after it)
static uint64_t arrived_at(uint64_t now, int count, int *how) {   // the time a report on this thread counts from
    const uint64_t at = t_arrived.ns;
    *how = !at ? (t_arrived.kind ? AT_MISSING : AT_NONE) : at > now ? AT_AHEAD : now - at > 250000000ull ? AT_OLD : AT_TIMED;
    if (count && *how < AT_KINDS) { atomic_fetch_add(&g_at[*how], 1); if (*how == AT_AHEAD || *how == AT_OLD) atomic_store(&g_at_off, (int64_t)(now - at)); }
    return *how == AT_TIMED ? at : now;
}
enum { READ_KIND = 0x0f, READ_TIMED = 0x40, READ_STICK = 0x80 };   // a read's low byte: what brought it, whether its report's time is known, and a stick instead of a press
typedef struct { _Atomic uint64_t at, pub; _Atomic int kind; } pending;
static pending g_pend[LAT_PATHS][DM_PLAYERS], g_spend[LAT_PATHS][DM_PLAYERS];   // the oldest press, and the oldest stick moved from rest, of each way in that the game has not read; pub is stored last
typedef struct { _Atomic uint64_t seq, a, b, c, d; } cell;   // seq: 1 + the entry's number once it is whole
static cell g_reads[READS], g_shows[SHOWS]; static _Atomic uint64_t g_nread, g_nshow;
static void put(cell *ring, uint64_t n, _Atomic uint64_t *next, uint64_t a, uint64_t b, uint64_t c, uint64_t d) {
    uint64_t i = atomic_fetch_add(next, 1); cell *x = &ring[i % n];
    atomic_store(&x->seq, 0); atomic_store(&x->a, a); atomic_store(&x->b, b); atomic_store(&x->c, c); atomic_store(&x->d, d); atomic_store(&x->seq, i + 1);
}
static int take(cell *ring, uint64_t n, _Atomic uint64_t *next, uint64_t *at, uint64_t v[4]) {   // the next entry; those overwritten before anyone came are passed over
    for (;;) {
        uint64_t w = atomic_load(next); if (*at >= w) return 0;
        if (w - *at > n) *at = w - n;
        cell *x = &ring[*at % n]; uint64_t s = atomic_load(&x->seq);
        if (s < *at + 1) return 0;   // being written: next time
        v[0] = atomic_load(&x->a); v[1] = atomic_load(&x->b); v[2] = atomic_load(&x->c); v[3] = atomic_load(&x->d);
        int whole = s == *at + 1 && atomic_load(&x->seq) == s; ++*at;
        if (whole) return 1;
    }
}
void dm_lat_arrived(uint64_t ns, int kind) { t_arrived.ns = ns; t_arrived.kind = kind; }
static int lat_way(int path, int player) { return lat_on() && path >= 0 && path < LAT_PATHS && player >= 0 && player < DM_PLAYERS; }
static void pend_put(pending *p, int path, uint64_t now, uint64_t at, int flags) {
    int kind = t_arrived.kind;
    if (!kind) kind = path == LAT_KEYS ? LAT_KEYBOARD : path == LAT_SCRIPTED ? LAT_SCRIPT : 0;
    atomic_store(&p->at, at); atomic_store(&p->kind, kind | flags); atomic_store(&p->pub, now);
}
static int pend_waits(pending *p, uint64_t now) { uint64_t was = atomic_load(&p->pub); return was && now - was < 50000000ull; }   // one before it still waits for the game. (Older: nobody read it, as while the game starts)
static void pend_read(pending *p, uint64_t frame, int game) {
    if (!atomic_load(&p->pub)) return;
    uint64_t at = atomic_load(&p->at); int kind = atomic_load(&p->kind);
    uint64_t pub = atomic_exchange(&p->pub, 0); if (!pub || !game) return;
    put(g_reads, READS, &g_nread, frame << 8 | (uint64_t)kind, at, pub, now_ns());
}
void dm_lat_press(int path, int player) {
    if (!lat_way(path, player)) return;
    uint64_t now = now_ns(); if (pend_waits(&g_pend[path][player], now)) return;
    int how; uint64_t at = arrived_at(now, 1, &how);
    pend_put(&g_pend[path][player], path, now, at, how == AT_TIMED ? READ_TIMED : 0);
}
void dm_lat_read(int path, int player, uint64_t frame, int game) { if (lat_way(path, player)) pend_read(&g_pend[path][player], frame, game); }

// ---- Sticks. Each way in has its reports from one thread at a time; the numbers are atomic only so that a controller may change threads
static struct { _Atomic int32_t v[4]; _Atomic uint64_t at; _Atomic int moving, out; } g_stick[LAT_PATHS][DM_PLAYERS];   // the last report: its values, its time, whether a movement was under way with it, and a stick away from rest
static _Atomic uint64_t g_stick_reports, g_stick_gaps, g_stick_gap_sum, g_stick_gap_max;   // since the last line: reports, the gaps between two of a movement, their sum and the longest (nanoseconds)
static int32_t far(int32_t v) { return v < 0 ? -(v + 1) : v; }
void dm_latency_stick(int path, int player, int32_t lx, int32_t ly, int32_t rx, int32_t ry) {
    if (!lat_way(path, player)) return;
    typeof(&g_stick[0][0]) s = &g_stick[path][player]; const int32_t v[4] = {lx, ly, rx, ry}; int32_t most = 0, moved = 0;
    for (int i = 0; i < 4; i++) { const int32_t was = atomic_exchange(&s->v[i], v[i]), d = v[i] > was ? v[i] - was : was - v[i]; if (d > moved) moved = d; if (far(v[i]) > most) most = far(v[i]); }
    int how; const uint64_t now = now_ns(), at = arrived_at(now, 0, &how), was = atomic_exchange(&s->at, at); const int moving = moved >= LAT_STICK_MOVE;
    atomic_fetch_add(&g_stick_reports, 1);
    if (atomic_exchange(&s->moving, moving && most > LAT_STICK_REST && most < LAT_STICK_EDGE) && moving && was && at > was && at - was < LAT_STICK_HELD_MS * 1000000ull) {   // in the middle of a movement: a stick held still says nothing, and that is no gap
        const uint64_t gap = at - was; uint64_t m = atomic_load(&g_stick_gap_max);
        atomic_fetch_add(&g_stick_gaps, 1); atomic_fetch_add(&g_stick_gap_sum, gap); while (gap > m && !atomic_compare_exchange_weak(&g_stick_gap_max, &m, gap)) {}
    }
    if (most <= LAT_STICK_REST) atomic_store(&s->out, 0);
    else if (most >= LAT_STICK_OUT && !atomic_exchange(&s->out, 1) && !pend_waits(&g_spend[path][player], now)) pend_put(&g_spend[path][player], path, now, at, READ_STICK | (how == AT_TIMED ? READ_TIMED : 0));
}
void dm_latency_stick_read(int path, int player, uint64_t frame, int game) { if (lat_way(path, player)) pend_read(&g_spend[path][player], frame, game); }

// ---- The quiet side: one serial queue ----
static os_unfair_lock g_screen_lock = OS_UNFAIR_LOCK_INIT; static struct { char name[64]; int composited; } g_screen;   // the main thread's word on the screen, now and then
static _Atomic int g_screen_hz;   // its rate, which every picture shown is kept with
void dm_lat_screen(const char *name, int hz, int composited) {
    os_unfair_lock_lock(&g_screen_lock);
    if (name) snprintf(g_screen.name, sizeof g_screen.name, "%s", name);
    if (hz > 0) atomic_store(&g_screen_hz, hz);
    if (composited >= 0) g_screen.composited = composited;
    os_unfair_lock_unlock(&g_screen_lock);
}
__attribute__((weak)) int dm_in_match(void) { return 0; }   // hle_smash.c: menus and matches differ in what the GPU has to do
typedef struct { double v[MANY]; int n; } series;
typedef struct { uint32_t bin[BINS]; uint32_t n; double most; } spread;   // the whole session's, in quarter milliseconds
typedef struct { uint64_t frame, at, pub, read; int kind, timed, stick; } press;
static struct {
    series half, own, handling, waiting, screen, stick_half, stick_own; uint32_t kinds[LAT_KINDS + 1], presses, pictures, on_target, late1, later, unshown, bare;
    press wait[WAITING]; int nwait; struct { uint64_t frame; double half, own; } shown[FRAMES]; double last_shown;
    uint64_t at_read, at_show; spread all_half, all_own, all_handling, all_stick; uint32_t all_presses, all_pictures, all_late, all_bare, all_refused; double all_gap; FILE *file; int tried;
} Q;
static void add(series *s, double v) { if (s->n < MANY) s->v[s->n++] = v; }
static void spread_add(spread *s, double ms) { int i = ms <= 0 ? 0 : (int)(ms / BIN_MS); s->bin[i < BINS ? i : BINS - 1]++; s->n++; if (ms > s->most) s->most = ms; }
static double spread_at(const spread *s, double share) { uint32_t want = (uint32_t)(share * (s->n ? s->n - 1 : 0)), k = 0; for (int i = 0; i < BINS; i++) if ((k += s->bin[i]) > want) return (i + 0.5) * BIN_MS; return 0; }
static int cmp(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }
static void sorted(series *s) { qsort(s->v, (size_t)s->n, sizeof(double), cmp); }
static double part(series *s, double share) { return s->n ? s->v[(int)(share * (s->n - 1) + 0.5)] : 0; }   // of a sorted one
static int session_name(const char *n) {   // session-YYYYMMDD-HHMMSS.log, exactly
    static const char like[] = "session-dddddddd-dddddd.log"; if (strlen(n) != sizeof like - 1) return 0;
    for (size_t i = 0; i < sizeof like - 1; i++) if (i >= 8 && like[i] == 'd' ? n[i] < '0' || n[i] > '9' : n[i] != like[i]) return 0;
    return 1;
}
static int by_name(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static void sessions_prune(const char *dir) {   // only the meter's own files, the oldest first: their names are their dates
    DIR *d = opendir(dir); if (!d) return;
    char *names[4096]; int n = 0;
    for (struct dirent *e; n < 4096 && (e = readdir(d));) if (session_name(e->d_name) && (names[n] = strdup(e->d_name))) n++;
    closedir(d); qsort(names, (size_t)n, sizeof *names, by_name);
    for (int i = 0; i < n; i++) {
        char p[1200]; struct stat st; snprintf(p, sizeof p, "%s/%s", dir, names[i]);
        if (i < n - LAT_KEEP && !lstat(p, &st) && S_ISREG(st.st_mode)) unlink(p);
        free(names[i]);
    }
}
static void session_open(void) {
    if (Q.tried++) return;
    const char *root = getenv("DM_ROOT"); if (!root || !*root) return;
    char dir[1024], p[1200], when[32]; time_t t = time(NULL); struct tm tm; localtime_r(&t, &tm); strftime(when, sizeof when, "%Y%m%d-%H%M%S", &tm);
    snprintf(dir, sizeof dir, "%s/latency-logs", root); mkdir(dir, 0755); snprintf(p, sizeof p, "%s/session-%s.log", dir, when);
    Q.file = fopen(p, "a"); if (!Q.file) { LOG("latency: %s cannot be written; the numbers are in this log only", p); return; }
    setvbuf(Q.file, NULL, _IOLBF, 0); sessions_prune(dir);
}
static void say(const char *line) {
    LOG("%s", line); session_open(); if (!Q.file) return;
    char when[16]; time_t t = time(NULL); struct tm tm; localtime_r(&t, &tm); strftime(when, sizeof when, "%H:%M:%S", &tm); fprintf(Q.file, "%s %s\n", when, line);
}
static void gather(void) {
    uint64_t v[4];
    while (take(g_shows, SHOWS, &g_nshow, &Q.at_show, v)) {
        uint64_t frame = v[0] >> 1; int half = (int)(v[0] & 1); double target, shown; memcpy(&target, &v[1], 8); memcpy(&shown, &v[2], 8);
        if (!(shown > 0)) { Q.unshown++; continue; }
        Q.pictures++; const double period = 1.0 / (v[3] ? (double)v[3] : 120.0);   // of the screen it was shown on: the window may have moved since
        if (target > 0) { double off = (shown - target) / period; if (off < 0.5) Q.on_target++; else if (off < 1.5) Q.late1++; else Q.later++; }
        double gap = shown - Q.last_shown; if (Q.last_shown > 0 && gap > 1.5 * period && gap < 0.5) Q.bare += (uint32_t)(gap / period + 0.5) - 1;   // (longer: a loading screen or a pause, not a stutter)
        if (shown > Q.last_shown) Q.last_shown = shown;
        typeof(Q.shown[0]) *f = &Q.shown[frame % FRAMES]; if (f->frame != frame + 1) { f->frame = frame + 1; f->half = f->own = 0; }
        if (half) f->half = shown; else f->own = shown;
    }
    while (take(g_reads, READS, &g_nread, &Q.at_read, v)) {
        if (Q.nwait == WAITING) { memmove(Q.wait, Q.wait + 1, sizeof Q.wait - sizeof *Q.wait); Q.nwait--; }
        Q.wait[Q.nwait++] = (press){.frame = v[0] >> 8, .kind = (int)(v[0] & READ_KIND), .timed = !!(v[0] & READ_TIMED), .stick = !!(v[0] & READ_STICK), .at = v[1], .pub = v[2], .read = v[3]};
    }
    uint64_t now = now_ns(); int keep = 0;
    for (int i = 0; i < Q.nwait; i++) {
        press *p = &Q.wait[i]; typeof(Q.shown[0]) *f = &Q.shown[p->frame % FRAMES]; double at = (double)p->at / 1e9;
        int known = f->frame == p->frame + 1;
        if (!known || !(f->own > at)) { if (now - p->read < 1000000000ull) Q.wait[keep++] = *p; continue; }   // its pictures are on their way; after a second there were none (a loading screen)
        double own = (f->own - at) * 1e3, first = f->half > at ? f->half : f->own;
        if (p->stick) { add(&Q.stick_own, own); spread_add(&Q.all_stick, first == f->own ? own : (first - at) * 1e3); if (f->half > at) add(&Q.stick_half, (f->half - at) * 1e3); continue; }
        add(&Q.own, own); spread_add(&Q.all_own, own);
        if (f->half > at) { add(&Q.half, (f->half - at) * 1e3); spread_add(&Q.all_half, (f->half - at) * 1e3); }
        if (p->timed && p->pub >= p->at) {   // (not so: a press nobody had read for 50 ms gave way to a newer one while this read took it, and the two times are of two presses)
            const double ms = (double)(p->pub - p->at) / 1e6; add(&Q.handling, ms); spread_add(&Q.all_handling, ms); }
        add(&Q.waiting, (double)(p->read - p->pub) / 1e6); add(&Q.screen, (first - (double)p->read / 1e9) * 1e3);
        Q.kinds[p->kind < LAT_KINDS ? p->kind : 0]++; Q.presses++;
    }
    Q.nwait = keep;
}
static void latency_tick(int last) {
    typeof(g_screen) s; os_unfair_lock_lock(&g_screen_lock); s = g_screen; os_unfair_lock_unlock(&g_screen_lock);
    int hz = atomic_load(&g_screen_hz); if (!hz) hz = 120;
    gather();
    if (Q.pictures || Q.presses || Q.stick_own.n) {
        static const char *const kind[LAT_KINDS] = {"controller", "HID", "GameController", "Bluetooth LE", "USB", "keyboard", "script"};
        char b[1500]; int o = snprintf(b, sizeof b, "latency: %s %d Hz%s%s; ", s.name[0] ? s.name : "screen", hz, s.composited ? " composited" : "", dm_in_match() ? ", in a match" : "");
        #define SAY(...) do { if (o < (int)sizeof b) o += snprintf(b + o, sizeof b - (size_t)o, __VA_ARGS__); } while (0)
        if (Q.presses) {
            series *all[] = {&Q.half, &Q.own, &Q.handling, &Q.waiting, &Q.screen}; for (int i = 0; i < 5; i++) sorted(all[i]);
            SAY("%u presses (", Q.presses); for (int i = 0, k = 0; i < LAT_KINDS; i++) if (Q.kinds[i]) SAY("%s%s %u", k++ ? ", " : "", kind[i], Q.kinds[i]);
            SAY(") to the screen, median/p95/max ms: ");
            if (Q.half.n) SAY("halfway picture %.1f/%.1f/%.1f, ", part(&Q.half, .5), part(&Q.half, .95), Q.half.v[Q.half.n - 1]);
            SAY("own picture %.1f/%.1f/%.1f (handling ", part(&Q.own, .5), part(&Q.own, .95), Q.own.v[Q.own.n - 1]);
            if (Q.handling.n) SAY("%.1f/%.1f/%.1f", part(&Q.handling, .5), part(&Q.handling, .95), Q.handling.v[Q.handling.n - 1]); else SAY("not known");
            SAY(", wait for Smash's read %.1f, read to screen %.1f); ", part(&Q.waiting, .5), part(&Q.screen, .5));
        } else SAY("no presses; ");
        uint32_t at[AT_KINDS], asked = 0; for (int i = 0; i < AT_KINDS; i++) asked += at[i] = atomic_exchange(&g_at[i], 0);
        if (asked) { const uint32_t no = asked - at[AT_TIMED]; Q.all_refused += no; SAY("report times: %u accepted, %u rejected", at[AT_TIMED], no);
            if (no) { SAY(" (%u missing, %u later than now, %u older than 250 ms", at[AT_MISSING], at[AT_AHEAD], at[AT_OLD]); if (at[AT_AHEAD] + at[AT_OLD]) SAY("; the last was off by %.3f ms", (double)atomic_load(&g_at_off) / 1e6); SAY(")"); }
            SAY("; "); }
        const uint64_t reports = atomic_exchange(&g_stick_reports, 0), gaps = atomic_exchange(&g_stick_gaps, 0), sum = atomic_exchange(&g_stick_gap_sum, 0), most = atomic_exchange(&g_stick_gap_max, 0);
        if (Q.stick_own.n) { sorted(&Q.stick_half); sorted(&Q.stick_own); SAY("%d sticks moved from rest to the screen: ", Q.stick_own.n);
            if (Q.stick_half.n) SAY("halfway picture %.1f/%.1f/%.1f, ", part(&Q.stick_half, .5), part(&Q.stick_half, .95), Q.stick_half.v[Q.stick_half.n - 1]);
            SAY("own picture %.1f/%.1f/%.1f; ", part(&Q.stick_own, .5), part(&Q.stick_own, .95), Q.stick_own.v[Q.stick_own.n - 1]); }
        if (gaps) { SAY("%llu stick reports, %.1f ms apart while moving, the longest gap %.1f ms; ", (unsigned long long)reports, (double)sum / (double)gaps / 1e6, (double)most / 1e6); if ((double)most / 1e6 > Q.all_gap) Q.all_gap = (double)most / 1e6; }
        SAY("%u pictures: %u on target, %u one refresh late, %u later; %u refreshes without a new picture", Q.pictures, Q.on_target, Q.late1, Q.later, Q.bare); if (Q.unshown) SAY(", %u never shown", Q.unshown);
        say(b);
        Q.all_presses += Q.presses; Q.all_pictures += Q.pictures; Q.all_late += Q.late1 + Q.later; Q.all_bare += Q.bare;
        Q.half.n = Q.own.n = Q.handling.n = Q.waiting.n = Q.screen.n = Q.stick_half.n = Q.stick_own.n = 0; memset(Q.kinds, 0, sizeof Q.kinds); Q.presses = Q.pictures = Q.on_target = Q.late1 = Q.later = Q.unshown = Q.bare = 0;
    }
    if (last && Q.all_pictures) {
        char b[900]; int o = snprintf(b, sizeof b, "latency, the whole session: %u presses", Q.all_presses);
        if (Q.all_half.n) SAY(", halfway picture %.1f/%.1f/%.1f ms", spread_at(&Q.all_half, .5), spread_at(&Q.all_half, .95), Q.all_half.most);
        if (Q.all_own.n) SAY(", own picture %.1f/%.1f/%.1f ms (median/p95/max)", spread_at(&Q.all_own, .5), spread_at(&Q.all_own, .95), Q.all_own.most);
        if (Q.all_handling.n) SAY(", handling %.1f/%.1f/%.1f ms", spread_at(&Q.all_handling, .5), spread_at(&Q.all_handling, .95), Q.all_handling.most);
        if (Q.all_refused) SAY(", %u report times rejected", Q.all_refused);
        if (Q.all_stick.n) SAY("; %u sticks from rest to their first picture %.1f/%.1f/%.1f ms", Q.all_stick.n, spread_at(&Q.all_stick, .5), spread_at(&Q.all_stick, .95), Q.all_stick.most);
        if (Q.all_gap > 0) SAY(", the longest gap between stick reports %.1f ms", Q.all_gap);
        SAY("; %u pictures, %u late, %u refreshes without a new picture", Q.all_pictures, Q.all_late, Q.all_bare); say(b); Q.all_pictures = 0;
    }
}
static dispatch_queue_t g_quiet; static dispatch_source_t g_timer;
static void latency_end(void) { dispatch_sync(g_quiet, ^{ latency_tick(1); }); }
static void latency_start(void *none) {
    (void)none; g_quiet = dispatch_queue_create("dm.latency", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
    g_timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, g_quiet);
    dispatch_source_set_timer(g_timer, dispatch_time(DISPATCH_TIME_NOW, LAT_EVERY_S * (int64_t)NSEC_PER_SEC), LAT_EVERY_S * NSEC_PER_SEC, NSEC_PER_SEC / 2);
    dispatch_source_set_event_handler(g_timer, ^{ latency_tick(0); }); dispatch_resume(g_timer); atexit(latency_end);
}
void dm_lat_shown(uint64_t frame, int halfway, double target, double shown) {
    if (!lat_on()) return;
    uint64_t t, s; memcpy(&t, &target, 8); memcpy(&s, &shown, 8); put(g_shows, SHOWS, &g_nshow, frame << 1 | (halfway != 0), t, s, (uint64_t)atomic_load_explicit(&g_screen_hz, memory_order_relaxed));
    static dispatch_once_t once; dispatch_once_f(&once, NULL, latency_start);
}
