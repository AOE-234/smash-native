// Super Smash Bros. Ultimate at 4K: the sizes that are data. The game's code makes its scene targets and draws its frame at 3840x2160 (its profile's patches.py); its other render targets
// and its passes' viewports take their sizes from records in the loaded render pipeline file, which are scaled here, in memory, when the game first copies one (observation gate
// OBS_SMASH_REC on that copy's first instruction). The records and which of them follow the screen were worked out by MacNativeGames (games/ssbu/runtime/game_patches.c, MIT).
#include "dm.h"
#include <mach/mach.h>
#include <mach/mach_vm.h>

enum { SCALE = 2, SEEN = 512 };   // 3840x2160 is twice 1920x1080 each way
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static const uint32_t *g_seen[SEEN]; static unsigned g_nseen;
// The sizes that follow the screen: every one that is not square from 16x8 to 1920x1080. Squares (shadows, reflections, the portraits of the results) and tiny helpers keep theirs
static int follows_screen(double w, double h) { return w != h && w >= 16 && h >= 8 && w <= 1920 && h <= 1080; }
static size_t read_mem(uintptr_t at, void *to, size_t n) {
    mach_vm_size_t got = 0; return mach_vm_read_overwrite(mach_task_self(), at, n, (mach_vm_address_t)(uintptr_t)to, &got) == KERN_SUCCESS ? (size_t)got : 0;
}
// The viewport records {name (relative), x, y, w, h, 0.0, 1.0, …}, in the 1 MiB after the first target record
static void scale_viewports(uintptr_t rec0) {
    enum { PIECE = 1 << 16, MOST = 1 << 20 };
    uint8_t *buf = malloc(MOST); if (!buf) return;
    uintptr_t from = rec0 & ~(uintptr_t)(PIECE - 1); size_t len = 0; unsigned scaled = 0, kept = 0;
    while (len < MOST && read_mem(from + len, buf + len, PIECE) == PIECE) len += PIECE;
    for (size_t i = 0; i + 0x28 <= len; i += 8) {
        int64_t rel; float f[6]; memcpy(&rel, buf + i, 8); memcpy(f, buf + i + 8, sizeof f);
        if (rel <= 0 || rel >= 0x400 || f[4] != 0.0f || f[5] != 1.0f) continue;
        if (!(f[0] >= 0 && f[1] >= 0 && f[2] > 0 && f[3] > 0 && f[0] + f[2] <= 4096 && f[1] + f[3] <= 4096)) continue;
        if (f[0] != (float)(int)f[0] || f[1] != (float)(int)f[1] || f[2] != (float)(int)f[2] || f[3] != (float)(int)f[3]) continue;
        size_t at = i + (size_t)rel, k = 0; if (at + 64 > len) continue;
        while (k < 64 && buf[at + k] >= 32 && buf[at + k] < 127) k++;
        if (!k || k == 64 || buf[at + k]) continue;   // the name: printable, and ended
        if (!follows_screen((double)f[0] + f[2], (double)f[1] + f[3])) { kept++; continue; }
        float *v = (float *)(from + i + 8); for (int j = 0; j < 4; j++) v[j] *= SCALE;
        scaled++;
    }
    free(buf);
    LOG("4K: %u viewports of the render pipeline scaled, %u kept", scaled, kept);
}
static void record(uint64_t *regs, int reg) {
    uint32_t *rec = (uint32_t *)(uintptr_t)regs[reg]; if (!rec) return;
    pthread_mutex_lock(&g_mu);
    unsigned i = 0; while (i < g_nseen && g_seen[i] != rec) i++;
    if (i == g_nseen && g_nseen < SEEN) {
        if (!g_nseen) scale_viewports((uintptr_t)rec);
        g_seen[g_nseen++] = rec; uint32_t w = rec[2], h = rec[3];
        if (follows_screen(w, h)) { rec[2] = w * SCALE; rec[3] = h * SCALE; }
        LOG("4K: render target record %u: %ux%u%s", g_nseen, w, h, follows_screen(w, h) ? " doubled" : " kept");
    } else if (i == SEEN) die("4K: more than %d render target records", SEEN);
    pthread_mutex_unlock(&g_mu);
}
__attribute__((constructor)) static void smash_init(void) { gate_obs_set(OBS_SMASH_REC, record); }

// DM_FIGHT=<file>: the fight as the game itself has it, once for each time it reads player 1's controller (its step), for comparing two runs of the same presses (tools/same_fight.py outside
// this tree): the step since GO, the frame, then for each fighter its stocks, damage, place, and what it does. Read where the game's own functions read them (app::lua_bind FighterManager__get_fighter_pos_impl,
// FighterInformation__stock_count_impl, DamageModule__damage_impl, StatusModule__status_kind_impl, MotionModule__frame_impl of 13.0.5), by its own symbol for the fighter manager. DM_KEYS' frames count from GO with DM_KEYS_EPOCH set: until then a match only
// loads and plays its entrance, whose length depends on the disk
#include <stdatomic.h>
uint64_t dm_guest_frame(void);
extern _Atomic uint64_t dm_keys_step;   // hle_hid.c: steps since GO + 1, 0 before
typedef struct { float pos[3], damage, frame; int32_t stock, status; uint8_t phase; } fighter_now;   // status: what the fighter is doing (its state's number), frame: how far its motion is
static int peek(uint64_t at, void *to, size_t n) { return at > 0x10000 && read_mem(at, to, n) == n; }
static uint64_t peek8(uint64_t at) { uint64_t v = 0; return peek(at, &v, 8) ? v : 0; }
static int fighter_read(uint64_t mgr, int slot, fighter_now *o) {
    uint64_t entry = peek8(mgr + 0x20 + 8 * (uint64_t)slot); memset(o, 0, sizeof *o); if (!entry) return 0;
    uint8_t cur = 0; peek(entry + 0x5918, &cur, 1); peek(entry + 0x5920, &o->phase, 1);
    uint64_t info = peek8(entry + 0xf0 + 8); if (!info) return 0;
    peek(info + 0xd8, &o->stock, 4);
    uint64_t fighter = cur < peek8(entry + 0x4150) ? peek8(entry + 0x4160 + 8 * (uint64_t)cur) : 0, boma = fighter ? peek8(fighter + 0x20) : 0, posture = boma ? peek8(boma + 0x38) : 0;
    if (!posture) return 1;
    // the position's place in its module, from the module's own accessor: add x0, x0, #place
    static uint32_t place; if (!place) { uint32_t in = 0; peek(peek8(peek8(posture) + 0x60), &in, 4); if ((in & 0xffc003ff) == 0x91000000) place = in >> 10 & 0xfff; else { static int said; if (!said++) LOG("[RED] DM_FIGHT: the position's accessor is %08x", in); return 1; } }
    peek(posture + place, o->pos, 12); peek(peek8(peek8(boma + 0xa8) + 0x18), &o->damage, 4); peek(peek8(boma + 0x40) + 0x98, &o->status, 4); peek(peek8(boma + 0x88) + 0x70, &o->frame, 4); return 1;
}
// DM_FIGHT_SEED=<n>: the game's dice (nine xorshift generators of four words and a count, behind main+0x52c35b0, 13.0.5: app::random, app::ai_random, sv_math::rand) start from n at GO, so two
// runs of the same presses throw the same: which stage and side (until GO they are put back at every step, as the way there takes a varying time), which idle motion, which item, the damage of a fighter off the screen
static void seed_dice(const uint8_t *base, int say) {
    static int on = -1; static uint64_t n; if (on < 0) { const char *e = getenv("DM_FIGHT_SEED"); on = e && *e; n = on ? strtoull(e, 0, 0) : 0; } if (!on) return;
    // The game's one global generator (xorshift128, main+0x52391c0, found by OpenSmash): the menus draw from it as often as they are shown, then the stage and the sides come from it
    for (int j = 0; j < 4; j++) { uint32_t w = (uint32_t)(((n + 1) * 0x9e3779b97f4a7c15ull) >> (8 * j)) | 1; memcpy((uint8_t *)(uintptr_t)base + 0x52391c0 + 4 * j, &w, 4); }
    uint64_t at = peek8(peek8(peek8((uintptr_t)base + 0x52c35b0))); uint32_t d[45], had = 0; if (!at || !peek(at, d, sizeof d)) { if (say) LOG("[RED] DM_FIGHT_SEED: no dice"); return; }
    for (int i = 0; i < 9; i++) { had += d[5 * i + 4]; for (int j = 0; j < 4; j++) { uint64_t z = n * 64 + (uint64_t)(i * 4 + j) + 1; z *= 0x9e3779b97f4a7c15ull; z ^= z >> 31; z *= 0xbf58476d1ce4e5b9ull; d[5 * i + j] = (uint32_t)(z >> 29) | 1; } d[5 * i + 4] = 0; }
    memcpy((void *)(uintptr_t)at, d, sizeof d); if (say) LOG("DM_FIGHT_SEED: the dice start from %llu (they had been thrown %u times)", (unsigned long long)n, had);
}
// DM_FIGHT_STAGE=<name>[,<form>]: the match's stage whatever the menus chose (battle_field, end, …; form 0 its own, 1 battlefield, 2 omega), written into the choice the game reads when the match is
// set up (main+0x530a7c0, 13.0.5; found by OpenSmash). A stage's id is 0x69 << 56 | hash40("ui_stage_<name>"), hash40 = length << 32 | crc32
static uint64_t hash40(const char *name) {
    uint32_t h = ~0u; for (const char *q = name; *q; q++) { h ^= (uint8_t)*q; for (int k = 0; k < 8; k++) h = h >> 1 ^ (0xEDB88320u & (0u - (h & 1u))); } return (uint64_t)strlen(name) << 32 | (uint32_t)~h;
}
static uint8_t *stage_choice(uint8_t *base) { uint32_t cur; memcpy(&cur, base + 0x530a968, 4); return base + 0x530a7c0 + 0x20 * (cur < 3 ? cur : 0); }
static void stage_write(uint8_t *base, uint64_t id, uint32_t form) {
    uint8_t *sel = stage_choice(base); uint64_t had; memcpy(&had, sel, 8); if (had >> 56 != 0x69) return;
    if (had != id) { memcpy(sel, &id, 8); LOG("DM_FIGHT_STAGE: %#llx instead of %#llx", (unsigned long long)id, (unsigned long long)had); }
    memcpy(sel + 8, &form, 4);
}
static void stage_set(uint8_t *base) {
    static uint64_t id; static uint32_t form; static int on = -1;
    if (on < 0) { const char *e = getenv("DM_FIGHT_STAGE"); on = e && *e; if (on) { char nm[96]; snprintf(nm, sizeof nm, "ui_stage_%s", e); char *c = strchr(nm, ','); form = c ? (uint32_t)atoi(c + 1) : 0; if (c) *c = 0; id = 0x69ull << 56 | hash40(nm); } }
    if (on) stage_write(base, id, form);
}
#ifdef DM_SWEEP_HOOK
// The sweep's test app only (make SWEEP=1): matches picked by a list, and the proof of what was played.
//   DM_FIGHT_FIGHTERS=<f0>,<f1>,...  the fighters of players 1 to 8 whatever the menus chose, by the game's own names (mario, flame_first, ...; an empty one stays as it was). Written into the player as the
//                                    screens left it (+0x88, 0xc1 << 56 | hash40("ui_chara_<name>")) just before the game makes that player's record of the match (gate at main+0x17880e8, 13.0.5)
//   DM_FIGHT_LIST=<file>             a match a line, "<stage> <form> <f0,...,f7>" with tabs or spaces between, '#' for a remark: the next line is taken each time player 1's record is made. The game reads
//                                    the stage's choice right after the eight records, in the same function, so it is written with player 1's
// Records are made for the menus' own purposes too: only those asked for from main+0x178f3b8 (the loop over a versus match's eight players) count; who else asks is logged once.
// At GO "DM_FIGHT_ACTUAL:" says what the game holds then: its record of the match (main+0x52c5730, 0x260 a player: the fighter, 0 a person 1 the computer 2 nobody), each fighter's own number (its battle
// object's kind) and the stage that is loaded (app::StageManager's number, a row of the game's table at main+0x454a7e8). Needs DM_FIGHT
enum { SWEEP_VERSUS = 0x178f3b8, SWEEP_RECORDS = 0x52c5730, SWEEP_RECORD = 0x260, SWEEP_STAGES = 0x454a7e8, SWEEP_STAGE_ROW = 0x48, SWEEP_STAGE_N = 0x16c, SWEEP_STAGE_MANAGER = 0x532a9d8, SWEEP_STAGE_ID = 0x52c55d0 };
typedef struct { uint64_t stage, fighter[8]; uint32_t form; } sweep_match;
static struct { sweep_match m; char *list, *at; int line, taken; uint8_t *base; } g_sweep;   // at: the rest of the list; line: of the file; taken: how many matches were taken
static pthread_mutex_t g_sweep_mu = PTHREAD_MUTEX_INITIALIZER;   // the menus' thread and the one that reads the controllers
static int sweep_fighters(char *names, uint64_t to[8]) {   // how many names; -1: not a list of up to eight names
    int n = 0; memset(to, 0, 8 * sizeof *to);
    for (char *c; names; names = c) {
        if ((c = strchr(names, ','))) *c++ = 0;
        if (n == 8 || strspn(names, "abcdefghijklmnopqrstuvwxyz0123456789_") != strlen(names) || strlen(names) > 40) return -1;
        char nm[64]; snprintf(nm, sizeof nm, "ui_chara_%s", names); if (*names) to[n] = 0xc1ull << 56 | hash40(nm);
        n++;
    }
    return n;
}
static void sweep_next(void) {   // the list's next match into g_sweep.m
    if (!g_sweep.list) return;
    memset(&g_sweep.m, 0, sizeof g_sweep.m);
    while (g_sweep.at) {
        char *l = g_sweep.at, *nl = strchr(l, '\n'), stage[64], names[400]; unsigned form; g_sweep.at = nl ? nl + 1 : NULL; if (nl) *nl = 0; g_sweep.line++;
        l += strspn(l, " \t\r"); if (!*l || *l == '#') continue;
        g_sweep.taken++; sweep_match m = {0};
        if (sscanf(l, "%47s %u %399s", stage, &form, names) != 3 || form > 2 || sweep_fighters(names, m.fighter) < 1) { LOG("[RED] DM_FIGHT_LIST: line %d is not <stage> <form> <fighters>: %s", g_sweep.line, l); return; }
        char nm[96]; snprintf(nm, sizeof nm, "ui_stage_%s", stage); m.stage = 0x69ull << 56 | hash40(nm); m.form = form; g_sweep.m = m;
        LOG("DM_FIGHT_LIST: match %d (line %d): %s", g_sweep.taken, g_sweep.line, l); return;
    }
    LOG("DM_FIGHT_LIST: no match left in the list, this one is as the menus have it"); g_sweep.taken++;
}
static void sweep_player(uint64_t *regs, int param) {
    (void)param; uint8_t *base = g_sweep.base; if (!base) return;
    uint64_t from = ((const uint64_t *)(uintptr_t)regs[99])[1] - (uint64_t)(uintptr_t)base; int p = (int)regs[1];   // x30 as the gate block pushed it (entry.S): untouched since the call
    pthread_mutex_lock(&g_sweep_mu);
    if (from != SWEEP_VERSUS) {
        static uint64_t seen[24]; static int n; int i = 0; while (i < n && seen[i] != from) i++;
        if (i == n && n < 24) { seen[n++] = from; LOG("DM_FIGHT_FIGHTERS: a player's record for main+%#llx, not a versus match's: left alone", (unsigned long long)from); }
    } else if (p >= 0 && p < 8) {
        if (!p) { sweep_next(); if (g_sweep.m.stage) stage_write(base, g_sweep.m.stage, g_sweep.m.form); }
        uint8_t *s = (uint8_t *)(uintptr_t)regs[0]; uint64_t had, want = g_sweep.m.fighter[p]; uint32_t who; memcpy(&had, s + 0x88, 8); memcpy(&who, s + 0x78, 4);
        if (want && who != 3) memcpy(s + 0x88, &want, 8);
        LOG("%sDM_FIGHT_FIGHTERS: player %d (%s) from main+%#llx: %#llx, was %#llx", want && who == 3 ? "[RED] " : "", p + 1, who == 0 ? "a person" : who == 1 ? "the computer" : who == 3 ? "NOBODY, nothing to change" : "other",
            (unsigned long long)from, (unsigned long long)(want && who != 3 ? want : had), (unsigned long long)had);
    }
    pthread_mutex_unlock(&g_sweep_mu);
}
static void sweep_start(uint8_t *base) {   // with the first step the game takes: DM_FIGHT is on
    const char *f = getenv("DM_FIGHT_FIGHTERS"), *l = getenv("DM_FIGHT_LIST"); int any = 0;
    if (f && *f) { char *c = strdup(f); any = 1; if (sweep_fighters(c, g_sweep.m.fighter) < 1) LOG("[RED] DM_FIGHT_FIGHTERS: not up to eight names: %s", f); free(c); }
    if (l && *l) {
        FILE *h = fopen(l, "r"); char *t = calloc(1, 1 << 16); any = 1;
        if (!h || !t || !fread(t, 1, (1 << 16) - 1, h)) { LOG("[RED] DM_FIGHT_LIST: cannot read %s", l); free(t); } else g_sweep.list = g_sweep.at = t;
        if (h) fclose(h);
    }
    if (any && !gate_obs_present(OBS_SMASH_PLAYER)) LOG("[RED] DM_FIGHT_FIGHTERS: this game code has no gate for it (patches.py DM_SWEEP_HOOK=1)");
    if (any) { g_sweep.base = base; LOG("DM_FIGHT_FIGHTERS: ready%s%s", g_sweep.list ? ", matches from " : "", g_sweep.list ? l : ""); }
}
static void sweep_actual(const uint8_t *base, uint64_t mgr) {
    pthread_mutex_lock(&g_sweep_mu); int taken = g_sweep.taken; pthread_mutex_unlock(&g_sweep_mu);
    char t[1024]; int n = 0; uint64_t sel, place = 0, b = (uintptr_t)base; uint32_t form; int32_t loaded = -1, asked = -1, own = -1; const uint8_t *c = stage_choice((uint8_t *)(uintptr_t)base); memcpy(&sel, c, 8); memcpy(&form, c + 8, 4);
    uint64_t sm = peek8(peek8(b + SWEEP_STAGE_MANAGER)); peek(sm + 0x17c, &loaded, 4); peek(b + SWEEP_STAGE_ID, &asked, 4);
    if (loaded >= 0 && loaded < SWEEP_STAGE_N) { uint64_t row = b + SWEEP_STAGES + (uint64_t)loaded * SWEEP_STAGE_ROW; place = peek8(row + 0x10); peek(row + 8, &own, 4); }
    for (int i = 0; i < 8; i++) {
        uint64_t rec = b + SWEEP_RECORDS + (uint64_t)i * SWEEP_RECORD, entry = peek8(mgr + 0x20 + 8 * (uint64_t)i); uint8_t who = 0xff, cur = 0; int32_t kind = -1; peek(rec + 0xa, &who, 1);
        if (entry) { peek(entry + 0x5918, &cur, 1); uint64_t o = cur < peek8(entry + 0x4150) ? peek8(entry + 0x4160 + 8 * (uint64_t)cur) : 0; if (o) peek(o + 0xc, &kind, 4); }
        n += snprintf(t + n, sizeof t - (size_t)n, " | %d %#llx who %d kind %d", i + 1, (unsigned long long)peek8(rec), who, kind);
    }
    LOG("DM_FIGHT_ACTUAL: match %d stage %#llx form %u asked %d loaded %d place %#llx own form %d%s", taken, (unsigned long long)sel, form, asked, loaded, (unsigned long long)place, own, t);
}
__attribute__((constructor)) static void sweep_init(void) { gate_obs_set(OBS_SMASH_PLAYER, sweep_player); }
#endif
void smash_step(void) {
    static int on = -1; static FILE *f; static uint64_t *inst; static const uint8_t *base; static uint64_t step; static int last_go;
    if (on < 0) {
        const char *e = getenv("DM_FIGHT"); on = 0; if (!e || !*e) return;
        for (int i = 0; i < g_nmod; i++) if (!strcmp(g_mod[i].name, "main") && !g_mod[i].nro) { inst = module_sym(&g_mod[i], "_ZN3lib9SingletonIN3app14FighterManagerEE9instance_E"); base = g_mod[i].base; }
        f = fopen(e, "w"); on = f && inst; LOG("DM_FIGHT: %s", on ? e : "[RED] no fighter manager or no file");
#ifdef DM_SWEEP_HOOK
        if (on) sweep_start((uint8_t *)(uintptr_t)base);
#endif
    }
    if (!on) return;
    if (!last_go) { seed_dice(base, 0); stage_set((uint8_t *)(uintptr_t)base); }
    uint64_t mgr = *inst ? peek8(*inst) : 0; if (!mgr) { last_go = 0; return; }
    uint8_t go = 0; peek(mgr + 0xd2, &go, 1); fighter_now a[8]; int n = 0, have[8]; for (int i = 0; i < 8; i++) n += have[i] = fighter_read(mgr, i, &a[i]);
    if (go && !last_go) { step = 0; seed_dice(base, 1); LOG("DM_FIGHT: GO at frame %llu, %d fighters", (unsigned long long)dm_guest_frame(), n);
#ifdef DM_SWEEP_HOOK
        if (g_sweep.base) sweep_actual(base, mgr);
#endif
    }
    last_go = go; if (go) step++;
    if (go) atomic_store(&dm_keys_step, step);
    if (!n) return;
    fprintf(f, "%lld\t%llu\t%d", go ? (long long)step - 1 : -1ll, (unsigned long long)dm_guest_frame(), go);
    for (int i = 0; i < 8; i++) if (have[i]) fprintf(f, "\t%d stock %d damage %.9g at %.9g %.9g %.9g does %d.%d frame %.9g", i + 1, a[i].stock, (double)a[i].damage, (double)a[i].pos[0], (double)a[i].pos[1], (double)a[i].pos[2], a[i].phase, a[i].status, (double)a[i].frame);
    fputc('\n', f); if (!(step % 30)) fflush(f);
}

// Whether a match is being fought now, between its GO and its end (front_mac.m asks four times a second, from the main thread): the same byte of the fighter manager, without DM_FIGHT
int dm_in_match(void);
int dm_in_match(void) {
    static uint64_t *_Atomic found; if (!dm_guest_frame()) return 0;   // no picture yet: the game's program is still being loaded
    uint64_t *inst = atomic_load_explicit(&found, memory_order_relaxed);   // the latency meter asks from its own queue as well
    if (!inst) for (int i = 0; i < g_nmod; i++) if (!strcmp(g_mod[i].name, "main") && !g_mod[i].nro) atomic_store_explicit(&found, inst = module_sym(&g_mod[i], "_ZN3lib9SingletonIN3app14FighterManagerEE9instance_E"), memory_order_relaxed);
    uint64_t mgr = inst ? peek8((uint64_t)(uintptr_t)inst) : 0; mgr = mgr ? peek8(mgr) : 0; uint8_t go = 0; return mgr && peek(mgr + 0xd2, &go, 1) && go;
}

// DM_FIGHT_SEED also fixes the four clock reads the game starts its other generators from (std::mt19937: the stage, the sides), by their return addresses, which OpenSmash (ssbu-recomp) found:
// two of nn::os::GetSystemTick, two of the time of day. Everything else reads the clock as before
static const uint8_t *g_main; static uint64_t (*tick0)(void); static uint32_t (*time0)(int64_t *);
static int seeds_at(const void *ra, uint32_t a, uint32_t b) { int64_t at = (const uint8_t *)ra - g_main; int y = at == a || at == b; if (y) LOG("DM_FIGHT_SEED: the clock read at main+%#llx is fixed", (unsigned long long)at); return y; }
static uint64_t tick1(void) { return seeds_at(__builtin_return_address(0), 0x47d20, 0x138534) ? 0x123456789ull : tick0(); }
static uint32_t time1(int64_t *t) { const void *ra = __builtin_return_address(0); uint32_t r = time0(t); if (seeds_at(ra, 0x366d7a0, 0x366d938)) *t = 1700000000; return r; }
void dm_game_loaded(void);
void dm_game_loaded(void) {
    const char *e = getenv("DM_FIGHT_SEED"); if (!e || !*e) return;
    for (int i = 0; i < g_nmod; i++) if (!strcmp(g_mod[i].name, "main") && !g_mod[i].nro) g_main = g_mod[i].base;
    if (!g_main) return;
    uint64_t *a = (uint64_t *)(uintptr_t)(g_main + 0x529f2b8), *b = (uint64_t *)(uintptr_t)(g_main + 0x529f718);   // where main's stubs for the two functions (main+0x39c07b0, +0x39c1070) read them from
    memcpy(&tick0, a, 8); memcpy(&time0, b, 8); uint64_t t = (uint64_t)(uintptr_t)tick1, u = (uint64_t)(uintptr_t)time1; memcpy(a, &t, 8); memcpy(b, &u, 8);
}
