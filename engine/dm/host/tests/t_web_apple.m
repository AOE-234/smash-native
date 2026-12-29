// Smoke test for web_apple.m's injected JS shim and DmWebBox script-message handler, without spawning a WKWebView WebContent process.
#import <JavaScriptCore/JavaScriptCore.h>
#import "../web_apple.m"
#include <assert.h>
#include <stdio.h>

static int ended, url_set;
static uint32_t last_reason;

void *front_metal_layer(void) { return NULL; }
void front_web_attach(DmView *box) { (void)box; }
void front_web_detach(DmView *box) { (void)box; }
static uint64_t held;
void dm_input_peek(uint64_t *b, int32_t a[4]) { *b = held; a[0] = a[1] = a[2] = a[3] = 0; }
void dm_web_message(const char *msg, size_t n) { (void)msg; (void)n; }
void dm_web_ended(uint32_t reason, const char *url) { ended++; last_reason = reason; url_set = url != NULL; }
void dm_web_failed(const char *why) { (void)why; }
int dm_audio_muted(void) { return 0; }

@interface FakeScriptMessage : NSObject
@property (nonatomic, strong) id body;
@end
@implementation FakeScriptMessage
@end

static uint64_t given(DmWebBox *b) { return [[b valueForKey:@"last_b"] unsignedLongLongValue]; }   // the buttons the page was told of last
static void run_js_close(NSString *js, uint32_t want_reason) {
    DmWebBox *box = [DmWebBox new];
    box.shown = YES; g_touch = 1;
    ended = 0; last_reason = 999; url_set = 1;

    JSContext *ctx = [JSContext new];
    __block NSString *exc = nil;
    ctx.exceptionHandler = ^(JSContext *c, JSValue *e) { (void)c; exc = e.toString; };
    ctx[@"__post"] = ^(id body) {
        FakeScriptMessage *m = [FakeScriptMessage new];
        m.body = body;
        [box script:(WKScriptMessage *)m];
    };
    [ctx evaluateScript:
        @"var window = this;"
         "window.addEventListener = function () {};"
         "var document = {readyState: 'loading', addEventListener: function () {}, querySelector: function () { return null; },"
         "                createElement: function () { return {}; }, fonts: {addEventListener: function () {}}, documentElement: {insertBefore: function () {}, firstChild: null}};"
         "var history = {}, location = {pathname: ''};"
         "var Navigator = {prototype: {}};"
         "var requestAnimationFrame = function () {};"
         "window.webkit = {messageHandlers: {dm: {postMessage: __post}}};"];
    [ctx evaluateScript:SHIM];
    assert(!exc);
    [ctx evaluateScript:js];
    assert(!exc);
    assert(ended == 1 && last_reason == want_reason && !url_set);
    assert(box.closed && !box.shown && !front_web_touch());
}

int main(void) {
    @autoreleasepool {
        DmWebBox *page = g_box = [DmWebBox new];   // the window is in front again: what is held then does not reach the page until it is let go
        held = 1; front_web_mask(); [page poll]; int bad = given(page) != 0; held = 3; [page poll]; bad |= given(page) != 2; held = 0; [page poll]; held = 1; [page poll]; bad |= given(page) != 1; held = 0; g_box = nil;
        if (bad) { puts("FAIL t_web_apple: a button held as the window came back"); return 1; }
        run_js_close(@"close();", 4);
        run_js_close(@"window.close();", 4);
        run_js_close(@"close(); close();", 4);
        run_js_close(@"nx.endApplet();", 0);
        run_js_close(@"var performance = {now: function () { return 0; }};"
                      "var seen = '';"
                      "nx.footer.setAssign('L', 'Prev', function () { seen += 'L'; });"
                      "nx.footer.setAssign('R', 'Next', function () { seen += 'R'; });"
                      "nx.footer.setAssign('A', 'OK', function () { if (seen === 'LR') close(); });"
                      "__dm.pad(64,0,0,0,0); __dm.pad(128,0,0,0,0); __dm.pad(1,0,0,0,0);", 4);
        puts("t_web_apple: close(), window.close(), duplicate close, nx.endApplet() and footer assignments passed");
    }
    return 0;
}
