// The save's safety on this Mac: one process owns a save at a time, each start keeps a copy of the save it begins with, and a snapshot of the committed save is never torn.
// The first save mount stages and atomically publishes a clone of the save the game starts from in <DM_SAVE>-backups/<date> start when its hash differs from the newest
// start copy's (checked via <backup>/.hash without re-hashing the backup), unless DM_SAVE_BACKUPS=0; the newest 10 stay within a 256 MiB logical byte budget (always
// keeping at least the newest 1). Only copies known to be Smash's own and unchanged are counted and removed (is_start_copy in save_sync.c).
#pragma once
#include <stddef.h>
#include <stdint.h>

#define SS_HASH 32   // hex digits of a save's hash: the first 16 bytes of a SHA-256

typedef struct {
    char hash[SS_HASH + 1];   // over the paths, the guest names and the contents (a link's: where it leads), not the dates
    int64_t saved;            // the newest file's modification time (seconds since 1970)
    int files;                // regular files; 0 = no save
    int64_t bytes;            // their contents' size
} ss_meta;

// The committed save as it is on disk (save, and save + "_device"). 0 on success; m->files == 0: no save yet
int ss_scan(const char *save, ss_meta *m);
// ---- the host ----
// Process-level save store ownership (nonblocking OS-released flock on <base>.lock):
// Prevents competing processes (two host runs) from racing
// on backup staging cleanup, transactional .work/.new trees, or capacity records.
// SS_LOCK_OK (0): store owned by this process; SS_LOCK_BUSY (1): another process holds it; SS_LOCK_ERR (-1): I/O or path error (errno set).
enum { SS_LOCK_ERR = -1, SS_LOCK_OK = 0, SS_LOCK_BUSY = 1 };
// Acquire persistent ownership for this process (reuses existing same-process ownership; OS releases on exit, crash, or execve via O_CLOEXEC).
int save_store_acquire(const char *base);
// Acquire temporary ownership when not already persistently owned by this process: returns SS_LOCK_OK and stores a release token in *token_out
// (passed to save_store_release(); releasing while persistent ownership is held leaves the persistent lock intact).
int save_store_acquire_temp(const char *base, uint64_t *token_out);
void save_store_release(uint64_t token);

// ---- what is Smash's own ----
// The player may give any name to anything beside the save, so a name is no proof that something is Smash's to delete or to replace. A folder made by ss_own_make is known by the number macOS gave it,
// which is written in its name: nothing gets that number by being renamed, moved or copied. Smash then reaches it by that number (/.vol/<disk>/<number>), wherever it lies: what is put under its name
// while the game runs is never touched
int ss_own_make(const char *prefix, char *folder, size_t cap);                    // makes <prefix><its number>, and says how to reach it; 0, or -1 (errno)
int ss_own_is(const char *path, const char *prefix, char *folder, size_t cap);    // 1: path is a folder made so, and how to reach it
int ss_mark(int fd);                    // writes into a file's extended attributes that Smash made it, with its number; 0, or -1 (errno)
int ss_marked(const char *path);        // 1: a file marked so lies there: no copy of one, and nothing whose text only looks like Smash's
int ss_put_aside(const char *path);     // something lies where Smash needs a file of its own: it is renamed first, never over anything, and only then looked at. Marked, it is deleted, else it stays there; 0, or -1 (errno)
int ss_lock_open(const char *path);     // the save's lock file, never emptied or followed as a link: its descriptor, or -1 (errno)

// The game's first save mount (hle_fs.c): acquires store ownership, cleans leftover backup staging and keeps the start copy.
// 0 (SS_LOCK_OK): the save may be mounted; 1 (SS_LOCK_BUSY): another process owns the save store; -1 (SS_LOCK_ERR): the store lock could not be opened. Neither failure is latched
int save_sync_mount_user(const char *save, int user);
void save_sync_committed_user(int user);  // a Commit went through (hle_fs.c, under its locks)

// Called on the <save>-backups root for a platform that excludes it from device backups (a no-op here).
void front_save_backup_exclude(const char *dir);
// Shared component-copy implementation: checks and clones both committed save directories (<save>, <save>_device)
// and both regular capacity records (<save>.size, <save>_device.size) into <snap>*. Caller holds any host locks.
// Returns 0 on success, -1 on error (errno set; what this call had made is gone again, and what lay there before stays).
int ss_snapshot_committed_unlocked(const char *save, const char *snap);
// Takes one consistent snapshot of the committed save (both directories and both .size records) into <snap>*.
// hle_fs.c holds its path and mount mutexes once in their existing order and releases them before returning or discarding partial outputs;
// the weak default (with no host running) calls ss_snapshot_committed_unlocked directly. 0 on success
int dm_fs_snapshot_committed(const char *save, const char *snap);
