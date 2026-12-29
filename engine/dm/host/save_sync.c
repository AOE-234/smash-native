// The save's safety (save_sync.h): one owner at a time, a copy of the save at each start, consistent snapshots of the committed save. Plain C on system calls and CommonCrypto.
// A save's hash runs over an entry header (u8 type: 1 folder, 2 file, 3 size record, 4 link, 5 anything else; u8 0, u16 path length, u16 guest-name length, u16 0, u64 size), its path (save/...,
// save_device/..., save.size, save_device.size), its guest name and its contents, for every entry in the order hash_save_n() visits them. Dates are not part of it.
#include "save_sync.h"
#include <CommonCrypto/CommonDigest.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/clonefile.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <time.h>
#include <unistd.h>

#define SRED(...) do { fprintf(stderr, "[dm] [RED] save: " __VA_ARGS__); fputc('\n', stderr); } while (0)
#define GUEST_NAME "org.d2rmobile.guest-name"   // hle_fs.c FS_GUEST_NAME: a file's guest name when its host name had to differ (a case collision); part of the save
#define KEEP_BACKUPS 10  // start copies kept; older ones are removed when a new one is made
#define SS_USERS 8       // matches account_users.h DM_USERS without coupling save_sync.c to account state
enum { ENT = 16, CHUNK = 1 << 16 };   // entry header bytes, the read buffer
static const char *const FOLDERS[2] = {"save", "save_device"};   // their names in a start copy; on disk DM_SAVE and DM_SAVE_device (hle_fs.c h_fs_MountDeviceSave)
static const char *const SIZE_FILES[2] = {"save.size", "save_device.size"};   // optional capacity records beside DM_SAVE and DM_SAVE_device (hle_fs.c save_size_path)
static int folder_count(int user) { return user == 0 ? 2 : 1; }   // user 0's save is the account + device save; users 1..7 have an account save only

// ---------- files ----------
static void folder_path(const char *save, int i, char *out, size_t n) { snprintf(out, n, i ? "%s_device" : "%s", save); }
static int folder_path_checked(const char *save, int i, char *out, size_t n) {
    int w = snprintf(out, n, i ? "%s_device" : "%s", save);
    if (w < 0 || w >= (int)n) { errno = ENAMETOOLONG; return -1; }
    return 0;
}
static int size_file_path(const char *save, int i, char *out, size_t n) {
    int w = snprintf(out, n, i ? "%s_device.size" : "%s.size", save);
    if (w < 0 || w >= (int)n) { errno = ENAMETOOLONG; return -1; }
    return 0;
}
// Parse a capacity record ("<size> <journal>") with size > 0 and journal >= 0, matching hle_fs.c save_size_read_locked.
static int parse_size_record(const char *buf, size_t len, int64_t *size, int64_t *journal) {
    if (!len || len >= 128 || memchr(buf, 0, len)) return -1;
    char tmp[128]; memcpy(tmp, buf, len); tmp[len] = 0;
    char *p = tmp, *end = NULL;
    errno = 0;
    long long s = strtoll(p, &end, 10);
    if (errno == ERANGE || end == p || s <= 0 || !isspace((unsigned char)*end)) return -1;
    p = end;
    errno = 0;
    long long j = strtoll(p, &end, 10);
    if (errno == ERANGE || end == p || j < 0) return -1;
    while (isspace((unsigned char)*end)) end++;
    if (*end) return -1;
    *size = (int64_t)s; *journal = (int64_t)j;
    return 0;
}
// Read an optional capacity record from disk: 1 = valid record loaded (canonical payload in `canon`, mtime in `mt`),
// 0 = absent, non-regular, or malformed (matching hle_fs.c), -1 = I/O error (errno set).
static int read_size_record(const char *path, char *canon, size_t cap, size_t *out_len, int64_t *mt) {
    struct stat st;
    if (lstat(path, &st)) return errno == ENOENT ? 0 : -1;
    if (!S_ISREG(st.st_mode)) return 0;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return errno == ENOENT ? 0 : -1;
    char raw[128]; size_t got = 0;
    for (;;) {
        ssize_t k = read(fd, raw + got, sizeof raw - got);
        if (k < 0) { if (errno == EINTR) continue; int e = errno; close(fd); errno = e; return -1; }
        if (k == 0) break;
        got += (size_t)k;
        if (got == sizeof raw) break;
    }
    close(fd);
    int64_t s = 0, j = 0;
    if (got == sizeof raw || parse_size_record(raw, got, &s, &j)) return 0;
    int w = snprintf(canon, cap, "%lld %lld\n", (long long)s, (long long)j);
    if (w <= 0 || (size_t)w >= cap) { errno = EINVAL; return -1; }
    *out_len = (size_t)w;
    *mt = st.st_mtimespec.tv_sec;
    return 1;
}

static void free_names(char **v, size_t n) { for (size_t i = 0; i < n; i++) free(v[i]); free(v); }
static int by_name(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
// A folder's names in byte order, without . and ..; -1 (errno set) when it cannot be read, all of it: a readdir that fails partway is a failure, not the folder's end
static int names_of(const char *dir, char ***out, size_t *count) {
    DIR *d = opendir(dir); if (!d) return -1;
    char **v = NULL; size_t n = 0, cap = 0; struct dirent *e; int r = 0, err = 0;
    while ((errno = 0, e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (n == cap) { char **w = realloc(v, (cap = cap ? cap * 2 : 16) * sizeof *v); if (!w) { r = -1; err = ENOMEM; break; } v = w; }
        if (!(v[n] = strdup(e->d_name))) { r = -1; err = ENOMEM; break; }
        n++;
    }
    if (!r && errno) { r = -1; err = errno; }   // readdir's NULL with errno set
    closedir(d);
    if (r) { free_names(v, n); errno = err; return -1; }
    if (n) qsort(v, n, sizeof *v, by_name);
    *out = v; *count = n; return 0;
}

static int mkdirs(const char *path) {   // mkdir -p
    char p[PATH_MAX]; if (snprintf(p, sizeof p, "%s", path) >= (int)sizeof p) return -1;
    for (char *s = p + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(p, 0755); *s = '/'; }
    return mkdir(p, 0755) && errno != EEXIST ? -1 : 0;
}

static int rm_tree(const char *p) {   // rm -rf: 0 when nothing is left
    struct stat st; if (lstat(p, &st)) return errno == ENOENT ? 0 : -1;
    if (!S_ISDIR(st.st_mode)) return unlink(p);
    char **v; size_t n; if (names_of(p, &v, &n)) return -1;
    int r = 0;
    for (size_t i = 0; i < n; i++) { char c[PATH_MAX]; snprintf(c, sizeof c, "%s/%s", p, v[i]); if (rm_tree(c)) r = -1; }
    free_names(v, n);
    return rmdir(p) ? -1 : r;
}

// ---------- what is Smash's own (save_sync.h) ----------
static int folder_of(const struct stat *st, const char *path, char *folder, size_t cap) {   // how to reach the very folder st tells of. On an iPhone, without /.vol, by its name
    struct stat is; const int n = TARGET_OS_OSX ? snprintf(folder, cap, "/.vol/%d/%llu", st->st_dev, (unsigned long long)st->st_ino) : snprintf(folder, cap, "%s", path);
    if (n < (int)cap && !stat(folder, &is)) return 0;
    if (n >= (int)cap) errno = ENAMETOOLONG;
    *folder = 0; return -1;
}
int ss_own_make(const char *prefix, char *folder, size_t cap) {
    char p[PATH_MAX], own[PATH_MAX]; struct stat st;
    for (unsigned k = 0; k < 1000; k++) {
        if (snprintf(p, sizeof p, "%snew-%d-%u", prefix, (int)getpid(), k) >= (int)sizeof p) { errno = ENAMETOOLONG; return -1; }
        if (mkdir(p, 0755)) { if (errno == EEXIST) continue; return -1; }
        int e = lstat(p, &st) ? errno : snprintf(own, sizeof own, "%s%llu", prefix, (unsigned long long)st.st_ino) >= (int)sizeof own ? ENAMETOOLONG : renamex_np(p, own, RENAME_EXCL) ? errno : 0;
        if (!e) return folder_of(&st, own, folder, cap);
        rmdir(p); if (e != EEXIST) { errno = e; return -1; }
    }
    errno = EEXIST; return -1;
}
int ss_own_is(const char *path, const char *prefix, char *folder, size_t cap) {
    const size_t n = strlen(prefix); char no[24]; struct stat st;
    if (strncmp(path, prefix, n) || !isdigit((unsigned char)path[n]) || lstat(path, &st) || !S_ISDIR(st.st_mode)) return 0;
    snprintf(no, sizeof no, "%llu", (unsigned long long)st.st_ino); return !strcmp(path + n, no) && !folder_of(&st, path, folder, cap);
}
#define OWN_MARK "org.d2rmobile.own"
int ss_mark(int fd) { struct stat st; char no[24]; return fstat(fd, &st) ? -1 : fsetxattr(fd, OWN_MARK, no, (size_t)snprintf(no, sizeof no, "%llu", (unsigned long long)st.st_ino), 0, 0); }
int ss_marked(const char *path) {
    struct stat st; char no[24], is[24]; if (lstat(path, &st) || !S_ISREG(st.st_mode)) return 0;
    const ssize_t n = getxattr(path, OWN_MARK, is, sizeof is, 0, XATTR_NOFOLLOW); return n > 0 && n == snprintf(no, sizeof no, "%llu", (unsigned long long)st.st_ino) && !memcmp(is, no, (size_t)n);
}
int ss_put_aside(const char *path) {
    char day[32], to[PATH_MAX]; struct tm tm; const time_t now = time(NULL); strftime(day, sizeof day, "%Y-%m-%d %H.%M.%S", localtime_r(&now, &tm));
    for (int k = 1; k < 100; k++) {
        if (snprintf(to, sizeof to, k > 1 ? "%s (put aside %s, %d)" : "%s (put aside %s)", path, day, k) >= (int)sizeof to) { errno = ENAMETOOLONG; return -1; }
        if (!renamex_np(path, to, RENAME_EXCL)) { if (!ss_marked(to) || unlink(to)) SRED("%s is not Smash's: it is kept as %s", path, to); return 0; }
        if (errno != EEXIST) break;
    }
    return -1;
}
int ss_lock_open(const char *path) {
    for (int again = 0; ; again++) {
        int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0644), e = fd < 0 ? errno : EINVAL; struct stat st;
        if (fd >= 0 && fstat(fd, &st)) e = errno;
        else if (fd >= 0 && S_ISREG(st.st_mode)) return fd;
        if (fd >= 0) close(fd);
        if (again || lstat(path, &st) || S_ISREG(st.st_mode) || ss_put_aside(path)) { errno = e; return -1; }   // a folder or a link lies there
    }
}

// Anything in it but Finder's .DS_Store: an empty folder is no save (the host makes DM_SAVE at every mount, DM_SAVE_device at the device save's).
// 1: a save; 0: none (no folder, or an empty one); -1 (errno set): a folder that cannot be read, which is not "no save": a copy that took it
// for none would leave it out
static int has_entries(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return errno == ENOENT ? 0 : -1;
    int found = 0, err = 0;
    struct dirent *e;
    for (;;) {
        errno = 0;
        e = readdir(d);
        if (!e) { err = errno; break; }
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || !strcmp(e->d_name, ".DS_Store")) continue;
        found = 1;
        break;
    }
    closedir(d);
    if (err) { errno = err; return -1; }
    return found;
}

static int write_all(int fd, const void *b, size_t n) {
    for (const char *p = b; n; ) { ssize_t k = write(fd, p, n); if (k < 0 && errno == EINTR) continue; if (k <= 0) return -1; p += k; n -= (size_t)k; }
    return 0;
}

static void hex(const uint8_t *d, char *out) { for (int i = 0; i < SS_HASH / 2; i++) snprintf(out + 2 * i, 3, "%02x", d[i]); }

// ---------- the hash ----------
typedef struct { CC_SHA256_CTX sha; ss_meta *m; uint8_t buf[CHUNK]; } hasher;

static int hash_entry(hasher *k, const char *abs, const char *rel, const struct stat *st) {
    char guest[1024]; ssize_t gl = getxattr(abs, GUEST_NAME, guest, sizeof guest, 0, XATTR_NOFOLLOW);
    if (gl < 0) {
        if (errno != ENOATTR) return -1;
        gl = 0;   // ENOATTR: the host name is the guest's
    }
    size_t pl = strlen(rel); int file = S_ISREG(st->st_mode), link = S_ISLNK(st->st_mode); char to[PATH_MAX]; ssize_t tl = 0;
    if (link && (tl = readlink(abs, to, sizeof to)) < 0) return -1;
    if (pl > UINT16_MAX) { errno = ENAMETOOLONG; return -1; }
    uint8_t h[ENT] = {file ? 2 : link ? 4 : S_ISDIR(st->st_mode) ? 1 : 5}; uint16_t pl16 = (uint16_t)pl, gl16 = (uint16_t)gl;
    uint64_t size = file ? (uint64_t)st->st_size : (uint64_t)tl; int64_t mt = st->st_mtimespec.tv_sec;
    memcpy(h + 2, &pl16, 2); memcpy(h + 4, &gl16, 2); memcpy(h + 8, &size, 8);
    CC_SHA256_Update(&k->sha, h, 16); CC_SHA256_Update(&k->sha, rel, (CC_LONG)pl); CC_SHA256_Update(&k->sha, guest, (CC_LONG)gl); CC_SHA256_Update(&k->sha, to, (CC_LONG)tl);
    if (!file) return 0;
    int fd = open(abs, O_RDONLY); if (fd < 0) return -1;
    uint64_t left = size; ssize_t got = 0;
    while (left && (got = read(fd, k->buf, left < CHUNK ? (size_t)left : CHUNK)) != 0) {
        if (got < 0) { if (errno == EINTR) continue; break; }
        CC_SHA256_Update(&k->sha, k->buf, (CC_LONG)got);
        left -= (uint64_t)got;
    }
    int read_err = left ? errno : 0;
    close(fd);
    if (left) { errno = read_err; return -1; }   // a failed read, or a file shorter than its size (the committed save is read in place, before its first mount: no Commit writes it meanwhile)
    k->m->files++; k->m->bytes += (int64_t)size;
    if (mt > k->m->saved) k->m->saved = mt;
    return 0;
}

// Every entry under abs into k, depth first, a folder before what it holds, names in byte order: the order that gives the same save the same hash.
// Finder's .DS_Store file is left out (a save folder someone opened in Finder is still the same save)
static int walk(const char *abs, const char *rel, hasher *k) {
    char **v; size_t n; if (names_of(abs, &v, &n)) return -1;
    int r = 0;
    for (size_t i = 0; i < n && !r; i++) {
        char a[PATH_MAX], p[PATH_MAX]; struct stat st;
        if (snprintf(a, sizeof a, "%s/%s", abs, v[i]) >= (int)sizeof a || snprintf(p, sizeof p, "%s/%s", rel, v[i]) >= (int)sizeof p || lstat(a, &st)) r = -1;
        else if (S_ISREG(st.st_mode) && !strcmp(v[i], ".DS_Store")) continue;
        else if (!(r = hash_entry(k, a, p, &st)) && S_ISDIR(st.st_mode)) r = walk(a, p, k);
    }
    int err = r ? errno : 0;
    free_names(v, n);
    if (r) errno = err;
    return r;
}

static int hash_size_entry(hasher *k, const char *rel, const char *payload, size_t len, int64_t mt) {
    size_t pl = strlen(rel);
    uint8_t h[ENT] = {3}; uint16_t pl16 = (uint16_t)pl, gl16 = 0;
    uint64_t size = (uint64_t)len;
    memcpy(h + 2, &pl16, 2); memcpy(h + 4, &gl16, 2); memcpy(h + 8, &size, 8);
    CC_SHA256_Update(&k->sha, h, 16); CC_SHA256_Update(&k->sha, rel, (CC_LONG)pl); CC_SHA256_Update(&k->sha, payload, (CC_LONG)len);
    if (mt > k->m->saved) k->m->saved = mt;
    return 0;
}

static int hash_save_n(const char *save, int nfolders, hasher *k) {
    CC_SHA256_Init(&k->sha);
    for (int i = 0; i < nfolders; i++) {
        char dir[PATH_MAX]; folder_path(save, i, dir, sizeof dir);
        int h = has_entries(dir);
        if (h < 0 || (h && walk(dir, FOLDERS[i], k))) return -1;
    }
    if (k->m->files) {
        for (int i = 0; i < nfolders; i++) {
            char sp[PATH_MAX], canon[64]; size_t len = 0; int64_t mt = 0;
            if (size_file_path(save, i, sp, sizeof sp)) return -1;
            int r = read_size_record(sp, canon, sizeof canon, &len, &mt);
            if (r < 0 || (r > 0 && hash_size_entry(k, SIZE_FILES[i], canon, len, mt))) return -1;
        }
    }
    uint8_t d[CC_SHA256_DIGEST_LENGTH]; CC_SHA256_Final(d, &k->sha); hex(d, k->m->hash);
    if (!k->m->files) k->m->hash[0] = 0;   // no save: no hash, so that "nothing here" compares as nothing
    return 0;
}

static int ss_scan_n(const char *save, int nfolders, ss_meta *m) {
    memset(m, 0, sizeof *m);
    hasher *k = calloc(1, sizeof *k); if (!k) return -1;
    k->m = m; int r = hash_save_n(save, nfolders, k), err = r ? errno : 0;
    free(k);
    if (r) errno = err;
    return r;
}

int ss_scan(const char *save, ss_meta *m) { return ss_scan_n(save, 2, m); }

// A backup this file made for `side`: "YYYY-MM-DD HH.MM.SS <side>", or with " <k>" after it (publish_staged_backup); anything else in <save>-backups is the player's
static int is_backup(const char *name, const char *side) {
    static const char form[] = "0000-00-00 00.00.00 ";
    for (int i = 0; form[i]; i++) if (form[i] == '0' ? !isdigit((unsigned char)name[i]) : name[i] != form[i]) return 0;
    const char *s = name + sizeof form - 1; size_t sl = strlen(side);
    if (strncmp(s, side, sl)) return 0;
    if (!s[sl]) return 1;
    if (s[sl] != ' ' || !s[sl + 1]) return 0;
    for (s += sl + 1; *s; s++) if (!isdigit((unsigned char)*s)) return 0;
    return 1;
}

static unsigned long backup_suffix(const char *name) {
    const char *s = strrchr(name + 19, ' ');
    return s && isdigit((unsigned char)s[1]) ? strtoul(s + 1, NULL, 10) : 1;
}

// Chronological order for dated backups of one side: timestamp first, then numeric collision suffix (no suffix = 1, " 2" = 2, " 10" = 10)
static int by_backup_order(const void *pa, const void *pb) {
    const char *a = *(const char *const *)pa, *b = *(const char *const *)pb;
    int c = strncmp(a, b, 19);
    if (c) return c;
    unsigned long na = backup_suffix(a), nb = backup_suffix(b);
    return na < nb ? -1 : na > nb ? 1 : strcmp(a, b);
}

// Ensure <save>-backups exists and apply platform backup exclusion (front_save_backup_exclude)
static int ensure_backup_root(const char *save, char *dir, size_t n) {
    if (snprintf(dir, n, "%s-backups", save) >= (int)n) { errno = ENAMETOOLONG; return -1; }
    struct stat st; if (!lstat(dir, &st) && !S_ISDIR(st.st_mode) && (stat(dir, &st) ? errno == ENOENT : !S_ISDIR(st.st_mode))) ss_put_aside(dir);   // a file, or a link to nothing or to a file
    if (mkdirs(dir)) return -1;
    front_save_backup_exclude(dir);
    return 0;
}

// Atomically publish a staged backup directory into <dir>/<date> <side>[ <k>] via RENAME_EXCL,
// starting above any existing suffix for that timestamp so pruning within the same second never breaks chronological order
static int publish_staged_backup(const char *dir, const char *stage, const char *side, char *kept, size_t kn) {
    char stamp[32]; time_t t = time(NULL); struct tm tm; localtime_r(&t, &tm);
    strftime(stamp, sizeof stamp, "%Y-%m-%d %H.%M.%S", &tm);
    unsigned long start_k = 1;
    char **v; size_t count;
    if (!names_of(dir, &v, &count)) {
        for (size_t i = 0; i < count; i++) {
            if (is_backup(v[i], side) && !strncmp(v[i], stamp, 19)) {
                unsigned long s = backup_suffix(v[i]);
                if (s >= start_k) start_k = s + 1;
            }
        }
        free_names(v, count);
    }
    for (unsigned long k = start_k; ; k++) {
        int w = k == 1 ? snprintf(kept, kn, "%s/%s %s", dir, stamp, side) : snprintf(kept, kn, "%s/%s %s %lu", dir, stamp, side, k);
        if (w < 0 || w >= (int)kn) { kept[0] = 0; errno = ENAMETOOLONG; return -1; }
        if (!renamex_np(stage, kept, RENAME_EXCL)) return 0;
        if (errno == EEXIST) continue;
        int e = errno; kept[0] = 0; errno = e; return -1;
    }
}

#define START_STAGE_PREFIX ".start-stage."
// Remove Smash's own staging (ss_own_make) left behind if a previous mount was interrupted mid-clone or mid-removal; all else in there is untouched
static void clean_backup_staging(const char *save) {
    char dir[PATH_MAX], **v; size_t n;
    if (snprintf(dir, sizeof dir, "%s-backups", save) >= (int)sizeof dir) return;
    if (names_of(dir, &v, &n)) return;
    for (size_t i = 0; i < n; i++) {
        if (strncmp(v[i], START_STAGE_PREFIX, sizeof START_STAGE_PREFIX - 1)) continue;
        char p[PATH_MAX], own[PATH_MAX], folder[PATH_MAX];
        if (snprintf(own, sizeof own, "%s/%s", dir, START_STAGE_PREFIX) < (int)sizeof own && snprintf(p, sizeof p, "%s/%s", dir, v[i]) < (int)sizeof p && ss_own_is(p, own, folder, sizeof folder) && rm_tree(folder))
            SRED("cannot remove leftover backup staging %s (errno=%d)", p, errno);
    }
    free_names(v, n);
}

// ---------- the copy at each start ----------
#define BLOG(...) do { fprintf(stderr, "[dm] save backup: " __VA_ARGS__); fputc('\n', stderr); } while (0)
#define BRED(...) do { fprintf(stderr, "[dm] [RED] save backup: " __VA_ARGS__); fputc('\n', stderr); } while (0)
#define START_SIDE "start"                 // what their folder names end with
#define START_HASH_FILE ".hash"            // <hash>\t<bytes>\n<the number of the <date> start folder>\n beside save/ inside <date> start, so the next start compares without re-hashing the backup
#define START_BUDGET_BYTES ((int64_t)(256 << 20))   // 256 MiB logical cap across retained start copies; the newest 1 always stays
static int64_t g_start_budget = START_BUDGET_BYTES; // test override in t_save_sync_metadata.c

static int read_start_hash(const char *bdir, char *hash_out, int64_t *bytes_out, unsigned long long *no_out) {   // *no_out: 0 in a note without a number (before 28 Dec 2026)
    char p[PATH_MAX], ln[128], no[32] = "";
    if (snprintf(p, sizeof p, "%s/%s", bdir, START_HASH_FILE) >= (int)sizeof p) return -1;
    FILE *f = fopen(p, "r"); if (!f) return -1;
    int ok = fgets(ln, sizeof ln, f) != NULL; if (ok && !fgets(no, sizeof no, f)) no[0] = 0;
    if (no_out) *no_out = strtoull(no, NULL, 10);
    fclose(f);
    if (!ok || strspn(ln, "0123456789abcdef") != SS_HASH) return -1;
    if (ln[SS_HASH] != '\0' && ln[SS_HASH] != '\n' && ln[SS_HASH] != '\t' && ln[SS_HASH] != ' ') return -1;
    if (hash_out) { memcpy(hash_out, ln, SS_HASH); hash_out[SS_HASH] = 0; }
    if (bytes_out) {
        *bytes_out = -1;
        if (ln[SS_HASH] == '\t' || ln[SS_HASH] == ' ') {
            char *end = NULL; long long v = strtoll(ln + SS_HASH + 1, &end, 10);
            if (end && end != ln + SS_HASH + 1 && (*end == '\n' || *end == '\0') && v >= 0) *bytes_out = (int64_t)v;
        }
    }
    return 0;
}

static int write_start_hash(const char *stage, const ss_meta *now) {
    char p[PATH_MAX], buf[96];
    if (snprintf(p, sizeof p, "%s/%s", stage, START_HASH_FILE) >= (int)sizeof p) { errno = ENAMETOOLONG; return -1; }
    struct stat st; if (lstat(stage, &st)) return -1;
    int n = snprintf(buf, sizeof buf, "%s\t%lld\n%llu\n", now->hash, (long long)now->bytes, (unsigned long long)st.st_ino);
    if (n <= 0 || n >= (int)sizeof buf) { errno = EINVAL; return -1; }
    int fd = open(p, O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd < 0) return -1;
    int err = write_all(fd, buf, (size_t)n) ? (errno ? errno : EIO) : 0;
    if (close(fd) && !err) err = errno;
    if (err) { unlink(p); errno = err; return -1; }
    return 0;
}

static int64_t dir_bytes(const char *dir) {
    char **v; size_t n;
    if (names_of(dir, &v, &n)) return errno == ENOENT ? 0 : -1;
    int64_t total = 0;
    for (size_t i = 0; i < n; i++) {
        if (!strcmp(v[i], ".DS_Store")) continue;
        char a[PATH_MAX]; struct stat st;
        if (snprintf(a, sizeof a, "%s/%s", dir, v[i]) >= (int)sizeof a || lstat(a, &st)) { total = -1; break; }
        if (S_ISDIR(st.st_mode)) {
            int64_t sub = dir_bytes(a);
            if (sub < 0) { total = -1; break; }
            total += sub;
        } else if (S_ISREG(st.st_mode)) total += (int64_t)st.st_size;
    }
    free_names(v, n);
    return total;
}

static int64_t held_bytes(const char *bdir) {
    int64_t total = 0;
    for (int i = 0; i < 2; i++) {
        char f[PATH_MAX];
        if (snprintf(f, sizeof f, "%s/%s", bdir, FOLDERS[i]) >= (int)sizeof f) return -1;
        int64_t sub = dir_bytes(f);
        if (sub < 0) return -1;
        total += sub;
    }
    return total;
}
static int64_t backup_bytes(const char *bdir) {
    int64_t cached = -1;
    return !read_start_hash(bdir, NULL, &cached, NULL) && cached >= 0 ? cached : held_bytes(bdir);
}

// Whether <dir>/<name> is a start copy that Smash made, as it made it: its note names its own number, every entry is one that Smash puts there, of the right kind, and it holds the very save the note was
// written for (it is read for that). folder: how to reach it, whatever takes its name meanwhile. A note without a number is an older Smash's; then one with a " <k>" after its name may be a copy made by hand, and is none
static int is_start_copy(const char *dir, const char *name, char *folder) {
    char *const p = folder, q[PATH_MAX], hash[SS_HASH + 1], canon[64], **v; size_t n, len; unsigned long long no; struct stat st; int64_t mt; ss_meta m;
    if (!is_backup(name, START_SIDE) || snprintf(q, sizeof q, "%s/%s", dir, name) >= (int)sizeof q || lstat(q, &st) || !S_ISDIR(st.st_mode) || folder_of(&st, q, folder, PATH_MAX)) return 0;
    if (read_start_hash(p, hash, NULL, &no) || (no ? no != st.st_ino : backup_suffix(name) != 1) || names_of(p, &v, &n)) return 0;
    int own = 1;
    for (size_t i = 0; i < n && own; i++) {
        if (snprintf(q, sizeof q, "%s/%s", p, v[i]) >= (int)sizeof q || lstat(q, &st)) own = 0;
        else if (!strcmp(v[i], FOLDERS[0]) || !strcmp(v[i], FOLDERS[1])) own = S_ISDIR(st.st_mode) && has_entries(q) == 1;
        else if (!strcmp(v[i], SIZE_FILES[0]) || !strcmp(v[i], SIZE_FILES[1])) own = read_size_record(q, canon, sizeof canon, &len, &mt) == 1;
        else own = S_ISREG(st.st_mode) && (!strcmp(v[i], START_HASH_FILE) || !strcmp(v[i], ".DS_Store"));
    }
    free_names(v, n);
    return own && snprintf(q, sizeof q, "%s/save", p) < (int)sizeof q && !ss_scan_n(q, 2, &m) && !strcmp(m.hash, hash);
}

// Whether the newest start copy holds the save with this hash
static int newest_is(const char *save, const char *hash) {
    char dir[PATH_MAX], folder[PATH_MAX], last[SS_HASH + 1], **v; size_t count; int own = 0;
    if (snprintf(dir, sizeof dir, "%s-backups", save) >= (int)sizeof dir || names_of(dir, &v, &count)) return 0;
    size_t k = 0; for (size_t i = 0; i < count; i++) if (is_backup(v[i], START_SIDE)) v[k++] = v[i]; else free(v[i]);
    qsort(v, k, sizeof *v, by_backup_order);
    for (size_t i = k; i-- > 0 && !own; ) own = is_start_copy(dir, v[i], folder);
    free_names(v, k);
    return own && !read_start_hash(folder, last, NULL, NULL) && !strcmp(last, hash);
}

// Of Smash's own copies (is_start_copy): keep at most KEEP_BACKUPS start copies and at most g_start_budget logical bytes across them, oldest pruned first;
// `made` (just published) always stays even if a single save exceeds the budget.
static void prune_start_backups(const char *save, const char *made, int64_t made_bytes) {
    char dir[PATH_MAX], folder[PATH_MAX], **v; size_t n, k = 0, gone = 0;
    if (snprintf(dir, sizeof dir, "%s-backups", save) >= (int)sizeof dir) return;
    if (names_of(dir, &v, &n)) return;
    const char *mine = strrchr(made, '/'); mine = mine ? mine + 1 : made;
    for (size_t i = 0; i < n; i++) if (strcmp(v[i], mine) && is_start_copy(dir, v[i], folder)) v[k++] = v[i]; else free(v[i]);
    if (k) qsort(v, k, sizeof *v, by_backup_order);
    size_t keep_from = k;
    int64_t budget = g_start_budget, total = made_bytes;
    for (size_t i = k; i-- > 0; ) {
        if (k - i > (size_t)(KEEP_BACKUPS - 1)) break;
        if (budget > 0) {
            char p[PATH_MAX];
            if (snprintf(p, sizeof p, "%s/%s", dir, v[i]) >= (int)sizeof p) break;
            int64_t sz = backup_bytes(p);
            if (sz < 0) sz = 0;
            if (sz > budget || total > budget - sz) break;
            total += sz;
        }
        keep_from = i;
    }
    for (size_t i = 0; i < keep_from; i++) {
        char p[PATH_MAX], own[PATH_MAX], pre[PATH_MAX]; struct stat st;   // first it gets a name by which the next start clears it too, should this one end halfway. Only when it is still the same folder then, it goes
        if (!is_start_copy(dir, v[i], folder) || lstat(folder, &st) || snprintf(p, sizeof p, "%s/%s", dir, v[i]) >= (int)sizeof p || snprintf(pre, sizeof pre, "%s/%s", dir, START_STAGE_PREFIX) >= (int)sizeof pre
            || snprintf(own, sizeof own, "%s%llu", pre, (unsigned long long)st.st_ino) >= (int)sizeof own) continue;
        if (renamex_np(p, own, RENAME_EXCL)) BRED("cannot remove the old start backup %s (errno=%d)", p, errno);
        else if (!ss_own_is(own, pre, folder, sizeof folder)) { if (renamex_np(own, p, RENAME_EXCL)) BRED("%s is no old start backup: it is kept as %s", p, own); }
        else if (rm_tree(folder)) BRED("cannot remove the old start backup %s (errno=%d)", own, errno);
        else gone++;
    }
    if (gone) BLOG("removed %zu old start backup%s", gone, gone == 1 ? "" : "s");
    free_names(v, k);
}

// The committed save as the game is about to start from it, cloned into same-filesystem staging and atomically published to
// <save>-backups/<date> start (save, save_device, plus .hash). Skipped when DM_SAVE_BACKUPS=0,
// when there is no save, or when its hash matches the newest start copy's. Older copies are pruned only after atomic publish;
// a failure removes its staging folder, logs a [RED] line, and lets the game start.
static void keep_start_copy_n(const char *save, int nfolders) {
    const char *opt = getenv("DM_SAVE_BACKUPS");
    if (opt && !strcmp(opt, "0")) return;
    ss_meta scanned; const ss_meta *now = &scanned;
    if (ss_scan_n(save, nfolders, &scanned)) { BRED("%s cannot be read (errno=%d): no copy of it this start", save, errno); return; }
    if (!now->files) return;
    if (newest_is(save, now->hash)) return;
    char dir[PATH_MAX], own[PATH_MAX], stage[PATH_MAX], made[PATH_MAX];
    if (ensure_backup_root(save, dir, sizeof dir)) { BRED("cannot make %s-backups (errno=%d): no copy of the save this start", save, errno); return; }
    if (snprintf(own, sizeof own, "%s/%s", dir, START_STAGE_PREFIX) >= (int)sizeof own || ss_own_make(own, stage, sizeof stage)) { BRED("cannot make %s... (errno=%d): no copy of the save this start", own, errno); return; }
    for (int i = 0; i < nfolders; i++) {
        char from[PATH_MAX], to[PATH_MAX]; folder_path(save, i, from, sizeof from);
        if (snprintf(to, sizeof to, "%s/%s", stage, FOLDERS[i]) >= (int)sizeof to) {
            rm_tree(stage); BRED("start backup path is too long: no copy of the save this start"); return;
        }
        int h = has_entries(from);
        if (h < 0 || (h && clonefile(from, to, 0))) {
            int e = errno; rm_tree(stage);
            BRED("%s %s failed (errno=%d): no copy of the save this start", h < 0 ? "reading" : "cloning", from, e); return;
        }
    }
    for (int i = 0; i < nfolders; i++) {
        char from[PATH_MAX], to[PATH_MAX], canon[64]; size_t len; int64_t mt;
        if (size_file_path(save, i, from, sizeof from) || snprintf(to, sizeof to, "%s/%s", stage, SIZE_FILES[i]) >= (int)sizeof to) {
            rm_tree(stage); BRED("start backup path is too long: no copy of the save this start"); return;
        }
        int h = read_size_record(from, canon, sizeof canon, &len, &mt);
        if (h < 0 || (h && clonefile(from, to, 0))) {
            int e = errno; rm_tree(stage);
            BRED("%s %s failed (errno=%d): no copy of the save this start", h < 0 ? "reading" : "cloning", from, e); return;
        }
    }
    char ns[PATH_MAX]; ss_meta copy;   // the save can be moved or replaced by hand between the look at it and its copy: only one that is what its note says counts among the ten
    if (snprintf(ns, sizeof ns, "%s/save", stage) >= (int)sizeof ns || ss_scan_n(ns, nfolders, &copy) || strcmp(copy.hash, now->hash)) {
        rm_tree(stage); BRED("the save was changed while it was copied: no copy of the save this start"); return;
    }
    if (write_start_hash(stage, now)) {
        int e = errno; rm_tree(stage);
        BRED("writing %s/%s failed (errno=%d): no copy of the save this start", stage, START_HASH_FILE, e); return;
    }
    if (publish_staged_backup(dir, stage, START_SIDE, made, sizeof made)) {
        int e = errno; rm_tree(stage);
        BRED("publishing start backup from %s failed (errno=%d): no copy of the save this start", stage, e); return;
    }
    prune_start_backups(save, made, now->bytes);
    BLOG("the save as the game starts from it (%d files) is kept in %s", now->files, made);
}

// ---------- process-level save store ownership (nonblocking OS-released flock) ----------
// On macOS, each save store has one stable sibling lock file (<base>.lock), opened with O_CLOEXEC and never unlinked so
// concurrent openers always synchronize on the same inode. Because BSD flock is per open file description,
// same-process aliases reuse the held descriptor by (st_dev, st_ino); fork() drops inherited descriptors in the
// child so parent exit releases ownership for the child immediately.
typedef struct {
    dev_t dev;
    ino_t ino;
    int fd;
    int persistent;
    int temp_refs;
    uint64_t id;
} store_lock_t;
static pthread_mutex_t g_store_lock_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_once_t g_store_lock_once = PTHREAD_ONCE_INIT;
static store_lock_t *g_store_locks;
static size_t g_store_lock_n, g_store_lock_cap;
static uint64_t g_store_lock_next_id;

static void store_lock_atfork_prepare(void) { pthread_mutex_lock(&g_store_lock_mu); }
static void store_lock_atfork_parent(void) { pthread_mutex_unlock(&g_store_lock_mu); }
static void store_lock_atfork_child(void) {
    for (size_t i = 0; i < g_store_lock_n; i++) close(g_store_locks[i].fd);
    g_store_lock_n = 0;
    pthread_mutex_unlock(&g_store_lock_mu);
}
static void store_lock_init(void) {
    pthread_atfork(store_lock_atfork_prepare, store_lock_atfork_parent, store_lock_atfork_child);
}

static int store_lock_acquire_impl(const char *base, int persistent, uint64_t *token_out) {
    if (token_out) *token_out = 0;
    if (!base || !*base) { errno = EINVAL; return SS_LOCK_ERR; }
    size_t len = strlen(base);
    while (len > 1 && base[len - 1] == '/') len--;
    char lp[PATH_MAX];
    int w = snprintf(lp, sizeof lp, "%.*s.lock", (int)len, base);
    if (w < 0 || (size_t)w >= sizeof lp) { errno = ENAMETOOLONG; return SS_LOCK_ERR; }
    pthread_once(&g_store_lock_once, store_lock_init);
    int fd = ss_lock_open(lp);
    if (fd < 0) return SS_LOCK_ERR;
    struct stat st;
    if (fstat(fd, &st)) { int e = errno; close(fd); errno = e; return SS_LOCK_ERR; }
    pthread_mutex_lock(&g_store_lock_mu);
    for (size_t i = 0; i < g_store_lock_n; i++) {
        if (g_store_locks[i].dev == st.st_dev && g_store_locks[i].ino == st.st_ino) {
            close(fd);
            if (persistent) g_store_locks[i].persistent = 1;
            else {
                g_store_locks[i].temp_refs++;
                if (token_out) *token_out = g_store_locks[i].id;
            }
            pthread_mutex_unlock(&g_store_lock_mu);
            return SS_LOCK_OK;
        }
    }
    while (flock(fd, LOCK_EX | LOCK_NB) < 0) {
        if (errno == EINTR) continue;
        int e = errno;
        pthread_mutex_unlock(&g_store_lock_mu);
        close(fd);
        errno = e;
        return (e == EWOULDBLOCK || e == EAGAIN) ? SS_LOCK_BUSY : SS_LOCK_ERR;
    }
    if (g_store_lock_n == g_store_lock_cap) {
        size_t ncap = g_store_lock_cap ? g_store_lock_cap * 2 : 16;
        store_lock_t *grown = realloc(g_store_locks, ncap * sizeof *grown);
        if (!grown) {
            pthread_mutex_unlock(&g_store_lock_mu);
            close(fd);
            errno = ENOMEM;
            return SS_LOCK_ERR;
        }
        g_store_locks = grown;
        g_store_lock_cap = ncap;
    }
    uint64_t id = ++g_store_lock_next_id;
    g_store_locks[g_store_lock_n++] = (store_lock_t){
        .dev = st.st_dev,
        .ino = st.st_ino,
        .fd = fd,
        .persistent = persistent,
        .temp_refs = persistent ? 0 : 1,
        .id = id,
    };
    if (!persistent && token_out) *token_out = id;
    pthread_mutex_unlock(&g_store_lock_mu);
    return SS_LOCK_OK;
}

int save_store_acquire(const char *base) { return store_lock_acquire_impl(base, 1, NULL); }

int save_store_acquire_temp(const char *base, uint64_t *token_out) {
    if (!token_out) { errno = EINVAL; return SS_LOCK_ERR; }
    return store_lock_acquire_impl(base, 0, token_out);
}

void save_store_release(uint64_t token) {
    if (!token) return;
    int close_fd = -1;
    pthread_mutex_lock(&g_store_lock_mu);
    for (size_t i = 0; i < g_store_lock_n; i++) {
        if (g_store_locks[i].id != token) continue;
        if (g_store_locks[i].temp_refs > 0) g_store_locks[i].temp_refs--;
        if (!g_store_locks[i].persistent && g_store_locks[i].temp_refs == 0) {
            close_fd = g_store_locks[i].fd;
            g_store_locks[i] = g_store_locks[--g_store_lock_n];
        }
        break;
    }
    pthread_mutex_unlock(&g_store_lock_mu);
    if (close_fd >= 0) close(close_fd);
}

// ---------- the host: each user's first mount ----------
static struct { pthread_mutex_t mu; int mounted; } g_slots[SS_USERS] = {
    {.mu = PTHREAD_MUTEX_INITIALIZER}, {.mu = PTHREAD_MUTEX_INITIALIZER}, {.mu = PTHREAD_MUTEX_INITIALIZER}, {.mu = PTHREAD_MUTEX_INITIALIZER},
    {.mu = PTHREAD_MUTEX_INITIALIZER}, {.mu = PTHREAD_MUTEX_INITIALIZER}, {.mu = PTHREAD_MUTEX_INITIALIZER}, {.mu = PTHREAD_MUTEX_INITIALIZER},
};

static void mount_once_user(const char *save, int user) {   // what an interrupted copy left goes, then the copy of the save this start begins with
    clean_backup_staging(save);
    keep_start_copy_n(save, folder_count(user));
}

int save_sync_mount_user(const char *save, int user) {   // the first mount of this user does it; a second one (e.g. device save for user 0) waits for it
    if (user < 0 || user >= SS_USERS) { errno = EINVAL; return SS_LOCK_ERR; }
    pthread_mutex_lock(&g_slots[user].mu);
    if (!g_slots[user].mounted) {
        int lr = save_store_acquire(save);
        if (lr != SS_LOCK_OK) {
            int e = errno;
            pthread_mutex_unlock(&g_slots[user].mu);
            if (lr == SS_LOCK_BUSY) SRED("save %s is in use by another process: not mounted", save);
            else SRED("cannot lock save %s (errno=%d): not mounted", save, e);
            errno = e;
            return lr;
        }
        g_slots[user].mounted = 1;
        mount_once_user(save, user);
    }
    pthread_mutex_unlock(&g_slots[user].mu);
    return SS_LOCK_OK;
}

void save_sync_committed_user(int user) { (void)user; }   // the hook after a Commit (hle_fs.c): the commit itself is complete, nothing waits on it

__attribute__((weak)) void front_save_backup_exclude(const char *dir) { (void)dir; }

int ss_snapshot_committed_unlocked(const char *save, const char *snap) {
    if (!save || !*save || !snap || !*snap) { errno = EINVAL; return -1; }
    char from[PATH_MAX], to[4][PATH_MAX]; struct stat st; int made = 0, bad = 0;
    for (int i = 0; i < 4; i++) {
        if (i < 2 ? folder_path_checked(snap, i, to[i], sizeof to[i]) : size_file_path(snap, i - 2, to[i], sizeof to[i])) return -1;
        if (!lstat(to[i], &st)) errno = EEXIST;
        if (errno != ENOENT) return -1;
    }
    for (int i = 0; i < 4 && !bad; i++) {
        if (i < 2 ? folder_path_checked(save, i, from, sizeof from) : size_file_path(save, i - 2, from, sizeof from)) { bad = errno; break; }
        const int h = i < 2 ? has_entries(from) : lstat(from, &st) ? (errno == ENOENT ? 0 : -1) : S_ISREG(st.st_mode);
        if (h < 0) bad = errno;   // unreadable save folder: never treat as empty
        else if (h && clonefile(from, to[i], 0)) bad = errno;
        else made |= h << i;
    }
    for (int i = 0; i < 4 && bad; i++) if (made >> i & 1) rm_tree(to[i]);
    if (bad) errno = bad;
    return bad ? -1 : 0;
}

__attribute__((weak)) int dm_fs_snapshot_committed(const char *save, const char *snap) { return ss_snapshot_committed_unlocked(save, snap); }
