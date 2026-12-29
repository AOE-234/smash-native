// Save write and save transaction unit test (takes seconds): includes hle_fs.c directly and calls its static implementation; pwrite, clonefile, renamex_np and the pause between two tries are replaced by scriptable fakes.
// All expected values are hand-written from the semantics, not computed by calling the implementation under test:
//   (1) pwrite returns 0 (can happen when the disk is full) -> the save waits and the write is tried again (it used to loop forever here, then to fail);
//   (2) pwrite writes in pieces (3 bytes first, then the rest) -> success and the file content is complete;
//   (3) transaction: a write that no waiting cures causes this transaction's Commit to be rejected and the working directory to return to the committed version; the next transaction writes in the working directory, the committed directory is still the old version before Commit and the new version after Commit;
//   (4) DM_TEST_FS_FAIL=write:N:errno makes only the Nth save write fail, once: it is tried again, and the transaction commits with it;
//   (5) remounting discards uncommitted content;
//   (8) a save folder that cannot clone (ENOTSUP: HFS+, exFAT) mounts read-only and tells the front end; recursive deletes unlink symlinks and never empty their targets;
//   (14) a save that cannot be written now (disk full at the start, in a write, in the Commit) waits: Smash is never told of a failure, which it would answer by ending itself (main+0x37225f4),
//      a Commit answers after some seconds and is published later, by itself or by the next one, never in the middle of a write; a write waits until it can be done;
//      the committed save stays whole meanwhile and never holds a mix of two states, the player is told once, and what was played is there afterwards;
//   (9) a save whose names hold backslashes (a host from before backslash paths) moves to today's names at mount, a taken name kept as it is.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <signal.h>
#include <pthread.h>
#include <errno.h>
#include <time.h>
#include <sys/clonefile.h>                // declared before the define, so only hle_fs.c's calls go to the fake
static ssize_t fake_pwrite(int fd, const void *buf, size_t n, off_t off);
static int fake_clonefile(const char *src, const char *dst, uint32_t flags);
static int fake_nanosleep(const struct timespec *t, struct timespec *left);
static int fake_renamex_np(const char *from, const char *to, unsigned flags);
static uint64_t fake_clock(clockid_t c);
static int fake_thread(pthread_t *t, const pthread_attr_t *a, void *(*run)(void *), void *with);
static int fake_atexit(void (*f)(void));
#define pthread_create fake_thread
#define atexit fake_atexit
#define pwrite fake_pwrite
#define clonefile fake_clonefile
#define nanosleep fake_nanosleep
#define renamex_np fake_renamex_np
#define clock_gettime_nsec_np fake_clock
#ifndef FS_SOURCE
#define FS_SOURCE "../hle_fs.c"   // another one: to show that the test notices its faults
#endif
#include FS_SOURCE
#undef pthread_create
#undef atexit
#undef pwrite
#undef clonefile
#undef nanosleep
#undef renamex_np
#undef clock_gettime_nsec_np
ssize_t pwrite(int, const void *, size_t, off_t);
static uint64_t g_ahead; static uint64_t fake_clock(clockid_t c) { return clock_gettime_nsec_np(c) + g_ahead; }   // the host's clock, set forward by a test
// The thread that goes on trying a Commit that Smash was told is done (save_owe) is held here, and runs when the test says so (late_runs), or for real; so does what is left for exit()
static void *(*g_late)(void *); static void *g_late_with; static int g_late_real, g_no_thread; static void (*g_at_exit)(void);
static int fake_thread(pthread_t *t, const pthread_attr_t *a, void *(*run)(void *), void *with) {
    if (g_no_thread) return EAGAIN;
    if (g_late_real) return pthread_create(t, a, run, with);
    g_late = run; g_late_with = with; return pthread_create(t, a, (void *(*)(void *))getenv, "none");   // (one to detach)
}
static int fake_atexit(void (*f)(void)) { g_at_exit = f; return 0; }
static int late_runs(void) { if (!g_late) return 0; void *(*run)(void *) = g_late; g_late = NULL; run(g_late_with); return 1; }   // until nothing is owed
static void abort_exit(int sig) { (void)sig; _exit(97); }
static int g_clone_exdev, g_clone_enotsup, g_clone_err, g_clone_left = -1;      // g_clone_enotsup: clonefile fails as on HFS+ and exFAT (ENOTSUP); g_clone_err: injected clonefile errno, for the next g_clone_left calls (-1: for all)
static int fake_clonefile(const char *src, const char *dst, uint32_t flags) {
    if (g_clone_enotsup) { errno = ENOTSUP; return -1; }
    struct stat st; if (g_clone_exdev && !lstat(src, &st) && S_ISLNK(st.st_mode)) { errno = EXDEV; return -1; }   // a link to another disk
    if (g_clone_err && g_clone_left) { if (g_clone_left > 0) g_clone_left--; mkdir(dst, 0755); errno = g_clone_err; return -1; }   // it leaves a part of the copy
    return clonefile(src, dst, flags);
}
static int g_name_left;                                          // the next g_name_left times no new name can be had: a full disk
static int g_swap_left, g_swap_err;                              // the next g_swap_left swaps of two folders fail with g_swap_err
static int fake_renamex_np(const char *from, const char *to, unsigned flags) {
    if (flags == RENAME_SWAP && g_swap_left > 0) { g_swap_left--; errno = g_swap_err; return -1; }
    if (flags == RENAME_EXCL && g_name_left > 0) { g_name_left--; errno = ENOSPC; return -1; }
    return renamex_np(from, to, flags);
}

struct dm_flags g_flag; uint64_t g_t0_ns; uint64_t now_ns(void) { return 0; }   // stubs for log timestamps and the read path (not used by the write path)
void dm_guest_write_prepare(void *a, size_t n) { (void)a; (void)n; }
extern int g_nfail, g_lasterr, g_lastwaits, g_match;                                        // front-end notification count (the strong implementation in t_fs_stub.c replaces the weak one in hle_fs.c)
static int g_calls, g_part, g_fail_e; static _Atomic int g_fail_left;   // the next pwrite writes only g_part bytes; then g_fail_left calls fail with g_fail_e (0: they return 0)
static ssize_t fake_pwrite(int fd, const void *buf, size_t n, off_t off) {
    g_calls++;
    if (g_part && n > (size_t)g_part) { n = (size_t)g_part; g_part = 0; }
    else if (g_fail_left > 0) { g_fail_left--; if (!g_fail_e) return 0; errno = g_fail_e; return -1; }
    return pwrite(fd, buf, n, off);
}
// The pause between two tries of a save that waits: counted, and what must hold meanwhile is looked at
static _Atomic int g_waits, g_wait_locked, g_wait_bad, g_wait_unsaid; static void (*g_on_wait)(void); static int g_wait_threads;
static int fake_nanosleep(const struct timespec *t, struct timespec *left) {
    (void)t; (void)left;
    if (!dm_fs_save_waiting()) g_wait_unsaid++;   // the quit question asks this
    if (++g_waits > 20000) { printf("  ✗ a save waits without end\n"); exit(1); }
    if (!g_wait_threads) for (int i = 0; i < 3; i++) {   // no host lock is held: another thread could open a file, commit another save, or this one
        if (i < 2) { pthread_mutex_t *m = i ? &g_lock : &g_path_lock; if (pthread_mutex_trylock(m)) g_wait_locked++; else pthread_mutex_unlock(m); }
        else if (pthread_rwlock_trywrlock(&g_txn_lock[0])) g_wait_locked++; else pthread_rwlock_unlock(&g_txn_lock[0]);
    } else usleep(500);
    if (g_on_wait) g_on_wait();
    return 0;
}
static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("  ✗ "); } else printf("  ✓ "); printf(__VA_ARGS__); printf("\n"); } while (0)
static void put(const char *p, const char *s) { FILE *f = fopen(p, "w"); fputs(s, f); fclose(f); }
static int same(const char *p, const char *s) {
    char b[64] = {0}; FILE *f = fopen(p, "r"); if (!f) return 0; size_t k = fread(b, 1, sizeof b - 1, f); fclose(f);
    return k == strlen(s) && !memcmp(b, s, k);
}
static Result write_save(const char *path, const char *s) {           // open -> set size -> write -> close
    uint64_t h; Result r = h_fs_OpenFile(&h, path, MODE_WRITE); if (r) return r;
    h_fs_SetFileSize(h, (int64_t)strlen(s));
    r = h_fs_WriteFile(h, 0, s, strlen(s), NULL); h_fs_CloseFile(h); return r;
}
static int read_fs(const char *path, char *out, size_t n) { uint64_t h; size_t got = 0; if (h_fs_OpenFile(&h, path, MODE_READ)) return 0; Result r = h_fs_ReadFile(&got, h, 0, out, n - 1); h_fs_CloseFile(h); out[got] = 0; return !r; }

static void read_file(const char *p, char *out, size_t n) { FILE *f = fopen(p, "r"); size_t k = f ? fread(out, 1, n - 1, f) : 0; out[k] = 0; if (f) fclose(f); }
// As Smash writes its save: one range of an existing file, no new size (main+0x3723098)
static Result write_at(const char *path, int64_t off, const char *s) {
    uint64_t h; Result r = h_fs_OpenFile(&h, path, MODE_WRITE); if (r) return r;
    r = h_fs_WriteFile(h, off, s, strlen(s), NULL); h_fs_CloseFile(h); return r;
}
// What a waiting save has to leave alone (⑭), at every try: the committed file, and nothing half made beside the save
static const char *g_wait_file, *g_wait_want;
static int only_save(const char *own) {   // Smash's own folder beside the save holds the work directory and nothing else
    DIR *d = opendir(own); struct dirent *e; int n = 0, other = 0; while (d && (e = readdir(d))) if (*e->d_name != '.') { n++; other |= strcmp(e->d_name, "save"); }
    if (d) closedir(d); return n == 1 && !other;
}
static void wait_look(void) { if (!same(g_wait_file, g_wait_want) || !only_save(g_mnt[0].own)) g_wait_bad++; }
static void wait_end(void) { if (g_waits >= 3) _exit(42); }
static void wait_folder(void) { if (g_waits == 5) chmod(g_wait_file, 0755); }
static void wait_unmount(void) { h_fs_Unmount("save"); }
static int g_told_first, g_told_match, g_told_after;   // a disk that stays full: 25 minutes of a match, then 25 minutes of menus, five seconds a try
static void wait_long(void) {
    g_ahead += 5000000000ull; const int k = g_waits;
    if (k == 10) g_told_first = g_nfail; if (k == 300) { g_told_match = g_nfail; g_match = 0; } if (k == 302) g_told_after = g_nfail; if (k == 600) g_clone_err = 0;
}
static int put_there(const char *root, const char *want) {   // how many saves lie there under the name for those put in place by hand; want: only those that hold it
    int n = 0; DIR *d = opendir(root); struct dirent *e; char f[2300];
    while (d && (e = readdir(d))) if (strstr(e->d_name, "byhand (put there while playing 2")) { snprintf(f, sizeof f, "%s/%s/a", root, e->d_name); n += !want || same(f, want); }
    if (d) closedir(d); return n;
}
static int g_seen; static Result g_wrote;
static void wait_since(void) {   // a Commit is owed, and the game writes its next range: there is room from now on, but this is not to be published
    if (g_waits == 5) { g_clone_err = 0; g_wrote = write_at("save:/slot", 1, "9"); }
    if (g_waits > 5 && g_waits < 15 && same(g_wait_file, g_wait_want) && dm_fs_save_waiting()) g_seen++;
    if (g_waits == 15) { g_wrote |= write_at("save:/slot", 2, "8"); g_wrote |= h_fs_Commit("save"); g_seen += same(g_wait_file, "798E") && !dm_fs_save_waiting(); }
}
// While a Commit is owed the game makes one more call. One that changes nothing must not keep the owed save from being published; a real change must, until the next Commit
enum { STILL = 19, REAL = 11 };
static const char *const call_name[STILL + REAL] = {"a folder that is there already", "a file that is there already", "delete a file that is not there", "delete a folder as a file", "delete a folder that is not empty", "delete a folder that is not there",
    "rename onto a file that is there", "rename a file that is not there", "write no bytes", "set the size it has", "delete a folder with all in it that is not there", "empty an empty folder", "open for writing and close", "make a file of an impossible size",
    "set an impossible size", "write with a handle for reading", "a rename that is refused and undone", "delete a file in a locked folder", "empty a locked folder",
    "make a file", "make a folder", "delete a file", "delete an empty folder", "rename a file", "write a byte", "set another size", "delete a folder with all in it", "empty a folder", "empty a folder, in part", "write, in part"};
static int one_call(int k) {   // returns whether it answered as it should
    uint64_t h = 0; Result r = RES_OK; char in[1200]; snprintf(in, sizeof in, "%s/locked", g_mnt[0].dir);
    if (k == 8 || k == 9 || k == 12 || k == 14 || k == 24 || k == 25 || k == 29) { if (h_fs_OpenFile(&h, k == 24 ? "save:/x" : "save:/slot", MODE_WRITE)) return 0; }
    else if (k == 15 && h_fs_OpenFile(&h, "save:/slot", MODE_READ)) return 0;
    if (k == 17 || k == 18) chmod(in, 0555);
    if (k == 28) { snprintf(in, sizeof in, "%s/part/hold", g_mnt[0].dir); chmod(in, 0555); }
    switch (k) {
    case 0: r = h_fs_CreateDirectory("save:/d") != RES_PATH_EXISTS; break;
    case 1: r = h_fs_CreateFile("save:/slot", 0) != RES_PATH_EXISTS; break;
    case 2: r = h_fs_DeleteFile("save:/none") == RES_OK; break;
    case 3: r = h_fs_DeleteFile("save:/d") == RES_OK; break;
    case 4: r = h_fs_DeleteDir("save:/locked") == RES_OK; break;
    case 5: r = h_fs_DeleteDir("save:/none") == RES_OK; break;
    case 6: r = h_fs_RenameFile("save:/slot", "save:/x") != RES_PATH_EXISTS; break;
    case 7: r = h_fs_RenameFile("save:/none", "save:/y") == RES_OK; break;
    case 8: r = h_fs_WriteFile(h, 0, "", 0, NULL); break;
    case 9: r = h_fs_SetFileSize(h, 4); break;
    case 10: r = h_fs_DeleteDirRec("save:/none") == RES_OK; break;
    case 11: r = h_fs_CleanDirRec("save:/d"); break;
    case 13: r = h_fs_CreateFile("save:/n", -1) == RES_OK; break;
    case 14: r = h_fs_SetFileSize(h, -1) == RES_OK; break;
    case 15: r = h_fs_WriteFile(h, 0, "Z", 1, NULL) == RES_OK; break;
    case 16: setenv("DM_TEST_FS_FAILAT", "guestname", 1); r = h_fs_RenameFile("save:/slot", "save:/y") == RES_OK; setenv("DM_TEST_FS_FAILAT", "none", 1); dm_fs_test_fail("guestname"); unsetenv("DM_TEST_FS_FAILAT"); break;   // (counts anew the next time)
    case 17: r = h_fs_DeleteDirRec("save:/locked") == RES_OK; break;
    case 18: r = h_fs_CleanDirRec("save:/locked") == RES_OK; break;
    case 19: r = h_fs_CreateFile("save:/made", 1); break;
    case 20: r = h_fs_CreateDirectory("save:/madedir"); break;
    case 21: r = h_fs_DeleteFile("save:/x"); break;
    case 22: r = h_fs_DeleteDir("save:/d"); break;
    case 23: r = h_fs_RenameFile("save:/x", "save:/y"); break;
    case 24: r = h_fs_WriteFile(h, 0, "Y", 1, NULL); break;
    case 25: r = h_fs_SetFileSize(h, 5); break;
    case 26: r = h_fs_DeleteDirRec("save:/locked"); break;
    case 27: r = h_fs_CleanDirRec("save:/locked"); break;
    case 28: /* macOS lists some of its files before the folder that cannot be emptied */ r = h_fs_CleanDirRec("save:/part") == RES_OK; break;
    case 29: g_part = 1; g_fail_left = 1; g_fail_e = EFAULT; r = h_fs_WriteFile(h, 0, "QQ", 2, NULL) == RES_OK; break;
    }
    if (k == 17 || k == 18 || k == 28) chmod(in, 0755);
    if (h) h_fs_CloseFile(h);
    return r == RES_OK;
}
static int g_helped;
static void wait_help(void) { if (same(g_wait_file, g_wait_want) && dm_fs_save_waiting()) g_seen++; if (g_waits == 6) { g_helped = 1; g_wrote = h_fs_Commit("save"); } }   // not published by itself: the game's next Commit
static void wait_hopeless(void) { if (g_waits == 2) g_fail_e = EFAULT; }
static void *wait_writer(void *r) { *(Result *)r = write_at("save:/slot", 0, "FFFF"); return NULL; }
static void *wait_committer(void *r) { *(Result *)r = h_fs_Commit("save"); return NULL; }

// A stand-in for the SDK's own mount table: one RAM disk, and what the host asks of it (Unmount of an SDK-owned mount, GitHub issue #1012)
extern void *(*t_guest_sym)(const char *);
static int g_sdk_cache_mounted, g_sdk_asked, g_sdk_unmounts, g_sdk_no_is_mounted;
static int sdk_is_mounted(const char *name) { g_sdk_asked++; return g_sdk_cache_mounted && !strcmp(name, "cache"); }
static _Noreturn void as_the_sdk(void) { fprintf(stderr, "FAIL: a call the SDK would end the game for\n"); exit(1); }
static void sdk_unmount(const char *name) { g_sdk_unmounts++; if (!g_sdk_cache_mounted || strcmp(name, "cache")) as_the_sdk(); g_sdk_cache_mounted = 0; }   // as the SDK's: not mounted aborts
static void *sdk_sym(const char *name) {
    if (!strcmp(name, "_ZN2nn2fs9IsMountedEPKc")) return g_sdk_no_is_mounted ? NULL : (void *)sdk_is_mounted;
    if (!strcmp(name, "_ZN2nn2fs7UnmountEPKc")) return (void *)sdk_unmount;
    return NULL;
}
// A stand-in for an SDK-owned RAM disk with files, as Nintendo Switch Sports Resort's "vtapi": VoiceText/ holds vt/, and vt/vtpath.ini holds "ini". Each SDK file call is counted
#define VT_FILE ((uint64_t)0x7bbd001230)   // the SDK's handles: FileAccessor / DirectoryAccessor pointers
#define VT_DIR ((uint64_t)0x7bbd004560)
#define VT_INI "vtapi:/VoiceText/vt/vtpath.ini"
static int g_vt_calls, g_vt_closed, g_vt_dirs_closed, g_vt_mount_asks;
static int vt_is_mounted(const char *n) { g_vt_mount_asks++; return !strcmp(n, "vtapi"); }
static int vt_on(const char *p) { return !strncmp(p, "vtapi:", 6); }
static Result vt_entry_type(int32_t *out, const char *p) { g_vt_calls++; if (!strcmp(p, VT_INI)) { *out = ENT_FILE; return RES_OK; } if (!strcmp(p, "vtapi:/VoiceText")) { *out = ENT_DIR; return RES_OK; } return RES_PATH_NOT_FOUND; }
static Result vt_path(const char *p) { g_vt_calls++; return vt_on(p) ? RES_OK : RES_FAIL; }
static Result vt_create_file(const char *p, int64_t sz) { (void)sz; return vt_path(p); }
static Result vt_rename(const char *a, const char *b) { g_vt_calls++; return vt_on(a) && vt_on(b) ? RES_OK : RES_FAIL; }
static Result vt_open(uint64_t *out, const char *p, int mode) { (void)mode; g_vt_calls++; if (strcmp(p, VT_INI)) return RES_PATH_NOT_FOUND; *out = VT_FILE; return RES_OK; }
static Result vt_read(size_t *out, uint64_t h, int64_t off, void *buf, size_t sz) {
    g_vt_calls++; if (h != VT_FILE) as_the_sdk();   // the SDK's ReadFile takes its handle as a FileAccessor*: anything else would crash on hardware
    size_t k = off >= 3 ? 0 : (size_t)(3 - off) < sz ? (size_t)(3 - off) : sz; memcpy(buf, &"ini"[off], k); *out = k; return RES_OK;
}
static Result vt_write(uint64_t h, int64_t off, const void *buf, size_t sz, const void *opt) { (void)off; (void)buf; (void)sz; (void)opt; g_vt_calls++; return h == VT_FILE ? RES_OK : RES_FAIL; }
static Result vt_size(int64_t *out, uint64_t h) { g_vt_calls++; *out = 3; return h == VT_FILE ? RES_OK : RES_FAIL; }
static Result vt_set_size(uint64_t h, int64_t sz) { (void)sz; g_vt_calls++; return h == VT_FILE ? RES_OK : RES_FAIL; }
static Result vt_flush(uint64_t h) { g_vt_calls++; return h == VT_FILE ? RES_OK : RES_FAIL; }
static void vt_close(uint64_t h) { g_vt_calls++; if (h == VT_FILE) g_vt_closed++; }
static int vt_open_mode(uint64_t h) { g_vt_calls++; return h == VT_FILE ? (MODE_READ | MODE_WRITE) : 0; }
static Result vt_open_dir(uint64_t *out, const char *p, int mode) { (void)mode; g_vt_calls++; if (strcmp(p, "vtapi:/VoiceText")) return RES_PATH_NOT_FOUND; *out = VT_DIR; return RES_OK; }
static Result vt_read_dir(int64_t *n, DirectoryEntry *e, uint64_t h, int64_t max) { g_vt_calls++; if (h != VT_DIR || max < 1) as_the_sdk(); memset(e, 0, sizeof *e); strcpy(e->name, "vt"); e->type = ENT_DIR; *n = 1; return RES_OK; }
static Result vt_dir_count(int64_t *out, uint64_t h) { g_vt_calls++; if (h != VT_DIR) as_the_sdk(); *out = 1; return RES_OK; }
static void vt_close_dir(uint64_t h) { g_vt_calls++; if (h == VT_DIR) g_vt_dirs_closed++; }
static void *vt_sym(const char *name) {
    static const struct { const char *name; void *fn; } t[] = {
        { "_ZN2nn2fs9IsMountedEPKc", (void *)vt_is_mounted },
        { "_ZN2nn2fs12GetEntryTypeEPNS0_18DirectoryEntryTypeEPKc", (void *)vt_entry_type },
        { "_ZN2nn2fs15CreateDirectoryEPKc", (void *)vt_path },
        { "_ZN2nn2fs10CreateFileEPKcl", (void *)vt_create_file },
        { "_ZN2nn2fs10DeleteFileEPKc", (void *)vt_path },
        { "_ZN2nn2fs26DeleteDirectoryRecursivelyEPKc", (void *)vt_path },
        { "_ZN2nn2fs25CleanDirectoryRecursivelyEPKc", (void *)vt_path },
        { "_ZN2nn2fs15DeleteDirectoryEPKc", (void *)vt_path },
        { "_ZN2nn2fs10RenameFileEPKcS2_", (void *)vt_rename },
        { "_ZN2nn2fs15RenameDirectoryEPKcS2_", (void *)vt_rename },
        { "_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci", (void *)vt_open },
        { "_ZN2nn2fs8ReadFileEPmNS0_10FileHandleElPvm", (void *)vt_read },
        { "_ZN2nn2fs9WriteFileENS0_10FileHandleElPKvmRKNS0_11WriteOptionE", (void *)vt_write },
        { "_ZN2nn2fs11GetFileSizeEPlNS0_10FileHandleE", (void *)vt_size },
        { "_ZN2nn2fs11SetFileSizeENS0_10FileHandleEl", (void *)vt_set_size },
        { "_ZN2nn2fs9FlushFileENS0_10FileHandleE", (void *)vt_flush },
        { "_ZN2nn2fs9CloseFileENS0_10FileHandleE", (void *)vt_close },
        { "_ZN2nn2fs15GetFileOpenModeENS0_10FileHandleE", (void *)vt_open_mode },
        { "_ZN2nn2fs13OpenDirectoryEPNS0_15DirectoryHandleEPKci", (void *)vt_open_dir },
        { "_ZN2nn2fs13ReadDirectoryEPlPNS0_14DirectoryEntryENS0_15DirectoryHandleEl", (void *)vt_read_dir },
        { "_ZN2nn2fs22GetDirectoryEntryCountEPlNS0_15DirectoryHandleE", (void *)vt_dir_count },
        { "_ZN2nn2fs14CloseDirectoryENS0_15DirectoryHandleE", (void *)vt_close_dir },
    };
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) if (!strcmp(name, t[i].name)) return t[i].fn;
    return NULL;
}

int main(void) {
    char root[1024], save[1100], p[1200];
    const char *sp = getenv("TMPDIR"); snprintf(root, sizeof root, "%s/t_fs.XXXXXX", sp ? sp : "/private/tmp");
    if (!mkdtemp(root)) { perror("mkdtemp"); return 1; }
    {   // cache storage list: the <DM_TEMP>_cache<N> folders that exist when the list opens, in index order, a page at a time; a closed or foreign handle finds no list
        char temp[1100], c[1200]; snprintf(temp, sizeof temp, "%s/temp", root); setenv("DM_TEMP", temp, 1);
        uint64_t empty = 0; int count = -1; uint8_t rec[4 * 0x20];
        CHECK(h_fs_OpenCacheList(&empty) == RES_OK && h_fs_ReadCacheList(&count, rec, empty, 4) == RES_OK && count == 0, "cache list: none on a fresh run");
        h_fs_CloseCacheList(empty);
        for (int i = 0; i < 4; i++) { static const char *names[] = {"_cache8", "_cache2", "_cache300", "_cache65535"}; snprintf(c, sizeof c, "%s%s", temp, names[i]); mkdir(c, 0755); }
        snprintf(c, sizeof c, "%s_cache08", temp); mkdir(c, 0755);   // not a name cache_dir writes
        snprintf(c, sizeof c, "%s_cache65536", temp); mkdir(c, 0755);
        snprintf(c, sizeof c, "%s_cache9x", temp); mkdir(c, 0755);
        snprintf(c, sizeof c, "%s_cache5", temp); put(c, "a file");
        uint64_t l = 0; CHECK(h_fs_OpenCacheList(&l) == RES_OK && l, "cache list opens");
        snprintf(c, sizeof c, "%s_cache6", temp); mkdir(c, 0755);   // after the open: the next list's
        memset(rec, 0xff, sizeof rec);
        CHECK(h_fs_ReadCacheList(&count, rec, l, 3) == RES_OK && count == 3 && rec[0] == 2 && rec[0x20] == 8 && rec[0x40] == 0x2c && rec[0x41] == 1, "cache list: first page in index order");
        int zero = 1; for (int i = 4; i < 0x20; i++) zero &= !rec[i];
        CHECK(zero && !rec[1] && !rec[2] && !rec[3], "cache list: an entry is the index and zeroed reserved bytes");
        CHECK(h_fs_ReadCacheList(&count, rec, l, 3) == RES_OK && count == 1 && rec[0] == 0xff && rec[1] == 0xff, "cache list: second page, index 65535; nothing the open did not see");
        CHECK(h_fs_ReadCacheList(&count, rec, l, 3) == RES_OK && count == 0, "cache list: the end");
        uint64_t l2 = 0; CHECK(h_fs_OpenCacheList(&l2) == RES_OK && l2 != l && h_fs_ReadCacheList(&count, rec, l2, 4) == RES_OK && count == 4 && rec[0x40] == 8, "cache list: a new list sees the folder made since");
        h_fs_CloseCacheList(l); h_fs_CloseCacheList(l);
        CHECK(h_fs_ReadCacheList(&count, rec, l, 1) != RES_OK && count == 0, "cache list: a closed handle is no list");
        CHECK(h_fs_ReadCacheList(&count, rec, 0x7bbd001230ull, 1) != RES_OK, "cache list: a handle never opened is no list");
        h_fs_CloseCacheList(l2);
        uint64_t many[17]; int opened = 0; for (int i = 0; i < 17; i++) opened += h_fs_OpenCacheList(&many[i]) == RES_OK;
        CHECK(opened == 16, "cache list: 16 open at once, the 17th fails");
        for (int i = 0; i < 16; i++) h_fs_CloseCacheList(many[i]);
        CHECK(h_fs_OpenCacheList(&l) == RES_OK, "cache list: closed lists free their slots"); h_fs_CloseCacheList(l);
        unsetenv("DM_TEMP");
    }
    {   // fs::GetCacheStorageMax: the application's control data, DM_CONTROL_NACP else control.nacp beside the RomFS
        char ver[1100], rom[1200], control[1300]; snprintf(ver, sizeof ver, "%s/v65536", root); snprintf(rom, sizeof rom, "%s/RomFS", ver); mkdir(ver, 0755); mkdir(rom, 0755);
        snprintf(control, sizeof control, "%s/control.nacp", ver);
        unsetenv("DM_CONTROL_NACP"); setenv("DM_ROMFS", rom, 1);
        int index = -1; int64_t size = -1;
        CHECK(h_fs_CacheMax(&index, &size) != RES_OK && index == -1, "cache storage max: no control data is an error, not a guess");
        static uint8_t nacp[0x4000]; const uint64_t max = 1715470336; memcpy(nacp + 0x3180, &max, 8); nacp[0x3188] = 43;
        FILE *f = fopen(control, "wb"); fwrite(nacp, 1, sizeof nacp, f); fclose(f);
        CHECK(h_fs_CacheMax(&index, &size) == RES_OK && index == 43 && size == 1715470336, "cache storage max: control.nacp beside the RomFS folder");
        char slash[1300]; snprintf(slash, sizeof slash, "%s/", rom); setenv("DM_ROMFS", slash, 1); index = -1;
        CHECK(h_fs_CacheMax(&index, &size) == RES_OK && index == 43, "cache storage max: a RomFS path with a trailing slash");
        nacp[0x3188] = 7; nacp[0x3189] = 1; char other[1300]; snprintf(other, sizeof other, "%s/other.nacp", root);
        f = fopen(other, "wb"); fwrite(nacp, 1, sizeof nacp, f); fclose(f); setenv("DM_CONTROL_NACP", other, 1);
        CHECK(h_fs_CacheMax(&index, &size) == RES_OK && index == 0x107, "cache storage max: DM_CONTROL_NACP first, the index a u16");
        put(other, "short"); CHECK(h_fs_CacheMax(&index, &size) != RES_OK, "cache storage max: a short file is an error");
        unsetenv("DM_CONTROL_NACP");
        // fs::GetCacheStorageSize: the size the storage was created with; a folder without a record takes the control data's default (here none, then 50 MB / 1 MB); no storage is an error
        char temp[1100], c[1300]; snprintf(temp, sizeof temp, "%s/temp2", root); setenv("DM_TEMP", temp, 1);
        int64_t journal = -1; size = -1;
        CHECK(h_fs_CacheSize(&size, &journal, 3) == RES_TARGET_NOT_FOUND && size == -1, "cache storage size: no storage is ResultTargetNotFound");
        CHECK(h_fs_CreateCache(3, 54198272, 180224) == RES_OK && h_fs_CacheSize(&size, &journal, 3) == RES_OK && size == 54198272 && journal == 180224, "cache storage size: the size it was created with");
        CHECK(h_fs_CreateCache(3, 1 << 20, 1 << 20) == RES_OK && h_fs_CacheSize(&size, &journal, 3) == RES_OK && size == 54198272, "cache storage size: creating it again keeps its size");
        uint64_t l = 0; int count = -1; uint8_t rec[2 * 0x20];
        CHECK(h_fs_OpenCacheList(&l) == RES_OK && h_fs_ReadCacheList(&count, rec, l, 2) == RES_OK && count == 1 && rec[0] == 3, "cache storage size: the list skips the record beside the folder");
        h_fs_CloseCacheList(l);
        CHECK(h_fs_DeleteCache(3) == RES_OK && h_fs_CacheSize(&size, &journal, 3) == RES_TARGET_NOT_FOUND, "cache storage size: deleting removes the storage");
        snprintf(c, sizeof c, "%s_cache3.size", temp); CHECK(access(c, F_OK), "cache storage size: deleting removes the record");
        CHECK(h_fs_MountCache("cachet", 4) == RES_OK && h_fs_CacheSize(&size, &journal, 4) == RES_OK && size == 256 << 20 && journal == 256 << 20, "cache storage size: no record, no default: 256 MB");
        const int64_t def[2] = {50 << 20, 1 << 20}; memcpy(nacp + 0x3170, def, sizeof def);
        f = fopen(control, "wb"); fwrite(nacp, 1, sizeof nacp, f); fclose(f); setenv("DM_ROMFS", rom, 1);
        CHECK(h_fs_CacheSize(&size, &journal, 4) == RES_OK && size == 50 << 20 && journal == 1 << 20, "cache storage size: no record: the control data's default");
        {   // one mount name for the cache storages in turn, unmounted in between (Taiko no Tatsujin: Rhythm Festival mounts index 1, unmounts, mounts index 2, all as "MyIndexCache")
            char got[16], f1[1300], f2[1300]; int before = g_nmnt;
            snprintf(c, sizeof c, "%s_cache11", temp); mkdir(c, 0755); snprintf(f1, sizeof f1, "%s/song", c); put(f1, "one");
            snprintf(c, sizeof c, "%s_cache12", temp); mkdir(c, 0755); snprintf(f2, sizeof f2, "%s/song", c); put(f2, "two");
            CHECK(h_fs_MountCache("MyCache", 11) == RES_OK && read_fs("MyCache:/song", got, sizeof got) && !strcmp(got, "one"), "cache storage mount: the first index under a name");
            CHECK(h_fs_MountCache("MyCache", 12) == RES_PATH_EXISTS && read_fs("MyCache:/song", got, sizeof got) && !strcmp(got, "one"), "cache storage mount: another index under a name still in use is refused, as on Horizon");
            h_fs_Unmount("MyCache"); CHECK(!h_fs_IsMounted("MyCache"), "cache storage mount: Unmount releases the name");
            CHECK(h_fs_MountCache("MyCache", 12) == RES_OK && read_fs("MyCache:/song", got, sizeof got) && !strcmp(got, "two"), "cache storage mount: the next index under that name shows its own files (got %s)", got);
            h_fs_Unmount("MyCache");
            CHECK(h_fs_MountCache("MyCache", 11) == RES_OK && read_fs("MyCache:/song", got, sizeof got) && !strcmp(got, "one") && g_nmnt == before + 2,
                  "cache storage mount: the first index again takes its entry back (%d entries for two storages)", g_nmnt - before);
            CHECK(h_fs_MountCache("MyCache", 11) == RES_OK, "cache storage mount: the same index again under a name in use is harmless");
            h_fs_Unmount("MyCache"); h_fs_Unmount("MyCache");   // an unmount of a name not mounted is a no-op
            CHECK(h_fs_MountCache("MyCache", 12) == RES_OK && read_fs("MyCache:/song", got, sizeof got) && !strcmp(got, "two"), "cache storage mount: and the second");
            h_fs_Unmount("MyCache");
            snprintf(c, sizeof c, "%s_cache13", temp); mkdir(c, 0755);
            CHECK(mount("PermCache", c, 0) == RES_OK && h_fs_MountCache("PermCache", 13) == RES_OK, "cache storage mount: repeating a permanent mount of the same folder succeeds");
            h_fs_Unmount("PermCache");
            CHECK(h_fs_IsMounted("PermCache"), "cache storage mount: repeating a permanent mount does not make it releasable");
        }
        unsetenv("DM_TEMP"); unsetenv("DM_ROMFS");
    }
    {   // fs::GetSaveDataSize, GetDeviceSaveDataSize, GetSaveDataSizeMax, ExtendSaveData, ExtendDeviceSaveData
        char sroot[1100], sdir[1200], nacp_path[1200], rec[1300], tmp[1300];
        snprintf(sroot, sizeof sroot, "%s/savesize", root); mkdir(sroot, 0755);
        snprintf(sdir, sizeof sdir, "%s/save", sroot);
        snprintf(nacp_path, sizeof nacp_path, "%s/control.nacp", sroot);
        const uint64_t uid1[2] = {DM_UID0, DM_UID1}, uid2[2] = {DM_UID0 + 1, DM_UID1}, bad_uid[2] = {0x1234, 0x5678};
        int64_t size = -1, journal = -1;
        setenv("DM_SAVE", sdir, 1); setenv("DM_CONTROL_NACP", nacp_path, 1);
        // No control.nacp and no record: fallback is 512 MB data + 256 MB journal (size > journal)
        CHECK(h_fs_SaveSize(&size, &journal, uid1) == RES_OK && size == ((int64_t)512 << 20) && journal == ((int64_t)256 << 20), "save size: fallback without control.nacp or record is 512 MB / 256 MB");
        size = journal = -1;
        CHECK(h_fs_DeviceSaveSize(&size, &journal) == RES_OK && size == ((int64_t)512 << 20) && journal == ((int64_t)256 << 20), "device save size: fallback without control.nacp or record is 512 MB / 256 MB");
        size = journal = -1;
        CHECK(h_fs_SaveSizeMax(&size, &journal) == RES_OK && size == ((int64_t)512 << 20) && journal == ((int64_t)256 << 20), "save size max: fallback without control.nacp is 512 MB / 256 MB");
        // Without control.nacp, ExtendSaveData and ExtendDeviceSaveData enforce the same 512 MB / 256 MB fallback max
        snprintf(rec, sizeof rec, "%s.size", sdir);
        CHECK(h_fs_ExtendSave(uid1, (int64_t)1024 << 20, (int64_t)256 << 20) == RES_EXT_SIZE_TOO_LARGE && access(rec, F_OK) != 0,
              "extend save: rejects 1024 MiB above fallback max when control.nacp is absent");
        CHECK(h_fs_ExtendSave(uid1, (int64_t)512 << 20, (int64_t)512 << 20) == RES_EXT_SIZE_TOO_LARGE && access(rec, F_OK) != 0,
              "extend save: rejects 512 MiB journal above fallback max when control.nacp is absent");
        CHECK(h_fs_ExtendSave(uid1, (int64_t)512 << 20, (int64_t)256 << 20) == RES_OK && access(rec, F_OK) != 0,
              "extend save: no-op at fallback limit succeeds without writing a record");
        CHECK(h_fs_ExtendDeviceSave((int64_t)1024 << 20, (int64_t)256 << 20) == RES_EXT_SIZE_TOO_LARGE && h_fs_ExtendDeviceSave((int64_t)512 << 20, (int64_t)512 << 20) == RES_EXT_SIZE_TOO_LARGE,
              "extend device save: rejects requests above fallback max when control.nacp is absent");
        // Grandfathering pre-existing oversized records when control.nacp is absent: GetSaveDataSizeMax stays title-level (512/256),
        // existing oversized capacity stays readable and usable as monotonic no-ops, non-oversized dimensions can still grow up to max,
        // and new growth above max (on this user or another user) is rejected.
        {
            char u2rec[1300], drec[1300];
            const uint64_t uid3[2] = {DM_UID0 + 2, DM_UID1};
            CHECK(dm_account_create_user(1) == 0 && dm_account_create_user(2) == 0, "save size: register users 2 and 3 for grandfathering");
            snprintf(u2rec, sizeof u2rec, "%s_user2.size", sdir);
            snprintf(drec, sizeof drec, "%s_device.size", sdir);
            put(rec, "1073741824 536870912\n");   // 1024 MiB / 512 MiB
            put(u2rec, "1073741824 134217728\n"); // 1024 MiB / 128 MiB (data oversized, journal below 256 MiB max)
            put(drec, "1073741824 536870912\n");  // 1024 MiB / 512 MiB device
            CHECK(h_fs_SaveSizeMax(&size, &journal) == RES_OK && size == ((int64_t)512 << 20) && journal == ((int64_t)256 << 20),
                  "save size max: stays title-level 512 MB / 256 MB even with grandfathered oversized records");
            CHECK(h_fs_SaveSize(&size, &journal, uid1) == RES_OK && size == ((int64_t)1024 << 20) && journal == ((int64_t)512 << 20),
                  "save size: pre-existing oversized account record stays readable (1024 MiB / 512 MiB)");
            CHECK(h_fs_ExtendSave(uid1, (int64_t)1024 << 20, (int64_t)512 << 20) == RES_OK && h_fs_ExtendSave(uid1, (int64_t)600 << 20, (int64_t)256 << 20) == RES_OK,
                  "extend save: requests within grandfathered capacity remain monotonic no-ops");
            CHECK(h_fs_ExtendSave(uid1, (int64_t)1200 << 20, (int64_t)512 << 20) == RES_EXT_SIZE_TOO_LARGE && h_fs_ExtendSave(uid1, (int64_t)1024 << 20, (int64_t)576 << 20) == RES_EXT_SIZE_TOO_LARGE,
                  "extend save: further growth past grandfathered record above max is rejected");
            CHECK(h_fs_ExtendSave(uid2, (int64_t)1024 << 20, (int64_t)256 << 20) == RES_OK && h_fs_SaveSize(&size, &journal, uid2) == RES_OK &&
                  size == ((int64_t)1024 << 20) && journal == ((int64_t)256 << 20),
                  "extend save: under-limit journal can still grow to policy max while preserving grandfathered data size");
            CHECK(h_fs_ExtendSave(uid2, (int64_t)1024 << 20, (int64_t)288 << 20) == RES_EXT_SIZE_TOO_LARGE,
                  "extend save: growing journal above policy max on grandfathered record is rejected");
            CHECK(h_fs_ExtendSave(uid3, (int64_t)1024 << 20, (int64_t)256 << 20) == RES_EXT_SIZE_TOO_LARGE,
                  "extend save: another user without an oversized record is bounded by reported 512 MiB max");
            CHECK(h_fs_DeviceSaveSize(&size, &journal) == RES_OK && size == ((int64_t)1024 << 20) && journal == ((int64_t)512 << 20) &&
                  h_fs_ExtendDeviceSave((int64_t)1024 << 20, (int64_t)512 << 20) == RES_OK && h_fs_ExtendDeviceSave((int64_t)1200 << 20, (int64_t)512 << 20) == RES_EXT_SIZE_TOO_LARGE,
                  "extend device save: grandfathers existing oversized record and rejects further growth above fallback max");
            unlink(rec); unlink(u2rec); unlink(drec);
        }
        // Unknown or NULL UID is rejected as TargetNotFound without touching outputs
        size = journal = -1;
        CHECK(h_fs_SaveSize(&size, &journal, bad_uid) == RES_TARGET_NOT_FOUND && size == -1 && journal == -1, "save size: unknown UID returns TargetNotFound");
        CHECK(h_fs_SaveSize(&size, &journal, NULL) == RES_TARGET_NOT_FOUND && size == -1 && journal == -1, "save size: NULL UID returns TargetNotFound");
        CHECK(h_fs_ExtendSave(bad_uid, 64 << 20, 4 << 20) == RES_TARGET_NOT_FOUND && h_fs_ExtendSave(NULL, 64 << 20, 4 << 20) == RES_TARGET_NOT_FOUND, "extend save: unknown or NULL UID returns TargetNotFound");
        // Short/corrupt control.nacp falls back cleanly
        put(nacp_path, "short");
        CHECK(h_fs_SaveSize(&size, &journal, uid1) == RES_OK && size == ((int64_t)512 << 20) && journal == ((int64_t)256 << 20), "save size: short control.nacp falls back to 512 MB / 256 MB");
        // control.nacp with account (62 MB / 1 MB) and device (32 MB / 2 MB), no separate max
        static uint8_t snacp[0x4000]; memset(snacp, 0, sizeof snacp);
        const int64_t acc[2] = {62 << 20, 1 << 20}, dev[2] = {32 << 20, 2 << 20};
        memcpy(snacp + 0x3080, acc, sizeof acc); memcpy(snacp + 0x3090, dev, sizeof dev);
        FILE *f = fopen(nacp_path, "wb"); fwrite(snacp, 1, sizeof snacp, f); fclose(f);
        CHECK(h_fs_SaveSize(&size, &journal, uid1) == RES_OK && size == (62 << 20) && journal == (1 << 20), "save size: reads UserAccountSaveDataSize/JournalSize from control.nacp");
        CHECK(h_fs_DeviceSaveSize(&size, &journal) == RES_OK && size == (32 << 20) && journal == (2 << 20), "device save size: reads DeviceSaveDataSize/JournalSize from control.nacp");
        CHECK(h_fs_SaveSizeMax(&size, &journal) == RES_OK && size == (62 << 20) && journal == (1 << 20), "save size max: falls back to base NACP account size when max is 0");
        // Without a separate NACP max, extending above base returns ResultExtensionSizeTooLarge; a no-op within base succeeds without writing a record
        snprintf(rec, sizeof rec, "%s.size", sdir);
        CHECK(h_fs_ExtendSave(uid1, 64 << 20, 1 << 20) == RES_EXT_SIZE_TOO_LARGE && access(rec, F_OK) != 0, "extend save: rejects growth past base when NACP max is 0");
        CHECK(h_fs_ExtendDeviceSave(48 << 20, 2 << 20) == RES_EXT_SIZE_TOO_LARGE, "extend device save: rejects growth past base when NACP device max is 0");
        CHECK(h_fs_ExtendSave(uid1, 62 << 20, 1 << 20) == RES_OK && access(rec, F_OK) != 0, "extend save: no-op within base succeeds without writing a record");
        // Partial NACP max (journal max 0 < base journal 1 MB) never reports max below base
        const int64_t partial_mx[2] = {128 << 20, 0}; memcpy(snacp + 0x3148, partial_mx, sizeof partial_mx);
        f = fopen(nacp_path, "wb"); fwrite(snacp, 1, sizeof snacp, f); fclose(f);
        CHECK(h_fs_SaveSizeMax(&size, &journal) == RES_OK && size == (128 << 20) && journal == (1 << 20), "save size max: clamps partial NACP max journal >= base journal");
        // control.nacp with explicit account max (128 MB / 8 MB) and device max (64 MB / 4 MB)
        const int64_t mx[2] = {128 << 20, 8 << 20}, dmx[2] = {64 << 20, 4 << 20};
        memcpy(snacp + 0x3148, mx, sizeof mx); memcpy(snacp + 0x3158, dmx, sizeof dmx);
        f = fopen(nacp_path, "wb"); fwrite(snacp, 1, sizeof snacp, f); fclose(f);
        CHECK(h_fs_SaveSizeMax(&size, &journal) == RES_OK && size == (128 << 20) && journal == (8 << 20), "save size max: reads UserAccountSaveDataSizeMax/JournalSizeMax from control.nacp");
        // Negative arguments, over-max requests, and unaligned growing sizes are rejected without writing a record
        CHECK(h_fs_ExtendSave(uid1, -1, 0) == RES_INVALID_SIZE && h_fs_ExtendSave(uid1, 64 << 20, -1) == RES_INVALID_SIZE, "extend save: rejects negative size or journal with ResultInvalidSize");
        CHECK(h_fs_ExtendDeviceSave(-1, 0) == RES_INVALID_SIZE && h_fs_ExtendDeviceSave(48 << 20, -1) == RES_INVALID_SIZE, "extend device save: rejects negative size or journal with ResultInvalidSize");
        CHECK(h_fs_ExtendSave(uid1, 129 << 20, 4 << 20) == RES_EXT_SIZE_TOO_LARGE && h_fs_ExtendSave(uid1, 96 << 20, 9 << 20) == RES_EXT_SIZE_TOO_LARGE, "extend save: rejects requests above NACP max");
        CHECK(h_fs_ExtendDeviceSave(65 << 20, 4 << 20) == RES_EXT_SIZE_TOO_LARGE && h_fs_ExtendDeviceSave(48 << 20, 5 << 20) == RES_EXT_SIZE_TOO_LARGE, "extend device save: rejects requests above NACP device max");
        CHECK(h_fs_ExtendSave(uid1, (96 << 20) + 1, 4 << 20) == RES_EXT_SIZE_INVALID && h_fs_ExtendSave(uid1, 96 << 20, (4 << 20) + 1) == RES_EXT_SIZE_INVALID, "extend save: rejects unaligned growth with ResultExtensionSizeInvalid");
        CHECK(access(rec, F_OK) != 0, "extend save: rejected requests write no record");
        // ExtendSaveData persists beside DM_SAVE and grows monotonically per dimension (never shrinks)
        CHECK(h_fs_ExtendSave(uid1, 96 << 20, 4 << 20) == RES_OK && h_fs_SaveSize(&size, &journal, uid1) == RES_OK && size == (96 << 20) && journal == (4 << 20), "extend save: subsequent GetSaveDataSize returns extended size");
        CHECK(!access(rec, F_OK), "extend save: record sits beside DM_SAVE");
        CHECK(h_fs_ExtendSave(uid1, 112 << 20, 0) == RES_OK && h_fs_SaveSize(&size, &journal, uid1) == RES_OK && size == (112 << 20) && journal == (4 << 20), "extend save: journal 0 grows data while preserving current journal");
        CHECK(h_fs_ExtendSave(uid1, 0, 8 << 20) == RES_OK && h_fs_SaveSize(&size, &journal, uid1) == RES_OK && size == (112 << 20) && journal == (8 << 20), "extend save: size 0 grows journal while preserving current data size");
        CHECK(h_fs_ExtendSave(uid1, 80 << 20, 2 << 20) == RES_OK && h_fs_ExtendSave(uid1, (80 << 20) + 1, (2 << 20) + 1) == RES_OK && h_fs_SaveSize(&size, &journal, uid1) == RES_OK && size == (112 << 20) && journal == (8 << 20), "extend save: smaller sizes are monotonic no-ops and never shrink");
        // Device save has its own record, isolated from account save
        CHECK(h_fs_DeviceSaveSize(&size, &journal) == RES_OK && size == (32 << 20) && journal == (2 << 20), "device save size: unaffected by account ExtendSaveData");
        CHECK(h_fs_ExtendDeviceSave(48 << 20, 4 << 20) == RES_OK && h_fs_DeviceSaveSize(&size, &journal) == RES_OK && size == (48 << 20) && journal == (4 << 20), "extend device save: recorded independently");
        CHECK(h_fs_SaveSize(&size, &journal, uid1) == RES_OK && size == (112 << 20) && journal == (8 << 20), "account save size: unaffected by ExtendDeviceSaveData");
        // Additional account user keeps its own record
        CHECK(h_fs_SaveSize(&size, &journal, uid2) == RES_OK && size == (62 << 20) && journal == (1 << 20), "save size: user 2 reads control.nacp before its own extend");
        CHECK(h_fs_ExtendSave(uid2, 80 << 20, 2 << 20) == RES_OK && h_fs_SaveSize(&size, &journal, uid2) == RES_OK && size == (80 << 20) && journal == (2 << 20), "extend save: user 2 gets its own record");
        CHECK(h_fs_SaveSize(&size, &journal, uid1) == RES_OK && size == (112 << 20) && journal == (8 << 20), "extend save: user 1 record is untouched by user 2");
        // Persistence failures return failure instead of RES_OK
        char bad_save[1200];
        snprintf(bad_save, sizeof bad_save, "%s/missing_dir/save", sroot);
        setenv("DM_SAVE", bad_save, 1);
        CHECK(h_fs_ExtendSave(uid1, 96 << 20, 4 << 20) == RES_FAIL, "extend save: returns failure when parent directory does not exist");
        char blk_save[1200]; struct stat rst;
        snprintf(blk_save, sizeof blk_save, "%s/blocked", sroot);
        snprintf(rec, sizeof rec, "%s.size", blk_save); mkdir(rec, 0755);   // a folder lies where the record goes
        setenv("DM_SAVE", blk_save, 1);
        CHECK(h_fs_ExtendSave(uid1, 96 << 20, 4 << 20) == RES_OK && h_fs_SaveSize(&size, &journal, uid1) == RES_OK && size == (96 << 20) && !lstat(rec, &rst) && S_ISREG(rst.st_mode), "extend save: the size is recorded there, and the folder is put aside");
        unlink(rec);
        setenv("DM_SAVE", sdir, 1);
        // NULL output pointers and unset DM_SAVE
        CHECK(h_fs_SaveSize(&size, NULL, uid1) == RES_OK && h_fs_SaveSize(NULL, &journal, uid1) == RES_OK && h_fs_DeviceSaveSize(NULL, NULL) == RES_OK && h_fs_SaveSizeMax(NULL, NULL) == RES_OK, "save size: NULL output pointers are accepted");
        unsetenv("DM_SAVE");
        CHECK(h_fs_SaveSize(&size, &journal, uid1) == RES_OK && size == (62 << 20) && journal == (1 << 20), "save size: reads control.nacp cleanly when DM_SAVE is unset");
        CHECK(h_fs_ExtendSave(uid1, 64 << 20, 1 << 20) == RES_FAIL && h_fs_ExtendDeviceSave(48 << 20, 4 << 20) == RES_FAIL, "extend save: fails when DM_SAVE is unset instead of returning RES_OK");
        unsetenv("DM_CONTROL_NACP");
    }
    char rom[1100], overlay[1100], rdata[1200], odata[1200], fn[1300], got[64];
    snprintf(rom, sizeof rom, "%s/rom", root); snprintf(overlay, sizeof overlay, "%s/overlay", root); snprintf(rdata, sizeof rdata, "%s/data", rom); snprintf(odata, sizeof odata, "%s/data", overlay);
    mkdir(rom, 0755); mkdir(overlay, 0755); mkdir(rdata, 0755); mkdir(odata, 0755);
    snprintf(fn, sizeof fn, "%s/same", rdata); put(fn, "base"); snprintf(fn, sizeof fn, "%s/same", odata); put(fn, "overlay"); snprintf(fn, sizeof fn, "%s/base", rdata); put(fn, "only-base"); snprintf(fn, sizeof fn, "%s/over", odata); put(fn, "only-overlay");
    setenv("DM_ROMFS", rom, 1); setenv("DM_ROMFS_OVERLAY", overlay, 1); CHECK(h_fs_MountRom("rom", NULL, 0) == RES_OK, "mount RomFS with two layers (base + overlay)");
    size_t rom_cache = 0; CHECK(h_fs_QueryRomCacheIdx(&rom_cache, 0) == RES_OK && rom_cache == 0x1000, "SDK 19: the cache size overload with a program index");
    CHECK(h_fs_MountRomIdx("rom2", 0, NULL, 0) == RES_OK && read_fs("rom2:/data/base", got, sizeof got) && !strcmp(got, "only-base"), "SDK 19: MountRom with a program index mounts the RomFS");
    CHECK(read_fs("rom:/data/same", got, sizeof got) && !strcmp(got, "overlay"), "the overlay file wins"); CHECK(read_fs("rom:/data/base", got, sizeof got) && !strcmp(got, "only-base"), "falls back to the base when the overlay lacks the file");
    uint64_t rh; CHECK(h_fs_OpenFile(&rh, "rom:/data/same", MODE_WRITE) == RES_FAIL, "the two-layer mount refuses writes");
    CHECK(read_fs("rom:\\data\\over", got, sizeof got) && !strcmp(got, "only-overlay") && read_fs("rom:\\data\\base", got, sizeof got) && !strcmp(got, "only-base"), "backslashes separate as slashes do, in both layers");
    CHECK(h_fs_OpenFile(&rh, "rom:/data/base", MODE_READ) == RES_OK && rh && !(rh & 15), "a folder file's handle is 16-byte aligned, as a Horizon FileAccessor pointer is (%#llx)", (unsigned long long)rh); h_fs_CloseFile(rh);
    g_nmnt = 0;
    unsetenv("DM_ROMFS_OVERLAY");
    {   // game files that are neither a folder nor a file (a stale path, a fifo) stop the rom mount with a FATAL line, in a child that ends its abort with exit code 97: no end of this test, and no crash report
        char gone[1200], fifo[1200], out[1200]; snprintf(gone, sizeof gone, "%s/RomFS", root); snprintf(fifo, sizeof fifo, "%s/fifo", root); snprintf(out, sizeof out, "%s/fatal.txt", root);
        mkfifo(fifo, 0644);
        const char *paths[2] = {gone, fifo};
        for (int i = 0; i < 2; i++) {
            fflush(NULL); pid_t pid = fork();
            if (!pid) { signal(SIGABRT, abort_exit); freopen(out, "w", stderr); setenv("DM_ROMFS", paths[i], 1); h_fs_MountRom("rom", NULL, 0); _exit(0); }
            int st = 0; waitpid(pid, &st, 0);
            char line[512] = {0}; FILE *f = fopen(out, "r"); if (f) { fread(line, 1, sizeof line - 1, f); fclose(f); }
            CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 97 && strstr(line, "FATAL the game files") && strstr(line, paths[i]), "%s game files stop the rom mount", i ? "a fifo as the" : "missing");
        }
    }

    printf("RomFS image\n");   // written by hand in romfs_image.py's layout: /data/a = "hello", /data/b empty directory, /data/c = "xy"
    {   uint8_t img[32 + 7 + 5 * 24 + 7] = {0}; uint64_t hd[3] = {39, 5 * 24 + 7, 5};
        img_ent e[5] = {{1, 1, 0, 0, 0, 0}, {2, 3, 0, 4, 0, 0}, {32, 5, 4, 1, 1, 0}, {5, 0, 5, 1, 0, 0}, {37, 2, 6, 1, 1, 0}};
        memcpy(img, "DMROMFS1", 8); memcpy(img + 8, hd, sizeof hd); memcpy(img + 32, "helloxy", 7); memcpy(img + 39, e, sizeof e); memcpy(img + 39 + sizeof e, "dataabc", 7);
        char ip[1100]; snprintf(ip, sizeof ip, "%s/rom.img", root); FILE *f = fopen(ip, "wb"); fwrite(img, 1, sizeof img, f); fclose(f);
        setenv("DM_ROMFS", ip, 1); unsetenv("DM_ROMFS_OVERLAY"); CHECK(h_fs_MountRom("rom", NULL, 0) == RES_OK, "mount the image");
        {   // DM_FSLOG names a file read from the image by the path it was opened with (it printed "?"), and starts at the first open even when that is an image entry
            char lp[1100], line[256]; snprintf(lp, sizeof lp, "%s/fslog.tsv", root);
            if (g_fslog) fclose(g_fslog);
            g_fslog = NULL; g_fslog_ready = 0; setenv("DM_FSLOG", lp, 1);
            CHECK(read_fs("rom:/data/c", got, sizeof got) && read_fs("rom:/data/a", got, sizeof got) && read_fs("rom:\\data\\c", got, sizeof got), "three image reads with DM_FSLOG");
            if (g_fslog) fclose(g_fslog);
            g_fslog = NULL; unsetenv("DM_FSLOG");
            const char *want[] = {"\trom:/data/c\t0\t2\t", "\trom:/data/a\t0\t5\t", "\trom:\\data\\c\t0\t2\t"}; int lines = 0, ok = 1;
            FILE *lf = fopen(lp, "r");
            while (lf && fgets(line, sizeof line, lf)) { ok &= lines < 3 && strstr(line, want[lines]) != NULL; lines++; }
            if (lf) fclose(lf);
            CHECK(lf && lines == 3 && ok, "the log has the three reads, each under the path it was opened by (%d lines)", lines);
            for (uint64_t k = 0; g_imgpath[0] && k < g_mnt[0].img->n; k++) free(g_imgpath[0][k]);
            free(g_imgpath[0]); g_imgpath[0] = NULL;   // the tests reuse mount slot 0 for other images
        }
        CHECK(read_fs("rom:/data/a", got, sizeof got) && !strcmp(got, "hello"), "reads a file"); CHECK(read_fs("rom:/data/../data/c", got, sizeof got) && !strcmp(got, "xy"), "reads the next file, through ..");
        uint64_t h; size_t n = 0; int64_t sz = 0; char b[16] = {0};
        CHECK(h_fs_OpenFile(&h, "rom:/data/a", MODE_READ) == RES_OK && h_fs_ReadFile(&n, h, 3, b, 10) == RES_OK && n == 2 && !memcmp(b, "lo", 2), "a read stops at the end of the file (got %zu)", n);
        CHECK(h_fs_GetFileSize(&sz, h) == RES_OK && sz == 5 && h_fs_GetFileOpenMode(h) == MODE_READ, "size 5, open for reading");
        // the overloads without a bytes-read output must read in full: a short read is a failure, with or without read options
        { const uint32_t opt = 0; memset(b, 0, sizeof b);
          CHECK(h_fs_ReadFileExact(h, 1, b, 4) == RES_OK && !memcmp(b, "ello", 4) && h_fs_ReadFileExactOpt(h, 0, b, 5, &opt) == RES_OK && !memcmp(b, "hello", 5), "full reads without a byte count succeed");
          CHECK(h_fs_ReadFileExact(h, 3, b, 10) != RES_OK && h_fs_ReadFileExactOpt(h, 3, b, 10, &opt) != RES_OK, "short reads without a byte count fail"); }
        h_fs_CloseFile(h);
        // entry 4: its index has low bits set, which Metroid Prime 4's file device masks off (handle & ~7) as it may of a Horizon pointer
        CHECK(h_fs_OpenFile(&h, "rom:/data/c", MODE_READ) == RES_OK && !(h & 15) && h_fs_ReadFile(&n, h & ~7ull, 0, b, 10) == RES_OK && n == 2 && !memcmp(b, "xy", 2), "entry 4 still reads after its handle's low bits are masked off (%#llx)", (unsigned long long)h);
        CHECK(h_fs_GetFileSize(&sz, h & ~7ull) == RES_OK && sz == 2, "and is 2 bytes"); h_fs_CloseFile(h & ~7ull);
        CHECK(read_fs("rom:\\data\\c", got, sizeof got) && !strcmp(got, "xy") && read_fs("rom:\\data\\..\\data\\a", got, sizeof got) && !strcmp(got, "hello"), "backslash paths, also through ..");
        CHECK(h_fs_OpenFile(&h, "rom:/data/x", MODE_READ) == RES_PATH_NOT_FOUND, "a missing file is not found");
        CHECK(h_fs_OpenFile(&h, "rom:/data/A", MODE_READ) == RES_PATH_NOT_FOUND, "names are case-sensitive");
        CHECK(h_fs_OpenFile(&h, "rom:/data/b", MODE_READ) == RES_PATH_NOT_FOUND, "a directory does not open as a file");
        CHECK(h_fs_OpenFile(&h, "rom:/data/a", MODE_WRITE) == RES_FAIL && h_fs_CreateFile("rom:/data/a", 1) == RES_PATH_EXISTS, "refuses writes; create answers \"exists\"");
        int32_t t = -1; CHECK(h_fs_GetEntryType(&t, "rom:/data/b") == RES_OK && t == ENT_DIR && h_fs_GetEntryType(&t, "rom:/data/c") == RES_OK && t == ENT_FILE, "entry types");
        DirectoryEntry de[4]; int64_t cnt = 0;
        CHECK(h_fs_OpenDirectory(&h, "rom:/data", DIRMODE_DIR | DIRMODE_FILE) == RES_OK && h_fs_DirCount(&cnt, h) == RES_OK && cnt == 3, "a directory of 3 entries (%lld)", (long long)cnt);
        CHECK(h_fs_ReadDirectory(&cnt, de, h, 4) == RES_OK && cnt == 3 && !strcmp(de[0].name, "a") && de[0].size == 5 && de[1].type == ENT_DIR && !strcmp(de[2].name, "c"), "lists a, b, c"); h_fs_CloseDirectory(h);
        CHECK(h_fs_OpenDirectory(&h, "rom:/", DIRMODE_FILE) == RES_OK && h_fs_ReadDirectory(&cnt, de, h, 4) == RES_OK && cnt == 0, "the file filter hides directories"); h_fs_CloseDirectory(h);
        CHECK(h_fs_OpenDirectory(&h, "rom:/data/b", DIRMODE_DIR | DIRMODE_FILE) == RES_OK && h_fs_DirCount(&cnt, h) == RES_OK && cnt == 0, "an empty directory"); h_fs_CloseDirectory(h);
        {   // image directory handle streams via cursor without a snapshot: batched filtered reads, zeroed padding, and DirCount leaves cursor untouched
            CHECK(h_fs_OpenDirectory(&h, "rom:/data", DIRMODE_FILE) == RES_OK && !((dirh_t *)h)->snap && ((dirh_t *)h)->img, "image directory opens with a cursor and no snapshot");
            memset(de, 0xaa, sizeof de);
            CHECK(h_fs_ReadDirectory(&cnt, de, h, 0) == RES_OK && cnt == 0, "a 0-entry read returns 0 and leaves the cursor at the start");
            CHECK(h_fs_ReadDirectory(&cnt, de, h, 1) == RES_OK && cnt == 1 && !strcmp(de[0].name, "a") && de[0].type == ENT_FILE && de[0].size == 5, "first filtered 1-entry batch returns a");
            int zero = 1; for (size_t i = 2; i < sizeof de[0].name; i++) zero &= !de[0].name[i];
            for (size_t i = 0; i < sizeof de[0].pad0; i++) zero &= !de[0].pad0[i];
            for (size_t i = 0; i < sizeof de[0].pad1; i++) zero &= !de[0].pad1[i];
            CHECK(zero, "DirectoryEntry padding and name tail are zeroed");
            CHECK(h_fs_DirCount(&cnt, h) == RES_OK && cnt == 2, "DirCount counts filtered files (2) mid-read");
            CHECK(h_fs_ReadDirectory(&cnt, de, h, 1) == RES_OK && cnt == 1 && !strcmp(de[0].name, "c") && de[0].type == ENT_FILE && de[0].size == 2, "second batch skips directory b and returns c (cursor untouched by DirCount)");
            CHECK(h_fs_ReadDirectory(&cnt, de, h, 1) == RES_OK && cnt == 0, "third batch reaches the end");
            h_fs_CloseDirectory(h);
            CHECK(h_fs_OpenDirectory(&h, "rom:/data", DIRMODE_DIR) == RES_OK && h_fs_DirCount(&cnt, h) == RES_OK && cnt == 1, "dir-only filter counts 1");
            CHECK(h_fs_ReadDirectory(&cnt, de, h, 1) == RES_OK && cnt == 1 && !strcmp(de[0].name, "b") && de[0].type == ENT_DIR && de[0].size == 0, "dir-only batch returns b with size 0");
            CHECK(h_fs_ReadDirectory(&cnt, de, h, 1) == RES_OK && cnt == 0, "dir-only second batch reaches the end");
            h_fs_CloseDirectory(h);
            CHECK(h_fs_OpenDirectory(&h, "rom:/data", 0) == RES_OK && h_fs_DirCount(&cnt, h) == RES_OK && cnt == 0 && h_fs_ReadDirectory(&cnt, de, h, 4) == RES_OK && cnt == 0, "mode 0 counts and lists nothing");
            h_fs_CloseDirectory(h);
        }
        g_nmnt = 0;
        char ov[1100], ovd[1200]; snprintf(ov, sizeof ov, "%s/imgov", root); snprintf(ovd, sizeof ovd, "%s/data", ov); mkdir(ov, 0755); mkdir(ovd, 0755);
        snprintf(fn, sizeof fn, "%s/a", ovd); put(fn, "mod"); snprintf(fn, sizeof fn, "%s/new", ovd); put(fn, "added");
        setenv("DM_ROMFS_OVERLAY", ov, 1); CHECK(h_fs_MountRom("rom", NULL, 0) == RES_OK, "mount the image with an overlay folder");
        CHECK(read_fs("rom:/data/a", got, sizeof got) && !strcmp(got, "mod"), "the overlay file wins over the image");
        CHECK(read_fs("rom:/data/c", got, sizeof got) && !strcmp(got, "xy") && read_fs("rom:/data/new", got, sizeof got) && !strcmp(got, "added"), "image files and overlay-only files both read");
        CHECK(h_fs_OpenDirectory(&h, "rom:/data", DIRMODE_DIR | DIRMODE_FILE) == RES_OK && h_fs_ReadDirectory(&cnt, de, h, 4) == RES_OK && cnt == 4, "the listing merges both, once each (%lld)", (long long)cnt);
        int seen = 0; for (int i = 0; i < cnt; i++) { if (!strcmp(de[i].name, "a")) seen += de[i].size == 3; if (!strcmp(de[i].name, "b")) seen += de[i].type == ENT_DIR; if (!strcmp(de[i].name, "c")) seen += de[i].size == 2; if (!strcmp(de[i].name, "new")) seen += de[i].size == 5; }
        CHECK(seen == 4, "with the right types and sizes"); h_fs_CloseDirectory(h);
        CHECK(read_fs("rom:\\data\\a", got, sizeof got) && !strcmp(got, "mod") && read_fs("rom:\\data\\c", got, sizeof got) && !strcmp(got, "xy"), "backslash paths reach the overlay folder and the image");
        h = 0; cnt = -1; CHECK(h_fs_OpenDirectory(&h, "rom:\\data", DIRMODE_DIR | DIRMODE_FILE) == RES_OK && h_fs_DirCount(&cnt, h) == RES_OK && cnt == 4, "and list the merged directory (%lld)", (long long)cnt); h_fs_CloseDirectory(h);
        unsetenv("DM_ROMFS_OVERLAY"); g_nmnt = 0;
        {   // another program's RomFS by its index (Super Mario Bros. Wonder's Switch 2 program mounts its Switch 1 program's, index 0): romfs_programs/<index>.img beside DM_ROMFS
            char pd[1100], pd2[1100]; snprintf(pd, sizeof pd, "%s/romfs_programs", root); snprintf(pd2, sizeof pd2, "%s/progs", root); mkdir(pd, 0755); mkdir(pd2, 0755);
            int own = (int)(DM_GAME_PROGRAM_ID & 0xfff), other = own == 0 ? 1 : 0;
            memcpy(img + 32, "HELLO", 5); snprintf(fn, sizeof fn, "%s/%d.img", pd, other); f = fopen(fn, "wb"); fwrite(img, 1, sizeof img, f); fclose(f); memcpy(img + 32, "hello", 5);
            CHECK(h_fs_MountRomIdx("content", other, NULL, 0) == RES_OK && read_fs("content:/data/a", got, sizeof got) && !strcmp(got, "HELLO"), "MountRom with another program's index mounts that program's image (got %s)", got);
            char own_image[1200]; snprintf(own_image, sizeof own_image, "%s/%d.img", pd, own); CHECK(!link(fn, own_image), "stage a stale image at the current index");
            CHECK(h_fs_MountRomIdx("own", own, NULL, 0) == RES_OK && read_fs("own:/data/a", got, sizeof got) && !strcmp(got, "hello"), "the current index uses DM_ROMFS even when a stale sibling image exists (got %s)", got);
            int missing = own == 2 ? 3 : 2;
            CHECK(h_fs_MountRomIdx("fallback", missing, NULL, 0) == RES_OK && read_fs("fallback:/data/a", got, sizeof got) && !strcmp(got, "hello"), "an index with no image falls back to the current RomFS (got %s)", got);
            snprintf(fn, sizeof fn, "%s/%d.img", pd2, other); CHECK(!link(ip, fn), "stage a program image elsewhere"); setenv("DM_ROMFS_PROGRAMS", pd2, 1);
            CHECK(h_fs_MountRomIdx("content2", other, NULL, 0) == RES_OK && read_fs("content2:/data/a", got, sizeof got) && !strcmp(got, "hello"), "DM_ROMFS_PROGRAMS names the folder (the iOS app's, when its RomFS is in Documents)");
            unsetenv("DM_ROMFS_PROGRAMS"); g_nmnt = 0;

            // Multi-program apps (DM_PROGRAMS, programs.tsv): resolve sibling RomFS image or folder without duplicating into romfs_programs/
            char ptsv[1200], sib_img[1200], sib_dir[1200], sib_sub[1300], sib_file[1400], empty_pd[1200];
            snprintf(empty_pd, sizeof empty_pd, "%s/no_progs", root); mkdir(empty_pd, 0755);
            snprintf(sib_img, sizeof sib_img, "%s/sib_p.img", root);
            memcpy(img + 32, "SIBLM", 5); f = fopen(sib_img, "wb"); fwrite(img, 1, sizeof img, f); fclose(f); memcpy(img + 32, "hello", 5);
            snprintf(sib_dir, sizeof sib_dir, "%s/sib_dir", root); snprintf(sib_sub, sizeof sib_sub, "%s/data", sib_dir);
            mkdir(sib_dir, 0755); mkdir(sib_sub, 0755);
            snprintf(sib_file, sizeof sib_file, "%s/a", sib_sub); put(sib_file, "SIBDR");
            int dir_prog = (own == 2 || other == 2) ? (own == 3 || other == 3 ? 4 : 3) : 2;
            int absent_prog = dir_prog + 1;
            snprintf(ptsv, sizeof ptsv, "%s/programs.tsv", root);
            f = fopen(ptsv, "w");
            fprintf(f, "# comment\r\n%d\tDM_ROMFS=%s\r\n%d\tDM_ROMFS=%s\tDM_MSL_DIR=%s\r\n%d\tDM_ROMFS=%s\n", own, sib_img, other, sib_img, root, dir_prog, sib_dir);
            fclose(f);
            setenv("DM_ROMFS_PROGRAMS", empty_pd, 1);   // isolate DM_PROGRAMS path from pd/romfs_programs above
            setenv("DM_PROGRAMS", ptsv, 1);
            CHECK(h_fs_MountRomIdx("sibimg", other, NULL, 0) == RES_OK && read_fs("sibimg:/data/a", got, sizeof got) && !strcmp(got, "SIBLM"), "DM_PROGRAMS resolves a sibling program's RomFS image (got %s)", got);
            CHECK(h_fs_MountRomIdx("sibdir", dir_prog, NULL, 0) == RES_OK && read_fs("sibdir:/data/a", got, sizeof got) && !strcmp(got, "SIBDR"), "DM_PROGRAMS resolves a sibling program's RomFS folder (got %s)", got);
            CHECK(h_fs_MountRomIdx("own2", own, NULL, 0) == RES_OK && read_fs("own2:/data/a", got, sizeof got) && !strcmp(got, "hello"), "the current index still uses DM_ROMFS even when DM_PROGRAMS lists another image for it (got %s)", got);
            setenv("DM_ROMFS_PROGRAMS", pd, 1);
            CHECK(h_fs_MountRomIdx("precedence", other, NULL, 0) == RES_OK && read_fs("precedence:/data/a", got, sizeof got) && !strcmp(got, "HELLO"), "romfs_programs/<idx>.img takes precedence over DM_PROGRAMS (got %s)", got);
            setenv("DM_ROMFS_PROGRAMS", empty_pd, 1);
            {   // missing non-self index (including index 0 when running a non-zero program) logs [RED] before falling back to DM_ROMFS
                char red_log[1200]; snprintf(red_log, sizeof red_log, "%s/mount_red.txt", root);
                fflush(NULL); pid_t pid = fork();
                if (!pid) { freopen(red_log, "w", stderr); h_fs_MountRomIdx("miss", absent_prog, NULL, 0); fflush(stderr); _exit(0); }
                int st = 0; waitpid(pid, &st, 0);
                char line[512] = {0}; FILE *rf = fopen(red_log, "r"); if (rf) { fread(line, 1, sizeof line - 1, rf); fclose(rf); }
                CHECK(WIFEXITED(st) && !WEXITSTATUS(st) && strstr(line, "[RED] fs::MountRom(miss, program index"), "missing sibling program index logs [RED]");
                if (own != 0) {
                    fflush(NULL); pid = fork();
                    if (!pid) { unsetenv("DM_PROGRAMS"); freopen(red_log, "w", stderr); h_fs_MountRomIdx("miss0", 0, NULL, 0); fflush(stderr); _exit(0); }
                    st = 0; waitpid(pid, &st, 0);
                    memset(line, 0, sizeof line); rf = fopen(red_log, "r"); if (rf) { fread(line, 1, sizeof line - 1, rf); fclose(rf); }
                    CHECK(WIFEXITED(st) && !WEXITSTATUS(st) && strstr(line, "[RED] fs::MountRom(miss0, program index 0)"), "missing program index 0 from a non-zero program logs [RED]");
                }
            }
            unsetenv("DM_PROGRAMS"); unsetenv("DM_ROMFS_PROGRAMS"); g_nmnt = 0;
        }
        snprintf(fn, sizeof fn, "%s/2.img", root); CHECK(!link(ip, fn), "stage a DLC image"); setenv("DM_AOC_DIR", root, 1);
        size_t cache = 0;
        CHECK(h_fs_QueryAocCache(&cache, 2) == RES_OK && cache == 176, "DLC image reports Horizon table size (176, got %zu)", cache);
        CHECK(h_fs_MountAoc("aoc", 2, NULL, 0) == RES_OK && read_fs("aoc:/data/a", got, sizeof got) && !strcmp(got, "hello"), "DLC mounts and reads directly from its image");
        {   // one mount name for each add-on in turn, unmounted in between (Pokémon Friends' AocVersionCheker: "AVCtitle")
            memcpy(img + 32, "HELLO", 5); snprintf(fn, sizeof fn, "%s/3.img", root); f = fopen(fn, "wb"); fwrite(img, 1, sizeof img, f); fclose(f); memcpy(img + 32, "hello", 5);
            int before = g_nmnt;
            CHECK(h_fs_MountAoc("AVC", 2, NULL, 0) == RES_OK && read_fs("AVC:/data/a", got, sizeof got) && !strcmp(got, "hello"), "the first add-on under a name");
            h_fs_Unmount("AVC"); CHECK(!h_fs_IsMounted("AVC"), "Unmount releases an add-on's name");
            CHECK(!h_fs_IsMounted("") && !read_fs(":/data/a", got, sizeof got), "a released entry answers to no name, the empty one included");
            CHECK(h_fs_MountAoc("AVC", 3, NULL, 0) == RES_OK && read_fs("AVC:/data/a", got, sizeof got) && !strcmp(got, "HELLO"), "the next add-on under that name shows its own files (got %s)", got);
            h_fs_Unmount("AVC");
            CHECK(h_fs_MountAoc("AVC", 2, NULL, 0) == RES_OK && read_fs("AVC:/data/a", got, sizeof got) && !strcmp(got, "hello") && g_nmnt == before + 2,
                  "the first add-on again takes its entry back (%d entries for two add-ons)", g_nmnt - before);
            CHECK(h_fs_MountAoc("AVC", 3, NULL, 0) == RES_PATH_EXISTS && read_fs("AVC:/data/a", got, sizeof got) && !strcmp(got, "hello"), "another add-on under a name still in use is refused, as on Horizon");
            CHECK(h_fs_MountAoc("AVC", 2, NULL, 0) == RES_OK && read_fs("AVC:/data/a", got, sizeof got) && !strcmp(got, "hello"), "the same add-on again under a name in use is harmless");
            CHECK(h_fs_MountRom("rom", NULL, 0) == RES_OK, "mount the RomFS"); h_fs_Unmount("rom");
            CHECK(h_fs_IsMounted("rom") && read_fs("rom:/data/c", got, sizeof got) && !strcmp(got, "xy"), "Unmount leaves the RomFS mounted, as every non-releasable mount");
        }
        {   // add-on content mod overlays (DM_AOC_OVERLAY_<n>): .img and folder DLC, multi-folder precedence, isolation, and Unmount/remount slot reuse
            char aov1[1100], aov1d[1200], aov2[1100], aov2d[1200], aoc4[1100], aoc4d[1200], spec[2300];
            snprintf(aov1, sizeof aov1, "%s/aov1", root); snprintf(aov1d, sizeof aov1d, "%s/data", aov1); mkdir(aov1, 0755); mkdir(aov1d, 0755);
            snprintf(aov2, sizeof aov2, "%s/aov2", root); snprintf(aov2d, sizeof aov2d, "%s/data", aov2); mkdir(aov2, 0755); mkdir(aov2d, 0755);
            snprintf(aoc4, sizeof aoc4, "%s/4", root); snprintf(aoc4d, sizeof aoc4d, "%s/data", aoc4); mkdir(aoc4, 0755); mkdir(aoc4d, 0755);
            snprintf(fn, sizeof fn, "%s/a", aov1d); put(fn, "MOD1");
            snprintf(fn, sizeof fn, "%s/a", aov2d); put(fn, "MOD2");
            snprintf(fn, sizeof fn, "%s/only2", aov2d); put(fn, "TWO");
            snprintf(fn, sizeof fn, "%s/a", aoc4d); put(fn, "BASE4");
            snprintf(fn, sizeof fn, "%s/base", aoc4d); put(fn, "KEEP4");
            snprintf(spec, sizeof spec, "%s:%s", aov1, aov2);
            h_fs_Unmount("AVC");
            int before_ov = g_nmnt;
            setenv("DM_AOC_OVERLAY_2", spec, 1);
            CHECK(h_fs_MountAoc("aoc2", 2, NULL, 0) == RES_OK && g_nmnt == before_ov, "DLC overlay reuses released slot without growing mount table");
            CHECK(read_fs("aoc2:/data/a", got, sizeof got) && !strcmp(got, "MOD1"), "DLC overlay: first folder wins over second and .img (%s)", got);
            CHECK(read_fs("aoc2:/data/only2", got, sizeof got) && !strcmp(got, "TWO"), "DLC overlay: second folder adds files");
            CHECK(read_fs("aoc2:/data/c", got, sizeof got) && !strcmp(got, "xy"), "DLC overlay: falls back to .img base");
            int32_t et = -1;
            CHECK(h_fs_GetEntryType(&et, "aoc2:/data/only2") == RES_OK && et == ENT_FILE, "DLC overlay: GetEntryType sees overlay file");
            h = 0; cnt = 0;
            CHECK(h_fs_OpenDirectory(&h, "aoc2:/data", DIRMODE_DIR | DIRMODE_FILE) == RES_OK && h_fs_ReadDirectory(&cnt, de, h, 8) == RES_OK && cnt == 4, "DLC overlay: merged directory lists base + overlay (%lld)", (long long)cnt);
            h_fs_CloseDirectory(h);
            CHECK(h_fs_MountAoc("aoc3", 3, NULL, 0) == RES_OK && read_fs("aoc3:/data/a", got, sizeof got) && !strcmp(got, "HELLO"), "DLC overlay: other index without DM_AOC_OVERLAY_3 stays untouched");
            CHECK(h_fs_GetEntryType(&et, "aoc3:/data/only2") == RES_PATH_NOT_FOUND, "DLC overlay: overlay files do not leak to another index");
            h_fs_Unmount("aoc3");
            h_fs_Unmount("aoc2");
            setenv("DM_AOC_OVERLAY_2", aov2, 1);
            CHECK(h_fs_MountAoc("aoc2", 2, NULL, 0) == RES_OK && g_nmnt == before_ov && read_fs("aoc2:/data/a", got, sizeof got) && !strcmp(got, "MOD2"), "DLC overlay: remount updates overlay on reused slot");
            h_fs_Unmount("aoc2");
            unsetenv("DM_AOC_OVERLAY_2");
            CHECK(h_fs_MountAoc("aoc2", 2, NULL, 0) == RES_OK && g_nmnt == before_ov && read_fs("aoc2:/data/a", got, sizeof got) && !strcmp(got, "hello"), "DLC overlay: remount after unset clears stale overlay");
            h_fs_Unmount("aoc2");
            setenv("DM_AOC_OVERLAY_4", spec, 1);
            CHECK(h_fs_MountAoc("aoc4", 4, NULL, 0) == RES_OK && read_fs("aoc4:/data/a", got, sizeof got) && !strcmp(got, "MOD1"), "DLC overlay: folder-backed DLC uses first overlay folder");
            CHECK(read_fs("aoc4:/data/only2", got, sizeof got) && !strcmp(got, "TWO") && read_fs("aoc4:/data/base", got, sizeof got) && !strcmp(got, "KEEP4"), "DLC overlay: folder-backed DLC merges second overlay and base");
            h_fs_Unmount("aoc4");
            unsetenv("DM_AOC_OVERLAY_4");
        }
        unsetenv("DM_AOC_DIR"); g_nmnt = 0;
        {   // a file written as read from a damaged NSP (nx_extract --allow-damaged) still reads, and the mount counts it and the first open names it once
            romfs_img *clean = img_open(ip); CHECK(clean && !clean->damaged, "a clean image has no damaged files"); romfs_image_close(clean);
            e[2].flags = IMG_ENT_DAMAGED; memcpy(img + 39, e, sizeof e);
            f = fopen(ip, "wb"); fwrite(img, 1, sizeof img, f); fclose(f);
            CHECK(h_fs_MountRom("rom", NULL, 0) == RES_OK && g_mnt[0].img && g_mnt[0].img->damaged == 1, "a damaged file mounts, and is counted");
            CHECK(g_mnt[0].img->e[2].flags == IMG_ENT_DAMAGED, "not named before its first open");
            CHECK(read_fs("rom:/data/c", got, sizeof got) && !strcmp(got, "xy") && g_mnt[0].img->e[4].flags == 0, "opening a clean file names nothing");
            CHECK(read_fs("rom:/data/a", got, sizeof got) && !strcmp(got, "hello") && g_mnt[0].img->e[2].flags == (IMG_ENT_DAMAGED | IMG_ENT_REPORTED), "the damaged file reads as written, and is named");
            CHECK(read_fs("rom:/data/a", got, sizeof got) && !strcmp(got, "hello"), "and reads again");
            g_nmnt = 0;
            e[2].flags = 2; memcpy(img + 39, e, sizeof e); f = fopen(ip, "wb"); fwrite(img, 1, sizeof img, f); fclose(f);
            CHECK(!img_open(ip), "an unknown flag on a file is refused");
            e[2].flags = 0; e[1].flags = IMG_ENT_DAMAGED; memcpy(img + 39, e, sizeof e); f = fopen(ip, "wb"); fwrite(img, 1, sizeof img, f); fclose(f);
            CHECK(!img_open(ip), "a damaged flag on a directory is refused");
            e[1].flags = 0; memcpy(img + 39, e, sizeof e);
        }
        f = fopen(ip, "wb"); fwrite(img, 1, 39 + 50, f); fclose(f);   // cut off inside the index, as a copy stopped partway
        CHECK(!img_open(ip), "a cut-off image is refused");
    }
    snprintf(save, sizeof save, "%s/save", root);
    #define work (g_mnt[0].dir)   // the work directory of the save that is mounted
    mkdir(save, 0755); snprintf(p, sizeof p, "%s/a", save); put(p, "old");
    setenv("DM_SAVE", save, 1); setenv("DM_TEST_FS_FAIL", "write:6:28", 1);   // the 6th save write fails once, errno 28 = ENOSPC
    CHECK(h_fs_MountSave("save", NULL) == RES_OK, "mount the save");
    CHECK(h_fs_MountSave("save", NULL) == RES_MOUNT_NAME_EXISTS, "a second caller cannot acquire an already-mounted save name");

    // Save write count: (1)=1st (2)=2nd (3)=3rd/4th (4)=5th/6th/7th/8th (5)=9th
    printf("① pwrite returns 0\n");
    g_fail_left = 2; g_fail_e = 0; g_calls = 0; g_waits = 0;
    CHECK(write_save("save:/a", "xyz") == RES_OK && g_waits == 2 && g_calls == 3, "two calls that write nothing: the save waits twice (%d), the third call writes (%d)", g_waits, g_calls);
    snprintf(p, sizeof p, "%s/a", work); CHECK(same(p, "xyz"), "the work directory holds xyz");

    printf("② pwrite writes in pieces\n");
    g_part = 3; g_calls = 0;
    CHECK(write_save("save:/a", "abcdefg") == RES_OK, "WriteFile succeeds");
    CHECK(g_calls == 2, "pwrite called twice (3 bytes + 4 bytes; actually %d)", g_calls);
    snprintf(p, sizeof p, "%s/a", work); CHECK(same(p, "abcdefg"), "the work directory holds the complete abcdefg");

    printf("③ transaction\n");
    g_fail_left = 1; g_fail_e = EFAULT; g_waits = 0;   // the guest's buffer is no memory: no waiting cures that
    CHECK(write_save("save:/a", "bad") == RES_FAIL && !g_waits, "a write that waiting cannot cure returns failure at once");
    CHECK(h_fs_Commit("save") == RES_FAIL && g_nfail == 1 && g_lasterr == EFAULT, "the Commit of the transaction holding it is refused, front end notified once errno=EFAULT (actually %d times errno=%d)", g_nfail, g_lasterr);
    CHECK(!g_lastwaits, "and told that this save is not tried again");
    snprintf(p, sizeof p, "%s/a", work); CHECK(same(p, "old"), "work directory discarded, back to the committed version old");
    CHECK(write_save("save:/a", "new") == RES_OK, "next transaction: write new");
    snprintf(p, sizeof p, "%s/a", save); CHECK(same(p, "old"), "before Commit the committed directory is still old");
    CHECK(h_fs_Commit("save") == RES_OK, "Commit");
    CHECK(same(p, "new"), "after Commit the committed directory is new");
    snprintf(p, sizeof p, "%s/new", g_mnt[0].own); CHECK(access(p, F_OK) != 0 && only_save(g_mnt[0].own), "the swapped-out old version is deleted (nothing but the work directory is left)");

    printf("④ DM_TEST_FS_FAIL=write:6:28\n");
    CHECK(write_save("save:/b", "4") == RES_PATH_NOT_FOUND, "(b does not exist: open fails, not counted as a write)");
    h_fs_CreateFile("save:/b", 0);
    CHECK(write_save("save:/b", "4") == RES_OK, "5th write succeeds");
    g_waits = 0; CHECK(write_save("save:/b", "5") == RES_OK && g_waits == 1, "6th write fails once, waits once and is written");
    snprintf(p, sizeof p, "%s/b", work); CHECK(same(p, "5"), "work directory b = 5");
    snprintf(p, sizeof p, "%s/b", save); CHECK(access(p, F_OK) != 0, "committed directory unchanged (no b)");
    CHECK(write_save("save:/b", "6") == RES_OK && h_fs_Commit("save") == RES_OK && same(p, "6"), "7th write and that transaction's Commit succeed: committed b = 6");
    CHECK(g_nfail == 1, "a failure that passes within a second is not shown to the player");
    CHECK(write_save("save:/b", "7") == RES_OK && h_fs_Commit("save") == RES_OK, "next transaction: write b=7, Commit succeeds");
    snprintf(p, sizeof p, "%s/b", save); CHECK(same(p, "7"), "final committed b = 7 (the next transaction's content)");
    CHECK(g_nfail == 1, "a successful transaction sends no notification (still %d times in total)", g_nfail);

    printf("⑤ remounting discards uncommitted content\n");
    CHECK(write_save("save:/a", "v9") == RES_OK, "write a=v9 without committing");
    g_nmnt = 0;                                                        // simulate a process restart: clear the mount table
    CHECK(h_fs_MountSave("save", NULL) == RES_OK, "remount");
    snprintf(p, sizeof p, "%s/a", work); CHECK(same(p, "new"), "work directory a is back to the committed version new");
    snprintf(p, sizeof p, "%s/b", work); CHECK(same(p, "7"), "work directory b = the committed 7");

    printf("⑥ failed writes are handled without exiting (DM_TEST_FS_FAILAT)\n");
    unsetenv("DM_TEST_FS_FAIL");
    // 6a Recloning after a refused commit fails: do not exit, the work directory is untouched and the committed version unchanged; the next commit is refused again and the reclone succeeds; the transaction after that commits normally
    setenv("DM_TEST_FS_FAILAT", "reclone:1", 1);
    CHECK(write_save("save:/a", "bad") == RES_OK, "write a=bad");
    save_poison(ENOSPC); int nf0 = g_nfail;   // a save write of this transaction failed
    CHECK(h_fs_Commit("save") == RES_FAIL && g_nfail == nf0 + 1, "this transaction is refused (injected reclone failure), the process is still alive, front end notified once");
    snprintf(p, sizeof p, "%s/a", save); CHECK(same(p, "new"), "committed directory a is still new");
    snprintf(p, sizeof p, "%s/a", work); CHECK(same(p, "bad"), "work directory not deleted (a is still bad)");
    CHECK(h_fs_Commit("save") == RES_FAIL && g_nfail == nf0 + 2, "still tainted: the next commit is refused too");
    snprintf(p, sizeof p, "%s/a", work); CHECK(same(p, "new"), "this time the reclone works: work directory a is back to new");
    CHECK(only_save(g_mnt[0].own), "no rollback left");
    CHECK(write_save("save:/a", "good") == RES_OK && h_fs_Commit("save") == RES_OK, "next transaction writes a=good, commit succeeds");
    snprintf(p, sizeof p, "%s/a", save); CHECK(same(p, "good"), "committed a = good");
    // The same when the reclone is made and its swap with the work directory fails
    CHECK(write_save("save:/a", "bad") == RES_OK, "write a=bad again"); save_poison(ENOSPC); g_swap_err = EIO; g_swap_left = 1;
    char wa[1300], wre[1300]; snprintf(wa, sizeof wa, "%s/a", work); snprintf(wre, sizeof wre, "%s/re", g_mnt[0].own);
    CHECK(h_fs_Commit("save") == RES_FAIL && !g_swap_left && same(p, "good") && same(wa, "bad") && access(wre, F_OK), "refused, committed a is still good, the work directory is left as it is, no .re left");
    CHECK(h_fs_Commit("save") == RES_FAIL && same(p, "good") && same(wa, "good"), "the next commit is refused too and reclones it");
    // 6b Writing the guest name after a rename fails and the rollback fails too: do not exit; the file is in a transactional save, so this transaction's commit is refused and the committed version is unchanged; after recloning everything works
    setenv("DM_TEST_FS_FAILAT", "guestname:1,renameback:1", 1);
    h_fs_CreateFile("save:/c", 0); CHECK(write_save("save:/c", "c") == RES_OK, "write c");
    CHECK(h_fs_RenameFile("save:/c", "save:/d") != RES_OK, "rename c → d returns failure (both steps injected to fail), the process is still alive");
    nf0 = g_nfail; CHECK(h_fs_Commit("save") == RES_FAIL && g_nfail == nf0 + 1, "this transaction's commit is refused");
    snprintf(p, sizeof p, "%s/c", save); CHECK(access(p, F_OK) != 0, "committed directory has no c");
    snprintf(p, sizeof p, "%s/d", save); CHECK(access(p, F_OK) != 0, "committed directory has no d");
    snprintf(p, sizeof p, "%s/a", save); CHECK(same(p, "good"), "committed a is still good");
    CHECK(write_save("save:/a", "ok2") == RES_OK && h_fs_Commit("save") == RES_OK, "the next transaction commits as usual");
    // 6c Cloning the work directory at mount fails: do not exit; mount the committed directory read-only instead. Reads work, commits are no-ops, the committed version is unchanged, and the front end is notified once; the first write tries again until the work directory is there (⑭ A)
    setenv("DM_TEST_FS_FAILAT", "mountclone:3", 1); g_nmnt = 0; nf0 = g_nfail;
    snprintf(p, sizeof p, "rm -rf '%s'", work); system(p);
    CHECK(h_fs_MountSave("save", NULL) == RES_OK && g_nfail == nf0 + 1, "mount returns success, front end notified once (actually %d times)", g_nfail - nf0);
    CHECK(read_fs("save:/a", got, sizeof got) && !strcmp(got, "ok2"), "the read-only mount reads the committed a=ok2 (read %s)", got);
    CHECK(h_fs_Commit("save") == RES_OK, "commit is a no-op");
    snprintf(p, sizeof p, "%s/a", save); CHECK(same(p, "ok2"), "committed a is still ok2");
    g_waits = 0; CHECK(write_save("save:/a", "zzz") == RES_OK && g_waits == 2 && same(p, "ok2"), "the first write waits until the work directory can be made (%d times), the committed version is unchanged", g_waits);
    CHECK(h_fs_Commit("save") == RES_OK && same(p, "zzz"), "and is committed");
    unsetenv("DM_TEST_FS_FAILAT"); g_nmnt = 0;
    CHECK(h_fs_MountSave("save", NULL) == RES_OK && write_save("save:/a", "ok3") == RES_OK && h_fs_Commit("save") == RES_OK, "remount without injection: transactional as usual, writing a=ok3 and committing succeed");
    snprintf(p, sizeof p, "%s/a", save); CHECK(same(p, "ok3"), "committed a = ok3");
    // 6d The game was killed during a reclone: the next mount clears the half-made rollback. One under the name of an older Smash is not known to be Smash's: it stays, and the save still mounts writable
    char re[1300]; snprintf(re, sizeof re, "%s/re", g_mnt[0].own);
    snprintf(p, sizeof p, "%s/x", re); CHECK(!mkdir(re, 0755) && (put(p, "half"), same(p, "half")), "a rollback left behind"); g_nmnt = 0; nf0 = g_nfail;
    CHECK(h_fs_MountSave("save", NULL) == RES_OK && access(re, F_OK) != 0 && g_nfail == nf0, "the next mount clears it");
    CHECK(read_fs("save:/a", got, sizeof got) && !strcmp(got, "ok3") && write_save("save:/a", "ok4") == RES_OK && h_fs_Commit("save") == RES_OK, "the save reads a=ok3 and commits a=ok4");
    snprintf(re, sizeof re, "%s.work.re", save); put(re, "file"); g_nmnt = 0;
    CHECK(h_fs_MountSave("save", NULL) == RES_OK && g_nfail == nf0 && write_save("save:/a", "ok3") == RES_OK && h_fs_Commit("save") == RES_OK, "a file named as an older Smash's rollback: the save is writable"); CHECK(same(re, "file"), "and the file is still there");
    snprintf(p, sizeof p, "%s/a", save); CHECK(same(p, "ok3"), "committed a = ok3"); unlink(re);

    printf("⑦ backslash paths on a save\n");
    {   uint64_t h; DirectoryEntry de[4]; int64_t cnt = 0; int32_t t = -1;
        CHECK(h_fs_CreateDirectory("save:\\dir") == RES_OK && h_fs_CreateFile("save:\\dir\\f", 0) == RES_OK && write_save("save:\\dir\\f", "bs") == RES_OK, "create and write save:\\dir\\f");
        CHECK(read_fs("save:/dir/f", got, sizeof got) && !strcmp(got, "bs"), "it is save:/dir/f");
        CHECK(h_fs_RenameFile("save:\\dir\\f", "save:\\dir\\g") == RES_OK && h_fs_GetEntryType(&t, "save:/dir/g") == RES_OK && t == ENT_FILE, "rename by backslash path");
        h = 0; CHECK(h_fs_OpenDirectory(&h, "save:\\dir", DIRMODE_FILE) == RES_OK && h_fs_ReadDirectory(&cnt, de, h, 4) == RES_OK && cnt == 1 && !strcmp(de[0].name, "g"), "the directory lists g, not a name with backslashes (%s)", cnt ? de[0].name : "-"); h_fs_CloseDirectory(h);
    }

    printf("⑦b a rename between two mounts is refused before either is touched, as Horizon refuses it (ResultRenameToOtherFileSystem)\n");
    {   char rod[1100], tmpd[1100], q[1200]; int32_t t = -1;
        snprintf(rod, sizeof rod, "%s/rodir", root); mkdir(rod, 0755); snprintf(tmpd, sizeof tmpd, "%s/tmpst", root); mkdir(tmpd, 0755);
        CHECK(mount("rodir", rod, 1) == RES_OK && mount("tmpst", tmpd, 0) == RES_OK && mount_ex("dsave", save, 0, 1) == RES_OK && g_mnt[g_nmnt - 1].txn_root == g_mnt[0].txn_root,
              "mount a read-only folder, a writable one and a second name for the save (one transaction)");
        CHECK(h_fs_RenameFile("save:/dir/g", "rodir:/g") == RES_RENAME_OTHER_FS && h_fs_GetEntryType(&t, "save:/dir/g") == RES_OK, "a file into the read-only mount is refused, and stays");
        snprintf(q, sizeof q, "%s/g", rod); CHECK(access(q, F_OK) != 0, "nothing is written into the read-only folder");
        CHECK(h_fs_RenameDir("save:/dir", "tmpst:/dir") == RES_RENAME_OTHER_FS && h_fs_GetEntryType(&t, "save:/dir") == RES_OK && h_fs_GetEntryType(&t, "tmpst:/dir") != RES_OK,
              "a directory into another writable mount is refused, and stays");
        CHECK(h_fs_RenameFile("dsave:/dir/g", "save:/dir/h") == RES_RENAME_OTHER_FS && h_fs_GetEntryType(&t, "dsave:/dir/g") == RES_OK && h_fs_GetEntryType(&t, "save:/dir/h") != RES_OK,
              "between two names of one save too: two mounts on Horizon");
        CHECK(h_fs_RenameFile("dsave:/dir/g", "dsave:/dir/h") == RES_OK && h_fs_GetEntryType(&t, "save:/dir/h") == RES_OK, "on one mount the rename is made");
        CHECK(h_fs_CreateFile("tmpst:/a", 0) == RES_OK && h_fs_RenameFile("tmpst:/a", "tmpst:/b") == RES_OK && h_fs_GetEntryType(&t, "tmpst:/b") == RES_OK, "and on a plain writable mount");
    }

    printf("⑧ a save folder that cannot clone, and symlinks in recursive deletes\n");
    {   g_nmnt = 0; g_clone_enotsup = 1; int nf1 = g_nfail;
        CHECK(h_fs_MountSave("save", NULL) == RES_OK && g_mnt[0].ro && g_nfail == nf1 + 1, "clonefile ENOTSUP: the committed save mounts read-only and the front end is told once");
        CHECK(read_fs("save:/a", got, sizeof got) && !strcmp(got, "ok3"), "the committed save still reads (a = %s)", got);
        CHECK(write_save("save:/a", "lost") != RES_OK, "a write is refused");
        {   // Repeated writes to a read-only mount keep failing, while their log lines are capped at 8 + 1 suppression notice
            char logp[1200], line[1024]; snprintf(logp, sizeof logp, "%s/ro_log.txt", root);
            int saved_err = dup(STDERR_FILENO), logfd = open(logp, O_CREAT | O_TRUNC | O_WRONLY, 0644);
            int all_fail = 1, nlines = 0, nsup = 0;
            atomic_store(&g_ro_write_logs, 0);
            fflush(stderr); dup2(logfd, STDERR_FILENO); close(logfd);
            for (int k = 0; k < 20; k++) if (write_save("save:/a", "lost") != RES_FAIL) all_fail = 0;
            fflush(stderr); dup2(saved_err, STDERR_FILENO); close(saved_err);
            FILE *lf = fopen(logp, "r");
            while (lf && fgets(line, sizeof line, lf)) {
                if (strstr(line, "fs write to a read-only mount:")) nlines++;
                if (strstr(line, "(suppressing further messages)")) nsup++;
            }
            if (lf) fclose(lf);
            CHECK(all_fail && nlines == 9 && nsup == 1, "20 read-only writes all fail and emit 8 lines + 1 suppression notice (got %d lines, %d notice)", nlines, nsup);
        }
        snprintf(p, sizeof p, "%s/a", save); CHECK(same(p, "ok3"), "committed a is still ok3");
        g_clone_enotsup = 0; g_nmnt = 0;
        CHECK(h_fs_MountSave("save", NULL) == RES_OK && !g_mnt[0].ro, "with cloning back, the save mounts writable");
        char victim[1100], vf[1200], lnk[1200];
        snprintf(victim, sizeof victim, "%s/victim", root); mkdir(victim, 0755); snprintf(vf, sizeof vf, "%s/keep", victim); put(vf, "keep");
        CHECK(h_fs_CreateDirectory("save:/d") == RES_OK, "create save:/d");
        snprintf(lnk, sizeof lnk, "%s/d/lnk", work); CHECK(symlink(victim, lnk) == 0, "a symlink to a directory outside the save inside save:/d");
        CHECK(h_fs_DeleteDirRec("save:/d") == RES_OK && access(lnk, F_OK) && same(vf, "keep"), "DeleteDirectoryRecursively removes the symlink, not its target's files");
        CHECK(h_fs_CreateDirectory("save:/d") == RES_OK && symlink(victim, lnk) == 0, "the same again in a new save:/d");
        CHECK(h_fs_CleanDirRec("save:/d") == RES_OK && access(lnk, F_OK) && same(vf, "keep"), "CleanDirectoryRecursively removes the symlink, not its target's files");
        snprintf(lnk, sizeof lnk, "%s/lnk2", root); symlink(victim, lnk); errno = 0;
        CHECK(rm_tree(lnk) == -1 && errno == ENOTDIR && same(vf, "keep"), "rm_tree of a symlink to a directory refuses it (ENOTDIR) and leaves the target alone");
    }

    {   // Unmount releases a host save locally and an SDK-owned RAM disk in the SDK.
        CHECK(h_fs_IsMounted("save"), "the host holds save");
        h_fs_Unmount("cache"); CHECK(1, "Unmount with no SDK in the process is a no-op");
        t_guest_sym = sdk_sym; g_sdk_cache_mounted = 1;
        h_fs_Unmount("save");
        CHECK(!g_sdk_asked && !g_sdk_unmounts && !host_mounted("save"), "a host save is unmounted without asking the SDK");
        h_fs_Unmount("nowhere");
        CHECK(g_sdk_asked == 1 && !g_sdk_unmounts, "a name in neither table is a no-op (the SDK's Unmount would abort on it)");
        h_fs_Unmount(NULL);
        CHECK(g_sdk_asked == 1 && !g_sdk_unmounts, "a null name reaches no SDK call");
        h_fs_Unmount("cache");
        CHECK(g_sdk_unmounts == 1 && !g_sdk_cache_mounted, "an SDK-owned mount is released in the SDK");
        h_fs_Unmount("cache");
        CHECK(g_sdk_unmounts == 1, "unmounting it again does not reach the SDK's Unmount");
        g_sdk_cache_mounted = 1; g_sdk_no_is_mounted = 1; h_fs_Unmount("cache");
        CHECK(g_sdk_unmounts == 1 && g_sdk_cache_mounted, "an SDK without an IsMounted symbol: no blind Unmount");
        t_guest_sym = NULL;
        CHECK(h_fs_MountSave("save", NULL) == RES_OK, "the host can mount the save again under the released name");
    }

    printf("⑩ paths and handles on a mount in the SDK's own table (a RAM disk) go to the SDK\n");
    {   int32_t et = -1; uint64_t h = 0; size_t n = 0; int64_t sz = 0, cnt = 0; DirectoryEntry de[4]; char b[16] = {0}; int calls;
        CHECK(h_fs_GetEntryType(&et, "vtapi:/VoiceText") == RES_PATH_NOT_FOUND, "with no SDK in the process, a name the host does not hold is not found");
        t_guest_sym = vt_sym;
        CHECK(h_fs_IsMounted("vtapi") && h_fs_IsPathMounted("vtapi:/VoiceText") && !h_fs_IsMounted("nowhere"), "IsMounted and IsPathMounted answer from the SDK's table too");
        calls = g_vt_calls;
        CHECK(h_fs_GetEntryType(&et, "vtapi:/VoiceText") == RES_OK && et == ENT_DIR && g_vt_calls == calls + 1, "GetEntryType on the RAM disk is the SDK's");
        CHECK(h_fs_CreateDirectory("vtapi:/VoiceText/vt") == RES_OK && h_fs_CreateFile("vtapi:/VoiceText/vt/new", 4) == RES_OK && g_vt_calls == calls + 3, "CreateDirectory and CreateFile on the RAM disk are the SDK's");
        CHECK(h_fs_OpenFile(&h, "vtapi:/VoiceText/vt/vtpath.ini", MODE_READ | MODE_WRITE) == RES_OK && h == VT_FILE, "OpenFile on the RAM disk returns the SDK's handle as it is");
        CHECK(h_fs_GetFileSize(&sz, h) == RES_OK && sz == 3, "GetFileSize of an SDK handle is the SDK's");
        CHECK(h_fs_ReadFile(&n, h, 0, b, sizeof b) == RES_OK && n == 3 && !memcmp(b, "ini", 3), "ReadFile of an SDK handle reads the SDK's file");
        memset(b, 0, sizeof b);
        CHECK(h_fs_ReadFileExact(h, 1, b, 2) == RES_OK && !memcmp(b, "ni", 2), "the ReadFile overload without a byte count reads through it too");
        CHECK(h_fs_WriteFile(h, 0, "INI", 3, NULL) == RES_OK && h_fs_SetFileSize(h, 3) == RES_OK && h_fs_FlushFile(h) == RES_OK && h_fs_GetFileOpenMode(h) == (MODE_READ | MODE_WRITE), "WriteFile, SetFileSize, FlushFile and GetFileOpenMode of an SDK handle are the SDK's");
        calls = g_vt_calls; h_fs_CloseFile(h);
        CHECK(g_vt_closed == 1 && g_vt_calls == calls + 1, "CloseFile of an SDK handle closes it in the SDK");
        calls = g_vt_calls;
        CHECK(!sdk_handle_known(VT_FILE) && h_fs_GetFileSize(&sz, h) != RES_OK && g_vt_calls == calls, "a closed SDK handle is forgotten: the next call does not reach the SDK");
        CHECK(h_fs_OpenDirectory(&h, "vtapi:/VoiceText", DIRMODE_DIR | DIRMODE_FILE) == RES_OK && h == VT_DIR, "OpenDirectory on the RAM disk returns the SDK's handle");
        CHECK(h_fs_DirCount(&cnt, h) == RES_OK && cnt == 1 && h_fs_ReadDirectory(&cnt, de, h, 4) == RES_OK && cnt == 1 && !strcmp(de[0].name, "vt"), "GetDirectoryEntryCount and ReadDirectory of an SDK handle list the SDK's directory");
        calls = g_vt_calls; h_fs_CloseDirectory(h);
        CHECK(g_vt_dirs_closed == 1 && g_vt_calls == calls + 1 && !sdk_handle_known(VT_DIR), "CloseDirectory closes it in the SDK and forgets it");
        calls = g_vt_calls;
        CHECK(h_fs_RenameFile("vtapi:/VoiceText/vt/new", "vtapi:/VoiceText/vt/old") == RES_OK && h_fs_DeleteFile("vtapi:/VoiceText/vt/old") == RES_OK
              && h_fs_DeleteDirRec("vtapi:/VoiceText/vt") == RES_OK && h_fs_CleanDirRec("vtapi:/VoiceText") == RES_OK && h_fs_DeleteDir("vtapi:/VoiceText") == RES_OK && g_vt_calls == calls + 5,
              "RenameFile, DeleteFile and the directory deletes on the RAM disk are the SDK's");
        calls = g_vt_calls;
        CHECK(h_fs_RenameFile("vtapi:/VoiceText/vt/vtpath.ini", "save:/vtpath.ini") == RES_RENAME_OTHER_FS && g_vt_calls == calls, "a rename between the SDK's mount and the host's is refused as two mounts and reaches neither");
        calls = g_vt_calls; g_vt_mount_asks = 0;
        CHECK(h_fs_CreateFile("save:/vt", 0) == RES_OK && write_save("save:/vt", "x") == RES_OK && read_fs("save:/vt", b, sizeof b) && h_fs_GetEntryType(&et, "save:/vt") == RES_OK && g_vt_calls == calls && !g_vt_mount_asks,
              "the host's own mounts never ask the SDK");
        CHECK(h_fs_GetEntryType(&et, "nowhere:/x") == RES_PATH_NOT_FOUND && g_vt_calls == calls, "a name in neither table is still not found");
        t_guest_sym = NULL;
    }

    printf("⑨ saves named by a host before backslash paths\n");
    {   char old[1100], q[1300], r[1300]; struct stat ost; uint64_t h = 0; DirectoryEntry de[32]; int64_t cnt = 0;
        snprintf(old, sizeof old, "%s/oldsave", root); mkdir(old, 0755);
        setenv("DM_SAVE", old, 1);
#define OLD(rel) (snprintf(q, sizeof q, "%s/%s", old, rel), q)
        put(OLD("\\savedata0.bin"), "one");                               // save:\savedata0.bin
        put(OLD("\\sub\\deep.bin"), "deep");                              // save:\sub\deep.bin: one file in the root, its folder never made
        mkdir(OLD("\\dir"), 0755); put(OLD("\\dir/in"), "in");            // save:\dir then save:\dir/in: a folder, as the old host made it
        put(OLD("\\dir\\f"), "f");                                        // save:\dir\f: beside that folder, not in it
        mkdir(OLD("plain"), 0755); put(OLD("plain/\\x"), "x");            // deeper in an ordinary folder
        put(OLD("both.bin"), "new"); put(OLD("\\both.bin"), "old");       // the game wrote a new save under today's host: that one stays what it reads
        mkdir(OLD("m"), 0755); put(OLD("m/b"), "mb"); put(OLD("m/same"), "newer");
        mkdir(OLD("\\m"), 0755); put(OLD("\\m/a"), "ma"); put(OLD("\\m/same"), "older");   // a folder with both names: merged, a taken name kept
        put(OLD("foo"), "small"); put(OLD("\\Foo"), "big");               // differs only in case, which Horizon's paths tell apart
        put(OLD("\\..\\up"), "up");                                       // would leave the save
        put(OLD("keep"), "kept");
        g_nmnt = 0;
        CHECK(h_fs_MountSave("save", NULL) == RES_OK && !g_mnt[0].ro, "the save mounts");
        CHECK(read_fs("save:\\savedata0.bin", got, sizeof got) && !strcmp(got, "one") && read_fs("save:/savedata0.bin", got, sizeof got) && !strcmp(got, "one"), "save:\\savedata0.bin finds the old file");
        CHECK(same(OLD("savedata0.bin"), "one") && lstat(OLD("\\savedata0.bin"), &ost), "the committed save has the new name and not the old");
        CHECK(read_fs("save:\\sub\\deep.bin", got, sizeof got) && !strcmp(got, "deep"), "a file with its folder in its name gets the folder");
        CHECK(read_fs("save:/dir/in", got, sizeof got) && !strcmp(got, "in") && read_fs("save:/dir/f", got, sizeof got) && !strcmp(got, "f") && lstat(OLD("\\dir"), &ost), "a folder and a file that named it become one folder");
        CHECK(read_fs("save:/plain/x", got, sizeof got) && !strcmp(got, "x"), "a name deeper in the save");
        CHECK(read_fs("save:/both.bin", got, sizeof got) && !strcmp(got, "new") && same(OLD("\\both.bin"), "old"), "a taken name is not overwritten, and the old file stays");
        CHECK(read_fs("save:/m/a", got, sizeof got) && !strcmp(got, "ma") && read_fs("save:/m/b", got, sizeof got) && !strcmp(got, "mb") && read_fs("save:/m/same", got, sizeof got) && !strcmp(got, "newer") && same(OLD("\\m/same"), "older"), "folders merge, and a taken name in them stays too");
        CHECK(read_fs("save:/Foo", got, sizeof got) && !strcmp(got, "big") && read_fs("save:/foo", got, sizeof got) && !strcmp(got, "small"), "names that differ in case stay two files");
        snprintf(r, sizeof r, "%s/up", root); CHECK(same(OLD("\\..\\up"), "up") && lstat(r, &ost), "a name with .. stays where it is");
        CHECK(read_fs("save:/keep", got, sizeof got) && !strcmp(got, "kept"), "an ordinary name is untouched");
        CHECK(h_fs_OpenDirectory(&h, "save:/", DIRMODE_FILE) == RES_OK && h_fs_ReadDirectory(&cnt, de, h, 32) == RES_OK, "the root lists");
        int foo = 0, Foo = 0; for (int64_t i = 0; i < cnt; i++) { foo += !strcmp(de[i].name, "foo"); Foo += !strcmp(de[i].name, "Foo"); }
        CHECK(foo == 1 && Foo == 1, "the listing shows foo and Foo");
        CHECK(h_fs_DeleteFile("save:/savedata0.bin") == RES_OK && h_fs_Commit("save") == RES_OK, "the game erases the moved file and commits");
        g_nmnt = 0;
        CHECK(h_fs_MountSave("save", NULL) == RES_OK && h_fs_OpenFile(&h, "save:/savedata0.bin", MODE_READ) != RES_OK, "an erased file stays erased at the next mount");
        CHECK(read_fs("save:/both.bin", got, sizeof got) && !strcmp(got, "new") && read_fs("save:/m/a", got, sizeof got) && !strcmp(got, "ma"), "a second mount changes nothing else");
#undef OLD
        g_nmnt = 0;
    }

    printf("⑩ stale writable handles rejected after rollback\n");
    {   char s1[1100], s2[1100], f1[1200], f2[1200];
        snprintf(s1, sizeof s1, "%s/stale1", root); snprintf(s2, sizeof s2, "%s/stale2", root);
        mkdir(s1, 0755); mkdir(s2, 0755);
        unsetenv("DM_TEST_FS_FAIL"); unsetenv("DM_TEST_FS_FAILAT");
        setenv("DM_SAVE", s1, 1); g_nmnt = 0;
        CHECK(h_fs_MountSave("save", NULL) == RES_OK && mount_ex("save2", s2, 0, 1) == RES_OK, "mount two independent transactional saves");
        CHECK(h_fs_CreateFile("save:/stale", 0) == RES_OK && write_save("save:/stale", "orig") == RES_OK && h_fs_Commit("save") == RES_OK, "commit original bytes to save:/stale");
        CHECK(h_fs_CreateFile("save2:/peer", 0) == RES_OK && write_save("save2:/peer", "peer0") == RES_OK && h_fs_Commit("save2") == RES_OK, "commit original bytes to save2:/peer");
        uint64_t h = 0, h2 = 0, h_new = 0;
        CHECK(h_fs_OpenFile(&h, "save:/stale", MODE_WRITE) == RES_OK, "open writable handle on save:/stale");
        CHECK(h_fs_OpenFile(&h2, "save2:/peer", MODE_WRITE) == RES_OK, "open writable handle on unaffected save2:/peer");
        g_fail_left = 1; g_fail_e = EFAULT;
        CHECK(h_fs_WriteFile(h, 0, "bad", 3, NULL) == RES_FAIL, "injected bad write fails and taints save");
        CHECK(h_fs_Commit("save") == RES_FAIL, "commit rolls back save while handle h remains open");
        snprintf(f1, sizeof f1, "%s/stale", s1); snprintf(f2, sizeof f2, "%s/peer", s2);
        CHECK(same(f1, "orig"), "committed save:/stale remains orig after rollback");
        CHECK(h_fs_WriteFile(h, 0, "after", 5, NULL) == RES_FAIL, "WriteFile rejects stale handle after rollback");
        CHECK(h_fs_SetFileSize(h, 1) == RES_FAIL, "SetFileSize rejects stale handle after rollback");
        CHECK(h_fs_SetFileSize(h2, 5) == RES_OK && h_fs_WriteFile(h2, 0, "peer1", 5, NULL) == RES_OK, "unaffected second transaction handle still writes and resizes");
        h_fs_CloseFile(h2);
        CHECK(h_fs_Commit("save2") == RES_OK && same(f2, "peer1"), "unaffected second transaction commits peer1");
        h_fs_CloseFile(h);
        CHECK(h_fs_OpenFile(&h_new, "save:/stale", MODE_WRITE) == RES_OK, "close and reopen save:/stale (FD reuse)");
        CHECK(h_fs_SetFileSize(h_new, 8) == RES_OK && h_fs_WriteFile(h_new, 0, "replaced", 8, NULL) == RES_OK, "reopened handle writes replacement bytes");
        h_fs_CloseFile(h_new);
        CHECK(h_fs_Commit("save") == RES_OK && same(f1, "replaced"), "commit succeeds and on-disk save:/stale equals replaced");
        g_nmnt = 0;
    }

    printf("⑪ final save publication failure notifies the front end and stays retryable\n");
    {   char s3[1100], f3[1200], wf3[1200], neu[1200], tgt[1200];
        snprintf(s3, sizeof s3, "%s/pubfail", root); snprintf(f3, sizeof f3, "%s/slot", s3); snprintf(tgt, sizeof tgt, "%s/pubtarget", root);
        mkdir(s3, 0755); mkdir(tgt, 0755);
        unsetenv("DM_TEST_FS_FAIL"); unsetenv("DM_TEST_FS_FAILAT");
        setenv("DM_SAVE", s3, 1); g_nmnt = 0;
        CHECK(h_fs_MountSave("save", NULL) == RES_OK, "mount transactional save for final-publish test"); snprintf(wf3, sizeof wf3, "%s/slot", g_mnt[0].dir); snprintf(neu, sizeof neu, "%s/new", g_mnt[0].own);
        CHECK(h_fs_CreateFile("save:/slot", 0) == RES_OK && write_save("save:/slot", "base") == RES_OK && h_fs_Commit("save") == RES_OK, "commit initial base bytes");
        // Mount-list Commit: final clone ENOSPC notifies once with ENOSPC, preserves committed bytes and clean work tree, and retry publishes without another alert. (The single-mount Commit, the one Smash calls, waits: ⑭ B.)
        const char *list[] = {"save"};
        CHECK(write_save("save:/slot", "edit2") == RES_OK, "write edit2 to working save");
        int nf0 = g_nfail; g_lasterr = 0; g_clone_err = ENOSPC;
        CHECK(h_fs_CommitList(list, 1) == RES_FAIL && g_nfail == nf0 + 1 && g_lasterr == ENOSPC,
              "CommitList returns failure and notifies once with ENOSPC on final clone failure (count=%d errno=%d)", g_nfail - nf0, g_lasterr);
        CHECK(same(f3, "base") && same(wf3, "edit2") && access(neu, F_OK) != 0,
              "CommitList failure keeps previous committed bytes, preserves clean work save, and leaves no new one");
        g_clone_err = 0;
        CHECK(h_fs_CommitList(list, 1) == RES_OK && g_nfail == nf0 + 1 && same(f3, "edit2"),
              "clearing fault and retrying CommitList publishes edit2 without another alert");
        // What a Commit left and cannot be cleared also notifies with the original errno and stays retryable.
        CHECK(write_save("save:/slot", "edit3") == RES_OK, "stage edit3 with a new one left behind that cannot be cleared"); mkdir(neu, 0755); snprintf(tgt, sizeof tgt, "%s/x", neu); put(tgt, "x"); chmod(neu, 0555);
        nf0 = g_nfail; g_lasterr = 0;
        CHECK(h_fs_CommitList(list, 1) == RES_FAIL && g_nfail == nf0 + 1 && g_lasterr == EACCES && same(f3, "edit2") && same(wf3, "edit3"),
              "Commit notifies once with EACCES when clearing it fails and preserves committed/work saves");
        CHECK(chmod(neu, 0755) == 0 && h_fs_CommitList(list, 1) == RES_OK && g_nfail == nf0 + 1 && same(f3, "edit3"),
              "once it can be cleared, retrying Commit publishes edit3 without another alert");
        g_nmnt = 0;
    }

    printf("⑪b the save folder is a link to one that was moved by hand\n");
    {   char there[1100], link[1100], in_there[1200], in_link[1200], neu[1110]; struct stat st;
        snprintf(there, sizeof there, "%s/moved", root); snprintf(link, sizeof link, "%s/linked", root); snprintf(in_there, sizeof in_there, "%s/a", there); snprintf(in_link, sizeof in_link, "%s/a", link); snprintf(neu, sizeof neu, "%s.new", link);
        mkdir(there, 0755); put(in_there, "before"); setenv("DM_SAVE", link, 1); g_nmnt = 0;
        CHECK(symlink(there, link) == 0 && h_fs_MountSave("save", NULL) == RES_OK && !g_mnt[0].ro, "a save folder that is a link mounts writable");
        CHECK(write_save("save:/a", "first") == RES_OK && h_fs_Commit("save") == RES_OK && same(in_link, "first"), "the first save goes through");
        CHECK(write_save("save:/a", "second") == RES_OK && h_fs_Commit("save") == RES_OK && same(in_link, "second"), "and so does the second");
        CHECK(!lstat(link, &st) && S_ISDIR(st.st_mode) && lstat(neu, &st) && same(in_there, "before"), "the save lies where the link was, nothing is left beside it, and what the link pointed to is untouched");
        g_nmnt = 0;
    }

    printf("⑪c a link lies beside it as .new, as an older Smash called its own, and a link to another disk\n");
    {   char there[1100], link[1100], in_there[1200], in_link[1200], in_deep[1300], neu[1110], gone[1100]; struct stat st;
        for (int k = 0; k < 3; k++) {   // what the .new leads to: the folder it led to before, nothing; and nothing, met by a Commit
            snprintf(there, sizeof there, "%s/left%d", root, k); snprintf(link, sizeof link, "%s/leftsave%d", root, k); snprintf(in_there, sizeof in_there, "%s/a", there); snprintf(in_link, sizeof in_link, "%s/a", link); snprintf(neu, sizeof neu, "%s.new", link); snprintf(gone, sizeof gone, "%s/nowhere%d", root, k);
            mkdir(there, 0755); put(in_there, "before"); mkdir(link, 0755); put(in_link, "today"); setenv("DM_SAVE", link, 1); g_nmnt = 0; g_waits = 0;
            if (k < 2) CHECK(!symlink(k ? gone : there, neu), "a link lies there as .new, to %s", k ? "nothing" : "a folder");
            CHECK(h_fs_MountSave("save", NULL) == RES_OK && !g_mnt[0].ro, "the save mounts writable");
            if (k == 2) CHECK(!symlink(gone, neu), "a link to nothing appears there while the game runs");
            CHECK(write_save("save:/a", "tomorrow") == RES_OK && h_fs_Commit("save") == RES_OK && same(in_link, "tomorrow") && !g_waits, "the save goes through at once");
            CHECK(!lstat(link, &st) && S_ISDIR(st.st_mode) && !lstat(neu, &st) && S_ISLNK(st.st_mode) && same(in_there, "before") && lstat(gone, &st), "it is a folder of its own, the link is still there, and what it led to is as it was");
        }
        snprintf(there, sizeof there, "%s/disk", root); snprintf(link, sizeof link, "%s/disklink", root); snprintf(in_there, sizeof in_there, "%s/a", there); snprintf(in_link, sizeof in_link, "%s/a", link); snprintf(neu, sizeof neu, "%s.new", link);
        mkdir(there, 0755); put(in_there, "before"); snprintf(in_deep, sizeof in_deep, "%s/deep", there); mkdir(in_deep, 0755); strlcat(in_deep, "/b", sizeof in_deep); put(in_deep, "deep"); snprintf(in_deep, sizeof in_deep, "%s/deep/b", link);
        setenv("DM_SAVE", link, 1); g_nmnt = 0; g_waits = 0; g_clone_exdev = 1;
        CHECK(!symlink(there, link) && h_fs_MountSave("save", NULL) == RES_OK && !g_mnt[0].ro, "a link to another disk mounts writable");
        CHECK(write_save("save:/a", "first") == RES_OK, "a write"); save_poison(EFBIG); CHECK(h_fs_Commit("save") == RES_FAIL && read_fs("save:/a", gone, sizeof gone) && !strcmp(gone, "before"), "one that is refused goes back to what the disk holds");
        for (int k = 0; k < 2; k++) CHECK(write_save("save:/a", k ? "second" : "first") == RES_OK && h_fs_Commit("save") == RES_OK && same(in_link, k ? "second" : "first") && same(in_deep, "deep") && !g_waits, "save %d goes through, whole", k + 1);
        CHECK(!lstat(link, &st) && S_ISDIR(st.st_mode) && lstat(neu, &st) && same(in_there, "before"), "it lies where the link was, and the other disk is as it was");
        g_clone_exdev = 0; g_nmnt = 0;
    }

    printf("⑪d an older save is put in place by hand while the game runs\n");
    {   char dir[1100], f[1200], away[1100], older[1200], of[1300], name[1200]; g_nmnt = 0; g_waits = 0;
        snprintf(dir, sizeof dir, "%s/byhand", root); snprintf(f, sizeof f, "%s/a", dir); snprintf(older, sizeof older, "%s/older", root); snprintf(of, sizeof of, "%s/a", older);
        mkdir(dir, 0755); put(f, "today"); setenv("DM_SAVE", dir, 1);
        CHECK(h_fs_MountSave("save", NULL) == RES_OK && write_save("save:/a", "now") == RES_OK && h_fs_Commit("save") == RES_OK && write_save("save:/a", "now") == RES_OK && h_fs_Commit("save") == RES_OK && put_there(root, NULL) == 0, "ordinary saves leave nothing beside them");
        for (int k = 0; k < 4; k++) {   // within a second or two; the last one while the disk has no room for a name
            char was[8], mine[8]; snprintf(was, sizeof was, "old%d", k); snprintf(mine, sizeof mine, "new%d", k); mkdir(older, 0755); put(of, was); snprintf(away, sizeof away, "%s/taken%d", root, k); g_waits = 0; if (k == 3) { g_name_left = 5; g_wait_file = f; g_wait_want = was; g_wait_bad = 0; g_on_wait = wait_look; }
            CHECK(!rename(dir, away) && !rename(older, dir) && write_save("save:/a", mine) == RES_OK && h_fs_Commit("save") == RES_OK && late_runs() == (k == 3) && same(f, mine), "%d: his save is moved away and an older one put there; the next save goes through", k + 1);
            CHECK(put_there(root, was) == 1 && put_there(root, NULL) == k + 1, "%d: the older one is kept beside it, and so are those before", k + 1);
            if (k == 3) CHECK(g_waits == 5 && !g_wait_bad, "no room for a name: the save is owed and tried on (%d waits), and the older one stays where he put it", g_waits);
            g_on_wait = NULL;
        }
        mkdir(older, 0755); put(of, "old4"); snprintf(away, sizeof away, "%s/taken4", root); g_swap_err = EIO; g_swap_left = 2; g_waits = 0;
        CHECK(!rename(dir, away) && !rename(older, dir) && write_save("save:/a", "new4") == RES_OK && h_fs_Commit("save") == RES_OK && g_waits == 2 && same(f, "new4") && put_there(root, "old4") == 1 && put_there(root, NULL) == 5, "a swap that fails twice: kept once, and nothing half made beside it");
        CHECK(write_save("save:/a", "on") == RES_OK && h_fs_Commit("save") == RES_OK && put_there(root, NULL) == 5, "the save after that keeps nothing more");
        snprintf(away, sizeof away, "%s/taken5", root); snprintf(name, sizeof name, "%s/taken4", root); snprintf(of, sizeof of, "%s/a", name);
        CHECK(!rename(dir, away) && !symlink(name, dir) && write_save("save:/a", "link") == RES_OK && h_fs_Commit("save") == RES_OK && same(f, "link") && same(of, "new3") && put_there(root, NULL) == 5, "a link put there: what it points to is untouched, and nothing is kept");
        g_nmnt = 0; CHECK(h_fs_MountSave("save", NULL) == RES_OK && put_there(root, NULL) == 5 && write_save("save:/a", "again") == RES_OK && h_fs_Commit("save") == RES_OK && put_there(root, NULL) == 5, "the next start leaves them all alone");
        g_nmnt = 0;
    }

    printf("⑫ SD card mount creates nested folder, serves read/write, and releases name on Unmount\n");
    {   char sd[1100], sdfile[1200], blocker[1100], got[64] = {0};
        snprintf(sd, sizeof sd, "%s/nested/sdmc", root);
        snprintf(sdfile, sizeof sdfile, "%s/mod.txt", sd);
        snprintf(blocker, sizeof blocker, "%s/sd_blocker", root);
        put(blocker, "not-a-dir");
        g_nmnt = 0;
        CHECK(h_fs_IsSdCardInserted() == 1, "IsSdCardInserted reports inserted");
        setenv("DM_SDCARD", blocker, 1);
        CHECK(h_fs_MountSdCard("sdmc") == RES_FAIL && !h_fs_IsMounted("sdmc"), "MountSdCard fails when DM_SDCARD is a regular file");
        setenv("DM_SDCARD", sd, 1);
        CHECK(h_fs_MountSdCard("sdmc") == RES_OK && h_fs_IsMounted("sdmc"), "MountSdCard creates missing nested DM_SDCARD and mounts it");
        CHECK(h_fs_CreateFile("sdmc:/mod.txt", 0) == RES_OK && write_save("sdmc:/mod.txt", "fast") == RES_OK, "write file on sdmc:");
        CHECK(same(sdfile, "fast") && read_fs("sdmc:/mod.txt", got, sizeof got) && !strcmp(got, "fast"), "read file back from sdmc:");
        h_fs_Unmount("sdmc");
        CHECK(!h_fs_IsMounted("sdmc"), "Unmount releases SD card mount name");
        CHECK(h_fs_MountSdCardDebug("sdmc") == RES_OK && h_fs_IsMounted("sdmc"), "MountSdCardForDebug remounts released name");
        h_fs_Unmount("sdmc");
        unsetenv("DM_SDCARD");
        g_nmnt = 0;
    }

    printf("⑬ host file opened on descriptor 0 works end-to-end and stays distinct from handle 0\n");
    {   char s4[1100], f4[1200], lp[1200];
        snprintf(s4, sizeof s4, "%s/fd0save", root);
        snprintf(f4, sizeof f4, "%s/data.bin", s4);
        snprintf(lp, sizeof lp, "%s/fd0.log", root);
        mkdir(s4, 0755);
        put(f4, "hello");
        fflush(NULL);
        pid_t pid = fork();
        if (!pid) {
            int bad = 0;
            if (g_fslog) fclose(g_fslog);
            g_fslog = NULL; g_fslog_ready = 0;
            setenv("DM_SAVE", s4, 1);
            setenv("DM_FSLOG", lp, 1);
            g_nmnt = 0;
            if (h_fs_MountSave("save", NULL) != RES_OK) _exit(1);
            close(STDIN_FILENO);
            if (fcntl(0, F_GETFD) != -1 || errno != EBADF) _exit(2);
            uint64_t h = 0; size_t got = 0; int64_t sz = -1; char buf[32] = {0};
            if (h_fs_OpenFile(&h, "save:/data.bin", MODE_READ | MODE_WRITE) != RES_OK) bad |= 1;
            if (!h || (h & 15) || fh_fd(FH_IN(h)) != 0) bad |= 2;
            if (h_fs_GetFileOpenMode(h) != (MODE_READ | MODE_WRITE) || h_fs_GetFileOpenMode(0) != 0) bad |= 4;
            if (h_fs_GetFileSize(&sz, h) != RES_OK || sz != 5) bad |= 8;
            if (h_fs_ReadFile(&got, h & ~7ull, 0, buf, sizeof buf) != RES_OK || got != 5 || memcmp(buf, "hello", 5)) bad |= 16;
            if (h_fs_SetFileSize(h, 8) != RES_OK || h_fs_WriteFile(h, 0, "fd0works", 8, NULL) != RES_OK) bad |= 32;
            if (h_fs_GetFileSize(&sz, h) != RES_OK || sz != 8 ||
                h_fs_ReadFile(&got, h, 0, buf, sizeof buf) != RES_OK || got != 8 || memcmp(buf, "fd0works", 8)) bad |= 64;
            got = 99;
            if (h_fs_ReadFile(&got, 0, 0, buf, 4) != RES_FAIL || got != 0 ||
                h_fs_WriteFile(0, 0, "x", 1, NULL) != RES_FAIL ||
                h_fs_GetFileSize(&sz, 0) != RES_FAIL ||
                h_fs_SetFileSize(0, 1) != RES_FAIL) bad |= 128;
            h_fs_CloseFile(0);
            if (fcntl(0, F_GETFD) == -1) bad |= 256;   // CloseFile(0) must not close fd 0
            h_fs_CloseFile(h);
            if (fcntl(0, F_GETFD) != -1 || errno != EBADF || h_fs_GetFileOpenMode(h) != 0) bad |= 512;
            if (h_fs_Commit("save") != RES_OK) bad |= 1024;
            if (g_fslog) fclose(g_fslog);
            _exit(bad ? 10 + __builtin_ctz((unsigned)bad) : 0);
        }
        int st = 0; waitpid(pid, &st, 0);
        CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "fd 0 open/read/write/size/close/commit all succeed (exit=%d)", WIFEXITED(st) ? WEXITSTATUS(st) : -1);
        CHECK(same(f4, "fd0works"), "committed file written through fd 0 has expected bytes");
        char logbuf[1024] = {0}; FILE *lf = fopen(lp, "r");
        if (lf) { fread(logbuf, 1, sizeof logbuf - 1, lf); fclose(lf); }
        CHECK(strstr(logbuf, "\tsave:/data.bin\t") != NULL, "DM_FSLOG records guest path for fd 0");
    }

    printf("⑭ a save that cannot be written now waits, and Smash is told only that it is done\n");
    {   static char s5[1100], f5[1300], wf5[1300]; uint64_t n; int nf;
        snprintf(s5, sizeof s5, "%s/wait", root); snprintf(f5, sizeof f5, "%s/slot", s5);
        mkdir(s5, 0755); put(f5, "AAAA");
        unsetenv("DM_TEST_FS_FAIL"); unsetenv("DM_TEST_FS_FAILAT"); g_clone_err = 0; g_clone_left = -1; g_fail_left = 0;
        g_wait_file = f5; g_wait_locked = g_wait_bad = g_wait_unsaid = 0;

        printf("  A: no room at the start\n");
        setenv("DM_SAVE", s5, 1); g_nmnt = 0; nf = g_nfail; g_lasterr = 0; g_waits = 0;
        g_clone_err = ENOSPC; g_clone_left = 6;
        CHECK(h_fs_MountSave("save", NULL) == RES_OK && g_nfail == nf + 1 && g_lasterr == ENOSPC && !g_waits, "the game starts at once and the player is told (%d times, errno=%d)", g_nfail - nf, g_lasterr);
        CHECK(read_fs("save:/slot", got, sizeof got) && !strcmp(got, "AAAA"), "the save reads (%s)", got);
        CHECK(h_fs_Commit("save") == RES_OK && same(f5, "AAAA"), "a Commit with nothing written changes nothing");
        CHECK(g_lastwaits && !dm_fs_save_waiting(), "the player is told that it will be saved later; nothing waits yet");
        g_wait_want = "AAAA"; g_on_wait = wait_look; n = dm_fs_commit_count();
        CHECK(write_at("save:/slot", 0, "BB") == RES_OK && g_waits == 5, "the first write waits until there is room (%d times) and is done", g_waits);
        CHECK(g_nfail == nf + 2 && g_lasterr == ENOSPC, "the player is told once more, not at every try (%d in all)", g_nfail - nf);
        snprintf(wf5, sizeof wf5, "%s/slot", g_mnt[0].dir); CHECK(same(f5, "AAAA") && same(wf5, "BBAA"), "before the Commit: old save committed, new one in the work directory");
        CHECK(h_fs_Commit("save") == RES_OK && same(f5, "BBAA") && dm_fs_commit_count() == n + 1, "the Commit publishes it");
        g_clone_err = 0;

        printf("  B: no room in the Commit\n");
        CHECK(write_at("save:/slot", 2, "CC") == RES_OK, "the game writes only what changed");
        g_clone_err = ENOSPC; g_clone_left = 5; g_waits = 0; nf = g_nfail; g_lasterr = 0; g_wait_want = "BBAA"; n = dm_fs_commit_count();
        CHECK(h_fs_Commit("save") == RES_OK && g_waits == 3, "the Commit tries for some seconds (%d waits) and answers OK: Smash's one thread for the save is free again", g_waits);
        CHECK(same(f5, "BBAA") && dm_fs_commit_count() == n && dm_fs_save_waiting(), "nothing is published yet, and the quit question knows it");
        CHECK(read_fs("save:/slot", got, sizeof got) && !strcmp(got, "BBCC"), "the game reads what it saved (%s)", got);
        CHECK(late_runs() && g_waits == 5 && !dm_fs_save_waiting(), "it is tried on until there is room (%d waits in all), and nothing waits any more", g_waits);
        CHECK(g_nfail == nf + 1 && g_lasterr == ENOSPC, "the player is told once (%d times, errno=%d)", g_nfail - nf, g_lasterr);
        CHECK(same(f5, "BBCC") && dm_fs_commit_count() == n + 1, "that save is published, once");
        g_clone_err = 0;

        printf("  C: no room in a write\n");
        g_part = 1; g_fail_left = 5; g_fail_e = ENOSPC; g_waits = 0; nf = g_nfail; g_lasterr = 0; g_wait_want = "BBCC";
        CHECK(write_at("save:/slot", 0, "DDD") == RES_OK && g_waits == 5, "the write waits with one byte of three done (%d times) and is finished", g_waits);
        CHECK(g_nfail == nf + 1 && g_lasterr == ENOSPC, "the player is told once (%d times, errno=%d)", g_nfail - nf, g_lasterr);
        CHECK(h_fs_Commit("save") == RES_OK && same(f5, "DDDC"), "the Commit publishes all of it");
        CHECK(write_at("save:/slot", 3, "E") == RES_OK && h_fs_Commit("save") == RES_OK && same(f5, "DDDE"), "and the next range lands on it: no mix of two states");

        printf("  the last step of the Commit: the copy is made, but its swap with the old save fails\n");
        for (int times = 2; times <= 5; times += 3) {
            CHECK(write_at("save:/slot", 0, "S") == RES_OK, "the game writes what changed");
            g_swap_err = EIO; g_swap_left = times; g_waits = 0; nf = g_nfail; g_wait_want = "DDDE"; n = dm_fs_commit_count();
            CHECK(h_fs_Commit("save") == RES_OK && g_waits == (times < 3 ? times : 3) && dm_fs_save_waiting() == (times > 3), "%d times: the Commit answers OK after %d waits", times, g_waits);
            CHECK(late_runs() == (times > 3) && g_waits == times && !g_swap_left, "and it is tried as often as it fails");
            CHECK(same(f5, "SDDE") && dm_fs_commit_count() == n + 1 && only_save(g_mnt[0].own), "the new save is published, once, and nothing else is left");
            CHECK(g_nfail == nf + (times > 3), "the player is told %d times", g_nfail - nf);
            g_wait_want = "SDDE"; CHECK(write_at("save:/slot", 0, "D") == RES_OK && h_fs_Commit("save") == RES_OK && same(f5, "DDDE"), "and the next save lands on it");
        }
        CHECK(!g_wait_locked, "no lock was held in any wait (%d were)", g_wait_locked);
        CHECK(!g_wait_unsaid && !dm_fs_save_waiting() && g_lastwaits, "in every wait the quit question was told of it (%d times not), and not after the last one", g_wait_unsaid);
        CHECK(!g_wait_bad, "in every wait the committed save was the last whole one, and no new one lay beside it");

        printf("  a Commit is still to be written, and the game goes on\n");
        {   uint64_t t; char want[8];
#define OWE(text) do { g_clone_err = EACCES; g_clone_left = -1; g_waits = 0; CHECK(write_at("save:/slot", 0, text) == RES_OK && h_fs_Commit("save") == RES_OK && g_waits == 3 && dm_fs_save_waiting(), "a Commit that cannot be published is answered after %d waits", g_waits); } while (0)
            g_wait_want = "DDDE"; g_on_wait = NULL; nf = g_nfail; n = dm_fs_commit_count(); OWE("7");
            g_waits = 0; CHECK(write_at("save:/slot", 1, "6") == RES_OK && h_fs_Commit("save") == RES_OK && !g_waits && same(f5, "DDDE"), "the next Commit fails too and answers at once");
            g_part = 1; g_fail_left = 5; g_fail_e = ENOSPC; CHECK(write_at("save:/slot", 1, "DD") == RES_OK && g_waits == 5 && h_fs_Commit("save") == RES_OK, "a write that finds no room waits as ever (%d times)", g_waits);
            CHECK(g_nfail == nf + 1, "and all this time the player is told once (%d times)", g_nfail - nf);
            g_waits = 3; g_seen = 0; g_wrote = RES_FAIL; g_on_wait = wait_since; CHECK(late_runs() && g_wrote == RES_OK && g_seen == 10, "there is room again after the game began to write: %d of 9 tries publish nothing, then its Commit publishes all of it", g_seen - 1);
            CHECK(dm_fs_commit_count() == n + 1 && !dm_fs_save_waiting() && same(f5, "798E"), "one save was published, the whole one, and nothing waits any more"); g_on_wait = NULL;

            OWE("5"); g_clone_err = 0; g_waits = 0; CHECK(write_at("save:/slot", 1, "5") == RES_OK && h_fs_Commit("save") == RES_OK && !g_waits && same(f5, "558E") && !dm_fs_save_waiting(), "the next Commit comes first and publishes both");
            n = dm_fs_commit_count(); CHECK(late_runs() && dm_fs_commit_count() == n && same(f5, "558E"), "and the thread finds nothing to do");

            char dev[1200]; snprintf(dev, sizeof dev, "%s-second", s5); OWE("4"); g_clone_err = 0;
            CHECK(mount_ex("dev", dev, 0, 1) == RES_OK && (strlcat(dev, "/slot", sizeof dev), 1) && h_fs_CreateFile("dev:/slot", 0) == RES_OK && write_save("dev:/slot", "OWN") == RES_OK && h_fs_Commit("dev") == RES_OK && same(dev, "OWN") && same(f5, "558E") && dm_fs_save_waiting(), "another save is written meanwhile: it is published, this one still waits");
            CHECK(late_runs() && same(f5, "458E") && same(dev, "OWN"), "and is published after it"); h_fs_Unmount("dev");

            OWE("3"); h_fs_Unmount("save"); CHECK(h_fs_MountSave("save", NULL) == RES_OK && read_fs("save:/slot", got, sizeof got) && !strcmp(got, "358E") && dm_fs_save_waiting(), "unmounted and mounted again: the game still reads what it saved (%s)", got);
            g_clone_err = 0; CHECK(late_runs() && same(f5, "358E"), "and it is published");
            OWE("2"); nf = g_nfail; CHECK(write_at("save:/slot", 1, "2") == RES_OK && (h_fs_Unmount("save"), 1) && g_nfail == nf + 1 && !g_lastwaits && !dm_fs_save_waiting(), "unmounted in the middle of a save: neither is published, and the player is told");
            g_clone_err = 0; CHECK(late_runs() && h_fs_MountSave("save", NULL) == RES_OK && read_fs("save:/slot", got, sizeof got) && !strcmp(got, "358E") && same(f5, "358E"), "the last whole save is there (%s)", got);

            OWE("1"); nf = g_nfail; g_clone_err = 0; save_poison(EFBIG); n = dm_fs_commit_count();
            CHECK(h_fs_Commit("save") == RES_FAIL && g_nfail == nf + 1 && !g_lastwaits && !dm_fs_save_waiting() && late_runs() && dm_fs_commit_count() == n + 1 && same(f5, "158E"), "the next Commit has to be refused: the player is told, and the one still owed is published before it");
            OWE("0"); save_poison(EFBIG); CHECK(h_fs_Commit("save") == RES_FAIL && !dm_fs_save_waiting() && same(f5, "158E"), "without room it goes with the refused one, and the last whole save stays"); g_clone_err = 0; late_runs();

            printf("  a Commit is owed, and one more call of the game before there is room again\n");
            for (int k = 0; k < STILL + REAL; k++) for (int out = 0; out < (k < STILL ? 2 : 1); out++) {
                g_on_wait = NULL; h_fs_Unmount("save"); snprintf(want, sizeof want, "rm -rf"); char sh[3000]; snprintf(sh, sizeof sh, "rm -rf '%s'/*; mkdir -p '%s'/d '%s'/locked '%s'/part/hold; printf 358E >'%s'/slot; for f in x locked/f part/a part/b part/c part/d part/e part/f part/g part/hold/f; do printf 1 >'%s'/$f; done", s5, s5, s5, s5, s5, s5);
                if (system(sh) || h_fs_MountSave("save", NULL) != RES_OK) { CHECK(0, "the test cannot make its save"); break; }
                char text[2] = {(char)('A' + k), 0}, now[8]; snprintf(now, sizeof now, "%c58E", text[0]); g_clone_err = EACCES; g_clone_left = -1; g_waits = 0;
                const int owed = write_at("save:/slot", 0, text) == RES_OK && h_fs_Commit("save") == RES_OK && dm_fs_save_waiting(), right = one_call(k);
                g_clone_err = 0; g_waits = g_seen = g_helped = 0; g_wait_want = "358E"; g_wrote = RES_OK; g_on_wait = wait_help;
                if (k < STILL) { if (out) g_at_exit(); const int at_exit = same(f5, now); late_runs(); CHECK(owed && right && !g_helped && same(f5, now) && (!out || at_exit), "%s: the owed save is published %s", call_name[k], out ? "on the way out" : "by itself"); }
                else { g_at_exit(); const int left = same(f5, "358E"); late_runs(); const int bad = k >= STILL + REAL - 2; CHECK(owed && right && left && g_helped && g_seen == 6 && (g_wrote != RES_OK) == bad && !same(f5, bad ? now : "358E"), "%s: nothing is published until the next Commit%s", call_name[k], bad ? ", which is refused" : ""); }
                g_part = 0; g_fail_left = 0; g_clone_err = 0;
            }
            g_on_wait = NULL; h_fs_Unmount("save"); put(f5, "158E"); h_fs_MountSave("save", NULL);

            g_no_thread = 1; g_clone_err = EACCES; g_clone_left = 7; g_waits = 0; CHECK(write_at("save:/slot", 0, "D") == RES_OK && h_fs_Commit("save") == RES_OK && g_waits == 7 && same(f5, "D58E"), "no thread can be had: the Commit waits until it is written (%d times)", g_waits); g_no_thread = 0; g_clone_err = 0;

            for (int room = 0; room < 2; room++) { fflush(NULL); pid_t pid = fork(); if (!pid) { OWE("0"); if (room) g_clone_err = 0; fails = 0; if (g_at_exit) g_at_exit(); _exit(same(f5, room ? "058E" : "D58E") ? 42 : 3); }
                int st = 0; waitpid(pid, &st, 0); CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 42, "Smash quits while one waits, %s", room ? "and there is room now: it is published on the way out" : "still no room: the last whole save stays"); }

            // For real: the thread and the game's own Commits at the same time, with room or without
            g_late_real = g_wait_threads = 1; g_on_wait = NULL; int bad = 0; t = clock_gettime_nsec_np(CLOCK_MONOTONIC); g_waits = 0;
            for (int i = 0; i < 300; i++) { snprintf(want, sizeof want, "%04d", i); char is[8] = ""; g_clone_err = i % 3 ? EACCES : 0;
                bad |= write_at("save:/slot", 0, want) != RES_OK || (usleep(i % 7 * 100), write_at("save:/slot", 2, want + 2)) != RES_OK || h_fs_Commit("save") != RES_OK; read_file(f5, is, sizeof is); bad |= i % 3 ? 0 : strcmp(is, want) != 0;
                g_clone_err = 0; usleep(i % 5 * 300); }
            for (int i = 0; i < 4000 && dm_fs_save_waiting(); i++) usleep(500);
            CHECK(!bad && !dm_fs_save_waiting() && same(f5, "0299"), "300 saves with a thread that tries beside them: each is published whole (%.1f s)", (clock_gettime_nsec_np(CLOCK_MONOTONIC) - t) / 1e9);
            usleep(20000); g_late_real = g_wait_threads = 0;
            CHECK(write_at("save:/slot", 0, "DDDE") == RES_OK && h_fs_Commit("save") == RES_OK && same(f5, "DDDE"), "and saving goes on as usual"); g_wait_want = "DDDE"; g_waits = 0;
        }

        printf("  the drive, permissions, file handles\n");
        static const int waits_for[] = {EIO, EDQUOT, EROFS, EACCES, EMFILE, ENOMEM};
        g_on_wait = NULL;
        for (size_t i = 0; i < sizeof waits_for / sizeof *waits_for; i++) {
            char one[2] = {(char)('a' + i), 0}, want[5]; snprintf(want, sizeof want, "DD%sE", one);
            g_fail_left = 1; g_fail_e = waits_for[i]; Result r = write_at("save:/slot", 2, one);
            g_clone_err = waits_for[i]; g_clone_left = 1; Result rc = h_fs_Commit("save"); g_clone_err = 0;
            CHECK(r == RES_OK && rc == RES_OK && same(f5, want), "errno %d once in the write and once in the Commit: both answer OK, committed %s", waits_for[i], want);
        }

        printf("  a write that waits and then cannot be done at all\n");
        g_fail_left = 3; g_fail_e = ENOSPC; g_waits = 0; g_on_wait = wait_hopeless;
        CHECK(write_at("save:/slot", 0, "X") == RES_FAIL && g_waits == 2 && !dm_fs_save_waiting(), "it gives up after %d waits, and nothing waits any more", g_waits);
        g_on_wait = NULL; CHECK(h_fs_Commit("save") == RES_FAIL && !g_lastwaits, "its Commit is refused, and the player is told that this save is not tried again");

        printf("  the save is unmounted while a write waits\n");
        g_fail_left = 5; g_fail_e = ENOSPC; g_waits = 0; g_on_wait = wait_unmount;
        CHECK(write_at("save:/slot", 0, "X") == RES_FAIL && g_waits == 1 && !dm_fs_save_waiting(), "it gives up after %d wait", g_waits);
        g_fail_left = 0; g_on_wait = NULL; CHECK(h_fs_MountSave("save", NULL) == RES_OK, "and the save mounts again");

        printf("  a Commit of another thread while a write waits half done\n");
        g_wait_threads = 1; g_waits = 0; g_part = 1; g_fail_e = ENOSPC; g_fail_left = 1 << 30;
        pthread_t writer, committer; Result wrote = RES_FAIL, committed = RES_FAIL;
        pthread_create(&writer, NULL, wait_writer, &wrote);
        for (int i = 0; i < 4000 && !g_waits; i++) usleep(500);
        char before[8] = ""; read_file(f5, before, sizeof before);
        pthread_create(&committer, NULL, wait_committer, &committed);
        int seen = g_waits; for (int i = 0; i < 4000 && g_waits < seen + 40; i++) usleep(500);
        CHECK(g_waits >= seen + 40 && same(f5, before), "both wait, and the committed save is still %s", before);
        pthread_mutex_lock(&g_path_lock); pthread_mutex_lock(&g_lock); int said = dm_fs_save_waiting(); pthread_mutex_unlock(&g_lock); pthread_mutex_unlock(&g_path_lock);
        CHECK(said, "the quit question has its answer while somebody holds the save's locks");
        g_fail_left = 0; pthread_join(writer, NULL); pthread_join(committer, NULL);
        CHECK(wrote == RES_OK && committed == RES_OK && same(f5, "FFFF"), "room again: the write is finished first, then published whole");
        CHECK(!dm_fs_save_waiting(), "and nothing waits any more");
        g_wait_threads = 0;

        printf("  the game ended (quit, crash, power cut) while a save waits\n");
        for (int in_commit = 0; in_commit < 2; in_commit++) {
            char s6[1100], f6[1200]; snprintf(s6, sizeof s6, "%s/ended%d", root, in_commit); snprintf(f6, sizeof f6, "%s/slot", s6); mkdir(s6, 0755); put(f6, "FFFF");   // one of its own: a running game's save is locked
            setenv("DM_SAVE", s6, 1); fflush(NULL); pid_t pid = fork();
            if (!pid) {
                g_nmnt = 0; g_waits = 0; g_on_wait = wait_end; if (h_fs_MountSave("save", NULL) != RES_OK) _exit(1);
                if (in_commit) { if (write_at("save:/slot", 0, "GG") != RES_OK) _exit(2); g_clone_err = ENOSPC; g_clone_left = -1; h_fs_Commit("save"); }
                else { g_part = 1; g_fail_e = ENOSPC; g_fail_left = 1 << 30; write_at("save:/slot", 0, "GG"); }
                _exit(3);
            }
            int st = 0; waitpid(pid, &st, 0);
            CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 42 && same(f6, "FFFF"), "ended in the %s (exit=%d): the committed save is the last whole one", in_commit ? "Commit" : "write", WIFEXITED(st) ? WEXITSTATUS(st) : -1);
            g_nmnt = 0;
            CHECK(h_fs_MountSave("save", NULL) == RES_OK && read_fs("save:/slot", got, sizeof got) && !strcmp(got, "FFFF") && write_at("save:/slot", 3, "I") == RES_OK && h_fs_Commit("save") == RES_OK && same(f6, "FFFI"),
                  "the next start begins from it and saves as usual");
        }
        setenv("DM_SAVE", s5, 1);

        printf("  the save folder is moved away while the game runs, or it could not be made at the start\n");
        {   static char s7[1100], f7[1200], away[1100], fa[1200], up[1100], s8[1200], f8[1300], to[1100], ft[1200]; struct stat st;
            snprintf(s7, sizeof s7, "%s/here", root); snprintf(f7, sizeof f7, "%s/slot", s7); snprintf(away, sizeof away, "%s/away", root); snprintf(fa, sizeof fa, "%s/slot", away);
            mkdir(s7, 0755); put(f7, "AAAA"); setenv("DM_SAVE", s7, 1); g_nmnt = 0; g_waits = 0; nf = g_nfail; n = dm_fs_commit_count();
            CHECK(h_fs_MountSave("save", NULL) == RES_OK && write_at("save:/slot", 0, "B") == RES_OK && !rename(s7, away), "it is moved after a write");
            CHECK(h_fs_Commit("save") == RES_OK && same(f7, "BAAA") && dm_fs_commit_count() == n + 1, "the Commit makes it again, with the whole save (%d waits)", g_waits);
            CHECK(same(fa, "AAAA") && only_save(g_mnt[0].own) && g_nfail == nf, "the one that was moved is untouched, nothing is left beside it, and the player reads nothing");
            CHECK(write_at("save:/slot", 1, "C") == RES_OK && h_fs_Commit("save") == RES_OK && same(f7, "BCAA") && same(fa, "AAAA"), "and the next save lands on it");
            snprintf(to, sizeof to, "%s/drive", root); snprintf(ft, sizeof ft, "%s/slot", to); mkdir(to, 0755); put(ft, "LLLL"); snprintf(s8, sizeof s8, "%s/pointer", root); snprintf(f8, sizeof f8, "%s/slot", s8);
            setenv("DM_SAVE", s8, 1); g_nmnt = 0; g_waits = 0; snprintf(away, sizeof away, "%s/drive-off", root);
            CHECK(!symlink(to, s8) && h_fs_MountSave("save", NULL) == RES_OK && write_at("save:/slot", 0, "M") == RES_OK && !rename(to, away), "a link, and what it points to goes away (a drive is taken off)");
            CHECK(h_fs_Commit("save") == RES_OK && same(f8, "MLLL") && !lstat(s8, &st) && S_ISDIR(st.st_mode) && !g_waits, "the save lies where the link was");
            snprintf(up, sizeof up, "%s/later", root); snprintf(s8, sizeof s8, "%s/save", up); snprintf(f8, sizeof f8, "%s/slot", s8); g_wait_file = up; mkdir(up, 0755);
            setenv("DM_SAVE", s8, 1); g_nmnt = 0; CHECK(h_fs_MountSave("save", NULL) == RES_OK && !rmdir(g_mnt[0].dir) && !rmdir(g_mnt[0].own) && !rmdir(s8) && !chmod(up, 0555), "a first start that may not write there");   // (its lock is there from before)
            g_nmnt = 0; g_waits = 0; g_on_wait = wait_folder;
            CHECK(h_fs_MountSave("save", NULL) == RES_OK && h_fs_CreateFile("save:/slot", 0) == RES_OK && g_waits == 5, "the game's first file waits until it may (%d times)", g_waits);
            CHECK(write_save("save:/slot", "NEW") == RES_OK && h_fs_Commit("save") == RES_OK && same(f8, "NEW"), "and the save is there");
            g_on_wait = NULL; g_nmnt = 0; setenv("DM_SAVE", s5, 1);
        }

        printf("  the disk stays full for most of an hour, first in a match, then in the menus\n");
        g_nmnt = 0; CHECK(h_fs_MountSave("save", NULL) == RES_OK && write_at("save:/slot", 0, "K") == RES_OK, "the game writes");
        nf = g_nfail; g_match = 1; g_clone_err = ENOSPC; g_clone_left = -1; g_waits = 0; g_on_wait = wait_long;
        CHECK(h_fs_Commit("save") == RES_OK && g_waits == 3 && late_runs() && g_waits == 600 && same(f5, "KFFF"), "the Commit answers, and is tried until there is room (%d waits)", g_waits);
        CHECK(g_told_first == nf + 1 && g_told_match == nf + 1, "in the match the player is told once, at the start of the wait (%d times)", g_told_match - nf);
        CHECK(g_told_after == nf + 2, "again within seconds of its end (%d times)", g_told_after - nf);
        CHECK(g_nfail == nf + 4, "and in the menus every ten minutes (%d times in all)", g_nfail - nf);
        g_on_wait = NULL; g_ahead = 0; g_nmnt = 0;

        printf("  two names of one save, both mounted without room\n");
        g_nmnt = 0; g_clone_err = ENOSPC; g_clone_left = 2;
        CHECK(h_fs_MountSave("save", NULL) == RES_OK && h_fs_MountSave("alias", NULL) == RES_OK && g_mnt[0].ro && g_mnt[1].ro, "both mount");
        g_clone_err = 0;
        CHECK(write_at("save:/slot", 0, "H") == RES_OK && write_at("alias:/slot", 1, "H") == RES_OK && h_fs_Commit("save") == RES_OK && same(f5, "HHFF"), "their writes go into one work directory");
        g_nmnt = 0;
    }

    char cmd[1200]; snprintf(cmd, sizeof cmd, "rm -rf '%s'", root); system(cmd);
    printf("== %d checks, %d failed ==\n", checks, fails);
    return fails != 0;
}
