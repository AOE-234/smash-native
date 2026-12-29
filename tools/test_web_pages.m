// Smash's own help and notice pages, opened as the game opens them (hle_web.c, web_apple.m) and worked with a controller alone, in a window that is never on the screen and without
// sound: test_web_pages.sh. Every page shows its words and pictures and can be left, the Mode Guide's "Details" open and lead back, and nothing of a page stays over the game.
#import <Cocoa/Cocoa.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <sys/socket.h>
#define DM_TEST_WEB_FRONT
#include "hle_web.c"
#undef DM_TEST_WEB_FRONT
#import "web_apple.m"

// What stands around the two: the window (WebKit draws and runs timers only for one it takes for visible), the controller, the game's events
@interface HiddenWindow : NSWindow
@end
@implementation HiddenWindow
- (BOOL)isVisible { return YES; }
- (BOOL)isKeyWindow { return YES; }
- (BOOL)canBecomeKeyWindow { return YES; }
- (NSWindowOcclusionState)occlusionState { return NSWindowOcclusionStateVisible; }
@end
static HiddenWindow *g_win; static int g_on, g_held; static uint64_t g_pressed;
void *front_metal_layer(void) { return &g_win; }
void front_web_attach(NSView *box) { box.frame = g_win.contentView.bounds; [g_win.contentView addSubview:box]; [g_win makeFirstResponder:((DmWebBox *)box).web]; g_on++; }
void front_web_detach(NSView *box) { (void)box; g_on--; }
int dm_audio_muted(void) { return 1; }
int dm_guest_as_contains(uintptr_t a) { (void)a; return 0; }
void dm_input_hold(int on) { g_held = on; }
void dm_input_peek(uint64_t *b, int32_t a[4]) { *b = g_pressed; memset(a, 0, 4 * sizeof *a); }
void hle_bind_system_event(void *g, int autoclear) { (void)g; (void)autoclear; }
void hle_clear_system_event(void *g) { (void)g; }
void hle_signal_system_event(void *g) { (void)g; }

static int g_checks, g_failed;
#define OK(c, ...) do { g_checks++; if (!(c)) { g_failed++; printf("FAIL (line %d) ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)
static void spin(double s) { NSDate *end = [NSDate dateWithTimeIntervalSinceNow:s]; while (end.timeIntervalSinceNow > 0) [NSRunLoop.mainRunLoop runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:.004]]; }
static int until(double s, int (^there)(void)) { for (NSDate *end = [NSDate dateWithTimeIntervalSinceNow:s]; !there(); spin(.02)) if (end.timeIntervalSinceNow < 0) return 0; return 1; }
static id js(NSString *s) {
    if (!g_box) return nil;
    __block id r = nil; __block int done = 0; [g_box.web evaluateJavaScript:s completionHandler:^(id v, NSError *e) { (void)e; r = v; done = 1; }]; until(5, ^{ return done; }); return r;
}
enum { LEFT = DM_BTN_LEFT, RIGHT = DM_BTN_RIGHT, DOWN = DM_BTN_DOWN, A = DM_BTN_A, B = DM_BTN_B, Y = DM_BTN_Y };
static int g_slow;   // presses of 60 ms that would have been over before the viewer looked: this Mac is busy
static void press(uint64_t b) {   // until the viewer has read it, and has read that it is over
    int (^read)(void) = ^{ return (int)(!g_box || g_box.closed || g_box.last_b == g_pressed); };
    g_pressed = b; spin(.06); g_slow += !read(); until(2, read); g_pressed = 0; spin(.06); until(2, read);
}

// The game's thread, waiting in ShowOfflineHtmlPage
static char g_path[256]; static _Atomic int g_over; static uint64_t g_reason; static Result g_result; static pthread_t g_thread;
static void *game(void *p) {
    static _Alignas(16) uint8_t arg[ARG_SIZE], rv[8 + URL_SIZE + 8]; memset(arg, 0, sizeof arg); (void)p;
    *(uint16_t *)arg = 1; *(uint16_t *)(arg + 8) = TLV_DOCUMENT_PATH; *(uint16_t *)(arg + 10) = sizeof g_path; memcpy(arg + 16, g_path, sizeof g_path);
    g_result = h_web_Offline(rv, arg); g_reason = *(uint64_t *)rv; g_over = 1; return NULL;
}
static void open_page(NSString *path) {
    memset(g_path, 0, sizeof g_path); snprintf(g_path, sizeof g_path, "%s", path.UTF8String); g_over = 0; pthread_create(&g_thread, NULL, game, NULL);
    until(10, ^{ return (int)(g_over || (g_box && g_box.loaded)); });
}
static int ended(double s) { return until(s, ^{ return (int)g_over; }); }
static void over(NSString *what) {   // what is left behind once the game's thread goes on
    if (!g_over) dm_web_ended(2, NULL);
    ended(2); pthread_join(g_thread, NULL); spin(.05); OK(!g_box && !g_on && !g_held, "%s: something of the page stays over the game (%d views, input held %d)", what.UTF8String, g_on, g_held);
    if (g_box) [g_box close]; g_box = nil; g_on = 0;
}
// What there is to see: words that are not transparent, pictures without a file, button signs (the Switch's own characters) that no font of the page has, a black sheet over it all; and
// whether it is deaf: a page of the Mode Guide takes no A or B until its sounds are loaded, a how-to-play page until it is ready, on a busy Mac later than its words are there
static NSDictionary *look(void) {
    return js(@"(function () { var see = function (e) { for (var o = 1; e && e.nodeType === 1; e = e.parentElement) { var s = getComputedStyle(e); if (s.display === 'none' || s.visibility === 'hidden') return 0; o *= +s.opacity; } return o; };"
               "var signs = {}; document.fonts.forEach(function (f) { if (f.status === 'loaded' && /^u\\+e000/i.test(f.unicodeRange)) signs[f.family.replace(/[\"']/g, '')] = 1; });"
               "var w = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT), n = 0, no = 0, t; while ((t = w.nextNode())) if (t.data.trim() && !/^(SCRIPT|STYLE)$/.test(t.parentElement.tagName) && see(t.parentElement) > .9) { n += t.data.trim().length;"
               "  if (/[\\ue000-\\ue1ff]/.test(t.data) && !getComputedStyle(t.parentElement).fontFamily.split(',').some(function (f) { return signs[f.trim().replace(/[\"']/g, '')]; })) no++; }"
               "var all = Array.from(document.images).filter(function (i) { return i.getAttribute('ref') || i.getAttribute('src'); }), none = all.filter(function (i) { return !(i.complete && i.naturalWidth); });"
               "return {words: n, pictures: all.length, missing: none.length, boxes: no, black: !!document.querySelector('.fade-mask'), deaf: (typeof canPageSwitch === 'function' && !canPageSwitch()) || (typeof isPageReady === 'boolean' && !isPageReady), y: Math.round(scrollY), end: document.documentElement.scrollHeight - innerHeight - scrollY < 2,"
               "        page: location.pathname.split('/').pop(), focus: (document.activeElement || {}).id || ''}; })()") ?: @{};
}
static int seen(double s) { __block int n = 0; until(s, ^{ NSDictionary *l = look(); n = [l[@"words"] intValue]; return (int)(n > 20 && ![l[@"missing"] intValue] && ![l[@"boxes"] intValue] && ![l[@"black"] boolValue] && ![l[@"deaf"] boolValue]); }); return n > 20; }
static void picture(NSString *name) {   // TEST_WEB_SHOTS=<folder>: to look at
    const char *dir = getenv("TEST_WEB_SHOTS"); if (!dir || !g_box) return;
    __block int done = 0; [g_box.web takeSnapshotWithConfiguration:nil completionHandler:^(NSImage *im, NSError *e) { (void)e; NSData *t = im.TIFFRepresentation; if (t) [[[[NSBitmapImageRep alloc] initWithData:t] representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:[NSString stringWithFormat:@"%s/%@.png", dir, name] atomically:YES]; done = 1; }];
    until(5, ^{ return done; });
}

// Any page: seen, and left with B, or by going down to its button and A
static void a_page(NSString *path) {
    NSString *name = path.lastPathComponent.stringByDeletingPathExtension; if ([path containsString:@"/howto/"]) name = [@"how-to-play " stringByAppendingString:name]; open_page(path); OK(g_box && !g_box.web.configuration.websiteDataStore.isPersistent, "%s: WebKit keeps a store on the disk for it", name.UTF8String); const int words = seen(15); NSDictionary *l = look(); picture(name);
    OK(words, "%s: no words to see (%d letters)", name.UTF8String, [l[@"words"] intValue]); OK(![l[@"missing"] intValue], "%s: %d of %d pictures are missing", name.UTF8String, [l[@"missing"] intValue], [l[@"pictures"] intValue]); OK(![l[@"boxes"] intValue], "%s: %d button signs are empty boxes", name.UTF8String, [l[@"boxes"] intValue]); OK(![l[@"black"] boolValue], "%s: black", name.UTF8String);
    const char *how = "B"; for (int i = 0; i < 3 && !g_over; i++) { press(B); ended(g_slow ? 8 : 1); } if (!g_over) { how = "down to the end, then A"; g_pressed = DOWN; until(8, ^{ return (int)[look()[@"end"] boolValue]; }); g_pressed = 0; spin(.2); picture([name stringByAppendingString:@"-end"]); press(A); ended(15); }
    OK(g_over, "%s: a controller cannot leave it", name.UTF8String); if (g_over) printf("ok   %s: %d letters, %d pictures, left with %s\n", name.UTF8String, [l[@"words"] intValue], [l[@"pictures"] intValue], how);
    over(name);
}
static NSString *at(void) { return look()[@"page"]; }
static int gone_to(NSString *page, double s) { return until(s, ^{ return (int)[at() isEqual:page]; }); }
static int gone_from(NSString *page, double s) { return until(s, ^{ NSString *is = at(); return (int)(is && ![is isEqual:page]); }); }
static int focus(NSString *button) {   // with the D-pad alone, to and fro and down
    static const uint64_t way[] = {RIGHT, DOWN, LEFT, DOWN}; for (int i = 0; i < 60; i++) { if ([look()[@"focus"] isEqual:button]) return 1; press(way[i % 4]); } return 0;
}
static void good(NSString *what) {   // what is there now has words, pictures and signs, and no black sheet over it
    seen(15); NSDictionary *l = look(); OK([l[@"words"] intValue] > 20 && ![l[@"missing"] intValue] && ![l[@"boxes"] intValue] && ![l[@"black"] boolValue] && ![l[@"deaf"] boolValue], "%s: %d letters, %d pictures missing, %d signs that are empty boxes, black %d, takes no button %d", what.UTF8String, [l[@"words"] intValue], [l[@"missing"] intValue], [l[@"boxes"] intValue], [l[@"black"] intValue], [l[@"deaf"] intValue]);
}
static const char *state(void) {   // for a press that did nothing: what the page was doing
    return [js(@"[location.pathname, Math.round(performance.now()) + ' ms old', 'going ' + window.isPageSwitched, 'sounds ' + window.isSoundLoaded, 'on ' + (document.activeElement || {}).tagName + ' ' + ((document.activeElement || {}).getAttribute ? document.activeElement.getAttribute('ref') : ''), 'black ' + !!document.querySelector('.fade-mask')].join(', ')") description].UTF8String;
}
static NSString *chosen(void) { return [js(@"(function (a) { return Array.from(document.querySelectorAll('a,[tabindex]')).indexOf(a) + ' ' + a.textContent.trim().slice(0, 40); })(document.activeElement)") description]; }   // the entry the player stands on
static void still(NSString *was, NSString *page) { NSString *is = chosen(); OK([is isEqual:was], "%s after coming back: he stood on \"%s\" and stands on \"%s\"", page.UTF8String, was.UTF8String, is.UTF8String); }
static void go_down(int n) { NSString *top = chosen(); for (int i = 0; i < n; i++) press(DOWN); OK(![chosen() isEqual:top], "the D-pad does not leave the first entry"); }
static int back_to(NSString *page) { spin(.3); press(B); const int is = gone_to(page, 15); OK(is, "B does not lead back to %s: %s", page.UTF8String, state()); if (is) { spin(.6); good([page stringByAppendingString:@" after coming back"]); picture([page.stringByDeletingPathExtension stringByAppendingString:@"-again"]); } return is; }
// From the front page of the Mode Guide to an entry of one of its pages, or from a how-to-play page to its "Details", and all the way back: every page on the way answers again
static void there_and_back(NSString *from, NSString *button) {
    NSString *name = from.lastPathComponent, *first = @"index.html"; const int guide = [from containsString:@"/help/"]; char what[128]; snprintf(what, sizeof what, "%s > %s", name.UTF8String, button.UTF8String);
    open_page(guide ? [from.stringByDeletingLastPathComponent stringByAppendingPathComponent:first] : from); good(guide ? first : name); spin(guide ? .2 : .8);
    NSString *front = nil, *stood = nil; const uint64_t go = guide || [button isEqual:@"A"] ? A : Y;
    if (guide) {
        NSString *entry = [@"btn-" stringByAppendingString:name.stringByDeletingPathExtension]; if (![js([NSString stringWithFormat:@"document.getElementById('%@').tabIndex >= 0", entry]) boolValue]) entry = [entry stringByAppendingString:@"-focus-area"];
        const int there = focus(entry); OK(there, "%s: the D-pad does not get to it on the front page", what); front = chosen(); press(A); if (!there || !gone_to(name, 15)) { OK(0, "%s: A on the front page does not open it", what); over(@(what)); return; }
        good(name);
        if (![button isEqual:@"A"] && !focus(button)) { OK(0, "%s: the D-pad does not get to it", what); over(@(what)); return; }
    }
    if ([button isEqual:@"A"]) go_down(5);
    stood = chosen(); press(go); if (!gone_from(name, 15)) { OK(0, "%s: opens nothing: %s", what, state()); over(@(what)); return; }
    NSString *to = at(); good(to); picture([NSString stringWithFormat:@"%@-%@", name.stringByDeletingPathExtension, to.stringByDeletingPathExtension]);
    if ([to hasPrefix:@"detail"]) { const int y = [look()[@"y"] intValue]; g_pressed = DOWN; spin(1); g_pressed = 0; OK([look()[@"y"] intValue] > y || [look()[@"end"] boolValue], "%s: the D-pad does not scroll it", to.UTF8String); }
    if (back_to(name)) { still(stood, name);
        press(go); const int again = gone_from(name, 15); OK(again, "%s after coming back: opens nothing any more", what); if (again && (good(to), back_to(name))) { still(stood, name); if (guide && back_to(first)) still(front, first); } }
    spin(.3); for (int i = 0; i < 3 && !g_over; i++) { press(B); ended(g_slow ? 8 : 1.5); } OK(g_over, "%s after coming back: B does not close it", what); if (g_over) printf("ok   %s > %s, and back\n", what, to.UTF8String);
    over(@(what));
}
// What no page of Smash is known to do, so that one that does is no trap: opened directly, an entry of Keyword Search, and back past the first page; a Mac whose sound system stops while a page is up; an
// address nobody can read; and a page that asks for something from outside, which gets nothing (Smash is offline)
static void odd_ones(NSString *keyword) {
    open_page(keyword); good(@"Keyword Search by itself"); press(A); OK(gone_from(@"keyword.html", 15), "Keyword Search by itself: A opens nothing"); good(@"its first entry"); back_to(@"keyword.html"); press(B); OK(ended(8), "Keyword Search by itself, after coming back: B does not leave it"); over(@"Keyword Search by itself");
    open_page(keyword); good(@"Keyword Search"); js(@"window.wsnd.suspend(); 1"); until(5, ^{ return (int)[js(@"window.wsnd.getState()") isEqual:@"suspended"]; }); press(B); OK(ended(8), "the sound system has stopped: B does not leave the page"); over(@"without sound");

    int s = socket(AF_INET, SOCK_STREAM, 0); struct sockaddr_in at = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)}; socklen_t n = sizeof at;
    OK(s >= 0 && !bind(s, (void *)&at, sizeof at) && !listen(s, 8) && !getsockname(s, (void *)&at, &n) && !fcntl(s, F_SETFL, O_NONBLOCK), "no listener"); NSString *host = [NSString stringWithFormat:@"127.0.0.1:%d", ntohs(at.sin_port)];
    open_page(keyword); good(@"Keyword Search"); js([NSString stringWithFormat:@"new Image().src = 'http://%@/a.png'; try { fetch('http://%@/b').catch(function () {}); } catch (e) {} try { new WebSocket('ws://%@/c'); } catch (e) {} 1", host, host, host]);
    __block int came = 0; until(3, ^{ int c = accept(s, NULL, NULL); if (c >= 0) { came++; close(c); } return came; }); OK(!came, "a page reached something outside Smash"); close(s);
    id how = js(@"var r = new XMLHttpRequest(), told = ''; try { r.open('GET', 'dmweb://doc/%ff', false); r.send(); told = String(r.status); } catch (e) { told = 'refused'; } told"); OK([how isEqual:@"404"] || [how isEqual:@"refused"], "an address that cannot be read: %s", [how description].UTF8String);
    press(B); OK(ended(8), "after all that B does not leave the page"); over(@"asking outside"); printf("ok   opened directly, without sound, asking outside\n");
}
static void thrown(NSException *e) { printf("FAIL an exception: %s\n", e.reason.UTF8String); fflush(stdout); _exit(1); }   // an exit code, not a crash and its report
int main(int argc, char **argv) { @autoreleasepool {   // <folder of the pages in the document> <what> ...: pages by name, or "<page>><button>": there and back
    setvbuf(stdout, NULL, _IOLBF, 0); NSSetUncaughtExceptionHandler(&thrown); [NSApplication sharedApplication]; [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
    g_win = [[HiddenWindow alloc] initWithContentRect:NSMakeRect(-20000, -20000, 1280, 720) styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO]; g_win.releasedWhenClosed = NO; g_win.contentView.wantsLayer = YES;
    for (int i = 1; i < argc; i++) { NSString *s = @(argv[i]); if ([s hasPrefix:@"odd:"]) { odd_ones([s substringFromIndex:4]); continue; } NSArray<NSString *> *p = [s componentsSeparatedByString:@">"]; if (p.count == 2) there_and_back(p[0], p[1]); else a_page(s); }
    OK(g_checks > 0, "nothing was looked at"); printf("web pages: %d checks, %d failed (%d presses were slow to be read)\n", g_checks, g_failed, g_slow); return g_failed != 0;
} }
