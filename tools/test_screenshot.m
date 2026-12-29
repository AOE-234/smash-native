// A screenshot asked for just before quitting: it has to be in its folder once the app is gone, whole, with nothing half made beside it (front_mac.m shot_take to shot_save_image, cut out by
// test_controllers.sh). Each case is a process of its own, which ends with exit() as the app does.
#import <Cocoa/Cocoa.h>
#import <ImageIO/ImageIO.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <dirent.h>
#include <errno.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include "dm.h"
#include "home_quit_mac.h"
@interface FakeWindow : NSObject
@property NSView *contentView;   // none: the note on the screen is not part of this
@end
@implementation FakeWindow
@end
static FakeWindow *g_win;
static void hq_fade(NSView *v, int in) { (void)v; (void)in; }
#include "front_shot.inc"

enum { PICTURE, NO_FRAME, REFUSED, CASES };
static const char *const g_name[CASES] = {"a picture that comes with the next frame", "no frame comes any more", "the graphics side has no picture"};
static int g_case; static CGImageRef g_picture;
uint64_t dm_gfx_capture_next(void (*cb)(void *cgimage, void *ctx), void *ctx) {   // the graphics side: a frame later, on a thread of its own
    if (g_case != NO_FRAME) dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 8 * NSEC_PER_MSEC), dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), ^{ cb(g_case == PICTURE ? g_picture : NULL, ctx); });
    return 1;
}
void dm_gfx_capture_cancel(uint64_t id) { (void)id; }
enum { WIDE = 1920, HIGH = 1080 };
static int child(void) {
    uint32_t *px = malloc(WIDE * HIGH * 4); for (uint32_t y = 0, r = 27; y < HIGH; y++) for (uint32_t x = 0; x < WIDE; x++) { r = r * 1664525 + 1013904223; px[y * WIDE + x] = (x >> 3 & 255) << 16 | (y >> 3 & 255) << 8 | r >> 29; }   // soft colours with a little noise, as a game's picture
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB); CGContextRef c = CGBitmapContextCreate(px, WIDE, HIGH, 8, WIDE * 4, cs, kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little); g_picture = CGBitmapContextCreateImage(c);
    g_win = [FakeWindow new]; shot_take(); usleep(20000); exit(0);
}
static double seconds(void) { return (double)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e9; }
int main(int argc, char **argv) { @autoreleasepool {
    if (argc > 1) { g_case = atoi(argv[1]); return child(); }
    int failed = 0; extern char **environ;
    for (int i = 0; i < CASES; i++) {
        char dir[1024], n[4]; snprintf(dir, sizeof dir, "%s/shot-%d", getenv("TMPDIR") ?: "/tmp", i); snprintf(n, sizeof n, "%d", i); mkdir(dir, 0755); setenv("DM_ALBUM_DIR", dir, 1);
        pid_t pid; int st = -1; const double t0 = seconds(); if (posix_spawn(&pid, argv[0], NULL, NULL, (char *const[]){argv[0], n, NULL}, environ)) { perror("posix_spawn"); return 1; }
        waitpid(pid, &st, 0); const double took = seconds() - t0;
        int whole = 0, other = 0; DIR *d = opendir(dir);
        for (struct dirent *e; d && (e = readdir(d));) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            NSString *p = [NSString stringWithFormat:@"%s/%s", dir, e->d_name]; CGImageSourceRef s = e->d_name[0] == '.' ? NULL : CGImageSourceCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:p], NULL); CGImageRef im = s ? CGImageSourceCreateImageAtIndex(s, 0, NULL) : NULL;
            if (im && CGImageGetWidth(im) == WIDE && CGImageGetHeight(im) == HIGH && CGImageSourceGetStatusAtIndex(s, 0) == kCGImageStatusComplete) whole++; else other++;
            if (im) CGImageRelease(im); if (s) CFRelease(s); unlink(p.fileSystemRepresentation);
        }
        if (d) closedir(d); rmdir(dir);
        const int ok = WIFEXITED(st) && !WEXITSTATUS(st) && whole == (i == PICTURE) && !other && (i == NO_FRAME ? took >= 1.9 : 1) && took < 20;   // (a quit that waits for nothing ends after 2 s)
        printf("%s quitting 20 ms after a screenshot was asked for, %s: %d saved, %d left half made, quit after %.1f s\n", ok ? "ok  " : "FAIL", g_name[i], whole, other, took); failed += !ok;
    }
    return failed != 0;
} }
