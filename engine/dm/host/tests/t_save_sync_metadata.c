// The start copies' and snapshots' failure paths (dm/host/save_sync.c) with failing system calls: a clone, a publish or a read that fails leaves no staging, prunes nothing and
// never stops the game; the hash ignores dates and .DS_Store and sees contents, guest names and capacity records.
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/clonefile.h>
#include <sys/time.h>
#include <sys/xattr.h>
#include <unistd.h>

static int fail_start_clone, fail_start_size_clone, fail_start_publish, fail_xattr_errno;
static const char *fail_xattr_suffix, *fail_snap_clone_suffix;
static int ends(const char *s, const char *suffix) { size_t a = strlen(s), b = strlen(suffix); return a >= b && !strcmp(s + a - b, suffix); }
static int by_number(const char *path) { return !strncmp(path, "/.vol/", 6); }   // what is made for a start copy, in its staging folder
static int test_renamex_np(const char *from, const char *to, unsigned flags) {
    if (fail_start_publish && by_number(from) && !strstr(to, "/.start-stage.")) { fail_start_publish = 0; errno = EIO; return -1; }
    return renamex_np(from, to, flags);
}
static ssize_t test_getxattr(const char *path, const char *name, void *value, size_t size, u_int32_t position, int options) {
    if (fail_xattr_suffix && ends(path, fail_xattr_suffix)) { errno = fail_xattr_errno; return -1; }
    return getxattr(path, name, value, size, position, options);
}
static int test_clonefile(const char *src, const char *dst, uint32_t flags) {
    if (fail_start_clone && by_number(dst)) { fail_start_clone = 0; errno = ENOSPC; return -1; }
    if (fail_start_size_clone && by_number(dst) && ends(dst, ".size")) { fail_start_size_clone = 0; errno = ENOSPC; return -1; }
    if (fail_snap_clone_suffix && ends(dst, fail_snap_clone_suffix)) { fail_snap_clone_suffix = NULL; errno = ENOSPC; return -1; }
    return clonefile(src, dst, flags);
}
#define getxattr test_getxattr
#define clonefile test_clonefile
#define renamex_np test_renamex_np
#include "../save_sync.c"
#undef getxattr
#undef clonefile
#undef renamex_np

static int checks, failures;
#define CHECK(c, label) do { checks++; if (!(c)) { failures++; fprintf(stderr, "FAIL: %s (%s)\n", name, label); } } while (0)
static int is(const char *path, const char *text) {
    char b[512] = {0}; FILE *f = fopen(path, "r"); if (!f) return 0; size_t k = fread(b, 1, sizeof b - 1, f); fclose(f);
    return k == strlen(text) && !memcmp(b, text, k);
}
static void put(const char *path, const char *text) { FILE *f = fopen(path, "w"); if (!f || fputs(text, f) < 0 || fclose(f)) { fprintf(stderr, "FAIL: %s cannot be written: %s\n", path, strerror(errno)); exit(1); } }
static void hash_cases(const char *folder) {
    const char *name = "the hash";
    char root[PATH_MAX], save[PATH_MAX], p[PATH_MAX]; ss_meta a, b;
    snprintf(root, sizeof root, "%s/hash", folder); snprintf(save, sizeof save, "%s/save", root); mkdirs(save);
    CHECK(!ss_scan(save, &a) && !a.files && !a.hash[0], "an empty save has no hash");
    // A hash written before the cloud code went, so that the copies already kept still compare as the same save
    snprintf(p, sizeof p, "%s/plain", save); put(p, "ordinary-file");
    snprintf(p, sizeof p, "%s/.dm-case-1", save); put(p, "alias-content"); CHECK(!setxattr(p, GUEST_NAME, "Plain", 5, 0, XATTR_NOFOLLOW), "attach a guest name");
    snprintf(p, sizeof p, "%s/sub", save); mkdirs(p); snprintf(p, sizeof p, "%s/sub/b", save); put(p, "xy");
    snprintf(p, sizeof p, "%s_device", save); mkdirs(p); snprintf(p, sizeof p, "%s_device/d", save); put(p, "dev");
    snprintf(p, sizeof p, "%s.size", save); put(p, "67108864 2097152\n");
    CHECK(!ss_scan(save, &a) && a.files == 4 && strlen(a.hash) == SS_HASH, "a save with a guest name, folders, a device save and a capacity record");
    CHECK(!strcmp(a.hash, "1a71bb03e9b85bd38d81beaae9cc4864"), a.hash);
    struct timeval tv[2] = {{1000000000, 0}, {1000000000, 0}}; snprintf(p, sizeof p, "%s/plain", save); utimes(p, tv);
    snprintf(p, sizeof p, "%s/.DS_Store", save); put(p, "finder");
    CHECK(!ss_scan(save, &b) && !strcmp(a.hash, b.hash), "dates and .DS_Store are not part of it");
    snprintf(p, sizeof p, "%s.size", save); put(p, "83886080 2097152\n"); CHECK(!ss_scan(save, &b) && strcmp(a.hash, b.hash), "a capacity record is");
    put(p, "67108864 2097152\n"); snprintf(p, sizeof p, "%s/plain", save); put(p, "ordinary-filf"); CHECK(!ss_scan(save, &b) && strcmp(a.hash, b.hash), "contents are");
    fail_xattr_suffix = "/.dm-case-1"; fail_xattr_errno = EIO;
    CHECK(ss_scan(save, &b) == -1 && errno == EIO, "a guest name that cannot be read fails the scan"); fail_xattr_suffix = NULL;
    rm_tree(root);
}
static int count_start_backups(const char *save) {
    char dir[PATH_MAX], **v; size_t n; int k = 0; snprintf(dir, sizeof dir, "%s-backups", save);
    if (names_of(dir, &v, &n)) return 0;
    for (size_t i = 0; i < n; i++) k += is_backup(v[i], START_SIDE);
    free_names(v, n); return k;
}
static void newest_start_copy(const char *save, char *out, size_t cap) {   // the newest one that is_start_copy knows as Smash's, "" when there is none
    char dir[PATH_MAX], folder[PATH_MAX], best[256] = "", **v; size_t n; snprintf(dir, sizeof dir, "%s-backups", save); *out = 0; if (names_of(dir, &v, &n)) return;
    for (size_t i = 0; i < n; i++) { const char *a = v[i], *b = best; if (is_start_copy(dir, v[i], folder) && (!*best || by_backup_order(&a, &b) > 0)) strlcpy(best, v[i], sizeof best); }
    free_names(v, n); if (*best) snprintf(out, cap, "%s/%s", dir, best);
}
static void note_it(const char *dir, const char *name, int number) {   // as Smash writes it for a start copy; number 0: as an older Smash did, without the folder's number
    char p[PATH_MAX], s[PATH_MAX], t[200]; ss_meta m; struct stat st; snprintf(p, sizeof p, "%s/%s", dir, name); snprintf(s, sizeof s, "%s/save", p);
    if (ss_scan(s, &m) || lstat(p, &st)) { fprintf(stderr, "FAIL: %s cannot be read\n", p); exit(1); }
    int n = snprintf(t, sizeof t, "%s\t%lld\n", m.hash, (long long)m.bytes); if (number) snprintf(t + n, sizeof t - (size_t)n, "%llu\n", (unsigned long long)st.st_ino);
    strlcat(p, "/" START_HASH_FILE, sizeof p); put(p, t);
}
static int has_start_stage(const char *save) {
    char dir[PATH_MAX], **v; size_t n; int found = 0; snprintf(dir, sizeof dir, "%s-backups", save);
    if (names_of(dir, &v, &n)) return 0;
    for (size_t i = 0; i < n; i++) if (!strncmp(v[i], START_STAGE_PREFIX, sizeof START_STAGE_PREFIX - 1)) found = 1;
    free_names(v, n); return found;
}
static void start_backup_cases(const char *folder) {
    const char *name = "start backup staging, hash cache, and budget";
    char root[PATH_MAX], save[PATH_MAX], backups[PATH_MAX], p[PATH_MAX], newest[PATH_MAX];
    snprintf(root, sizeof root, "%s/start-backup", folder);
    snprintf(save, sizeof save, "%s/save", root);
    snprintf(backups, sizeof backups, "%s-backups", save);
    rm_tree(root); mkdirs(save);
    unsetenv("DM_SAVE_BACKUPS");

    // 1. Seed 10 start backups + a player folder; inject clone failure and publish failure: neither prunes nor leaves staging.
    for (int i = 1; i <= KEEP_BACKUPS; i++) {
        snprintf(p, sizeof p, "%s/2020-01-%02d 00.00.00 start/save", backups, i); mkdirs(p);
        snprintf(p, sizeof p, "%s/2020-01-%02d 00.00.00 start/save/mark.txt", backups, i); put(p, "old");
        snprintf(p, sizeof p, "2020-01-%02d 00.00.00 start", i); note_it(backups, p, i & 1);
    }
    snprintf(p, sizeof p, "%s/player-keep", backups); mkdirs(p);
    snprintf(p, sizeof p, "%s/player-keep/note.txt", backups); put(p, "keep");
    snprintf(p, sizeof p, "%s/a", save); put(p, "v1");

    fail_start_clone = 1;
    mount_once_user(save, 0);
    CHECK(!fail_start_clone && !has_start_stage(save), "clone failure cleans up staging");
    CHECK(count_start_backups(save) == KEEP_BACKUPS, "clone failure prunes no existing start backups");
    snprintf(p, sizeof p, "%s/2020-01-01 00.00.00 start/save/mark.txt", backups);
    CHECK(is(p, "old"), "oldest start backup survives clone failure");

    fail_start_publish = 1;
    mount_once_user(save, 0);
    CHECK(!fail_start_publish && !has_start_stage(save), "publish failure cleans up staging");
    CHECK(count_start_backups(save) == KEEP_BACKUPS, "publish failure prunes no existing start backups");
    CHECK(is(p, "old"), "oldest start backup survives publish failure");

    // 2. Smash's own leftover interrupted .start-stage.* is swept on mount, then valid start copy publishes and rotates oldest out.
    char left[PATH_MAX]; snprintf(p, sizeof p, "%s/%s", backups, START_STAGE_PREFIX); CHECK(!ss_own_make(p, left, sizeof left), "a staging folder");
    snprintf(p, sizeof p, "%s/save", left); mkdirs(p); snprintf(p, sizeof p, "%s/save/partial", left); put(p, "half");
    CHECK(has_start_stage(save), "seeded interrupted start staging exists");
    mount_once_user(save, 0);   // sweeps staging and publishes the start copy
    CHECK(!has_start_stage(save), "no start staging remains after mount");
    CHECK(count_start_backups(save) == KEEP_BACKUPS, "start backups rotate to KEEP_BACKUPS after publish");
    snprintf(p, sizeof p, "%s/2020-01-01 00.00.00 start", backups);
    CHECK(access(p, F_OK) == -1 && errno == ENOENT, "oldest start backup rotated out");
    snprintf(p, sizeof p, "%s/player-keep/note.txt", backups);
    CHECK(is(p, "keep"), "player folder survives staging cleanup and rotation");

    // 3. The same save is not kept twice; but the newest copy counts as the same only by what it holds, not by its note or its size. One that was changed takes no place from the ten good ones
    newest_start_copy(save, newest, sizeof newest);
    CHECK(*newest != 0, "newest start copy found");
    CHECK((mount_once_user(save, 0), 1) && count_start_backups(save) == KEEP_BACKUPS, "an unchanged save is not kept twice");
    char changed[PATH_MAX]; strlcpy(changed, newest, sizeof changed); snprintf(p, sizeof p, "%s/save/a", newest); put(p, "xx"); mount_once_user(save, 0); newest_start_copy(save, newest, sizeof newest);
    CHECK(strcmp(changed, newest) && is(p, "xx") && count_start_backups(save) == KEEP_BACKUPS + 1, "another save of the same size in the newest copy: this start keeps its own");
    snprintf(p, sizeof p, "%s/2020-01-02 00.00.00 start", backups);
    CHECK(access(p, F_OK) == 0, "and no good copy goes for the changed one");
    rm_tree(changed);
    snprintf(p, sizeof p, "%s/%s", newest, START_HASH_FILE); unlink(p);
    CHECK((mount_once_user(save, 0), 1) && access(backups, F_OK) == 0, "mount without .hash succeeds");
    CHECK(access(newest, F_OK) == 0 && count_start_backups(save) == KEEP_BACKUPS + 1, "one without a note stays and is not counted, and the save is kept again");

    // A copy whose save was moved out of it, to put it back, is no copy any more: the next start keeps the save again. So is one whose folder was left there empty
    rm_tree(backups); mount_once_user(save, 0); newest_start_copy(save, newest, sizeof newest);
    char moved[PATH_MAX]; snprintf(moved, sizeof moved, "%s/moved", root); snprintf(p, sizeof p, "%s/save", newest);
    CHECK(count_start_backups(save) == 1 && !rename(p, moved), "the save is moved out of the only copy");
    mount_once_user(save, 0); newest_start_copy(save, newest, sizeof newest); snprintf(p, sizeof p, "%s/save/a", newest);
    CHECK(count_start_backups(save) == 2 && is(p, "v1"), "the next start keeps it again");
    unlink(p); mount_once_user(save, 0); newest_start_copy(save, newest, sizeof newest); snprintf(p, sizeof p, "%s/save/a", newest);
    CHECK(count_start_backups(save) == 3 && is(p, "v1"), "and again when only the files were moved out");
    mount_once_user(save, 0); CHECK(count_start_backups(save) == 3, "a copy that holds it is not made twice");

    // 4. Same-second collision suffix ordering ("start" < "start 2" < ... < "start 10")
    rm_tree(backups);
    char ten_path[PATH_MAX];
    for (int k = 1; k <= 10; k++) {
        if (k == 1) snprintf(p, sizeof p, "%s/2025-05-05 12.00.00 start/save", backups);
        else snprintf(p, sizeof p, "%s/2025-05-05 12.00.00 start %d/save", backups, k);
        mkdirs(p);
        char fp[PATH_MAX], body[32];
        snprintf(fp, sizeof fp, "%s/a", p); snprintf(body, sizeof body, "seq-%d", k); put(fp, body);
        *strrchr(p, '/') = 0; note_it(backups, strrchr(p, '/') + 1, 1);
        if (k == 10) snprintf(ten_path, sizeof ten_path, "%s/2025-05-05 12.00.00 start 10", backups);
    }
    newest_start_copy(save, newest, sizeof newest);
    CHECK(!strcmp(newest, ten_path), "same-second ordering picks start 10 over start 2");
    snprintf(p, sizeof p, "%s/a", save); put(p, "seq-10");
    CHECK((mount_once_user(save, 0), 1) && count_start_backups(save) == 10,
          "matching start 10 deduplicates without adding a copy");
    put(p, "seq-11");
    CHECK((mount_once_user(save, 0), 1) && count_start_backups(save) == 10,
          "adding an 11th same-second/later copy keeps 10");
    snprintf(p, sizeof p, "%s/2025-05-05 12.00.00 start", backups);
    CHECK(access(p, F_OK) == -1 && errno == ENOENT, "oldest same-second backup (no suffix) was pruned first");
    snprintf(p, sizeof p, "%s/2025-05-05 12.00.00 start 2", backups);
    CHECK(access(p, F_OK) == 0 && access(ten_path, F_OK) == 0, "start 2 and start 10 survive");

    // 5. Logical byte budget: cap total start backup bytes while always keeping at least the newest 1.
    rm_tree(backups);
    snprintf(p, sizeof p, "%s/2020-01-01 00.00.00 local/save", backups); mkdirs(p);
    snprintf(p, sizeof p, "%s/2020-01-01 00.00.00 local/save/keep", backups); put(p, "local-keep");
    int64_t saved_budget = g_start_budget;
    g_start_budget = 250;
    char blob[101]; memset(blob, 'A', 100); blob[100] = 0;
    for (int step = 0; step < 4; step++) {
        blob[0] = (char)('A' + step);
        snprintf(p, sizeof p, "%s/a", save); put(p, blob);
        mount_once_user(save, 0);
    }
    CHECK(count_start_backups(save) == 2, "250-byte budget retains only the newest 2 of four 100-byte saves");
    newest_start_copy(save, newest, sizeof newest);
    snprintf(p, sizeof p, "%s/save/a", newest); blob[0] = 'D';
    CHECK(is(p, blob), "newest budgeted backup holds latest save");
    snprintf(p, sizeof p, "%s/2020-01-01 00.00.00 local/save/keep", backups);
    CHECK(is(p, "local-keep"), "budget pruning leaves local backups untouched");
    // Single save larger than budget still keeps itself (newest 1) and prunes older start backups
    char big[401]; memset(big, 'Z', 400); big[400] = 0;
    snprintf(p, sizeof p, "%s/a", save); put(p, big);
    CHECK((mount_once_user(save, 0), 1) && count_start_backups(save) == 1,
          "oversized single save always keeps the newest 1 start backup and trims older ones");
    newest_start_copy(save, newest, sizeof newest);
    snprintf(p, sizeof p, "%s/save/a", newest);
    CHECK(is(p, big), "oversized single start backup holds the complete save");
    g_start_budget = saved_budget;

    // 6. DM_SAVE_BACKUPS=0 disables start copies completely.
    rm_tree(backups);
    setenv("DM_SAVE_BACKUPS", "0", 1);
    CHECK((mount_once_user(save, 0), 1) && access(backups, F_OK) == -1,
          "DM_SAVE_BACKUPS=0 skips start backups completely");
    unsetenv("DM_SAVE_BACKUPS");

    // 7. A clone failure on the capacity record cleans up staging and prunes nothing
    for (int i = 1; i <= KEEP_BACKUPS; i++) {
        snprintf(p, sizeof p, "%s/2020-01-%02d 00.00.00 start/save", backups, i); mkdirs(p);
        snprintf(p, sizeof p, "%s/2020-01-%02d 00.00.00 start/save/mark.txt", backups, i); put(p, "old");
        snprintf(p, sizeof p, "2020-01-%02d 00.00.00 start", i); note_it(backups, p, i & 1);
    }
    snprintf(p, sizeof p, "%s.size", save); put(p, "67108864 2097152\n");
    fail_start_size_clone = 1;
    mount_once_user(save, 0);
    CHECK(!fail_start_size_clone && !has_start_stage(save) && count_start_backups(save) == KEEP_BACKUPS, "a capacity record that cannot be cloned leaves no staging and prunes nothing");
    mount_once_user(save, 0); newest_start_copy(save, newest, sizeof newest); snprintf(p, sizeof p, "%s/save.size", newest);
    CHECK(is(p, "67108864 2097152\n"), "the next start's copy holds it");
    rm_tree(root);
}
static void snapshot_failure_cases(const char *folder) {
    const char *name = "snapshot clone failure";
    char root[PATH_MAX], local[PATH_MAX], dev[PATH_MAX], p[PATH_MAX], snap_dir[PATH_MAX], snap_base[PATH_MAX];
    snprintf(root, sizeof root, "%s/snap-fail", folder);
    snprintf(local, sizeof local, "%s/local/save", root);
    snprintf(dev, sizeof dev, "%s_device", local);
    snprintf(snap_dir, sizeof snap_dir, "%s/direct-snap", root);
    snprintf(snap_base, sizeof snap_base, "%s/s", snap_dir);
    mkdirs(local); mkdirs(dev); mkdirs(snap_dir);
    snprintf(p, sizeof p, "%s/progress.dat", local); put(p, "v2-acc");
    snprintf(p, sizeof p, "%s/dev.dat", dev); put(p, "v2-dev");
    snprintf(p, sizeof p, "%s.size", local); put(p, "83886080 4194304\n");
    snprintf(p, sizeof p, "%s_device.size", local); put(p, "50331648 4194304\n");

    // Direct dm_fs_snapshot_committed failure on component 2/3/4 must discard already-cloned earlier components
    const char *suffixes[] = { "/s_device", "/s.size", "/s_device.size" };
    for (size_t i = 0; i < sizeof suffixes / sizeof *suffixes; i++) {
        fail_snap_clone_suffix = suffixes[i];
        errno = 0;
        CHECK(dm_fs_snapshot_committed(local, snap_base) == -1 && errno == ENOSPC,
              "direct snapshot returns -1/ENOSPC when component clone fails");
        char c0[PATH_MAX], c1[PATH_MAX], c2[PATH_MAX], c3[PATH_MAX];
        snprintf(c0, sizeof c0, "%s", snap_base);
        snprintf(c1, sizeof c1, "%s_device", snap_base);
        snprintf(c2, sizeof c2, "%s.size", snap_base);
        snprintf(c3, sizeof c3, "%s_device.size", snap_base);
        CHECK(access(c0, F_OK) != 0 && access(c1, F_OK) != 0 && access(c2, F_OK) != 0 && access(c3, F_OK) != 0,
              "direct snapshot discards all partial components on failure");
    }
    CHECK(dm_fs_snapshot_committed(local, snap_base) == 0, "with nothing failing, the snapshot is taken");
    snprintf(p, sizeof p, "%s/progress.dat", snap_base); CHECK(is(p, "v2-acc"), "it holds the save");
    snprintf(p, sizeof p, "%s_device.size", snap_base); CHECK(is(p, "50331648 4194304\n"), "and the capacity records");
    rm_tree(root);
}

int main(void) {
    char folder[1024]; snprintf(folder, sizeof folder, "%s/dm-save-sync-metadata-XXXXXX", getenv("TMPDIR") ?: "/tmp");
    if (!mkdtemp(folder)) return 1;
    hash_cases(folder);
    start_backup_cases(folder);
    snapshot_failure_cases(folder);
    rmdir(folder);
    printf("save-sync metadata: %d checks, %d failed\n", checks, failures);
    return failures != 0;
}
