// The player's saves against every order of events: the real hle_fs.c and save_sync.c, with this test standing in front of each call that looks at, makes, moves or clears the save folder or what lies beside it.
// Between any two such steps it can act as a person or a Mac might: move the save folder away, put another real save, a link, an empty folder, a file or the first save (back) in its place, have no room for this
// step, refuse this look, or end the program there and start it again (no crash: it returns out of the step). Where the save folder is a link to a disk that finds nothing by its number, it can do the same to the
// folder at the link's end, also between two files of a copy. Files in a folder that can be changed by hand are opened and read in steps too; those in Smash's own work folder not: nothing done by hand is seen there.
// First every order of one and of two such events, then many at random (the seed is printed).
// Orders that are the same are played once: what is done by hand changes only the save's place, so it comes right before each step that touches this place or the folder the save was read from; an end comes
// before each step that changes something.
// After each call of the game, against this test's own book of what was where (by each folder's number and its contents, not by what the code says):
//   every save that was ever in place, whoever put it there, lies somewhere whole, or was Smash's own older one when Smash replaced it, and what a link leads to is never touched;
//   what lies in place is exactly what the game last published or what was put there by hand, and a Commit published what the game had read, with its changes, and nothing else;
//   a Commit that cannot be published for long is answered within three pauses, and published later: by the thread that tries on, by the next Commit or on the way out, whole, and never after the game began to
//   change something again;
//   no call waits without end; at the end nothing half made is left, and only what was put there by hand is kept under a name for it.
// t_fs_orders [all] [seed [random runs]]: with `all` every order of two events, whatever the start and the script (some minutes). Without it, as in the release gate, all of them where the save is an ordinary folder, and a fifth of
// those with a link, with no save yet and with a refused Commit, another fifth with each seed. t_fs_orders one <start> <script> <step>:<event> ... shows one order with the log (T_RANDOM=1 for one of those at random). FS_SOURCE, SYNC_SOURCE: another hle_fs.c or save_sync.c, to show that the test notices its faults
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <time.h>
#include <dirent.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <copyfile.h>
#include <pthread.h>
#include <sys/clonefile.h>
#include <math.h>
#include <stdarg.h>
#include <limits.h>
#include <sys/stat.h>
#include <sys/wait.h>
enum { LOOK, ROOM, CLEAR, FILE_ };   // what a step does: only a look can be refused, and only what needs room can find none; FILE_: a file in a folder that can be changed by hand is opened or read
static int step(int kind, const char *a, const char *b);
static void done(const char *to);
static int in_reach(const char *file);
static char g_reach[256];   // by descriptor: a file of such a folder
#define H(kind, a, b, call) (step(kind, a, b) ? -1 : (call))
static int h_stat(const char *p, struct stat *s) { return H(LOOK, p, NULL, stat(p, s)); }
static int h_lstat(const char *p, struct stat *s) { return H(LOOK, p, NULL, lstat(p, s)); }
static int h_access(const char *p, int m) { return H(LOOK, p, NULL, access(p, m)); }
static DIR *h_opendir(const char *p) { return step(LOOK, p, NULL) ? NULL : opendir(p); }
static int h_mkdir(const char *p, mode_t m) { int r = H(ROOM, p, NULL, mkdir(p, m)); if (!r) done(p); return r; }
static int h_unlink(const char *p) { return H(CLEAR, p, NULL, unlink(p)); }
static int h_rmdir(const char *p) { return H(CLEAR, p, NULL, rmdir(p)); }
static int h_rename(const char *a, const char *b) { int r = H(ROOM, a, b, rename(a, b)); if (!r) done(b); return r; }
static void old_copy_goes(const char *a, const char *b);
static int h_renamex_np(const char *a, const char *b, unsigned f) { old_copy_goes(a, b); int r = H(ROOM, a, b, renamex_np(a, b, f)); if (!r) done(b); return r; }
static int other_disk(const char *from);
static int h_clonefile(const char *a, const char *b, uint32_t f) { if (step(ROOM, a, b)) return -1; if (other_disk(a)) { errno = EXDEV; return -1; } return clonefile(a, b, f); }
static int h_copyfile(const char *a, const char *b, copyfile_state_t s, copyfile_flags_t f) { return H(ROOM, a, b, copyfile(a, b, s, f)); }
static int h_open(const char *p, int flags, ...) {
    va_list v; va_start(v, flags); const int mode = flags & O_CREAT ? va_arg(v, int) : 0, near = in_reach(p); va_end(v);
    if (near && step(flags & O_CREAT ? ROOM : FILE_, NULL, NULL)) return -1;
    int fd = open(p, flags, mode); if (fd >= 0 && fd < 256) g_reach[fd] = (char)near; return fd;
}
static int h_openat(int d, const char *p, int flags) { return H(FILE_, NULL, NULL, openat(d, p, flags)); }   // (only in a copy from a disk without numbers)
static ssize_t h_read(int fd, void *b, size_t n) { return fd >= 0 && fd < 256 && g_reach[fd] && step(FILE_, NULL, NULL) ? -1 : read(fd, b, n); }
static ssize_t h_pread(int fd, void *b, size_t n, off_t o) { return fd >= 0 && fd < 256 && g_reach[fd] && step(FILE_, NULL, NULL) ? -1 : pread(fd, b, n, o); }
static ssize_t h_pwrite(int fd, const void *b, size_t n, off_t o) { return step(ROOM, NULL, NULL) ? -1 : pwrite(fd, b, n, o); }
static int h_nanosleep(const struct timespec *t, struct timespec *l);
static int h_thread(pthread_t *t, const pthread_attr_t *a, void *(*run)(void *), void *with);
static void (*g_at_exit)(void); static int h_atexit(void (*f)(void)) { g_at_exit = f; return 0; }
#define pthread_create h_thread
#define atexit h_atexit
#define stat(p, s) h_stat(p, s)
#define lstat(p, s) h_lstat(p, s)
#define access(p, m) h_access(p, m)
#define opendir(p) h_opendir(p)
#define mkdir(p, m) h_mkdir(p, m)
#define unlink(p) h_unlink(p)
#define rmdir(p) h_rmdir(p)
#define rename(a, b) h_rename(a, b)
#define renamex_np(a, b, f) h_renamex_np(a, b, f)
#define clonefile(a, b, f) h_clonefile(a, b, f)
#define copyfile(a, b, s, f) h_copyfile(a, b, s, f)
#define pwrite(d, b, n, o) h_pwrite(d, b, n, o)
#define nanosleep(t, l) h_nanosleep(t, l)
#define open(p, ...) h_open(p, __VA_ARGS__)
#define openat(d, p, f) h_openat(d, p, f)
#define read(d, b, n) h_read(d, b, n)
#define pread(d, b, n, o) h_pread(d, b, n, o)
#ifndef FS_SOURCE
#define FS_SOURCE "../hle_fs.c"
#endif
#include FS_SOURCE
#define rm_tree ss_rm_tree   // (each of the two files has one)
#define dm_fs_snapshot_committed ss_dm_fs_snapshot_committed
#ifndef SYNC_SOURCE
#define SYNC_SOURCE "../save_sync.c"
#endif
#include SYNC_SOURCE
#undef rm_tree
#undef dm_fs_snapshot_committed
#ifndef SIZE_PUT
#define SIZE_PUT(p, s, j) size_put(p, s, j)
#endif
#undef stat
#undef lstat
#undef access
#undef opendir
#undef mkdir
#undef unlink
#undef rmdir
#undef rename
#undef renamex_np
#undef clonefile
#undef copyfile
#undef pwrite
#undef nanosleep
#undef open
#undef openat
#undef read
#undef pread
#undef pthread_create
#undef atexit
static int h_thread(pthread_t *t, const pthread_attr_t *a, void *(*run)(void *), void *with) { (void)run; (void)with; return pthread_create(t, a, (void *(*)(void *))getenv, "none"); }   // its tries are made by the test (late_try); this one is only there to be detached
struct dm_flags g_flag; uint64_t g_t0_ns; uint64_t now_ns(void) { return 0; }
void dm_guest_write_prepare(void *a, size_t n) { (void)a; (void)n; }

// ---------- the book ----------
enum { SAVE, LINK, EMPTY, PLAIN };                                 // what a thing is: a folder with a save in it, a link to one, an empty folder, a file
enum { PLACE, ASIDE, KEPT, GONE };                                 // where it has to be: in the save's place, at path, under a name beside the save, nowhere (Smash's own older one)
typedef struct { int kind, where, hand, far, b; ino_t no; char path[1100], a[20]; } thing;   // far: on a disk that finds nothing by its number (exFAT); a: what its file holds; b: it has the second file too
static thing g_thing[64]; static int g_things, g_place, g_own;     // g_place: the one in place now, or -1; g_own: the one the game read or last published
static char g_root[900], g_save[1000], g_hand[1000], g_end[1100]; static ino_t g_far;   // g_far: the folder that lies on another disk
static int g_numberless, g_at_end, g_full;                         // the save folder is a link to g_end on a disk without numbers; g_at_end: the thing that lies there now, or -1. g_full: no room there until the program waits
static int g_shut, g_failed;                                      // no room for long (SHUT): 1 + what happens to a Commit that is owed then; a call that waits finds room at its sixth wait. g_failed: how many steps failed
static char g_mem[20]; static int g_count, g_published;            // what the game holds of its file, "" when there is none
// ---------- the plan ----------
enum { AWAY, OTHER, TOLINK, TOEMPTY, TOFILE, BACK, FULL, REFUSED, END, END_AWAY, END_OTHER, END_BACK, WORK_OTHER, WORK_BACK, SHUT, EVENTS };   // END_: done to the folder the link leads to, on its own disk; WORK_: to Smash's own folder beside the save
static const char *const ev_name[EVENTS] = {"moved away", "another save", "a link", "an empty folder", "a file", "the first save put back", "no room", "look refused", "ended", "the link's folder moved away", "another save in the link's folder's place", "the link's folder put back", "another folder in the work folder's place", "the work folder put back", "no room for long"};
static int by_hand(int ev) { return ev <= BACK || (ev > END && ev < SHUT); }
typedef struct { int at, ev; } event;
static event g_plan[16]; static int g_plan_n, g_step, g_waits, g_hit, g_random, g_talk; static uint64_t g_seed;
static uint16_t g_trace[600], g_trace1[600]; static int g_life_end;   // which events make a difference before each step, a bit each; the last step of the first run of the program
static struct { ino_t own, no; char name[64], path[1100]; int in_place; } g_work[8]; static int g_works;   // work folders that somebody took away, and what lies in their place since: the numbers of both, the name, and where the other one is
static jmp_buf g_out; static char g_why[600]; enum { ENDED = 1, WRONG };
static _Noreturn void wrong(const char *f, ...) { va_list v; va_start(v, f); vsnprintf(g_why, sizeof g_why, f, v); va_end(v); longjmp(g_out, WRONG); }
static uint32_t rnd(uint32_t n) { g_seed ^= g_seed << 13; g_seed ^= g_seed >> 7; g_seed ^= g_seed << 17; return (uint32_t)(g_seed >> 11) % n; }

static void put(const char *dir, const char *name, const char *s) { char p[1300]; snprintf(p, sizeof p, "%s/%s", dir, name); int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644); if (fd < 0 || write(fd, s, strlen(s)) != (ssize_t)strlen(s)) wrong("the test cannot write %s", p); close(fd); }
static const char *text(const char *dir, const char *name) { static char t[32]; char p[1300]; snprintf(p, sizeof p, *name ? "%s/%s" : "%s", dir, name); int fd = open(p, O_RDONLY); ssize_t n = fd < 0 ? 0 : read(fd, t, 31); if (fd >= 0) close(fd); t[n < 0 ? 0 : n] = 0; return t; }
static ino_t number(const char *p) { struct stat st; return lstat(p, &st) ? 0 : st.st_ino; }
static thing *note(int kind, int where, int hand, const char *path, const char *a) {
    if (g_things == 64) wrong("the test's book is full");
    thing *t = &g_thing[g_things++]; *t = (thing){.kind = kind, .where = where, .hand = hand, .no = number(path)}; strlcpy(t->path, path, sizeof t->path); strlcpy(t->a, a, sizeof t->a); return t;
}
static thing *new_save(void) {   // one of the player's own saves, made aside
    char p[1100], a[20]; snprintf(p, sizeof p, "%s/%d", g_hand, g_things); snprintf(a, sizeof a, "--%06dbb%06d", g_things, g_things);
    mkdir(p, 0755); put(p, "a", a); if (g_numberless) put(p, "b", a + 8); thing *t = note(SAVE, ASIDE, 1, p, a); t->b = g_numberless; return t;   // b: a second file, as such a save is copied file by file
}
static void end_away(void) { if (g_at_end < 0) return; thing *t = &g_thing[g_at_end]; snprintf(t->path, sizeof t->path, "%s/%d", g_hand, g_at_end); g_at_end = -1; if (rename(g_end, t->path)) wrong("the test cannot move the link's folder away (errno %d)", errno); }
static void at_end(thing *t) { if (rename(t->path, g_end)) wrong("the test cannot put %s at the link's end (errno %d)", t->path, errno); strlcpy(t->path, g_end, sizeof t->path); t->far = 1; g_at_end = (int)(t - g_thing); }
static void take_away(void) {   // by hand: whatever lies in place goes aside
    if (g_place < 0) return;
    thing *t = &g_thing[g_place]; snprintf(t->path, sizeof t->path, "%s/%d", g_hand, g_place); g_place = -1; t->where = ASIDE;
    if (rename(g_save, t->path)) wrong("the test cannot move the save folder away (errno %d)", errno);
}
static void put_in_place(thing *t) { if (rename(t->path, g_save)) wrong("the test cannot put %s in place (errno %d)", t->path, errno); t->where = PLACE; g_place = (int)(t - g_thing); }
static thing *first(void) { return &g_thing[g_numberless]; }       // (on another disk: the link)
static int can_go_back(void) { return g_things > g_numberless && first()->where == ASIDE && first()->kind == (g_numberless ? LINK : SAVE); }   // (what a link leads to can be put in its place too)
static const char *const g_ours[] = {"save", "new", "re", "local", "old-1-2"};   // the names Smash uses in its own folder
static void work_other(void) {   // Smash's own folder is taken away, and one of the same name with another save under each name in it comes to its place
    DIR *d = opendir(g_root); struct dirent *e; char p[1100], q[1400]; int found = 0; if (g_works == 8 || (g_works && g_work[g_works - 1].in_place)) return;
    while (d && (e = readdir(d))) { snprintf(p, sizeof p, "%s/%s", g_root, e->d_name); if (!strncmp(e->d_name, "Progress.work-", 14) && strtoull(e->d_name + 14, NULL, 10) == number(p)) { found = 1; strlcpy(g_work[g_works].name, e->d_name, 64); break; } }
    if (d) closedir(d);
    if (!found) return;
    g_work[g_works].own = number(p); snprintf(g_work[g_works].path, sizeof g_work->path, "%s/work%d", g_hand, g_works); if (rename(p, g_work[g_works].path)) wrong("the test cannot take the work folder away");
    mkdir(p, 0755); for (size_t i = 0; i < sizeof g_ours / sizeof *g_ours; i++) { snprintf(q, sizeof q, "%s/%s", p, g_ours[i]); mkdir(q, 0755); put(q, "a", "a year"); }
    g_work[g_works].no = number(p); g_work[g_works++].in_place = 1;
}
static void work_back(void) {
    if (!g_works || !g_work[g_works - 1].in_place || number(g_work[g_works - 1].path) != g_work[g_works - 1].own) return;   // (one of an earlier run may have been cleared where it lay)
    char p[1100], q[1100]; snprintf(p, sizeof p, "%s/%s", g_root, g_work[g_works - 1].name); snprintf(q, sizeof q, "%s/other%d", g_hand, g_works - 1);
    if (rename(p, q) || rename(g_work[g_works - 1].path, p)) wrong("the test cannot put the work folder back"); strlcpy(g_work[g_works - 1].path, q, sizeof g_work->path); g_work[g_works - 1].in_place = 0;
}
static void act(int ev) {
    if (g_talk) printf("      step %d: %s\n", g_step, ev_name[ev]);
    if (ev == WORK_OTHER) work_other(); else if (ev == WORK_BACK) work_back();
    if ((ev == BACK && !can_go_back()) || (ev > END && !g_numberless) || ev >= WORK_OTHER) return;
    if (ev <= BACK) take_away();
    if (ev > END && (ev != END_BACK || g_at_end)) { end_away(); if (ev == END_OTHER) at_end(new_save()); else if (ev == END_BACK) at_end(&g_thing[0]); }
    char p[1100]; snprintf(p, sizeof p, "%s/%d", g_hand, g_things);
    if (ev == OTHER) put_in_place(new_save());
    else if (ev == BACK) put_in_place(first());
    else if (ev == TOLINK) { thing *t = new_save(); snprintf(p, sizeof p, "%s/%d", g_hand, g_things); if (symlink(t->path, p)) wrong("the test cannot make a link"); put_in_place(note(LINK, ASIDE, 1, p, "")); }
    else if (ev == TOEMPTY) { mkdir(p, 0755); put_in_place(note(EMPTY, ASIDE, 1, p, "")); }
    else if (ev == TOFILE) { char a[12]; snprintf(a, sizeof a, "--%06d", g_things); put(g_hand, strrchr(p, '/') + 1, a); put_in_place(note(PLAIN, ASIDE, 1, p, a)); }
}
static const char *in_own(const char *p) {   // the part of a path by number that lies in Smash's own folder, or NULL: all there has one of these names
    const char *s = strncmp(p, "/.vol/", 6) ? NULL : strchr(p + 6, '/'); if (!s || !(s = strchr(s + 1, '/'))) return NULL;
    for (size_t i = 0; i < 4; i++) { const size_t n = strlen(g_ours[i]); if (!strncmp(s + 1, g_ours[i], n) && (!s[1 + n] || s[1 + n] == '/')) return s + 1; }
    return strncmp(s + 1, "old-", 4) ? NULL : s + 1;
}
static int in_reach(const char *p) { const size_t n = strlen(g_save), m = strlen(g_end); return (!strncmp(p, "/.vol/", 6) && !(in_own(p) && strncmp(in_own(p), "local", 5))) || (!strncmp(p, g_save, n) && (!p[n] || p[n] == '/' || (!strncmp(p + n, ".work-", 6) && strstr(p + n, "/local/")))) || (g_numberless && !strncmp(p, g_end, m)); }
static int beside(const char *p) {   // the save folder, what lies beside it, where a link leads, or a folder named by its number: not what is in one
    if (!p) return 0;
    if (g_numberless && !strcmp(p, g_end)) return 1;
    const size_t n = strlen(g_save); const char *in = strstr(p, ".work-"); if (in && !strncmp(p, g_save, n) && (in = strchr(in, '/'))) return !strchr(in + 1, '/');   // what lies in Smash's own folder
    if (!strncmp(p, g_save, n)) return !strchr(p + n, '/') || !strncmp(p + n, "-backups/", 9) ? !strchr(p + n + (p[n] == '-' ? 9 : 0), '/') : 0;
    if (strncmp(p, "/.vol/", 6)) return 0;
    if (in_own(p)) return !strchr(in_own(p), '/');
    const char *s = strchr(p + 6, '/'); return s && !strchr(s + 1, '/');
}
static int in_book(const char *p) { unsigned long long no; int n = 0; if (sscanf(p, "/.vol/%*d/%llu%n", &no, &n) == 1 && !p[n]) for (int i = 0; i < g_things; i++) if (g_thing[i].no == no) return 1; return 0; }   // a save by its number
static int at_work(const char *p) { const size_t n = strlen(g_save); return p && (in_own(p) != NULL || (!strncmp(p, g_save, n) && !strncmp(p + n, ".work-", 6) && isdigit((unsigned char)p[n + 6]))); }
static int step(int kind, const char *a, const char *b) {
    if (a && kind != FILE_ && !beside(a) && !beside(b)) return 0;
    g_step++; if (g_talk > 1) printf("      step %d: %s %s %s\n", g_step, kind == LOOK ? "look" : kind == ROOM ? "make" : kind == CLEAR ? "clear" : "file", a ?: kind == FILE_ ? "read" : "write", b ?: "");
    if (g_step < 600) { const int place = kind == FILE_ || (a && (!strcmp(a, g_save) || in_book(a) || (b && !strcmp(b, g_save)))), work = at_work(a) || at_work(b), end = g_numberless && (place || (a && !strcmp(a, g_end)));
        g_trace[g_step] = (uint16_t)((place ? 1 << OTHER | 1 << TOLINK | 1 << TOEMPTY | 1 << TOFILE | (g_place >= 0) << AWAY | can_go_back() << BACK : 0) | (work ? 1 << WORK_OTHER | (g_works && g_work[g_works - 1].in_place) << WORK_BACK : 0) | (kind == ROOM) << FULL | (kind == ROOM) << SHUT | (kind == LOOK) << REFUSED | (kind == ROOM || kind == CLEAR) << END
            | (end ? (g_at_end >= 0) << END_AWAY | 1 << END_OTHER | (g_at_end != 0) << END_BACK : 0)); }
    int bad = (g_full || g_shut) && kind == ROOM ? ENOSPC : 0;
    for (int i = 0; i < g_plan_n; i++) if (g_random ? g_plan[i].at <= g_step : g_plan[i].at == g_step) {
        int ev = g_plan[i].ev; if (((ev == FULL || ev == SHUT) && kind != ROOM) || (ev == REFUSED && kind != LOOK)) continue;
        g_plan[i].at = INT_MAX; g_hit++; if (ev == END) { if (g_talk) printf("      step %d: ended\n", g_step); longjmp(g_out, ENDED); }
        if (ev == SHUT) { if (g_talk) printf("      step %d: %s\n", g_step, ev_name[ev]); g_shut = 1 + g_step % 4; bad = ENOSPC; continue; }
        act(ev); if (ev == FULL) { bad = ENOSPC; g_full = g_numberless; } if (ev == REFUSED) bad = EIO;
    }
    unsigned long long no; if (!bad && g_numberless && a && sscanf(a, "/.vol/%*d/%llu", &no) == 1) for (int i = 0; i < g_things; i++) if (g_thing[i].far && g_thing[i].no == no) bad = ENOENT;
    if (bad) { errno = bad; g_failed++; }
    return bad;
}
// Something was made at or moved to `to`: when that is the save's place, the book gets it, and what lay there has to be somewhere else now
static void done(const char *to) {
    if (strcmp(to, g_save)) return;
    const int before = g_place; struct stat st; if (lstat(g_save, &st)) wrong("nothing lies in the save's place after it was put there");
    if (before >= 0) { thing *o = &g_thing[before]; o->where = before == g_own || o->kind == LINK ? GONE : KEPT; }
    char d[1100]; strlcpy(d, g_save, sizeof d); const int empty = !*text(d, "a");
    if (empty) note(EMPTY, PLACE, 0, g_save, "");
    else { const int b = g_own >= 0 && g_thing[g_own].b; note(SAVE, PLACE, 0, g_save, g_mem)->b = b; g_own = g_things - 1; g_published++; }
    g_place = g_things - 1; g_thing[g_place].no = st.st_ino;
}
static int other_disk(const char *from) {
    struct stat st; if ((!g_far && !g_numberless) || stat(from, &st)) return 0;
    for (int i = 0; i < g_things; i++) if (g_thing[i].far && g_thing[i].no == st.st_ino) return 1;
    return st.st_ino == g_far;
}
static int h_nanosleep(const struct timespec *t, struct timespec *l) { (void)t; (void)l; g_full = 0; if (g_waits % 6 == 5) g_shut = 0; if (g_numberless && g_at_end < 0 && g_waits == 6) { act(END_BACK); g_waits = 0; }   // the disk is there again: only then can it go on
    if (++g_waits > 18) wrong("it waits without end"); return 0; }

static int whole(const thing *t, const char *at) { return t->kind == PLAIN ? !strcmp(text(at, ""), t->a) : t->kind != SAVE || !strcmp(text(at, "a"), t->a); }
static int in_work_aside(const thing *t) {   // somebody took Smash's folder away with this in it, and the program ended before it was settled: it is with them, whole
    char p[1400]; struct dirent *e; int found = 0;
    for (int i = 0; i < g_works; i++) { if (!g_work[i].in_place) continue; DIR *d = opendir(g_work[i].path); while (d && (e = readdir(d))) { snprintf(p, sizeof p, "%s/%s", g_work[i].path, e->d_name); found |= number(p) == t->no && whole(t, p); } if (d) closedir(d); }
    return found;
}
static void look_round(int end) {   // everything the book says, against the disk
    if (g_place < 0 ? number(g_save) != 0 : number(g_save) != g_thing[g_place].no) wrong("something else lies in the save's place than what was put there last");
    if (g_place >= 0 && !whole(&g_thing[g_place], g_save)) wrong("what lies in the save's place is not what was put there last: %s, not %s", text(g_save, "a"), g_thing[g_place].a);
    for (int i = 0; i < g_works; i++) { char q[1400]; int left = 1; if (g_work[i].in_place) snprintf(q, sizeof q, "%s/%s", g_root, g_work[i].name); else strlcpy(q, g_work[i].path, sizeof q);
        left &= number(q) == g_work[i].no; const size_t at = strlen(q); for (size_t k = 0; k < sizeof g_ours / sizeof *g_ours; k++) { snprintf(q + at, sizeof q - at, "/%s", g_ours[k]); left &= !strcmp(text(q, "a"), "a year"); }
        if (!left) wrong("the folder that somebody put in the work folder's place was touched"); }
    if (!end) return;   // the rest cannot come back once it is lost, so the end is soon enough for it
    struct { ino_t no; char name[256]; } have[64]; int n = 0; DIR *d = opendir(g_root); struct dirent *e; char p[1400];
    while (d && (e = readdir(d))) if (n < 64 && *e->d_name != '.') { snprintf(p, sizeof p, "%s/%s", g_root, e->d_name); have[n].no = number(p); strlcpy(have[n++].name, e->d_name, 256); }
    if (d) closedir(d);
    for (int i = 0; i < g_things; i++) { thing *t = &g_thing[i];
        if (t->where == ASIDE && (number(t->path) != t->no || !whole(t, t->path))) wrong("thing %d, which lies aside, was touched", i);
        if (t->where != KEPT && t->where != GONE) continue;
        int k = 0; while (k < n && have[k].no != t->no) k++;
        if (t->where == GONE) { if (k < n && strstr(have[k].name, "put there")) wrong("Smash's own older save is kept as if somebody had put it there: %s", have[k].name); continue; }
        if (t->kind == EMPTY) continue;   // nothing to lose
        if (k == n && in_work_aside(t)) continue;
        snprintf(p, sizeof p, "%s/%s", g_root, k < n ? have[k].name : ""); if (k == n || !whole(t, p)) wrong("thing %d (%s, %s, %s) is lost: it lay in the save's place, and Smash had neither read nor published it", i, t->kind == PLAIN ? "a file" : "a save", t->a, t->hand ? "put there by hand" : "published before");
        if (!strstr(have[k].name, " (put there while playing 2")) wrong("thing %d is kept, but under a name that does not say so: %s", i, have[k].name);
    }
    static const char *const may[] = {"hand", "Progress", "Progress.lock", "Progress-backups"}; int runs = 0;
    for (int k = 0; k < n; k++) { int ok = 0; for (size_t i = 0; i < sizeof may / sizeof *may; i++) ok |= !strcmp(have[k].name, may[i]);
        for (int i = 0; i < g_works; i++) if (g_work[i].in_place && g_work[i].no == have[k].no) ok = 1;
        if (!ok && !strncmp(have[k].name, "Progress.work-", 14)) {   // Smash's own folder of this start, with what it works on; and empty ones, when it ended before one had its name
            snprintf(p, sizeof p, "%s/%s", g_root, have[k].name); int left = 0, work = 0; if ((d = opendir(p))) { while ((e = readdir(d))) if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) { left++; work += !strcmp(e->d_name, "save") || (g_numberless && !strcmp(e->d_name, "local")); } closedir(d); }
            ok = left == work && (!left || (strtoull(have[k].name + 14, NULL, 10) == have[k].no && !runs++)); }
        const int named = !strncmp(have[k].name, "Progress (put there while playing 2", 35); if (!ok && !named) wrong("%s is left lying", have[k].name); }
}
typedef struct { ino_t no; char name[64]; } copy; static copy g_copy[64]; static int g_copies;
static ino_t g_taken[64]; static int g_takens;   // what somebody else had put under the names Smash uses (occupied)
static int taken(ino_t no) { for (int i = 0; i < g_takens; i++) if (g_taken[i] == no) return 1; return 0; }
static void look_at_copies(void) {   // the start copies: each one whole and of one save, none lost but the oldest once there are as many as are kept
    copy now[64]; char p[1100], q[1500]; snprintf(p, sizeof p, "%s-backups", g_save); int n = 0; DIR *d = opendir(p); struct dirent *e;
    while (d && (e = readdir(d))) if (is_backup(e->d_name, START_SIDE) && n < 64) { snprintf(q, sizeof q, "%s/%s", p, e->d_name); const ino_t no = number(q); if (taken(no)) continue;
        now[n].no = no; strlcpy(now[n++].name, e->d_name, sizeof now->name); strlcat(q, "/save", sizeof q); const char *a = text(q, "a"); int k = 0; while (k < g_things && strcmp(g_thing[k].a, a)) k++; if (k == g_things || !*a) wrong("the start copy %s is not whole", e->d_name); }
    if (d) closedir(d);
    if (n > KEEP_BACKUPS) wrong("there are %d start copies", n);
    for (int i = 0; i < g_copies; i++) { int k = 0; while (k < n && now[k].no != g_copy[i].no) k++; if (k < n) continue;
        const char *gone = g_copy[i].name; int older = n == KEEP_BACKUPS; for (k = 0; k < n; k++) { const char *left = now[k].name; older &= by_backup_order(&gone, &left) < 0; } if (!older) wrong("a start copy is gone"); }
    memcpy(g_copy, now, sizeof now); g_copies = n;
}

// ---------- the game ----------
// A Commit is owed. What happens then, by g_shut: 1 there is room again and the thread publishes it; 2 there is room right before the game writes its next change, and the thread tries only after it; 3 only for the game's
// next write, which waits for it; 4 only when the game quits
static void late_try(int may) { const int was = g_published; save_owed_try(&g_mnt[g_mnt[0].txn_root]); if (g_published != was && !may) wrong("a Commit that was owed is published after the game began to change something"); }
static void game_idles(void) {   // calls that change nothing: what is owed is published all the same (no rename: one that is refused a look marks the save as failed)
    uint64_t h; int bad = h_fs_CreateFile("save:/a", 0) != RES_PATH_EXISTS || h_fs_CreateDirectory("save:/a") != RES_PATH_EXISTS || h_fs_DeleteFile("save:/none") == RES_OK || h_fs_DeleteDir("save:/a") == RES_OK
        || h_fs_OpenFile(&h, "save:/a", MODE_WRITE) != RES_OK; if (!bad) { bad = h_fs_WriteFile(h, 0, "", 0, NULL) != RES_OK || h_fs_SetFileSize(h, 16) != RES_OK; h_fs_CloseFile(h); }
    if (bad) wrong("a call that changes nothing is answered wrongly");
}
static void late_all(void) { g_shut = 0; g_waits = 0; while (dm_fs_save_waiting()) late_try(1); if (g_own < 0 || strcmp(g_thing[g_own].a, g_mem)) wrong("what was owed is not published"); }   // (the last thing published; somebody may have put another in its place since)
static void late_end(void) {   // the game quits
    if (!dm_fs_save_waiting()) return;
    if (g_shut < 4) { late_all(); return; }
    const int was = g_published, bad = g_failed; g_shut = 0; g_at_exit(); if (g_published == was && g_failed == bad) wrong("what was owed is not published on the way out");
}
static void read_half(const char *file, int64_t at, char *out) {   // the file is opened for each half: something can happen in between
    for (int i = 0; i < 20; i++) { uint64_t h; size_t got = 0; Result r = h_fs_OpenFile(&h, file, MODE_READ);
        if (r == RES_PATH_NOT_FOUND) return;
        if (r) continue;
        r = h_fs_ReadFile(&got, h, at, out, 8); h_fs_CloseFile(h); if (!r) { out[got] = 0; return; } }
    wrong("the game cannot read its file");
}
static void game_reads(int refused) {
    char a[20] = "", b[20] = ""; read_half("save:/a", 0, a); read_half("save:/a", 8, b); strlcat(a, b, sizeof a); int k = 0;
    char b2[20] = ""; if (g_numberless) { read_half("save:/b", 0, b2); if (*b2 && (strlen(a) != 16 || strcmp(a + 8, b2))) wrong("the game reads files of two saves: %s and %s", a, b2); }
    if (refused && !strcmp(a, g_mem)) return;   // the work folder could not be made again yet: it stays, and so does the refusal
    while (k < g_things && (g_thing[k].kind != SAVE || strcmp(g_thing[k].a, a))) k++;
    if (k == g_things && *a) wrong("the game reads parts of two saves: %s", a);
    if (k < g_things && g_thing[k].b != !!*b2) wrong("the save %s is read %s its second file", a, *b2 ? "with somebody's" : "without");
    if (refused && k != (g_own < 0 ? g_things : g_own)) wrong("after a refused Commit the game reads another save than its own: %s", a);
    strlcpy(g_mem, a, sizeof g_mem); g_own = k < g_things ? k : -1;
}
static void game_writes(void) {   // only what changed, as Smash does: two characters. With no save, the whole file
    uint64_t h; g_waits = 0; if (g_shut == 2 && dm_fs_save_waiting()) g_shut = 0; char c[3] = {(char)('A' + g_count / 26 % 26), (char)('A' + g_count % 26), 0}; g_count++; const int fresh = !*g_mem;
    if (fresh) snprintf(g_mem, sizeof g_mem, "%s%06dbb%06d", c, 500000 + g_count, 500000 + g_count); else memcpy(g_mem, c, 2);
    if (fresh && h_fs_CreateFile("save:/a", 0)) wrong("the game cannot make its file");
    if (h_fs_OpenFile(&h, "save:/a", MODE_WRITE)) wrong("the game cannot open its file");
    if ((fresh && h_fs_SetFileSize(h, 16)) || h_fs_WriteFile(h, 0, fresh ? g_mem : c, fresh ? 16 : 2, NULL)) wrong("a write of the game fails");
    if (dm_fs_save_waiting()) { g_waits = 0; late_try(0); }
    h_fs_CloseFile(h);
}
static void game_commits(int refuse) {
    if (refuse) { save_poison(EFBIG); g_waits = 0; if (h_fs_Commit("save") == RES_OK) wrong("a Commit that had to be refused is taken"); look_round(0); game_reads(1); game_writes(); }
    for (int i = 0; ; i++) { const int was = g_published, owed = dm_fs_save_waiting(); g_waits = 0;
        if (h_fs_Commit("save") == RES_OK) {
            if (g_published == was && dm_fs_save_waiting()) { if (g_waits != (owed ? 0 : 3)) wrong("a Commit that cannot be published is answered after %d waits", g_waits); game_idles(); g_waits = 0; if (g_shut == 1) late_all(); else late_try(1); return; }
            if (g_waits > 3 || dm_fs_save_waiting()) wrong("a Commit is published after %d waits%s", g_waits, dm_fs_save_waiting() ? ", and still counted as waiting" : ""); if (g_published == was) wrong("a Commit says yes, and nothing was published"); return; }
        if (!refuse || i > 6) wrong("a Commit is refused"); g_shut = 0; game_reads(1); game_writes(); }
}

// ---------- one order ----------
static char g_keep[256];
static void new_process(void) {   // as if the program had just been started: what it held is gone, only its lock stays its own
    for (int fd = 0; fd < 256; fd++) { int lock = g_keep[fd]; for (size_t i = 0; i < g_store_lock_n; i++) lock |= g_store_locks[i].fd == fd; if (!lock) close(fd); }
    memset(g_mnt, 0, 2 * sizeof *g_mnt); g_nmnt = 0; g_save_waiting = 0; g_save_told = 0; memset(&t_try, 0, sizeof t_try);
    memset(&g_lock, 0, sizeof g_lock); pthread_mutex_init(&g_lock, NULL); memset(&g_path_lock, 0, sizeof g_path_lock); pthread_mutex_init(&g_path_lock, NULL);
    for (int i = 0; i < 2; i++) { memset(&g_txn_lock[i], 0, sizeof g_txn_lock[i]); pthread_rwlock_init(&g_txn_lock[i], NULL); }
    memset(&g_slots[0].mu, 0, sizeof g_slots[0].mu); pthread_mutex_init(&g_slots[0].mu, NULL); g_slots[0].mounted = 0;
    g_mem[0] = 0; g_own = -1;
}
static void clear(const char *dir, int top) {
    DIR *d = opendir(dir); struct dirent *e; char p[1400]; struct stat st; if (!d) return;
    while ((e = readdir(d))) { if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || (top && !strcmp(e->d_name, "Progress.lock"))) continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name); if (lstat(p, &st)) continue; if (S_ISDIR(st.st_mode)) { clear(p, 0); rmdir(p); } else unlink(p); }
    closedir(d);
}
enum { FOLDER, LINKED, FAR, NONE, DISK, STARTS };   // how the save folder lies there at the first start
static const char *const start_name[STARTS] = {"a folder", "a link", "a link to another disk", "none", "a link to a disk without numbers"};
static void life(int script, int saves) {   // one run of the program. script 1: a Commit that has to be refused comes first
    g_waits = 0; if (h_fs_MountSave("save", NULL) != RES_OK) wrong("the save does not mount");
    look_round(0); look_at_copies(); game_reads(0);
    for (int i = 0; i < saves; i++) { game_writes(); game_commits(script == 1 && !i); look_round(0); }
    late_end(); look_round(0);
}
static int play(int start, int script) {   // 0: as it has to be, else g_why
    static int lives; lives = g_things = g_step = g_hit = g_count = g_published = g_copies = g_takens = g_works = g_life_end = 0; g_place = g_own = -1; g_far = 0; g_why[0] = 0; g_numberless = start == DISK; g_at_end = -1; g_full = g_shut = 0;
    clear(g_root, 1); mkdir(g_hand, 0755);
    int r = setjmp(g_out); if (r == WRONG) return 1;
    if (!r) { thing *t = new_save(); if (start == FOLDER) put_in_place(t); else if (start != NONE) { char p[1100]; if (start == DISK) at_end(t); snprintf(p, sizeof p, "%s/link", g_hand); if (symlink(t->path, p)) return 2; put_in_place(note(LINK, ASIDE, 1, p, "")); if (start == FAR) g_far = t->no; } }
    for (;;) {
        if (lives) { look_round(0); look_at_copies(); }   // right after it ended
        if (lives && !g_life_end) g_life_end = g_step;
        new_process(); if (++lives > 20) wrong("the test does not come to its end");
        const int over = lives > 1 && g_hit == g_plan_n;   // the last run has no events, and there is room again: everything is cleared up, and it saves
        if (over) g_full = g_shut = 0;
        life(script, over ? 1 : 2); if (over) break;
    }
    look_round(1); look_at_copies(); return 0;
}
// Before the first start somebody has put something under the names that Smash uses beside the save, or once used: a save, a file, a link. All of it has to survive two starts with a save in each (thirteen
// where start copies lie, which is more than are kept), and nothing there may stop one
static const char *const g_names[] = {".local", ".new", ".work", ".work.re", ".old-1-2", ".work-1", ".work-new-1-0", ".lock", ".size", ".size.tmp", "_device.size", " (copying)", " (put there while playing 2020-01-01 00.00.00)", "-backups",
    "-backups/.start-stage.1-0", "-backups/.start-stage.1", "-backups/2020-01-01 00.00.00 start", "-backups/2020-01-01 00.00.00 start 2", "-backups/2099-01-01 00.00.00 start"};
enum { NAMES = sizeof g_names / sizeof *g_names, KINDS = 8 };
static const char *const kind_name[KINDS] = {"a save", "a file", "a link", "a start copy with something else in it", "a copy of a start copy", "a start copy with a save hidden in it as save_device.size", "a start copy with a save hidden in it as .DS_Store", "each a different thing"};
static const char *const hidden[] = {"/save_device.size", "/save/.DS_Store"};
static int occupied(int name, int kind) {   // name NAMES: under all of them at once
    ino_t no[NAMES] = {0}; int is[NAMES] = {0}; char p[1400], q[1400]; g_plan_n = g_things = g_step = g_count = g_published = g_copies = g_takens = g_works = 0; g_place = g_own = -1; g_far = 0; g_numberless = 0; g_at_end = -1; g_full = g_shut = 0; g_why[0] = 0;
    clear(g_root, 0); mkdir(g_hand, 0755); if (setjmp(g_out)) return 1;
    put_in_place(new_save()); snprintf(q, sizeof q, "%s/far", g_hand); mkdir(q, 0755); put(q, "a", "a year");
    for (int i = 0; i < NAMES; i++) if (name == i || (name == NAMES && strcmp(g_names[i], "-backups"))) {
        snprintf(p, sizeof p, "%s%s", g_save, g_names[i]); if (strchr(g_names[i], '/')) { snprintf(q, sizeof q, "%s-backups", g_save); mkdir(q, 0755); }
        is[i] = kind == KINDS - 1 ? i % (KINDS - 1) : kind; if (is[i] >= 3 && !strstr(g_names[i], " start")) is[i] = 0;
        if (is[i] == 0) { mkdir(p, 0755); put(p, "a", "a year"); }
        else if (is[i] == 1) put(g_root, p + strlen(g_root) + 1, "a year");
        else if (is[i] == 2) { snprintf(q, sizeof q, "%s/far", g_hand); if (symlink(q, p)) wrong("the test cannot make a link"); }
        else {   // one of Smash's own, by its note, in which the player has put another save; or a copy of one that the player made, so that only the number in its note is not its own
            mkdir(p, 0755); snprintf(q, sizeof q, "%s/save", p); mkdir(q, 0755); put(q, "a", "a year"); struct stat st; lstat(p, &st); char t[100]; ss_meta m; if (ss_scan(q, &m)) wrong("the test cannot read %s", q);
            snprintf(t, sizeof t, "%s\t6\n%llu\n", is[i] >= 4 ? m.hash : "0123456789abcdef0123456789abcdef", st.st_ino + (is[i] == 4)); put(p, ".hash", t);
            if (is[i] >= 5) { strlcpy(q, p, sizeof q); strlcat(q, hidden[is[i] - 5], sizeof q); mkdir(q, 0755); put(q, "a", "a year"); } }
        no[i] = g_taken[g_takens++] = number(p); }
    int64_t s, j; snprintf(p, sizeof p, "%s.size", g_save); if (SIZE_PUT(p, 96 << 20, 4 << 20) || save_size_read_locked(p, &s, &j) || s != 96 << 20) wrong("the size of the save cannot be recorded");
    const int many = name == NAMES || !strncmp(g_names[name], "-backups", 8); setenv("DM_SAVE_BACKUPS", "1", 1);
    for (int start = 0; start < (many ? 13 : 2); start++) { new_process(); life(0, 1); if (g_waits) wrong("a start or a save has to wait"); }
    if (g_copies != (many ? KEEP_BACKUPS : 2)) wrong("%d start copies are kept", g_copies);
    snprintf(q, sizeof q, "%s/far", g_hand); if (strcmp(text(q, "a"), "a year")) wrong("what a link leads to was touched");
    for (int i = 0; i < NAMES; i++) if (no[i]) { int found = 0;
        for (int in = 0; in < 2; in++) { snprintf(q, sizeof q, in ? "%s/Progress-backups" : "%s", g_root); DIR *d = opendir(q); struct dirent *e;
            while (d && (e = readdir(d))) { snprintf(p, sizeof p, "%s/%s", q, e->d_name); if (number(p) == no[i]) { found = !strcmp(is[i] == 1 ? text(p, "") : is[i] >= 3 ? text(p, "save/a") : text(p, "a"), "a year"); if (is[i] >= 5) { strlcat(p, hidden[is[i] - 5], sizeof p); found &= !strcmp(text(p, "a"), "a year"); } } }
            if (d) closedir(d); }
        if (!found) wrong("%s that somebody had put at Progress%s is gone", kind_name[is[i]], g_names[i]); }
    return 0;
}
// At the very moment when an old start copy gets the name under which it goes, somebody takes it away and puts another folder in its place: neither is touched
static int g_swap; static ino_t g_swapped[2]; static char g_swap_name[1400];
static void old_copy_goes(const char *a, const char *b) {
    if (!g_swap || !strstr(b, "/.start-stage.") || strstr(a, "/.start-stage.")) return;
    char q[1400], p[1100]; g_swap = 0; g_swapped[0] = number(a); DIR *d = opendir((snprintf(p, sizeof p, "%s-backups", g_save), p)); struct dirent *e; *g_swap_name = 0;
    while (d && (e = readdir(d))) { snprintf(q, sizeof q, "%s/%s", p, e->d_name); if (number(q) == g_swapped[0]) strlcpy(g_swap_name, q, sizeof g_swap_name); }
    if (d) closedir(d);
    snprintf(q, sizeof q, "%s/copy", g_hand); if (rename(g_swap_name, q)) wrong("the test cannot take the start copy away");
    mkdir(g_swap_name, 0755); snprintf(q, sizeof q, "%s/save", g_swap_name); mkdir(q, 0755); put(q, "a", "a year"); g_swapped[1] = number(g_swap_name);
}
static int swapped_copy(void) {
    char p[1400]; g_plan_n = g_things = g_step = g_count = g_published = g_copies = g_takens = g_works = 0; g_place = g_own = -1; g_far = 0; g_numberless = 0; g_at_end = -1; g_full = g_shut = 0; g_why[0] = 0;
    clear(g_root, 0); mkdir(g_hand, 0755); if (setjmp(g_out)) return 1;
    put_in_place(new_save()); setenv("DM_SAVE_BACKUPS", "1", 1); g_swap = 1;
    for (int start = 0; start < KEEP_BACKUPS + 1; start++) { new_process(); if (h_fs_MountSave("save", NULL) != RES_OK) wrong("the save does not mount"); game_reads(0); game_writes(); game_commits(0); }
    if (g_swap) wrong("no old start copy went");
    snprintf(p, sizeof p, "%s/copy", g_hand); if (number(p) != g_swapped[0] || !*text(p, "save/a")) wrong("the start copy that somebody took away was touched");
    if (number(g_swap_name) != g_swapped[1] || strcmp(text(g_swap_name, "save/a"), "a year")) wrong("the folder that somebody put in an old start copy's place is gone");
    return 0;
}
// The size of the save is written while something of somebody's lies there, and each step in turn is refused or finds no room: that stays, under whatever name
static int size_refused(int kind) {   // a file, a link, or a folder
    char p[1100], q[1400]; const char *in = kind == 2 ? "a" : "";
    for (int ev = FULL; ev <= REFUSED; ev++) for (int at = 1; at < 12; at++) {
        g_things = g_works = g_waits = g_hit = 0; g_place = g_own = -1; g_far = 0; g_numberless = 0; g_at_end = -1; g_full = g_shut = 0; g_random = 0; g_plan_n = 0; g_why[0] = 0; clear(g_root, 0); mkdir(g_hand, 0755); if (setjmp(g_out)) return 1;
        put(g_hand, "far", "a year"); snprintf(p, sizeof p, "%s.size", g_save); snprintf(q, sizeof q, "%s/far", g_hand);
        if (kind == 0) put(g_root, "Progress.size", "a year"); else if (kind == 1) symlink(q, p); else { mkdir(p, 0755); put(p, "a", "a year"); }
        const ino_t no = number(p); g_step = 0; g_plan[0] = (event){at, ev}; g_plan_n = 1; SIZE_PUT(p, 96 << 20, 4 << 20); g_plan_n = 0;
        int found = 0; DIR *d = opendir(g_root); struct dirent *e; while (d && (e = readdir(d))) { snprintf(q, sizeof q, "%s/%s", g_root, e->d_name); if (number(q) == no) found = !strcmp(text(q, in), "a year"); }
        if (d) closedir(d);
        if (!found || strcmp(text(g_hand, "far"), "a year")) wrong("%s that somebody had put at Progress.size is gone when step %d is refused (%s)", kind == 0 ? "a file" : kind == 1 ? "a link" : "a folder", at, ev_name[ev]);
        if (!g_hit) break; }
    return 0;
}
static pid_t parent; static long g_orders, g_bad, g_stop;   // g_stop: no more orders after so many wrong ones
static void report(int start, int script, const event *plan, int n) {
    if (g_bad++ >= 3) return;
    char s[600]; int at = 0; s[0] = 0; for (int i = 0; i < n; i++) at += snprintf(s + at, sizeof s - (size_t)at, "%s%d:%d (%s)", i ? ", " : "", plan[i].at, plan[i].ev, ev_name[plan[i].ev]);
    printf("  ✗ start with %s, script %d, %s%s\n      %s\n", start_name[start], script, s, strcmp(getenv("DM_SAVE_BACKUPS"), "0") ? " (to play it again: DM_SAVE_BACKUPS=1)" : "", g_why); fflush(stdout);
}
static void run_plan(int start, int script, const event *plan, int n) {
    if (getppid() != parent) _exit(4);   // the test was cut short: no worker goes on without it
    if (g_stop && g_bad >= g_stop) return;
    if (n) memcpy(g_plan, plan, (size_t)n * sizeof *plan);
    g_plan_n = n; g_orders++;
    if (play(start, script)) report(start, script, plan, n);
}
static int g_fifth;   // which fifth of the orders of two events with the work folder in them is played where all others are; 0: all
static void play_all(int start, int script, int part, int w, int workers, long *singles, long *pairs) {   // every order of one and of two events; part: only a fifth of those of two, -1: none of them (those of the fault found last, no room and then another save at the link's end, always). Each worker takes its share of the first ones, with all that can come second
    static uint16_t first[600]; long k = 0; run_plan(start, script, NULL, 0); const int end = g_life_end; memcpy(first, g_trace, sizeof first);
    for (int at = 1; at <= end; at++) for (int ev = 0; ev < EVENTS; ev++) if (first[at] >> ev & 1 && k++ % workers == w) {
        event e[2] = {{at, ev}}; run_plan(start, script, e, 1); ++*singles; const int last = ev == END ? g_step : g_life_end; memcpy(g_trace1, g_trace, sizeof g_trace1);   // after an end: the whole next run too
        if (part >= 0) for (int at2 = ev == END ? at : at + !by_hand(ev); at2 <= last && at2 < 600; at2++) for (int ev2 = 0; ev2 < EVENTS; ev2++) if (g_trace1[at2] >> ev2 & 1) {
            if (at2 == at && (by_hand(ev2) || ev == END)) continue;   // (by hand twice at once is the second one alone)
            const int fifth = part ? part : ev >= WORK_OTHER || ev2 >= WORK_OTHER ? g_fifth : 0;
            if (fifth && !(start == DISK && ev == FULL && ev2 == END_OTHER) && ((uint32_t)(at * 131 + at2) * 9 + (uint32_t)(ev * 7 + ev2)) % 5 != (uint32_t)fifth - 1) continue;
            e[1] = (event){at2, ev2}; run_plan(start, script, e, 2); ++*pairs; } }
}
// (T_CORES: fewer of them at a time, the same orders)
int main(int argc, char **argv) {
    enum { MOST = 8 }; const int cores = atoi(getenv("T_CORES") ?: "8"), WORKERS = getenv("T_ONE_CORE") || cores < 1 ? 1 : cores < MOST ? cores : MOST; char tmp[800]; snprintf(tmp, sizeof tmp, "%s/t_fs_orders.XXXXXX", getenv("TMPDIR") ?: "/tmp"); if (!mkdtemp(tmp)) return 2;
    char real[PATH_MAX]; if (!realpath(tmp, real)) return 2;
    const int all = argc > 1 && !strcmp(argv[1], "all"); if (all) { argc--; argv++; }
    const int one = argc > 3 && !strcmp(argv[1], "one"); const uint64_t seed = argc > 1 && !one ? strtoull(argv[1], NULL, 0) : (uint64_t)time(NULL) * 2654435761u | 1; const long random = argc > 2 && !one ? atol(argv[2]) : 1000;
    for (int fd = 0; fd < 256; fd++) g_keep[fd] = fcntl(fd, F_GETFD) != -1;
    const char *parts = getenv("T_PARTS") ?: "n12r", *starts = getenv("T_STARTS") ?: "01234"; g_stop = atol(getenv("T_STOP") ?: "0"); g_fifth = all ? 0 : 1 + (int)(seed % 5);
    pid_t kid[MOST]; int out[MOST]; const uint64_t t0 = clock_gettime_nsec_np(CLOCK_MONOTONIC);
    for (int w = 0; w < (one ? 1 : WORKERS); w++) {
        int p[2]; if (pipe(p)) return 2; fflush(NULL);
        if ((kid[w] = fork())) { close(p[1]); out[w] = p[0]; g_keep[p[0]] = 1; continue; }
        parent = getppid(); alarm(all ? 7200 : 550); g_keep[p[1]] = 1; snprintf(g_root, sizeof g_root, "%s/%d", real, w); mkdir(g_root, 0755); snprintf(g_save, sizeof g_save, "%s/Progress", g_root); snprintf(g_hand, sizeof g_hand, "%s/hand", g_root); snprintf(g_end, sizeof g_end, "%s/end", g_hand);
        setenv("DM_SAVE", g_save, 1); setenv("DM_ROOT", g_root, 1); pthread_once(&g_txn_lock_once, txn_locks_init);
        if (one) { setenv("DM_SAVE_BACKUPS", "0", 0); g_talk = 2; g_random = getenv("T_RANDOM") != NULL; event e[16]; int n = 0; for (int i = 4; i < argc && n < 16; i++) if (sscanf(argv[i], "%d:%d", &e[n].at, &e[n].ev) == 2) n++; dup2(1, 2); setvbuf(stdout, NULL, _IONBF, 0); run_plan(atoi(argv[2]), atoi(argv[3]), e, n); printf("%s\n", g_bad ? "wrong" : g_hit < n ? "an event comes after the last step" : "as it has to be"); _exit(g_bad != 0); }
        if (!freopen("/dev/null", "w", stderr)) _exit(2);
        long singles = 0, pairs = 0; uint64_t t1 = t0, t2;
        if (strchr(parts, 'n')) for (int i = w; i < (NAMES + 1) * KINDS; i += WORKERS) { g_orders++; if (occupied(i / KINDS, i % KINDS) && g_bad++ < 40) printf("  ✗ %s at Progress%s: %s\n", kind_name[i % KINDS], i / KINDS < NAMES ? g_names[i / KINDS] : "... under all names", g_why), fflush(stdout); }
        if (strchr(parts, 'n') && !w) for (int i = 0; i < 4; i++) { g_orders++; if (i ? size_refused(i - 1) : swapped_copy()) g_bad++, printf("  ✗ %s\n", g_why), fflush(stdout); }
        const int one_core = WORKERS == 1;
        for (int script = 0; script < 2; script++) for (int start = 0; start < STARTS; start++) if (strchr(parts, '1' + script) && strchr(starts, '0' + start)) {   // two events, in the gate: not where the steps are the same but for how a copy is made (another disk), nor all starts again for the refused Commit
            if (start == FOLDER && !script) { setenv("DM_SAVE_BACKUPS", "1", 1); play_all(start, script, -1, w, WORKERS, &singles, &pairs); }   // with a copy of the save at each start
            setenv("DM_SAVE_BACKUPS", "0", 1); play_all(start, script, all || (start == FOLDER && !script) ? 0 : start == FAR || (script && start != FOLDER) ? -1 : 1 + (int)(seed % 5), w, WORKERS, &singles, &pairs);
            if (one_core) printf("      %s, script %d: %ld and %ld so far\n", start_name[start], script, singles, pairs), fflush(stdout); }
        t2 = clock_gettime_nsec_np(CLOCK_MONOTONIC); const double s1 = (t2 - t1) / 1e9; t1 = t2; setenv("DM_SAVE_BACKUPS", "1", 1);
        g_random = 1; long many = 0;
        if (strchr(parts, 'r')) for (long i = w; i < random; i += WORKERS) { g_seed = (seed ^ (uint64_t)i * 0x9E3779B97F4A7C15ull) | 1; for (int j = 0; j < 8; j++) rnd(2); event e[8]; int n = 3 + (int)rnd(6), at = 0; for (int j = 0; j < n; j++) e[j] = (event){at += 1 + (int)rnd(25), (int)rnd(EVENTS)}; run_plan((int)rnd(STARTS), (int)rnd(2), e, n); many++; }
        dprintf(p[1], "%ld %ld %ld %ld %ld %.1f %.1f", singles, pairs, many, g_orders, g_bad, s1, (clock_gettime_nsec_np(CLOCK_MONOTONIC) - t1) / 1e9); fflush(NULL); _exit(g_bad != 0);
    }
    if (one) { int st; waitpid(kid[0], &st, 0); snprintf(g_root, sizeof g_root, "%s", real); clear(g_root, 0); rmdir(g_root); return WIFEXITED(st) ? WEXITSTATUS(st) : 3; }
    long sum[5] = {0}; double t[2] = {0}; int lost = 0;
    for (int w = 0; w < WORKERS; w++) { char b[200] = {0}; ssize_t n = read(out[w], b, sizeof b - 1); int st = 0; waitpid(kid[w], &st, 0); long v[5] = {0}; double s[2] = {0};
        if (n <= 0 || sscanf(b, "%ld %ld %ld %ld %ld %lf %lf", v, v + 1, v + 2, v + 3, v + 4, s, s + 1) != 7 || !WIFEXITED(st)) { lost++; printf("  ✗ worker %d did not come to its end (%d)\n", w, st); continue; }
        for (int i = 0; i < 5; i++) sum[i] += v[i]; for (int i = 0; i < 2; i++) t[i] = fmax(t[i], s[i]); }
    clear(real, 0); rmdir(real);
    if (!getenv("T_PARTS") && (sum[0] < 200 || sum[1] < 5000)) { printf("  ✗ too few orders were played\n"); lost++; }   // the steps are not seen any more
    printf("t_fs_orders: %ld checks, %ld failed (orders: %ld with one event, %ld with two, %ld at random, seed %llu; %.1f + %.1f s)\n", sum[3], sum[4] + lost, sum[0], sum[1], sum[2], (unsigned long long)seed, t[0], t[1]);
    return sum[4] || lost;
}
