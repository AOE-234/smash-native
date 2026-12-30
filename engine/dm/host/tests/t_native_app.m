// The app's first start (native_app.m): the progress inside the app is copied once, whole or not at all. A copy that fails stops the start with a message, so that the next start makes it, and progress
// that is there is never touched. Every folder is made up here; the program runs again out of one of them, as the app does, with the message replaced by a printed line. No window
#define DM_EMBED 1
#import <Foundation/Foundation.h>
#include <copyfile.h>
#include <spawn.h>
#include <sys/acl.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include "../../gfx/nvn/dmsh_chain.h"
static SInt32 test_alert(CFTimeInterval t, CFOptionFlags f, CFURLRef a, CFURLRef b, CFURLRef c, CFStringRef title, CFStringRef text, CFStringRef d, CFStringRef e, CFStringRef g, CFOptionFlags *r) {
    (void)t; (void)f; (void)a; (void)b; (void)c; (void)d; (void)e; (void)g; (void)r; printf("TOLD %s | %s\n", ((__bridge NSString *)title).UTF8String, ((__bridge NSString *)text).UTF8String); fflush(stdout); return 0;
}
#define CFUserNotificationDisplayAlert test_alert
static int test_box(const char *title, const char *text, const char *button, int code) {   // the box any controller closes; T_NOBOX: it cannot be shown
    if (getenv("T_NOBOX")) return 0;
    printf("BOX %d %s\nTOLD %s | %s\n", code, button, title, text); fflush(stdout); return 1;
}
#define START_BOX test_box
static int test_raise(pid_t p) { printf("RAISED %d\n", p); fflush(stdout); return getenv("T_RAISE") && atoi(getenv("T_RAISE")); }   // macOS brings that program to the front, or cannot
#define RAISE_APP test_raise
static int test_smash(pid_t p) { printf("ASKED %d\n", p); fflush(stdout); return !getenv("T_STRANGER"); }
#define IS_SMASH test_smash
// Exercise the default paths without consulting the signed-in user's folders.
static NSArray<NSString *> *fixturePaths(NSSearchPathDirectory dir) {
    return @[[ @(getenv("HOME")) stringByAppendingPathComponent:dir==NSPicturesDirectory ? @"Pictures" : @"Library/Application Support"]];
}
#define NSSearchPathForDirectoriesInDomains(dir,domain,expand) fixturePaths(dir)
#include "../native_app.m"
#undef NSSearchPathForDirectoriesInDomains
#undef CFUserNotificationDisplayAlert
extern char **environ;
static int checks, fails;
#define CHECK(c, msg) do { checks++; if (!(c)) { fails++; printf("FAIL: %s (line %d)\n", msg, __LINE__); } } while (0)
static NSString *g_root, *g_said;
static NSString *in(NSString *n) { return [g_root stringByAppendingPathComponent:n]; }
static int start(NSArray<NSString *> *more) {   // the app opened once: its exit code, and in g_said what it printed
    NSMutableDictionary<NSString *, NSString *> *env = [@{@"PATH": @"/usr/bin:/bin", @"HOME": in(@"nobody"), @"DM_ROOT": in(@"home"), @"DM_READ_AHEAD": @"0", @"DM_LOG_HERE": @"1", @"T_START": @"1"} mutableCopy];
    for (NSUInteger i = 0; i + 1 < more.count; i += 2) env[more[i]] = more[i + 1].length ? more[i + 1] : nil;   // "": without it
    char *e[32]; int n = 0; for (NSString *k in env) e[n++] = strdup([NSString stringWithFormat:@"%@=%@", k, env[k]].UTF8String); e[n] = NULL;
    NSString *exe = in(env[@"T_TITLE"] ? @"Super Smash Bros. Ultimate.app/Contents/MacOS/Smash" : @"app/program"), *out = in(@"out"); posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 1, out.fileSystemRepresentation, O_WRONLY | O_CREAT | O_TRUNC, 0600); posix_spawn_file_actions_adddup2(&fa, 1, 2);
    char *av[] = {(char *)exe.fileSystemRepresentation, NULL}; pid_t p; int st = -1; if (posix_spawn(&p, av[0], &fa, NULL, av, e)) return -1;
    waitpid(p, &st, 0); posix_spawn_file_actions_destroy(&fa); for (int i = 0; i < n; i++) free(e[i]);
    g_said = [NSString stringWithContentsOfFile:out encoding:NSUTF8StringEncoding error:nil] ?: @""; return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}
static NSDictionary *look(NSString *dir) {   // every file: its bytes and its date
    NSMutableDictionary *d = [NSMutableDictionary dictionary];
    for (NSString *f in [NSFileManager.defaultManager enumeratorAtPath:dir]) { NSString *p = [dir stringByAppendingPathComponent:f]; NSDictionary *a = [NSFileManager.defaultManager attributesOfItemAtPath:p error:nil];
        d[f] = @[a.fileModificationDate ?: NSNull.null, [NSData dataWithContentsOfFile:p] ?: NSData.data]; }
    return d;
}
static void write_to(NSString *p, NSString *s) { [NSFileManager.defaultManager createDirectoryAtPath:p.stringByDeletingLastPathComponent withIntermediateDirectories:YES attributes:nil error:nil]; [s writeToFile:p atomically:NO encoding:NSUTF8StringEncoding error:nil]; }
static NSString *text_of(NSString *name) { return [NSString stringWithContentsOfFile:in([@"home" stringByAppendingPathComponent:name]) encoding:NSUTF8StringEncoding error:nil]; }
static int logs(void) { int n = 0; for (NSString *f in [NSFileManager.defaultManager contentsOfDirectoryAtPath:in(@"home") error:nil]) n += [f hasSuffix:@".log"]; return n; }
static NSString *image(NSString *name, uint64_t missing) {   // an image as shader_lib.py and the game's extraction write it: "DMROMFS1", where its index starts, how long that is, how many files
    NSMutableData *d = [NSMutableData dataWithLength:4096]; uint64_t h[3] = {4000, 96 + missing, 1}; memcpy(d.mutableBytes, "DMROMFS1", 8); memcpy((char *)d.mutableBytes + 8, h, sizeof h);
    NSString *p = in([@"app" stringByAppendingPathComponent:name]); write_to(p, @""); [d writeToFile:p atomically:NO]; return p;
}
static void test_refusals(void) {
    NSFileManager *fm = NSFileManager.defaultManager; NSString *home = in(@"home"), *lock = in(@"home/Progress.lock"), *last = in(@"home/last run.log"); NSArray *log = @[@"DM_LOG_HERE", @""];
    [fm removeItemAtPath:home error:nil]; CHECK(start(log) == 0, "a whole app starts"); write_to(in(@"home/Progress/mine.bin"), @"a year"); write_to(last, @"[dm] CRASH sig=11\n"); NSDictionary *was = look(in(@"home/Progress"));
    #define SAYS(title) ([g_said containsString:@"TOLD " title " |"] && [look(in(@"home/Progress")) isEqual:was] && [text_of(@"last run.log") isEqual:@"[dm] CRASH sig=11\n"])
    for (NSString *f in @[@"game/RomFS.img", @"shaders/b-" DMSH_CHAIN ".img"]) {
        [fm removeItemAtPath:in([@"app" stringByAppendingPathComponent:f]) error:nil]; CHECK(start(log) == 1 && SAYS("Smash is damaged or incomplete"), "a big file of the app is missing");
        image(f, 1); CHECK(start(log) == 1 && SAYS("Smash is damaged or incomplete"), "or cut short by one byte"); write_to(in([@"app" stringByAppendingPathComponent:f]), @""); CHECK(start(log) == 1 && SAYS("Smash is damaged or incomplete"), "or empty"); image(f, 0);
    }
    for (NSString *f in @[@"code/main.fixups.tsv", @"code/nro.tsv", @"shaders/shader_map.tsv"]) { NSString *p = in([@"app" stringByAppendingPathComponent:f]);
        [fm removeItemAtPath:p error:nil]; CHECK(start(log) == 1 && SAYS("Smash is damaged or incomplete"), "a table is missing"); write_to(p, @"x"); }
    chmod(home.fileSystemRepresentation, 0500); CHECK(start(log) == 1 && SAYS("Cannot open Smash save folder"), "a folder without the right to write"); CHECK([g_said containsString:@"BOX 1 Quit\n"], "in the box that a controller closes");
    CHECK(start([log arrayByAddingObjectsFromArray:@[@"T_NOBOX", @"1"]]) == 1 && SAYS("Cannot open Smash save folder") && ![g_said containsString:@"BOX"], "macOS's own where that cannot be shown"); chmod(home.fileSystemRepresentation, 0700);
    int fd = open(lock.fileSystemRepresentation, O_RDWR | O_CREAT | O_CLOEXEC, 0644); CHECK(fd >= 0 && !flock(fd, LOCK_EX | LOCK_NB), "the test's own lock, as save_sync.c takes it");
    CHECK(start(log) == 1 && SAYS("Smash is already open") && [g_said containsString:@"BOX 1 OK\n"], "a second copy says so, and leaves the first one's log alone");
    NSString *front = [NSString stringWithFormat:@"ASKED %d\nRAISED %d\n", getpid(), getpid()];
    CHECK([g_said containsString:front], "after it tried to bring the open one to the front");
    CHECK(start([log arrayByAddingObjectsFromArray:@[@"T_RAISE", @"1"]]) == 0 && [g_said isEqual:front] && [look(in(@"home/Progress")) isEqual:was] && [text_of(@"last run.log") isEqual:@"[dm] CRASH sig=11\n"], "the open one comes to the front: no box, the second ends, and nothing of the first is touched");
    CHECK(start([log arrayByAddingObjectsFromArray:@[@"T_RAISE", @"1", @"DM_RAISED", @"1"]]) == 1 && SAYS("Smash is already open") && ![g_said containsString:@"RAISED"], "one that was itself opened that way does not try again");
    CHECK(start([log arrayByAddingObjectsFromArray:@[@"T_RAISE", @"1", @"T_STRANGER", @"1"]]) == 1 && SAYS("Smash is already open") && [g_said containsString:@"ASKED"] && ![g_said containsString:@"RAISED"], "another program that has the lock's file open is not brought to the front");
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 2), dispatch_get_global_queue(0, 0), ^{ close(fd); }); CHECK(start(log) == 0 && ![g_said containsString:@"TOLD"] && [look(in(@"home/Progress")) isEqual:was], "one that is just quitting is waited for");
    #undef SAYS
    [fm removeItemAtPath:home error:nil];
}
static _Noreturn void thrown_out(const char *why) { printf("FAIL: %s\n", why); fflush(stdout); _exit(1); }
static void log_is(NSString *s) {   // the last run's log, marked as Smash marks it
    NSString *p = in(@"home/last run.log"); write_to(p, s); int fd = open(p.fileSystemRepresentation, O_RDONLY); if (fd < 0 || ss_mark(fd)) thrown_out("a log cannot be marked"); close(fd);
}
static int kept(NSString *text) {   // whether a file with this text lies in the home folder, under any name
    for (NSString *n in [NSFileManager.defaultManager contentsOfDirectoryAtPath:in(@"home") error:nil]) if ([text_of(n) isEqual:text]) return 1;
    return 0;
}
// What the log says of a crash is there after the next start, and after the ones that follow; and however often the app is opened, there are three logs at most
static void test_logs(void) {
    NSArray *log = @[@"DM_LOG_HERE", @""]; NSString *last = in(@"home/last run.log"), *crash = @"[dm] fs mount rom\n[dm] CRASH sig=11 addr=0 pc=sdk+0x50ef8 lr=sdk+0x50ee8\nx0=0x1023\n[dm] bt: main+0x36eb22c\n";
    [NSFileManager.defaultManager removeItemAtPath:in(@"home") error:nil]; log_is(crash);
    for (int k = 1; k <= 3; k++) { CHECK(start(log) == 0 && [text_of(@"last crash.log") isEqual:crash], "the record of a crash is there after the next start, and two starts later"); CHECK(logs() <= 3 && text_of(@"last run.log") && ![text_of(@"last run.log") containsString:@"CRASH"], "beside a new log, and three at most"); log_is(@"[dm] an evening\n"); }
    CHECK([text_of(@"run before.log") isEqual:@"[dm] an evening\n"], "the log of an ordinary run is there for one start more");
    struct { const char *line; int bad; } const ends[] = {{"[dm] FATAL the game files x (rom:) are missing", 1}, {"[dm] [nvn-mtl] FATAL cannot read the shader map x", 1}, {"[dm] [RED] freeze: no frame presented for 10.0 s while focused (frames 7); dumping state", 1},
        {"[dm] [RED] watchdog: no progress since second 20, stuck at tick 0 / stage present frame", 1}, {"[dm] [RED] memory watchdog: resident 25000 MB over the limit of 24 GB (frame 300), exiting", 1},
        {"[dm] front end: the GPU no longer runs the game's work; telling the player and quitting", 1}, {"[dm] Break#1 reason=0 Result=0x2a2 svc at main+0x37225f4", 1}, {"[dm] Break#1 reason=0x80000000 Result=0 svc at main+0x10", 0},
        {"[dm] [RED] audio #0: the device has not called back for 210 ms while playing", 0}, {"[dm] fs open rom:/FATAL CRASH sig=.bin", 0}};
    for (size_t i = 0; i < sizeof ends / sizeof *ends; i++) {
        [NSFileManager.defaultManager removeItemAtPath:in(@"home") error:nil]; NSString *t = [NSString stringWithFormat:@"[dm] build: x\n%s\n[dm] bt:\n", ends[i].line]; log_is(t);
        CHECK(start(log) == 0 && [text_of(ends[i].bad ? @"last crash.log" : @"run before.log") isEqual:t] && !text_of(ends[i].bad ? @"run before.log" : @"last crash.log"), ends[i].line);
    }
    [NSFileManager.defaultManager removeItemAtPath:in(@"home") error:nil]; log_is(@"x"); truncate(last.fileSystemRepresentation, 65 << 20); FILE *f = fopen(last.fileSystemRepresentation, "a"); fprintf(f, "\n%s", crash.UTF8String); fclose(f);
    CHECK(start(log) == 0, "a log gone wild"); struct stat st; CHECK(!stat(in(@"home/last crash.log").fileSystemRepresentation, &st) && st.st_size == 4 << 20 && [[[NSString alloc] initWithData:[NSData dataWithContentsOfFile:in(@"home/last crash.log")] encoding:NSUTF8StringEncoding] hasSuffix:crash], "is kept as its last 4 MB");
    [NSFileManager.defaultManager removeItemAtPath:in(@"home") error:nil]; log_is(@"x"); truncate(last.fileSystemRepresentation, 65 << 20); f = fopen(last.fileSystemRepresentation, "a"); fprintf(f, "\n%s", crash.UTF8String); fclose(f);
    struct rlimit was, small; getrlimit(RLIMIT_FSIZE, &was); small = was; small.rlim_cur = 1 << 20; signal(SIGXFSZ, SIG_IGN); setrlimit(RLIMIT_FSIZE, &small); const int went = start(log); setrlimit(RLIMIT_FSIZE, &was);   // as on a full disk: 4 MB more cannot be written
    CHECK(went == 0 && !stat(in(@"home/last crash.log").fileSystemRepresentation, &st) && st.st_size > 65 << 20, "with no room for those 4 MB all of it is kept");

    // A note of the player's own is no log, whatever is pasted into it: neither replaced nor thrown away. Nor is a copy of a log
    for (int k = 0; k < 2; k++) { static NSString *const at[] = {@"last run.log", @"run before.log", @"last crash.log"};
        [NSFileManager.defaultManager removeItemAtPath:in(@"home") error:nil]; NSMutableArray *notes = [NSMutableArray array];
        for (int i = 0; i < 3; i++) { NSString *p = in([@"home" stringByAppendingPathComponent:at[i]]); [notes addObject:[NSString stringWithFormat:@"my note %d\n%@", i, crash]];
            if (!k) write_to(p, notes[i]); else { log_is(notes[i]); if (i) { copyfile(last.fileSystemRepresentation, p.fileSystemRepresentation, NULL, COPYFILE_ALL); } } }
        if (k) { [notes removeObjectAtIndex:0]; log_is(notes[1]); }
        if (k) copyfile(last.fileSystemRepresentation, in(@"home/last crash.log").fileSystemRepresentation, NULL, COPYFILE_ALL);
        for (int run = 0; run < 4; run++) { CHECK(start(log) == 0, "the start goes on"); log_is(run & 1 ? @"[dm] an evening\n" : crash); }
        for (NSString *t in notes) CHECK(kept(t), k ? "a copy of a log that the player made stays" : "a note with a line of a log in it stays"); }

    // When nothing can be moved in the folder, all stays as it is, what a link leads to as well, and the app starts without a log
    static const char *const what[] = {"a note", "a link", "a log"};
    for (int k = 0; k < 3; k++) {
        [NSFileManager.defaultManager removeItemAtPath:in(@"home") error:nil]; CHECK(start(log) == 0, "a first start"); [NSFileManager.defaultManager removeItemAtPath:last error:nil]; write_to(in(@"home/kept.txt"), @"a year");
        if (k == 0) write_to(last, @"a year"); else if (k == 1) symlink(in(@"home/kept.txt").fileSystemRepresentation, last.fileSystemRepresentation); else log_is(@"[dm] a year\n");
        acl_t a = acl_from_text("!#acl 1\ngroup:ABCDEFAB-CDEF-ABCD-EFAB-CDEF0000000C:everyone:12:deny:delete_child\n"); if (!a || acl_set_file(in(@"home").fileSystemRepresentation, ACL_TYPE_EXTENDED, a)) thrown_out("the folder cannot be shut");
        int went = start(log) == 0; NSString *left = text_of(@"last run.log"), *led = text_of(@"kept.txt"); acl_t none = acl_init(0); acl_set_file(in(@"home").fileSystemRepresentation, ACL_TYPE_EXTENDED, none); acl_free(none); acl_free(a);
        CHECK(went && [left isEqual:k == 2 ? @"[dm] a year\n" : @"a year"] && [led isEqual:@"a year"], what[k]);
    }
    [NSFileManager.defaultManager removeItemAtPath:in(@"home") error:nil];
}
static int files_open(void) { int n = 0; for (int i = 0; i < 8192; i++) n += fcntl(i, F_GETFD) != -1; return n; }
static void thrown(NSException *x) { printf("FAIL: thrown: %s\n", x.reason.UTF8String); fflush(stdout); _exit(1); }   // an exit code, not a crash
int main(int argc, char **argv) { @autoreleasepool { NSSetUncaughtExceptionHandler(thrown); @try {
    if (getenv("T_FILES")) {   // as T_START, and how many files are open before, right after, and once the readers are done (20 s at most)
        int before = files_open(); dm_native_app(&argc, &argv); int most = files_open(), left = most; for (int i = 0; i < 2000 && (left = files_open()) > before; i++) usleep(10000);
        struct rlimit rl = {0}; getrlimit(RLIMIT_NOFILE, &rl); printf("FILES %d %d %d %d\n", before, most, left, rl.rlim_cur > INT_MAX ? INT_MAX : (int)rl.rlim_cur); return 0; }
    if (getenv("T_TITLE")) {
        dm_native_app(&argc,&argv);
        NSString *home=@(getenv("HOME"));
        NSString *root=[home stringByAppendingPathComponent:@"Library/Application Support/Smash"];
        return !([NSProcessInfo.processInfo.processName isEqual:@"Super Smash Bros. Ultimate"] &&
                 [@(getenv("DM_ROOT")) isEqual:root] &&
                 [@(getenv("DM_SAVE")) isEqual:[root stringByAppendingPathComponent:@"Progress"]] &&
                 [@(getenv("DM_TEMP")) isEqual:[root stringByAppendingPathComponent:@"Temporary"]] &&
                 [@(getenv("DM_ALBUM_DIR")) isEqual:[home stringByAppendingPathComponent:@"Pictures/Smash"]]);
    }
    if (getenv("T_START")) { dm_native_app(&argc, &argv); printf("HYBRID %s\n", getenv("DM_PSO_HYBRID") ?: "-"); mkdir(getenv("DM_SAVE"), 0755); return 0; }   // then the game's first mount makes the folder if it is missing (hle_fs.c)
    char tmp[1024]; snprintf(tmp, sizeof tmp, "%s/t_native_app.XXXXXX", getenv("TMPDIR") ?: "/tmp"); if (!mkdtemp(tmp)) return 2;
    g_root = @(tmp); NSFileManager *fm = NSFileManager.defaultManager; NSString *bundled = in(@"app/progress"), *mine = in(@"home/Progress"), *locked = in(@"app/progress/b/two.bin");
    write_to(in(@"app/progress/one.bin"), @"one"); write_to(locked, @"two"); write_to(in(@"app/progress/b/three.bin"), @"three");
    image(@"game/RomFS.img", 0); image(@"shaders/b-" DMSH_CHAIN ".img", 0); for (NSString *f in @[@"code/main.fixups.tsv", @"code/sdk.fixups.tsv", @"code/subsdk0.fixups.tsv", @"code/nro.tsv", @"shaders/shader_map.tsv"]) write_to(in([@"app" stringByAppendingPathComponent:f]), @"x");
    if (![fm copyItemAtPath:NSProcessInfo.processInfo.arguments[0] toPath:in(@"app/program") error:nil]) return 2;

    NSString *bundle=in(@"Super Smash Bros. Ultimate.app/Contents");
    NSDictionary *info=@{@"CFBundleName":@"Super Smash Bros. Ultimate", @"CFBundleDisplayName":@"Super Smash Bros. Ultimate",
                         @"CFBundleExecutable":@"Smash", @"CFBundleIdentifier":@"local.player.smash", @"CFBundlePackageType":@"APPL"};
    if (![fm createDirectoryAtPath:[bundle stringByAppendingPathComponent:@"MacOS"] withIntermediateDirectories:YES attributes:nil error:nil] ||
        ![info writeToFile:[bundle stringByAppendingPathComponent:@"Info.plist"] atomically:YES] ||
        ![fm copyItemAtPath:in(@"app/program") toPath:[bundle stringByAppendingPathComponent:@"MacOS/Smash"] error:nil] ||
        ![fm copyItemAtPath:in(@"app") toPath:[bundle stringByAppendingPathComponent:@"Resources"] error:nil]) return 2;
    NSString *support=in(@"nobody/Library/Application Support"), *existing=[support stringByAppendingPathComponent:@"Smash/Progress"];
    write_to([existing stringByAppendingPathComponent:@"played.bin"],@"existing progress");
    NSDictionary *original=look(existing);
    CHECK(start(@[@"T_TITLE",@"1",@"DM_ROOT",@"",@"DM_LOG_HERE",@""])==0,"renamed app uses the original storage paths");
    CHECK([look(existing) isEqual:original] && [[fm contentsOfDirectoryAtPath:support error:nil] isEqual:@[@"Smash"]] &&
          [fm fileExistsAtPath:[support stringByAppendingPathComponent:@"Smash/last run.log"]],"no new save tree or other log location");

    // The copy fails (here a file that cannot be read; a full disk ends the same call the same way)
    chmod(locked.fileSystemRepresentation, 0);
    CHECK(start(nil) == 1 && [g_said containsString:@"TOLD "] && [g_said containsString:@"open Smash again"], "a copy that fails stops the start with a message"); printf("%s", g_said.UTF8String);
    CHECK(![fm fileExistsAtPath:mine], "and leaves no Progress behind, so that the next start copies it");
    chmod(locked.fileSystemRepresentation, 0644);
    CHECK(start(nil) == 0 && ![g_said containsString:@"TOLD"], "the next start goes on");
    CHECK([fm contentsEqualAtPath:bundled andPath:mine] && look(mine).count == 4 && [fm contentsOfDirectoryAtPath:in(@"home") error:nil].count == 3, "with the whole progress, and nothing half made beside it");

    // Whatever the player has put beside it, under any name that Smash uses or once used, stays, and the start goes on
    static NSString *const names[] = {@"Progress (copying)", @"Progress.work", @"Progress.work-1", @"Progress.lock", @"last run.log", @"run before.log", @"last crash.log"}; enum { NAMES = sizeof names / sizeof *names };
    for (int kind = 0; kind < 3; kind++) for (int k = 0; k <= NAMES; k++) {   // a save, a file, a link; k == NAMES: under all of them at once
        [fm removeItemAtPath:in(@"home") error:nil]; ino_t no[NAMES] = {0}; struct stat st; write_to(in(@"home/kept/mine.bin"), @"a year");
        for (int i = 0; i < NAMES; i++) if (k == i || k == NAMES) { NSString *p = in([@"home" stringByAppendingPathComponent:names[i]]);
            if (kind == 0) write_to([p stringByAppendingPathComponent:@"mine.bin"], @"a year"); else if (kind == 1) write_to(p, @"a year"); else symlink(in(@"home/kept/mine.bin").fileSystemRepresentation, p.fileSystemRepresentation);
            if (!lstat(p.fileSystemRepresentation, &st)) no[i] = st.st_ino; }
        int went = 1; for (int run = 0; run < 3; run++) { went &= start(@[@"DM_LOG_HERE", @""]) == 0 && ![g_said containsString:@"TOLD"]; NSString *l = text_of(@"last run.log"); went &= l && ![l containsString:@"a year"]; write_to(in(@"home/last run.log"), @"[dm] an evening\n"); }
        CHECK(went, "the start goes on"); CHECK([fm contentsEqualAtPath:bundled andPath:mine], "with the whole progress");
        for (int i = 0; i < NAMES; i++) if (no[i]) { int found = 0; for (NSString *n in [fm contentsOfDirectoryAtPath:in(@"home") error:nil]) { NSString *p = in([@"home" stringByAppendingPathComponent:n]); if (lstat(p.fileSystemRepresentation, &st) || st.st_ino != no[i]) continue;
                found = [[NSString stringWithContentsOfFile:kind ? p : [p stringByAppendingPathComponent:@"mine.bin"] encoding:NSUTF8StringEncoding error:nil] isEqual:@"a year"]; }
            if (!found) printf("%s, kind %d\n", names[i].UTF8String, kind); CHECK(found, "what the player put there is still there, whole"); }
        CHECK([text_of(@"kept/mine.bin") isEqual:@"a year"], "and what a link leads to");
    }

    // The player's own progress, older or newer than the app's, is never touched, whatever becomes of the copy
    write_to(in(@"home/Progress/one.bin"), @"played for a year"); write_to(in(@"home/Progress/new.bin"), @"new"); [fm removeItemAtPath:in(@"home/Progress/b/three.bin") error:nil]; NSDictionary *was = look(mine);
    for (int k = 0; k < 2; k++) { chmod(locked.fileSystemRepresentation, k ? 0 : 0644); CHECK(start(nil) == 0 && ![g_said containsString:@"TOLD"] && [look(mine) isEqual:was], "progress that is there stays as it is, to the byte and the date"); }
    [fm removeItemAtPath:mine error:nil]; mkdir(mine.fileSystemRepresentation, 0755); CHECK(start(nil) == 0 && !look(mine).count, "an empty one too");

    // Test runs with a save folder of their own, and an app without progress inside, go on as before
    [fm removeItemAtPath:in(@"home") error:nil]; CHECK(start(@[@"DM_SAVE", in(@"other")]) == 0 && ![g_said containsString:@"TOLD"] && ![fm fileExistsAtPath:mine], "DM_SAVE: no copy and no message");
    chmod(locked.fileSystemRepresentation, 0644); [fm removeItemAtPath:bundled error:nil]; [fm removeItemAtPath:in(@"home") error:nil]; CHECK(start(nil) == 0 && ![g_said containsString:@"TOLD"], "no progress in the app: the game starts with none");
    [fm removeItemAtPath:in(@"home") error:nil]; CHECK(start(nil) == 0 && [g_said containsString:@"HYBRID 0\n"], "the stand-in shaders are not loaded at the start"); CHECK(start(@[@"DM_PSO_HYBRID", @"1"]) == 0 && [g_said containsString:@"HYBRID 1\n"], "unless they are asked for");
    test_refusals(); test_logs();
    // The finished pipelines are read ahead by six threads: the files are closed again, or the game's own later ones cannot be opened
    [fm removeItemAtPath:in(@"home") error:nil]; for (int i = 0; i < 300; i++) write_to(in([NSString stringWithFormat:@"app/graphics/%d.mtl4a", i]), @"a pipeline");
    CHECK(start(@[@"DM_READ_AHEAD", @"1", @"T_FILES", @"1"]) == 0, "read ahead"); int before = -1, most = -1, left = -1, limit = -1; sscanf([g_said rangeOfString:@"FILES "].length ? [g_said substringFromIndex:[g_said rangeOfString:@"FILES "].location].UTF8String : "", "FILES %d %d %d %d", &before, &most, &left, &limit);
    CHECK(before > 0 && left == before, "every file read ahead is closed again"); CHECK(limit >= 4096, "and 4096 may be open at once"); printf("files open: %d before, %d at most seen, %d after; limit %d\n", before, most, left, limit);
    [fm removeItemAtPath:g_root error:nil];
    printf("t_native_app: %d checks, %d failed\n", checks, fails);
} @catch (NSException *x) { thrown(x); } } return fails != 0; }
