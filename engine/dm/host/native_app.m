// The game as a Mac app of its own (DM_EMBED builds: its code is part of this signed program, loader.c). Nothing is asked before it starts and there is no settings window: this sets where the app keeps
// its parts and how it plays, then main goes on as in any run. A switch already in the environment stays as it is, for test runs.
//
// Contents/Resources: code (the loader's tables; the code itself is in the program), game/RomFS.img, game/html (the help pages), addons, font, guide (the controller guide's pictures), shaders (finished GPU code), graphics (finished pipelines), progress (a copy of the
// player's progress, used only when there is none yet). ~/Library/Application Support/Smash: Progress, and what a run writes.
#if defined(DM_EMBED)
#import <AppKit/AppKit.h>
#include "../gfx/nvn/dmsh_chain.h"
#include "save_sync.h"
#include <fcntl.h>
#include <libproc.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <stdio.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
static void put(const char *key, NSString *value) { setenv(key, value.UTF8String, 0); }
// The finished graphics (4.3 GB) and the shader descriptions they are looked up by (2.9 GB) are read from the disk in one go as the app starts, so that after a restart of the Mac the pipelines are not
// fetched page by page: the first start took 19 s that way, a later one 4 s. Only macOS's file cache is filled; nothing is kept by the app
static int g_ahead_n; static _Atomic int g_ahead_i, g_ahead_left;   // left: the readers still at work; the last one closes the files
#define AHEAD_PIECE (64ull << 20)
typedef struct { int file; uint64_t at; } ahead_piece;
static ahead_piece g_pieces[1024]; static int g_pieces_n; static int g_ahead_fd[256];
static void ahead_done(void) { if (atomic_fetch_sub(&g_ahead_left, 1) == 1) for (int i = 0; i < g_ahead_n; i++) close(g_ahead_fd[i]); }
static void *ahead_main(void *arg) {
    (void)arg; pthread_setname_np("read ahead"); const size_t step = 4u << 20; char *b = malloc(step); if (!b) { ahead_done(); return NULL; }
    for (int i; (i = atomic_fetch_add(&g_ahead_i, 1)) < g_pieces_n;)
        for (uint64_t o = 0; o < AHEAD_PIECE; o += step) { ssize_t n = pread(g_ahead_fd[g_pieces[i].file], b, step, (off_t)(g_pieces[i].at + o)); if (n <= 0) break; if ((size_t)n < step) break; }
    free(b); ahead_done(); return NULL;
}
static void read_ahead(NSString *graphics, NSString *shaders) {
    // An app opened from the Finder may have 256 files open, and these are most of that. main.c raises the limit too, but later
    struct rlimit rl; if (!getrlimit(RLIMIT_NOFILE, &rl) && rl.rlim_cur < 4096) { rl.rlim_cur = rl.rlim_max < 4096 ? rl.rlim_max : 4096; setrlimit(RLIMIT_NOFILE, &rl); }
    NSFileManager *fm = NSFileManager.defaultManager;
    for (NSString *dir in @[graphics, shaders]) for (NSString *f in [[fm contentsOfDirectoryAtPath:dir error:nil] sortedArrayUsingSelector:@selector(compare:)]) {
        if (g_ahead_n >= 256) break;
        int fd = open([dir stringByAppendingPathComponent:f].fileSystemRepresentation, O_RDONLY | O_CLOEXEC); struct stat st; if (fd < 0) continue;
        if (fstat(fd, &st) || !S_ISREG(st.st_mode)) { close(fd); continue; }
        g_ahead_fd[g_ahead_n] = fd;
        for (uint64_t at = 0; at < (uint64_t)st.st_size && g_pieces_n < 1024; at += AHEAD_PIECE) g_pieces[g_pieces_n++] = (ahead_piece){g_ahead_n, at};
        g_ahead_n++;
    }
    enum { READERS = 6 }; g_ahead_left = READERS;
    for (int i = 0; i < READERS; i++) { pthread_t t; if (!pthread_create(&t, NULL, ahead_main, NULL)) pthread_detach(t); else ahead_done(); }
}
// Nothing of the game is on the screen yet when these come: a box of the front end's, which any controller closes, and the app ends. macOS's own, for the mouse and the keyboard alone, only where that cannot be shown
#ifndef START_BOX   // (t_native_app.m has its own)
#include "front.h"
#define START_BOX front_start_box
#endif
static void refuse_with(NSString *title, NSString *text, NSString *button, int code) {
    if (START_BOX(title.UTF8String, text.UTF8String, button.UTF8String, code)) _exit(code);
    CFUserNotificationDisplayAlert(0, kCFUserNotificationStopAlertLevel, NULL, NULL, NULL, (__bridge CFStringRef)title, (__bridge CFStringRef)text, (__bridge CFStringRef)button, NULL, NULL, NULL);
    _exit(code);
}
static void refuse(NSString *title, NSString *text, int code) { refuse_with(title, text, @"Quit", code); }
void dm_start_refused(void);   // loader.c
void dm_start_refused(void) { @autoreleasepool { refuse(@"Smash needs an update for this version of macOS", @"Smash was made for an earlier macOS, and the game cannot run on this one. Your saves are safe. Smash has to be rebuilt for this macOS before it can start.", 70); } }
static int whole_image(NSString *path) {   // the image's first lines say how long it is (romfs_image.h; the game file and the shader library are both one)
    int fd = open(path.fileSystemRepresentation, O_RDONLY | O_CLOEXEC); if (fd < 0) return 0;
    struct stat st; uint64_t h[4]; int whole = !fstat(fd, &st) && pread(fd, h, sizeof h, 0) == sizeof h && !memcmp(h, "DMROMFS1", 8) && h[1] <= (uint64_t)st.st_size && h[2] == (uint64_t)st.st_size - h[1]; close(fd); return whole;
}
// 1: another process holds the progress (save_sync.c locks this file); -1: the file cannot be opened or made. It is only asked: taken for a moment, the lock could refuse a copy that opens just then
static int progress_held(NSString *progress) {
    int fd = ss_lock_open([progress stringByAppendingString:@".lock"].fileSystemRepresentation); if (fd < 0) return -1;
    struct flock l = {.l_type = F_WRLCK, .l_whence = SEEK_SET}; int r = fcntl(fd, F_GETLK, &l); close(fd); return !r && l.l_type != F_UNLCK;
}
// The Smash that holds the progress comes to the front, out of the Dock or from behind another app; 1: it is there. Through macOS's own way to open an app, which also brings an open one back.
// Should macOS start a new one instead, that one shows the box (DM_RAISED) and tries nothing
static int raise_app(pid_t p) {
    NSRunningApplication *a = [NSRunningApplication runningApplicationWithProcessIdentifier:p]; if (!a.bundleURL) return 0;
    NSWorkspaceOpenConfiguration *c = [NSWorkspaceOpenConfiguration configuration]; c.activates = YES; c.createsNewApplicationInstance = NO; c.environment = @{@"DM_RAISED": @"1"};
    dispatch_semaphore_t done = dispatch_semaphore_create(0); __block int same = 0;
    [NSWorkspace.sharedWorkspace openApplicationAtURL:a.bundleURL configuration:c completionHandler:^(NSRunningApplication *r, NSError *e) { same = !e && r.processIdentifier == p; dispatch_semaphore_signal(done); }];
    if (dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC)) || !same) return 0;
    for (int i = 0; i < 20; i++) {
        if ([NSRunningApplication runningApplicationWithProcessIdentifier:p].active) return 1;
        if (i == 10) [a activateWithOptions:NSApplicationActivateAllWindows];
        usleep(100000);
    }
    return 0;
}
static int is_smash(pid_t p) { NSString *mine = NSBundle.mainBundle.bundleIdentifier; return mine && [[NSRunningApplication runningApplicationWithProcessIdentifier:p].bundleIdentifier isEqual:mine]; }   // a backup or a search can have that file open too
#ifndef RAISE_APP   // (t_native_app.m has its own)
#define RAISE_APP raise_app
#define IS_SMASH is_smash
#endif
static int raise_open(NSString *progress) {   // who has the lock's file open is asked of macOS: flock does not tell
    pid_t p[16]; int n = getenv("DM_RAISED") ? 0 : proc_listpidspath(PROC_ALL_PIDS, 0, [progress stringByAppendingString:@".lock"].fileSystemRepresentation, 0, p, sizeof p) / (int)sizeof *p;
    for (int i = 0; i < n; i++) if (p[i] > 0 && p[i] != getpid() && IS_SMASH(p[i]) && RAISE_APP(p[i])) return 1;
    return 0;
}
// The log of the last run, before this run's takes its name: after a bad end it is kept as "last crash.log", until the next bad end, any other as "run before.log"
static int bad_end(const char *b, size_t n) {
    static const char *const sign[] = {"CRASH sig=", "FATAL ", "[RED] freeze:", "[RED] watchdog:", "[RED] memory watchdog:", "front end: the GPU no longer runs"};
    for (const char *p = b, *end = b + n; p < end; p = (p = memchr(p, '\n', (size_t)(end - p))) ? p + 1 : end) {
        if (strncmp(p, "[dm] ", 5)) continue;
        p += 5; if (!strncmp(p, "[nvn-mtl] ", 10)) p += 10;
        for (size_t i = 0; i < sizeof sign / sizeof *sign; i++) if (!strncmp(p, sign[i], strlen(sign[i]))) return 1;
        unsigned long long reason; if (!strncmp(p, "Break#", 6) && sscanf(p, "Break#%*d reason=%llx", &reason) == 1 && !(reason & 0x80000000ull)) return 1;   // the game ends itself (hle_svc.c)
    }
    return 0;
}
static int new_log(NSString *path) {   // an empty file at path, marked as Smash's (ss_mark), open for writing; -1 when something lies there, or when it cannot be made
    int fd = open(path.fileSystemRepresentation, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644); if (fd >= 0) ss_mark(fd); return fd;
}
// Only its last 4 MB are looked through, and of one gone wild (over 64 MB) only they are kept. What is not surely one of Smash's logs is put aside, and when a step fails, all stays as it is
static void keep_log(NSString *home, NSString *log) {
    enum { END = 4 << 20 }; const char *from = log.fileSystemRepresentation; struct stat st;
    if (!ss_marked(from)) { ss_put_aside(from); return; }
    int fd = open(from, O_RDONLY | O_CLOEXEC | O_NOFOLLOW); if (fd < 0) return;
    char *b = fstat(fd, &st) ? NULL : malloc(END + 1); ssize_t n = b ? pread(fd, b, END, st.st_size > END ? st.st_size - END : 0) : -1; close(fd);
    if (!n) ss_put_aside(from);
    else if (n > 0) {
        b[n] = 0; NSString *to = [home stringByAppendingPathComponent:bad_end(b, (size_t)n) ? @"last crash.log" : @"run before.log"]; const char *t = to.fileSystemRepresentation;
        ss_put_aside(t);
        fd = st.st_size > 64 << 20 ? new_log(to) : -1; const int cut = fd >= 0 && write(fd, b, (size_t)n) == n; if (fd >= 0) close(fd);
        if (cut) ss_put_aside(from);
        else { if (fd >= 0) ss_put_aside(t); renamex_np(from, t, RENAME_EXCL); }   // (no room for them: all of it stays)
    }
    free(b);
}
// Made whole in a folder of Smash's own (save_sync.h) before it takes its name. What a run that ended halfway left of it is cleared when the game mounts the save (clear_runs in hle_fs.c)
static int first_copy(NSString *from, NSString *progress, NSError **e) {
    NSFileManager *fm = NSFileManager.defaultManager; char own[PATH_MAX];
    if (ss_own_make([progress stringByAppendingString:@".work-"].fileSystemRepresentation, own, sizeof own)) { *e = [NSError errorWithDomain:NSPOSIXErrorDomain code:errno userInfo:nil]; return 0; }
    NSString *half = [@(own) stringByAppendingPathComponent:@"new"]; const int made = [fm copyItemAtPath:from toPath:half error:e] && [fm moveItemAtPath:half toPath:progress error:e];
    if (!made) [fm removeItemAtPath:half error:nil];
    rmdir(own); return made;
}
void dm_native_app(int *argc, char ***argv);
void dm_native_app(int *argc, char ***argv) {
    if (*argc >= 2 && strncmp((*argv)[1], "-psn", 4)) return;   // a run given its folder by hand
    @autoreleasepool {
        NSFileManager *fm = NSFileManager.defaultManager; NSString *res = NSBundle.mainBundle.resourcePath;
        NSString *title = [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleDisplayName"];
        if (title.length) NSProcessInfo.processInfo.processName = title;
        // The installed data predates the display name. The lock, logs and
        // temporary files must stay beside the very same Progress directory.
        NSString *const dataFolder = @"Smash";
        NSString *home = getenv("DM_ROOT") ? @(getenv("DM_ROOT")) : [NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES).firstObject stringByAppendingPathComponent:dataFolder];
        NSString *progress = [home stringByAppendingPathComponent:@"Progress"], *temp = [home stringByAppendingPathComponent:@"Temporary"];
        [fm createDirectoryAtPath:temp withIntermediateDirectories:YES attributes:nil error:nil];
        if (!getenv("DM_SAVE")) {   // what would end the game later without a word
            int held = progress_held(progress); for (int i = 0; i < 20 && held == 1; i++) { usleep(100000); held = progress_held(progress); }   // (one that is just quitting)
            if (held == 1 && raise_open(progress)) _exit(0);
            if (held == 1) refuse_with(@"Smash is already open", @"Another copy of Smash is already open on this Mac. Only one copy can run at a time, so your saves stay safe.\n\nSwitch to the open Smash window, or quit it first.", @"OK", 1);   // ("Quit" could be taken for the one that is open)
            if (held < 0 || access(home.fileSystemRepresentation, W_OK) || access(temp.fileSystemRepresentation, W_OK)) refuse(@"Cannot open Smash save folder", @"Smash cannot open or use its save folder, so it cannot start. Smash has not changed your saves.\n\nMake sure this Mac has free space and lets Smash change its folder in Application Support. Then open Smash again.", 1);
        }
        int whole = (getenv("DM_ROMFS") || whole_image([res stringByAppendingPathComponent:@"game/RomFS.img"])) && (getenv("DM_MSL_DIR") || whole_image([res stringByAppendingPathComponent:@"shaders/b-" DMSH_CHAIN ".img"]));
        for (NSString *f in @[@"code/main.fixups.tsv", @"code/sdk.fixups.tsv", @"code/subsdk0.fixups.tsv", @"code/nro.tsv", @"shaders/shader_map.tsv"]) { struct stat st; whole &= !stat([res stringByAppendingPathComponent:f].fileSystemRepresentation, &st) && st.st_size > 0; }
        if (!whole) refuse(@"Smash is damaged or incomplete", @"Part of the Smash app is missing or damaged, so it cannot start. Your saves are safe.\n\nCopy the whole Smash app again, then open it.", 1);
        if (!getenv("DM_SAVE") && ![fm fileExistsAtPath:progress]) {   // the first start: a copy, made whole before it takes its name
            NSString *from = [res stringByAppendingPathComponent:@"progress"]; NSError *e = nil;
            if (![fm fileExistsAtPath:from]) NSLog(@"no progress to start from");
            else if (!first_copy(from, progress, &e) && ![fm fileExistsAtPath:progress]) {
                // Going on would make an empty Progress, and the copy would never be made again: say so and stop, so that the next start makes it
                NSLog(@"the progress in the app could not be copied: %@", e.localizedDescription);
                refuse(@"Smash could not copy its saved progress", [NSString stringWithFormat:@"%@\n\nFree up some space on this Mac, then open Smash again. Nothing is lost.", e.localizedDescription ?: @""], 1);
            }
        }
        put("DM_ROOT", home); put("DM_SAVE", progress); put("DM_TEMP", temp);
        put("DM_ROMFS", [res stringByAppendingPathComponent:@"game/RomFS.img"]); put("DM_AOC_DIR", [res stringByAppendingPathComponent:@"addons"]); put("DM_FONT_DIR", [res stringByAppendingPathComponent:@"font"]);
        put("DM_HTML", [res stringByAppendingPathComponent:@"game/html"]);   // the game's own help pages
        put("DM_ALBUM_DIR", [[NSSearchPathForDirectoriesInDomains(NSPicturesDirectory, NSUserDomainMask, YES).firstObject stringByAppendingPathComponent:dataFolder] stringByStandardizingPath]);   // Take Screenshot
        put("DM_MSL_DIR", [res stringByAppendingPathComponent:@"shaders"]); put("DM_NVN_SHMAP", [res stringByAppendingPathComponent:@"shaders/shader_map.tsv"]);
        NSString *g = [res stringByAppendingPathComponent:@"graphics"];
        put("DM_PSO_BUNDLE", g); put("DM_BAKED", [g stringByAppendingPathComponent:@"baked.bin"]); put("DM_SKELETONS", [g stringByAppendingPathComponent:@"skeletons.bin"]); put("DM_COPIES", [g stringByAppendingPathComponent:@"copies.tsv"]); put("DM_PSO_MANIFEST", [g stringByAppendingPathComponent:@"pipelines.tsv"]); put("DM_HOST_PSO", [g stringByAppendingPathComponent:@"player.bin"]);
        // Finished pipelines only, all of them in memory from the start; 120 pictures a second, the second of each pair halfway; full screen; no network
        // The stand-in shaders (_bp) are for a player that builds pipelines as it runs: not loaded at the start. Thick lines load the one they need themselves (nvn_wline.inc). With DM_PSO_HYBRID=1 too the finished app asks for no other (pull_load in nvn_mtl.m)
        put("DM_PSO_FINAL", @"1"); put("DM_PSO_HYBRID", @"0"); put("DM_PSO_HOLD", @"1"); put("DM_PSO_CACHE_CAP", @"0"); put("DM_INBETWEEN", @"1"); put("DM_PRESENT_LINK", @"2");
        put("DM_PLAIN_APP", @"1"); put("DM_WINDOW", @"1"); put("DM_FULLSCREEN", @"1"); put("DM_FULLSCREEN_ABOVE", @"1"); put("DM_AUDIO", @"1"); put("DM_LANG", @"en-US"); put("DM_SW2", @"1");
        if (!getenv("DM_READ_AHEAD") || atoi(getenv("DM_READ_AHEAD"))) read_ahead(@(getenv("DM_PSO_BUNDLE")), @(getenv("DM_MSL_DIR")));
        chdir(home.fileSystemRepresentation);
        if (!getenv("DM_LOG_HERE")) { NSString *log = [home stringByAppendingPathComponent:@"last run.log"]; keep_log(home, log); const int fd = new_log(log); if (fd >= 0) { if (fd != 2) { dup2(fd, 2); close(fd); } setvbuf(stderr, NULL, _IOLBF, 0); } }
        static char *args[3]; args[0] = (*argv)[0]; args[1] = strdup([res stringByAppendingPathComponent:@"code"].fileSystemRepresentation); *argc = 2; *argv = args;
    }
}
#else
typedef int dm_native_app_unused;
#endif
