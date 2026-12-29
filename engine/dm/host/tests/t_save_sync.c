// The save's safety (dm/host/save_sync.c) through hle_fs.c's own save mount and Commit (takes seconds). Each game session runs in a child process, as each start of the app does:
//   (1) a copy of the save at each start ("start"): one when the save changed since the newest copy, none when it did not, when DM_SAVE_BACKUPS=0, or when there is no save;
//       the oldest beyond 10 go while other backups and player folders stay; an unwritable backups folder does not stop the game
//   (2) one owner at a time: a second process is refused until the first exits, crashes or is replaced
//   (3) a snapshot of the committed save is never torn between the account save and the device save
#include "../save_sync.h"
static int test_snapshot_committed_unlocked(const char *save, const char *snap);
#define ss_snapshot_committed_unlocked test_snapshot_committed_unlocked
#include "../hle_fs.c"
#undef ss_snapshot_committed_unlocked
#include <ctype.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <sys/time.h>
#include <sys/sysctl.h>

static pthread_mutex_t g_snap_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_snap_cv = PTHREAD_COND_INITIALIZER;
static int g_snap_barrier_on, g_snap_entered, g_snap_hold_ms, g_snap_check_states;
static _Atomic int g_snap_writer_step;
static _Atomic int g_snap_writer_raced;
static _Atomic int g_snap_seen_count;
static _Atomic int g_snap_invalid_state;
static _Atomic int g_snap_seen_21;

static int read_small(const char *p, char *buf, size_t n) {
    FILE *f = fopen(p, "r");
    if (!f) return 0;
    size_t k = fread(buf, 1, n - 1, f);
    fclose(f);
    buf[k] = 0;
    return 1;
}

static int valid_snap_state(const char *snap, int *is_21) {
    char p[PATH_MAX], a[16] = "", d[16] = "", asz[64] = "", dsz[64] = "";
    snprintf(p, sizeof p, "%s/ver.txt", snap);
    if (!read_small(p, a, sizeof a)) return 0;
    snprintf(p, sizeof p, "%s_device/ver.txt", snap);
    if (!read_small(p, d, sizeof d)) return 0;
    snprintf(p, sizeof p, "%s.size", snap);
    (void)read_small(p, asz, sizeof asz);
    snprintf(p, sizeof p, "%s_device.size", snap);
    (void)read_small(p, dsz, sizeof dsz);
    // Actual local sequence is:
    //   1/1: acc="1" (64/2), dev="1" (40/3)
    //   2/1: acc="2" (64/2 or 80/4), dev="1" (40/3)
    //   2/2: acc="2" (80/4), dev="2" (40/3 or 48/4)
    // A torn state such as 1/2 (acc="1", dev="2") or a mismatched .size is never valid.
    int a1 = !strcmp(a, "1"), a2 = !strcmp(a, "2");
    int d1 = !strcmp(d, "1"), d2 = !strcmp(d, "2");
    int as1 = !strcmp(asz, "67108864 2097152\n"), as2 = !strcmp(asz, "83886080 4194304\n");
    int ds1 = !strcmp(dsz, "41943040 3145728\n"), ds2 = !strcmp(dsz, "50331648 4194304\n");
    if (is_21) *is_21 = (a2 && d1 && as2 && ds1);
    if (a1 && d1 && as1 && ds1) return 1;
    if (a2 && d1 && (as1 || as2) && ds1) return 1;
    if (a2 && d2 && as2 && (ds1 || ds2)) return 1;
    return 0;
}

static int test_snapshot_committed_unlocked(const char *save, const char *snap) {
    int hold_ms = 0, step_before = 0, check_states = 0;
    pthread_mutex_lock(&g_snap_mu);
    check_states = g_snap_check_states;
    if (g_snap_barrier_on) {
        g_snap_barrier_on = 0;
        g_snap_entered = 1;
        hold_ms = g_snap_hold_ms;
        step_before = atomic_load(&g_snap_writer_step);
        pthread_cond_broadcast(&g_snap_cv);
    }
    pthread_mutex_unlock(&g_snap_mu);
    if (hold_ms > 0) {
        usleep((useconds_t)hold_ms * 1000);
        if (atomic_load(&g_snap_writer_step) != step_before) atomic_store(&g_snap_writer_raced, 1);
    }
    int r = ss_snapshot_committed_unlocked(save, snap);
    if (hold_ms > 0 && atomic_load(&g_snap_writer_step) != step_before) atomic_store(&g_snap_writer_raced, 1);
    if (!r && check_states) {
        int is_21 = 0;
        atomic_fetch_add(&g_snap_seen_count, 1);
        if (!valid_snap_state(snap, &is_21)) atomic_store(&g_snap_invalid_state, 1);
        if (is_21) atomic_store(&g_snap_seen_21, 1);
    }
    return r;
}

typedef struct {
    const uint64_t *uid;
    int do_acc;
    int do_dev;
    int err;
} snap_writer_t;

static void *snap_writer_thread(void *arg) {
    snap_writer_t *w = arg;
    pthread_mutex_lock(&g_snap_mu);
    while (!g_snap_entered) pthread_cond_wait(&g_snap_cv, &g_snap_mu);
    pthread_mutex_unlock(&g_snap_mu);
    if (w->do_acc) {
        if (h_fs_Commit("save") != RES_OK) { w->err |= 1; return NULL; }
        atomic_store(&g_snap_writer_step, 21);
        if (h_fs_ExtendSave(w->uid, 80 << 20, 4 << 20) != RES_OK) { w->err |= 2; return NULL; }
    }
    if (w->do_dev) {
        if (h_fs_Commit("CommonSave") != RES_OK) { w->err |= 4; return NULL; }
        atomic_store(&g_snap_writer_step, 22);
        if (h_fs_ExtendDeviceSave(48 << 20, 4 << 20) != RES_OK) { w->err |= 8; return NULL; }
    }
    return NULL;
}

static int stage_ver(const char *path, const char *val) {
    uint64_t h = 0;
    if (h_fs_OpenFile(&h, path, MODE_WRITE) != RES_OK) {
        if (h_fs_CreateFile(path, (int64_t)strlen(val)) != RES_OK || h_fs_OpenFile(&h, path, MODE_WRITE) != RES_OK) return -1;
    }
    int bad = h_fs_SetFileSize(h, (int64_t)strlen(val)) != RES_OK ||
              h_fs_WriteFile(h, 0, val, strlen(val), NULL) != RES_OK;
    h_fs_CloseFile(h);
    return bad ? -1 : 0;
}

extern int (*t_game_imports)(const char *);
static int dual_save_imports(const char *prefix) { return !strcmp(prefix, "_ZN2nn2fs13MountSaveData"); }

struct dm_flags g_flag; uint64_t g_t0_ns;
uint64_t now_ns(void) { return clock_gettime_nsec_np(CLOCK_MONOTONIC); }
void dm_guest_write_prepare(void *a, size_t n) { (void)a; (void)n; }

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("  ✗ "); } else printf("  ✓ "); printf(__VA_ARGS__); printf("\n"); fflush(stdout); } while (0)
static void put(const char *p, const char *s) { FILE *f = fopen(p, "w"); fputs(s, f); fclose(f); }
static int same(const char *p, const char *s) {
    char b[64] = {0}; FILE *f = fopen(p, "r"); if (!f) return 0; size_t k = fread(b, 1, sizeof b - 1, f); fclose(f);
    return k == strlen(s) && !memcmp(b, s, k);
}
static int copy_file(const char *src, const char *dst) {
    FILE *in = fopen(src, "rb"), *out = in ? fopen(dst, "wb") : NULL;
    if (!in || !out) { if (in) fclose(in); if (out) fclose(out); return 0; }
    unsigned char buf[4096]; size_t n; int ok = 1;
    do {
        n = fread(buf, 1, sizeof buf, in);
        if (n && fwrite(buf, 1, n, out) != n) { ok = 0; break; }
    } while (n == sizeof buf);
    if (ferror(in)) ok = 0;
    if (fclose(out)) ok = 0;
    fclose(in);
    return ok;
}
static int same_file(const char *a, const char *b) {
    FILE *fa = fopen(a, "rb"), *fb = fa ? fopen(b, "rb") : NULL;
    if (!fa || !fb) { if (fa) fclose(fa); if (fb) fclose(fb); return 0; }
    unsigned char ba[4096], bb[4096]; int eq = 1;
    for (;;) {
        size_t na = fread(ba, 1, sizeof ba, fa), nb = fread(bb, 1, sizeof bb, fb);
        if (na != nb || memcmp(ba, bb, na)) { eq = 0; break; }
        if (na < sizeof ba) { eq = !ferror(fa) && !ferror(fb); break; }
    }
    fclose(fa); fclose(fb);
    return eq;
}
static void mkd(const char *p) { char c[1200]; snprintf(c, sizeof c, "%s", p); for (char *s = c + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(c, 0755); *s = '/'; } mkdir(c, 0755); }
static void set_mtime(const char *p, time_t t) { struct timeval tv[2] = {{t, 0}, {t, 0}}; utimes(p, tv); }
static time_t mtime_of(const char *p) { struct stat st; return stat(p, &st) ? 0 : st.st_mtimespec.tv_sec; }
static int exists(const char *p) { return !access(p, F_OK); }

static int is_side_backup(const char *name, const char *side) {
    if (strlen(name) < 20) return 0;
    const char *s = name + 19;
    if (*s != ' ') return 0;
    s++;
    size_t sl = strlen(side);
    if (strncmp(s, side, sl)) return 0;
    if (!s[sl]) return 1;
    if (s[sl] != ' ' || !s[sl + 1]) return 0;
    for (s += sl + 1; *s; s++) if (!isdigit((unsigned char)*s)) return 0;
    return 1;
}
static int cmp_backup_name(const char *a, const char *b) {
    int c = strncmp(a, b, 19);
    if (c) return c;
    const char *sa = strrchr(a + 19, ' '), *sb = strrchr(b + 19, ' ');
    unsigned long na = sa && isdigit((unsigned char)sa[1]) ? strtoul(sa + 1, NULL, 10) : 1;
    unsigned long nb = sb && isdigit((unsigned char)sb[1]) ? strtoul(sb + 1, NULL, 10) : 1;
    return na < nb ? -1 : na > nb ? 1 : strcmp(a, b);
}
// The newest backup of a save for `side` ("YYYY-MM-DD HH.MM.SS <side>" or with " <k>"), "" when there is none
static void backup_of(const char *save, const char *side, char *out, size_t n) {
    char dir[1200]; snprintf(dir, sizeof dir, "%s-backups", save); out[0] = 0;
    DIR *d = opendir(dir); struct dirent *e; char best[256] = "";
    while (d && (e = readdir(d))) if (is_side_backup(e->d_name, side) && (!*best || cmp_backup_name(e->d_name, best) > 0)) strlcpy(best, e->d_name, sizeof best);
    if (d) closedir(d);
    if (*best) snprintf(out, n, "%s/%s", dir, best);
}
static Result write_save(const char *path, const char *s) {           // create -> open -> set size -> write -> close, as a game does
    uint64_t h; h_fs_CreateFile(path, 0); Result r = h_fs_OpenFile(&h, path, MODE_WRITE); if (r) return r;
    h_fs_SetFileSize(h, (int64_t)strlen(s));
    r = h_fs_WriteFile(h, 0, s, strlen(s), NULL); h_fs_CloseFile(h); return r;
}

// One start of the game: the save mount, then, with a file, the game writing it and committing. Returns the child's failed steps
static int session(const char *save, const char *file, const char *value) {
    fflush(stdout); fflush(stderr);
    pid_t p = fork();
    if (!p) {
        setenv("DM_SAVE", save, 1);
        int bad = h_fs_MountSave("save", NULL) != RES_OK;
        if (file) { char gp[256]; snprintf(gp, sizeof gp, "save:/%s", file); bad += write_save(gp, value) != RES_OK; bad += h_fs_Commit("save") != RES_OK; }
        fflush(stdout); fflush(stderr); _exit(bad);
    }
    int st; waitpid(p, &st, 0);
    return WIFEXITED(st) ? WEXITSTATUS(st) : 99;
}
static int backups(const char *save, const char *side) {   // how many backups of that side
    char dir[1200]; snprintf(dir, sizeof dir, "%s-backups", save);
    int k = 0; DIR *d = opendir(dir); struct dirent *e;
    while (d && (e = readdir(d))) k += is_side_backup(e->d_name, side);
    if (d) closedir(d);
    return k;
}

int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "--check-lock")) {
        setenv("DM_SAVE", argv[2], 1);
        Result r = h_fs_MountSave("save", NULL);
        return r == RES_OK ? 0 : r == RES_TARGET_LOCKED ? 2 : 3;
    }
    char root[1024]; const char *sp = getenv("TMPDIR"); snprintf(root, sizeof root, "%s/t_save_sync.XXXXXX", sp ? sp : "/private/tmp");
    if (!mkdtemp(root)) { perror("mkdtemp"); return 1; }
    char p[1400], q[1400], u[1400], back[1400];

    printf("(1) a copy of the save at each start\n");
    {
        char S[1200], E[1200], W[1200], O[1200];
        snprintf(S, sizeof S, "%s/start-a/save", root); snprintf(E, sizeof E, "%s/start-empty/save", root);
        snprintf(W, sizeof W, "%s/start-ro/save", root); snprintf(O, sizeof O, "%s/start-off/save", root);
        mkd(S); mkd(E); mkd(W); mkd(O);
        snprintf(p, sizeof p, "%s/game.dat", S); put(p, "s1");
        snprintf(p, sizeof p, "%s_device", S); mkd(p); snprintf(p, sizeof p, "%s_device/dev.dat", S); put(p, "d1");
        CHECK(session(S, NULL, NULL) == 0 && backups(S, "start") == 1, "a start with a save makes one copy (%d)", backups(S, "start"));
        backup_of(S, "start", back, sizeof back);
        snprintf(q, sizeof q, "%s/save/game.dat", back); snprintf(u, sizeof u, "%s/save_device/dev.dat", back);
        char hf[1500]; snprintf(hf, sizeof hf, "%s/.hash", back);
        CHECK(*back && same(q, "s1") && same(u, "d1") && exists(hf), "it holds the save, device save, and cached .hash (%s)", back);
        CHECK(session(S, "game.dat", "s2") == 0 && backups(S, "start") == 1, "the next start, save unchanged: no copy, though the game then saves (%d)", backups(S, "start"));
        CHECK(session(S, NULL, NULL) == 0 && backups(S, "start") == 2, "the start after it, save changed: one more (%d)", backups(S, "start"));
        backup_of(S, "start", back, sizeof back); snprintf(q, sizeof q, "%s/save/game.dat", back);
        CHECK(*back && same(q, "s2"), "the newest holds what the game saved (%s)", back);
        snprintf(p, sizeof p, "%s/game.dat", S); CHECK(same(p, "s2"), "the save itself is untouched");
        CHECK(session(E, NULL, NULL) == 0, "a first start with no save");
        snprintf(q, sizeof q, "%s-backups", E); CHECK(!exists(q), "makes no copy");
        snprintf(p, sizeof p, "%s/game.dat", O); put(p, "opt-out");
        setenv("DM_SAVE_BACKUPS", "0", 1);
        CHECK(session(O, NULL, NULL) == 0, "DM_SAVE_BACKUPS=0 mounts normally");
        unsetenv("DM_SAVE_BACKUPS");
        snprintf(q, sizeof q, "%s-backups", O); CHECK(!exists(q), "DM_SAVE_BACKUPS=0 creates no backups folder");
        snprintf(q, sizeof q, "%s-backups", S);
        for (int i = 0; i < 12; i++) {   // with the note that Smash writes for each; every other one as an older Smash did, without the folder's number
            char f[1500], t[200]; ss_meta m; struct stat st; snprintf(p, sizeof p, "%s/2001-01-01 00.00.%02d start/save", q, i); mkd(p); snprintf(f, sizeof f, "%s/game.dat", p); put(f, "old");
            const int bad = ss_scan(p, &m); *strrchr(p, '/') = 0; if (bad || lstat(p, &st)) return 1;
            int n = snprintf(t, sizeof t, "%s\t%lld\n", m.hash, (long long)m.bytes); if (i & 1) snprintf(t + n, sizeof t - (size_t)n, "%llu\n", (unsigned long long)st.st_ino);
            snprintf(f, sizeof f, "%s/.hash", p); put(f, t); }
        snprintf(p, sizeof p, "%s/2001-01-01 00.00.00 local", q); mkd(p);
        snprintf(p, sizeof p, "%s/2001-01-01 00.00.00 cloud", q); mkd(p);
        snprintf(p, sizeof p, "%s/my copy", q); mkd(p);
        snprintf(p, sizeof p, "%s/game.dat", S); put(p, "s3");
        CHECK(session(S, NULL, NULL) == 0 && backups(S, "start") == 10, "with 14 start copies already there, a new one leaves the newest 10 (%d)", backups(S, "start"));
        snprintf(p, sizeof p, "%s/2001-01-01 00.00.04 start", q); snprintf(u, sizeof u, "%s/2001-01-01 00.00.05 start", q);
        CHECK(!exists(p) && exists(u), "the five oldest went (00 to 04)");
        snprintf(p, sizeof p, "%s/2001-01-01 00.00.00 local", q); snprintf(u, sizeof u, "%s/2001-01-01 00.00.00 cloud", q);
        char u3[1400]; snprintf(u3, sizeof u3, "%s/my copy", q);
        CHECK(exists(p) && exists(u) && exists(u3), "other backups and a folder of the player's stay");
        snprintf(p, sizeof p, "%s/game.dat", W); put(p, "w1");
        snprintf(q, sizeof q, "%s-backups", W); mkd(q); chmod(q, 0555);
        CHECK(session(W, "game.dat", "w2") == 0 && backups(W, "start") == 0, "an unwritable backups folder makes no copy and still lets the game mount, save and commit");
        chmod(q, 0755);
        snprintf(p, sizeof p, "%s/game.dat", W); CHECK(same(p, "w2"), "what it saved is in the save");
    }
    printf("(2) save store ownership: competing processes, crash release, aliases, independent roots/users, pre-mount extend, exec\n");
    {
        char lroot[1200], LA[1200], LB[1200], nacp_l[1200];
        const uint64_t uid1[2] = {DM_UID0, DM_UID1};
        const uint64_t uid2[2] = {DM_UID0 + 1, DM_UID1};
        snprintf(lroot, sizeof lroot, "%s/lock", root);
        snprintf(LA, sizeof LA, "%s/saveA", lroot);
        snprintf(LB, sizeof LB, "%s/saveB", lroot);
        snprintf(nacp_l, sizeof nacp_l, "%s/control.nacp", lroot);
        mkd(LA); mkd(LB);
        static uint8_t lnacp[0x4000];
        memset(lnacp, 0, sizeof lnacp);
        const int64_t acc[2] = {62 << 20, 1 << 20}, dev[2] = {32 << 20, 2 << 20};
        const int64_t mx[2] = {128 << 20, 8 << 20}, dmx[2] = {64 << 20, 4 << 20};
        memcpy(lnacp + 0x3080, acc, sizeof acc); memcpy(lnacp + 0x3090, dev, sizeof dev);
        memcpy(lnacp + 0x3148, mx, sizeof mx); memcpy(lnacp + 0x3158, dmx, sizeof dmx);
        FILE *nf = fopen(nacp_l, "wb"); fwrite(lnacp, 1, sizeof lnacp, nf); fclose(nf);
        setenv("DM_CONTROL_NACP", nacp_l, 1);

        // Register a second local user on LA before launching competing processes
        setenv("DM_SAVE", LA, 1);
        CHECK(dm_account_create_user(1) == 0, "lock: register second local user on LA");

        // Pre-mount capacity extension acquires lock transiently and releases it for another process
        {
            char pre_save[1200];
            snprintf(pre_save, sizeof pre_save, "%s/pre_extend", lroot);
            fflush(stdout); fflush(stderr);
            pid_t pext = fork();
            if (!pext) {
                setenv("DM_SAVE", pre_save, 1);
                int bad = h_fs_ExtendSave(uid1, 96 << 20, 4 << 20) != RES_OK;
                bad += h_fs_ExtendDeviceSave(48 << 20, 4 << 20) != RES_OK;
                _exit(bad);
            }
            int st = 0; waitpid(pext, &st, 0);
            CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "lock: capacity extension before first mount succeeds");
            // While a second process mounts pre_save, it reads back the extended capacity cleanly
            fflush(stdout); fflush(stderr);
            pid_t pmnt = fork();
            if (!pmnt) {
                setenv("DM_SAVE", pre_save, 1);
                int64_t s1 = 0, j1 = 0, s2 = 0, j2 = 0;
                int bad = h_fs_MountSave("save", NULL) != RES_OK;
                bad += h_fs_SaveSize(&s1, &j1, uid1) != RES_OK || s1 != (96 << 20) || j1 != (4 << 20);
                bad += h_fs_DeviceSaveSize(&s2, &j2) != RES_OK || s2 != (48 << 20) || j2 != (4 << 20);
                _exit(bad);
            }
            waitpid(pmnt, &st, 0);
            CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "lock: another process mounts after pre-mount capacity extension");
        }

        // Two competing processes on APFS: A mounts + aliases + dual device save + writes "A",
        // B fails on LA (writable, device, RO, extend) while succeeding on independent LB and user 2,
        // A commits "A" and exits, then B acquires LA and reads "A".
        {
            int ready[2], go[2];
            CHECK(pipe(ready) == 0 && pipe(go) == 0, "lock: create sync pipes");
            fflush(stdout); fflush(stderr);
            pid_t pa = fork();
            if (!pa) {
                close(ready[0]); close(go[1]);
                t_game_imports = dual_save_imports;
                setenv("DM_SAVE", LA, 1);
                int bad = 0;
                bad += h_fs_MountSave("save", uid1) != RES_OK;
                bad += h_fs_MountSave("alias", uid1) != RES_OK;
                bad += h_fs_MountDeviceSave("CommonSave") != RES_OK;
                bad += h_fs_MountSaveRO("ro", DM_GAME_PROGRAM_ID, uid1) != RES_OK;
                bad += h_fs_ExtendSave(uid1, 80 << 20, 2 << 20) != RES_OK;
                bad += h_fs_ExtendDeviceSave(40 << 20, 2 << 20) != RES_OK;
                uint64_t h = 0;
                if (h_fs_CreateFile("save:/slot.dat", 1) != RES_OK || h_fs_OpenFile(&h, "save:/slot.dat", MODE_WRITE) != RES_OK ||
                    h_fs_WriteFile(h, 0, "A", 1, NULL) != RES_OK) bad++;
                if (h) h_fs_CloseFile(h);
                uint64_t dh = 0;
                if (h_fs_CreateFile("CommonSave:/dev.dat", 1) != RES_OK || h_fs_OpenFile(&dh, "CommonSave:/dev.dat", MODE_WRITE) != RES_OK ||
                    h_fs_WriteFile(dh, 0, "D", 1, NULL) != RES_OK) bad++;
                if (dh) h_fs_CloseFile(dh);
                char b = bad ? 'E' : 'R';
                (void)write(ready[1], &b, 1);
                char cmd = 0;
                (void)read(go[0], &cmd, 1);
                // Verify A's uncommitted write survived B's rejected attempts, then commit
                if (h_fs_Commit("save") != RES_OK) bad++;
                if (h_fs_Commit("CommonSave") != RES_OK) bad++;
                close(ready[1]); close(go[0]);
                _exit(bad);
            }
            close(ready[1]); close(go[0]);
            char sig = 0;
            CHECK(read(ready[0], &sig, 1) == 1 && sig == 'R', "lock: process A owns LA (primary + alias + device + RO + extend) and wrote uncommitted A");
            close(ready[0]);

            // Competing process B tries every primary/device entry point on LA, plus independent root LB and independent local user 2
            fflush(stdout); fflush(stderr);
            pid_t pb = fork();
            if (!pb) {
                t_game_imports = dual_save_imports;
                setenv("DM_SAVE", LA, 1);
                int bad = 0;
                if (h_fs_MountSave("save", uid1) != RES_TARGET_LOCKED) bad |= 1;
                if (h_fs_MountDeviceSave("CommonSave") != RES_TARGET_LOCKED) bad |= 2;
                if (h_fs_MountSaveRO("ro", DM_GAME_PROGRAM_ID, uid1) != RES_TARGET_LOCKED) bad |= 4;
                if (h_fs_ExtendSave(uid1, 96 << 20, 4 << 20) != RES_TARGET_LOCKED) bad |= 8;
                if (h_fs_ExtendDeviceSave(48 << 20, 4 << 20) != RES_TARGET_LOCKED) bad |= 16;
                // Additional local user 2 on LA has an independent store
                if (h_fs_MountSave("u2", uid2) != RES_OK) bad |= 64;
                if (h_fs_ExtendSave(uid2, 80 << 20, 2 << 20) != RES_OK) bad |= 128;
                uint64_t uh = 0;
                if (h_fs_CreateFile("u2:/u2.dat", 2) != RES_OK || h_fs_OpenFile(&uh, "u2:/u2.dat", MODE_WRITE) != RES_OK ||
                    h_fs_WriteFile(uh, 0, "U2", 2, NULL) != RES_OK) bad |= 256;
                if (uh) h_fs_CloseFile(uh);
                if (h_fs_Commit("u2") != RES_OK) bad |= 256;
                // Independent save root LB mounts and commits cleanly while A owns LA
                setenv("DM_SAVE", LB, 1);
                if (h_fs_MountSave("saveB", NULL) != RES_OK) bad |= 512;
                uint64_t bh = 0;
                if (h_fs_CreateFile("saveB:/b.dat", 1) != RES_OK || h_fs_OpenFile(&bh, "saveB:/b.dat", MODE_WRITE) != RES_OK ||
                    h_fs_WriteFile(bh, 0, "B", 1, NULL) != RES_OK) bad |= 1024;
                if (bh) h_fs_CloseFile(bh);
                if (h_fs_Commit("saveB") != RES_OK) bad |= 1024;
                _exit(bad ? 1 : 0);
            }
            int stb = 0; waitpid(pb, &stb, 0);
            CHECK(WIFEXITED(stb) && WEXITSTATUS(stb) == 0,
                  "lock: process B refused on LA (mount/device/RO/extend) while succeeding on user 2 and independent root LB");

            // Tell A to commit and exit
            char c = 'G'; (void)write(go[1], &c, 1); close(go[1]);
            int sta = 0; waitpid(pa, &sta, 0);
            CHECK(WIFEXITED(sta) && WEXITSTATUS(sta) == 0, "lock: process A commits A + device D and exits cleanly");

            snprintf(p, sizeof p, "%s/slot.dat", LA);
            snprintf(q, sizeof q, "%s_device/dev.dat", LA);
            CHECK(same(p, "A") && same(q, "D"), "lock: A's committed files survived B's rejected attempts");
            snprintf(p, sizeof p, "%s_user2/u2.dat", LA);
            snprintf(q, sizeof q, "%s/b.dat", LB);
            CHECK(same(p, "U2") && same(q, "B"), "lock: B's user 2 and independent root LB committed cleanly");

            // And a new process B2 can mount LA and read "A"
            fflush(stdout); fflush(stderr);
            pid_t pb2 = fork();
            if (!pb2) {
                setenv("DM_SAVE", LA, 1);
                int bad = h_fs_MountSave("save", uid1) != RES_OK;
                uint64_t h = 0; char buf[8] = {0}; size_t got = 0;
                if (h_fs_OpenFile(&h, "save:/slot.dat", MODE_READ) != RES_OK ||
                    h_fs_ReadFile(&got, h, 0, buf, sizeof buf) != RES_OK || got != 1 || buf[0] != 'A') bad++;
                if (h) h_fs_CloseFile(h);
                _exit(bad);
            }
            int stb2 = 0; waitpid(pb2, &stb2, 0);
            CHECK(WIFEXITED(stb2) && WEXITSTATUS(stb2) == 0, "lock: process B acquires LA after A exits and reads A");
        }

        // Crash (SIGKILL) releases OS flock immediately so B can acquire LA and recover cleanly
        {
            int ready[2];
            CHECK(pipe(ready) == 0, "lock: create crash-test pipe");
            fflush(stdout); fflush(stderr);
            pid_t pk = fork();
            if (!pk) {
                close(ready[0]);
                setenv("DM_SAVE", LA, 1);
                int bad = h_fs_MountSave("save", uid1) != RES_OK;
                uint64_t h = 0;
                if (h_fs_OpenFile(&h, "save:/slot.dat", MODE_WRITE) != RES_OK ||
                    h_fs_WriteFile(h, 0, "X", 1, NULL) != RES_OK) bad++;
                if (h) h_fs_CloseFile(h);
                char b = bad ? 'E' : 'R';
                (void)write(ready[1], &b, 1);
                close(ready[1]);
                for (;;) pause();
            }
            close(ready[1]);
            char sig = 0;
            CHECK(read(ready[0], &sig, 1) == 1 && sig == 'R', "lock: crash holder owns LA with uncommitted X");
            close(ready[0]);

            // Confirm contention while holder is alive
            fflush(stdout); fflush(stderr);
            pid_t pc = fork();
            if (!pc) {
                setenv("DM_SAVE", LA, 1);
                _exit(h_fs_MountSave("save", uid1) == RES_TARGET_LOCKED ? 0 : 1);
            }
            int stc = 0; waitpid(pc, &stc, 0);
            CHECK(WIFEXITED(stc) && WEXITSTATUS(stc) == 0, "lock: competing mount refused before crash");

            kill(pk, SIGKILL);
            int stk = 0; waitpid(pk, &stk, 0);
            CHECK(WIFSIGNALED(stk) && WTERMSIG(stk) == SIGKILL, "lock: crash holder killed with SIGKILL");

            // After SIGKILL, OS releases flock and B mounts LA, seeing committed "A" (not uncommitted "X")
            fflush(stdout); fflush(stderr);
            pid_t pb3 = fork();
            if (!pb3) {
                setenv("DM_SAVE", LA, 1);
                int bad = h_fs_MountSave("save", uid1) != RES_OK;
                uint64_t h = 0; char buf[8] = {0}; size_t got = 0;
                if (h_fs_OpenFile(&h, "save:/slot.dat", MODE_READ) != RES_OK ||
                    h_fs_ReadFile(&got, h, 0, buf, sizeof buf) != RES_OK || got != 1 || buf[0] != 'A') bad++;
                if (h) h_fs_CloseFile(h);
                _exit(bad);
            }
            int stb3 = 0; waitpid(pb3, &stb3, 0);
            CHECK(WIFEXITED(stb3) && WEXITSTATUS(stb3) == 0, "lock: process B acquires LA after SIGKILL and sees committed A");
        }

        // O_CLOEXEC: execve (e.g. oe::ExecuteProgram / relaunch) releases the previous process's lock fd
        {
            fflush(stdout); fflush(stderr);
            pid_t px = fork();
            if (!px) {
                setenv("DM_SAVE", LA, 1);
                if (h_fs_MountSave("save", uid1) != RES_OK) _exit(10);
                execl(argv[0], argv[0], "--check-lock", LA, (char *)NULL);
                _exit(11);
            }
            int stx = 0;
            pid_t wp;
            do { wp = waitpid(px, &stx, 0); } while (wp < 0 && errno == EINTR);
            CHECK(wp == px && WIFEXITED(stx) && WEXITSTATUS(stx) == 0,
                  "lock: O_CLOEXEC releases store lock across execve so relaunched host can mount (wp=%d px=%d st=0x%x exited=%d code=%d sig=%d)",
                  (int)wp, (int)px, (unsigned)stx, WIFEXITED(stx), WIFEXITED(stx) ? WEXITSTATUS(stx) : -1, WIFSIGNALED(stx) ? WTERMSIG(stx) : 0);
        }

        unsetenv("DM_SAVE"); unsetenv("DM_CONTROL_NACP");
    }

    printf("(3) atomic committed save snapshot: deterministic 1/1 -> 2/1 -> 2/2 barrier\n");
    {
        char sroot[1200], SS[1200], nacp_s[1200];
        const uint64_t uid1[2] = {DM_UID0, DM_UID1};
        snprintf(sroot, sizeof sroot, "%s/snap", root);
        snprintf(SS, sizeof SS, "%s/save", sroot);
        snprintf(nacp_s, sizeof nacp_s, "%s/control.nacp", sroot);
        mkd(SS);
        static uint8_t snacp[0x4000];
        memset(snacp, 0, sizeof snacp);
        const int64_t acc[2] = {62 << 20, 1 << 20}, dev[2] = {32 << 20, 2 << 20};
        const int64_t mx[2] = {128 << 20, 8 << 20}, dmx[2] = {64 << 20, 4 << 20};
        memcpy(snacp + 0x3080, acc, sizeof acc); memcpy(snacp + 0x3090, dev, sizeof dev);
        memcpy(snacp + 0x3148, mx, sizeof mx); memcpy(snacp + 0x3158, dmx, sizeof dmx);
        FILE *nf = fopen(nacp_s, "wb"); fwrite(snacp, 1, sizeof snacp, nf); fclose(nf);

        // Phase 1: deterministic barrier at 1/1 while writer attempts 1/1 -> 2/1 -> 2/2.
        // Snapshot holds (g_path_lock, g_lock) once across all 4 components, blocking writer until snapshot completes;
        // snapshot captures exact 1/1 (never 1/2), then writer finishes 2/2 and the next snapshot is exact 2/2.
        {
            char SS1[1200], tmp1[1200];
            snprintf(SS1, sizeof SS1, "%s/p1/save", sroot);
            snprintf(tmp1, sizeof tmp1, "%s/p1/check", sroot);
            mkd(SS1); mkd(tmp1);
            fflush(stdout); fflush(stderr);
            pid_t p1 = fork();
            if (!p1) {
                t_game_imports = dual_save_imports;
                setenv("DM_SAVE", SS1, 1);
                setenv("DM_CONTROL_NACP", nacp_s, 1);
                if (h_fs_MountSave("save", uid1) != RES_OK || h_fs_MountDeviceSave("CommonSave") != RES_OK) _exit(1);
                if (stage_ver("save:/ver.txt", "1") || stage_ver("CommonSave:/ver.txt", "1")) _exit(2);
                if (h_fs_Commit("save") != RES_OK || h_fs_Commit("CommonSave") != RES_OK) _exit(3);
                if (h_fs_ExtendSave(uid1, 64 << 20, 2 << 20) != RES_OK || h_fs_ExtendDeviceSave(40 << 20, 3 << 20) != RES_OK) _exit(4);

                // Stage uncommitted "2" in both mounts (committed state is still 1/1)
                if (stage_ver("save:/ver.txt", "2") || stage_ver("CommonSave:/ver.txt", "2")) _exit(7);
                pthread_mutex_lock(&g_snap_mu);
                g_snap_barrier_on = 1; g_snap_entered = 0; g_snap_hold_ms = 25; g_snap_check_states = 1;
                pthread_mutex_unlock(&g_snap_mu);
                atomic_store(&g_snap_writer_step, 11);
                atomic_store(&g_snap_writer_raced, 0);
                atomic_store(&g_snap_invalid_state, 0);
                snap_writer_t w = { .uid = uid1, .do_acc = 1, .do_dev = 1, .err = 0 };
                pthread_t wt;
                if (pthread_create(&wt, NULL, snap_writer_thread, &w)) _exit(8);
                char snap_path[PATH_MAX];
                snprintf(snap_path, sizeof snap_path, "%s/manual_snap", tmp1);
                if (dm_fs_snapshot_committed(SS1, snap_path) != 0) _exit(9);
                pthread_join(wt, NULL);
                if (w.err || atomic_load(&g_snap_writer_raced) || atomic_load(&g_snap_invalid_state)) _exit(10);
                // Verify the snapshot taken at the barrier is exact 1/1 (never torn 1/2)
                char ver_a[16] = "", ver_d[16] = "", pchk[PATH_MAX];
                snprintf(pchk, sizeof pchk, "%s/ver.txt", snap_path);
                if (!read_small(pchk, ver_a, sizeof ver_a) || strcmp(ver_a, "1")) _exit(11);
                snprintf(pchk, sizeof pchk, "%s_device/ver.txt", snap_path);
                if (!read_small(pchk, ver_d, sizeof ver_d) || strcmp(ver_d, "1")) _exit(12);
                // The writer finished: a snapshot now is exact 2/2
                if (dm_fs_snapshot_committed(SS1, snap_path) == 0) _exit(13);   // a snapshot never goes over an earlier one
                snprintf(snap_path, sizeof snap_path, "%s/after", tmp1);
                if (dm_fs_snapshot_committed(SS1, snap_path) != 0) _exit(14);
                snprintf(pchk, sizeof pchk, "%s/ver.txt", snap_path); if (!read_small(pchk, ver_a, sizeof ver_a) || strcmp(ver_a, "2")) _exit(15);
                snprintf(pchk, sizeof pchk, "%s_device/ver.txt", snap_path); if (!read_small(pchk, ver_d, sizeof ver_d) || strcmp(ver_d, "2")) _exit(16);
                _exit(0);
            }
            int st1 = 0; waitpid(p1, &st1, 0);
            CHECK(WIFEXITED(st1) && WEXITSTATUS(st1) == 0,
                  "snap: barrier at 1/1 blocks 1/1->2/1->2/2 until snapshot completes (exact 1/1 then 2/2, never torn)");
        }

        // Phase 2: repeated concurrent 1/1 -> 2/1 -> 2/2 transitions racing snapshots verify zero torn states across all rounds
        {
            char SS3[1200], tmp3[1200];
            snprintf(SS3, sizeof SS3, "%s/p3/save", sroot);
            snprintf(tmp3, sizeof tmp3, "%s/p3/snaps", sroot);
            mkd(SS3); mkd(tmp3);
            fflush(stdout); fflush(stderr);
            pid_t p3 = fork();
            if (!p3) {
                t_game_imports = dual_save_imports;
                setenv("DM_SAVE", SS3, 1);
                setenv("DM_CONTROL_NACP", nacp_s, 1);
                if (h_fs_MountSave("save", uid1) != RES_OK || h_fs_MountDeviceSave("CommonSave") != RES_OK) _exit(1);
                if (stage_ver("save:/ver.txt", "1") || stage_ver("CommonSave:/ver.txt", "1")) _exit(2);
                if (h_fs_Commit("save") != RES_OK || h_fs_Commit("CommonSave") != RES_OK) _exit(3);
                if (h_fs_ExtendSave(uid1, 64 << 20, 2 << 20) != RES_OK || h_fs_ExtendDeviceSave(40 << 20, 3 << 20) != RES_OK) _exit(4);
                for (int r = 0; r < 12; r++) {
                    // Reset committed state to 1/1 via files and direct .size restore, then stage 2/2
                    char szp[PATH_MAX];
                    if (stage_ver("save:/ver.txt", "1") || stage_ver("CommonSave:/ver.txt", "1")) _exit(5);
                    if (h_fs_Commit("save") != RES_OK || h_fs_Commit("CommonSave") != RES_OK) _exit(6);
                    snprintf(szp, sizeof szp, "%s.size", SS3); put(szp, "67108864 2097152\n");
                    snprintf(szp, sizeof szp, "%s_device.size", SS3); put(szp, "41943040 3145728\n");
                    if (stage_ver("save:/ver.txt", "2") || stage_ver("CommonSave:/ver.txt", "2")) _exit(7);
                    pthread_mutex_lock(&g_snap_mu);
                    g_snap_barrier_on = 1; g_snap_entered = 0; g_snap_hold_ms = 2; g_snap_check_states = 1;
                    pthread_mutex_unlock(&g_snap_mu);
                    atomic_store(&g_snap_writer_step, 11);
                    atomic_store(&g_snap_writer_raced, 0);
                    atomic_store(&g_snap_invalid_state, 0);
                    snap_writer_t w = { .uid = uid1, .do_acc = 1, .do_dev = 1, .err = 0 };
                    pthread_t wt;
                    if (pthread_create(&wt, NULL, snap_writer_thread, &w)) _exit(8);
                    char spath[PATH_MAX];
                    snprintf(spath, sizeof spath, "%s/r%d", tmp3, r);
                    if (dm_fs_snapshot_committed(SS3, spath) != 0) _exit(9);
                    // Also take a second unblocked snapshot mid-transition
                    char spath2[PATH_MAX];
                    snprintf(spath2, sizeof spath2, "%s/r%d_mid", tmp3, r);
                    if (dm_fs_snapshot_committed(SS3, spath2) != 0) _exit(10);
                    pthread_join(wt, NULL);
                    if (w.err || atomic_load(&g_snap_writer_raced) || atomic_load(&g_snap_invalid_state)) _exit(11);
                }
                _exit(0);
            }
            int st3 = 0; waitpid(p3, &st3, 0);
            CHECK(WIFEXITED(st3) && WEXITSTATUS(st3) == 0,
                  "snap: 12 concurrent 1/1->2/1->2/2 barrier rounds produce zero torn snapshots");
        }
        unsetenv("DM_SAVE"); unsetenv("DM_CONTROL_NACP");
    }
    printf("== save sync: %d checks, %d failed ==\n", checks, fails);
    if (!fails) rm_tree(root);
    return fails != 0;
}
