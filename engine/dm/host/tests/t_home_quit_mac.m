// The views of the Home button's quit prompt (home_quit_mac.h), built without a game, a window or a controller: the texts are shown, the card stays inside a small
// window and a TV-sized one, a long title wraps instead of widening the card, and a glyph the system does not have falls back to the plain letter.
// DM_HOME_QUIT_CAPTURE=<folder> also draws both views over a stand-in picture into PNG files there (the pull request's screenshots), in an offscreen window.
#import "../home_quit_mac.h"
#include <stdio.h>

static int checks, fails;
#define CHECK(c, msg) do { checks++; if (!(c)) { fails++; fprintf(stderr, "FAIL: %s (line %d)\n", msg, __LINE__); } } while (0)

static void texts(NSView *v, NSMutableArray<NSString *> *out) {
    if ([v isKindOfClass:NSTextField.class]) [out addObject:((NSTextField *)v).stringValue];
    for (NSView *s in v.subviews) texts(s, out);
}
static NSView *card_of(NSView *scrim) { return scrim.subviews.firstObject; }
static NSImageView *first_image(NSView *v) {
    if ([v isKindOfClass:NSImageView.class]) return (NSImageView *)v;
    for (NSView *s in v.subviews) { NSImageView *i = first_image(s); if (i) return i; }
    return nil;
}

// A stand-in for the game's picture, so the scrim and the card are seen over something
@interface Backdrop : NSView @end
@implementation Backdrop
- (void)drawRect:(NSRect)r {
    (void)r;
    NSGradient *g = [[NSGradient alloc] initWithColors:@[hq_color(0.20, 0.42, 0.62, 1), hq_color(0.42, 0.62, 0.30, 1), hq_color(0.86, 0.74, 0.42, 1)]];
    [g drawInRect:self.bounds angle:-70];
}
@end

// The game's view behind the prompt: counts the clicks that reach it
@interface Clicks : NSView { @public int clicks; } @end
@implementation Clicks
- (void)mouseDown:(NSEvent *)e { (void)e; clicks++; }
- (void)mouseDragged:(NSEvent *)e { (void)e; clicks++; }
- (void)mouseUp:(NSEvent *)e { (void)e; clicks++; }
- (void)magnifyWithEvent:(NSEvent *)e { (void)e; clicks++; }
@end

static void capture(NSView *overlay, NSSize size, const char *dir, const char *name) {
    NSWindow *w = [[NSWindow alloc] initWithContentRect:NSMakeRect(-100000, -100000, size.width, size.height) styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
    Backdrop *b = [[Backdrop alloc] initWithFrame:NSMakeRect(0, 0, size.width, size.height)]; b.wantsLayer = YES;
    w.contentView = b; overlay.frame = b.bounds; [b addSubview:overlay];
    [b layoutSubtreeIfNeeded]; [b displayIfNeeded];
    NSBitmapImageRep *rep = [b bitmapImageRepForCachingDisplayInRect:b.bounds];
    if (!rep) { fprintf(stderr, "t_home_quit_mac: no bitmap for %s\n", name); [overlay removeFromSuperview]; return; }
    [b cacheDisplayInRect:b.bounds toBitmapImageRep:rep];
    NSString *path = [NSString stringWithFormat:@"%s/%s", dir, name];
    [[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:path atomically:YES];
    printf("t_home_quit_mac: wrote %s\n", path.UTF8String);
    [overlay removeFromSuperview];
}

int main(void) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        NSRect small = NSMakeRect(0, 0, 1280, 720), tv = NSMakeRect(0, 0, 1920, 1080);
        NSView *p = hq_prompt_view(small, @"Quit Super Mario Odyssey?", @"Unsaved progress will be lost.", @"Quit", @"Cancel", @"xmark.circle", @"circle.circle", 0);
        [p layoutSubtreeIfNeeded];
        NSMutableArray<NSString *> *t = [NSMutableArray new]; texts(p, t);
        CHECK([t containsObject:@"Quit Super Mario Odyssey?"] && [t containsObject:@"Unsaved progress will be lost."] && [t containsObject:@"Quit"] && [t containsObject:@"Cancel"], "the prompt shows its four texts");
        CHECK(NSContainsRect(p.bounds, card_of(p).frame), "the card is inside a 1280x720 window");
        CHECK(NSEqualPoints(NSMakePoint(NSMidX(card_of(p).frame), NSMidY(card_of(p).frame)), NSMakePoint(640, 360)), "the card is in the middle");
        CGFloat w720 = card_of(p).frame.size.width;

        NSView *ptv = hq_prompt_view(tv, @"Quit Super Mario Odyssey?", @"Unsaved progress will be lost.", @"Quit", @"Cancel", nil, nil, 0);
        [ptv layoutSubtreeIfNeeded];
        CHECK(NSContainsRect(ptv.bounds, card_of(ptv).frame) && card_of(ptv).frame.size.width > w720 * 1.4, "on a 1080p screen the card is larger and still inside");
        CHECK(first_image(ptv).image.size.width > 0, "no symbol from the controller: the plain letter glyph");

        NSView *plong = hq_prompt_view(small, @"Quit The Legend of Zelda: Tears of the Kingdom and every other very long name?", @"n", @"Quit", @"Cancel", @"no.such.symbol", nil, 0);
        [plong layoutSubtreeIfNeeded];
        CHECK(card_of(plong).frame.size.width == w720 && NSContainsRect(plong.bounds, card_of(plong).frame), "a long title wraps, the card keeps its width");
        CHECK(first_image(plong).image.size.width > 0, "a symbol the system does not have falls back to the letter");

        // The two actions keep one width whatever a front end passes (DM_HOME_QUIT_TEXT): short labels, Chinese ones ("quit", "cancel"), labels of about ten
        // letters, and a label far longer than any of them, which shrinks or is cut instead of widening its pill
        NSArray<NSArray<NSString *> *> *labels = @[@[@"Quit", @"Cancel"], @[@"\u9000\u51fa", @"\u53d6\u6d88"], @[@"Quit game", @"Keep playing"],
                                                  @[@"Quit this game right now please", @"Cancel and go back to the game"]];
        for (NSValue *size in @[[NSValue valueWithRect:small], [NSValue valueWithRect:tv]]) {
            NSRect r = size.rectValue; CGFloat want = HQ_ACTION_W * hq_scale(r.size);
            for (NSArray<NSString *> *l in labels) {
                NSView *pv = hq_prompt_view(r, @"Quit Hades?", @"n", l[0], l[1], nil, nil, 0);
                [pv layoutSubtreeIfNeeded];
                NSStackView *actions = (NSStackView *)((NSStackView *)card_of(pv)).arrangedSubviews.lastObject;
                CHECK(actions.arrangedSubviews.count == 2, "two actions");
                for (NSView *a in actions.arrangedSubviews) CHECK(fabs(a.frame.size.width - want) < 0.5 && fabs(a.frame.size.height - 56 * hq_scale(r.size)) < 0.5, l[0].UTF8String);
                for (NSView *a in actions.arrangedSubviews) {
                    NSStackView *row = (NSStackView *)a.subviews.firstObject;
                    CHECK(NSContainsRect(a.bounds, row.frame), "the glyph and the label stay inside their pill");
                }
            }
        }

        // While a save waits (front_mac.m hq_show_prompt): the longest words the prompt has, each of them whole, in the smallest and the largest size; the quit button's at full size
        NSString *more = @"Quitting now loses everything you played since your last save. Smash has not finished saving yet. Your earlier save is safe.";
        for (NSValue *size in @[[NSValue valueWithRect:NSMakeRect(0, 0, 640, 360)], [NSValue valueWithRect:small], [NSValue valueWithRect:tv], [NSValue valueWithRect:NSMakeRect(0, 0, 3840, 2160)]]) {
            NSRect r = size.rectValue; CGFloat k = hq_scale(r.size); NSView *pw = hq_prompt_view(r, @"Quit Smash without saving?", more, @"Quit anyway", @"Cancel", @"return", @"escape", 1); [pw layoutSubtreeIfNeeded];
            NSStackView *card = (NSStackView *)card_of(pw); NSTextField *title = card.arrangedSubviews[0], *note = card.arrangedSubviews[1];
            CHECK(NSContainsRect(pw.bounds, card.frame) && NSContainsRect(card.bounds, note.frame) && NSContainsRect(card.bounds, card.arrangedSubviews[2].frame), "a save waits: the card holds all of it");
            for (NSTextField *t in @[title, note]) { NSRect need = [t.stringValue boundingRectWithSize:NSMakeSize(t.frame.size.width, 1e6) options:NSStringDrawingUsesLineFragmentOrigin attributes:@{NSFontAttributeName: t.font}]; CHECK(t.frame.size.height + 1 >= need.size.height, "and no line of it is cut"); }
            NSArray<NSView *> *pills = ((NSStackView *)card.arrangedSubviews[2]).arrangedSubviews; CHECK([pills[0].accessibilityLabel isEqual:@"Quit anyway"] && !pills[0].layer.backgroundColor && [pills[1].accessibilityLabel isEqual:@"Cancel"] && CGColorEqualToColor(pills[1].layer.backgroundColor, HQ_CREAM.CGColor), "the bright one is Cancel, in its usual place");
            CHECK(hq_fit(@"Quit anyway", 22 * k, (HQ_ACTION_W - 40 - 24 - 10) * k) == 22 * k, "'Quit anyway' at full size");
            printf("a save waits, %.0fx%.0f: the card is %.0f high\n", r.size.width, r.size.height, card.frame.size.height);
        }

        // The third choice, under the two: they stay as they are, and the card holds it with the longest words too
        for (int waits = 0; waits < 2; waits++) for (NSValue *size in @[[NSValue valueWithRect:NSMakeRect(0, 0, 640, 360)], [NSValue valueWithRect:small], [NSValue valueWithRect:tv], [NSValue valueWithRect:NSMakeRect(0, 0, 3840, 2160)]]) {
            NSView *pw = hq_prompt_view(size.rectValue, @"Quit Smash without saving?", waits ? more : @"Unsaved progress will be lost.", @"Quit anyway", @"Cancel", nil, nil, waits); hq_prompt_third(pw, @"Controllers", @"y.circle"); [pw layoutSubtreeIfNeeded];
            NSStackView *card = (NSStackView *)card_of(pw); CHECK(card.arrangedSubviews.count == 4, "the third choice is there"); if (card.arrangedSubviews.count != 4) continue; NSStackView *two = (NSStackView *)card.arrangedSubviews[2]; NSView *third = card.arrangedSubviews[3];
            CHECK([third.accessibilityLabel isEqual:@"Controllers"] && !third.layer.backgroundColor && two.arrangedSubviews.count == 2 && [two.arrangedSubviews[0].accessibilityLabel isEqual:@"Quit anyway"], "a quiet one, and the two are as before");
            CHECK(NSContainsRect(pw.bounds, card.frame) && NSContainsRect(card.bounds, third.frame) && NSContainsRect(card.bounds, card.arrangedSubviews[0].frame) && NSMaxY(third.frame) < NSMinY(two.frame) && fabs(NSMidX(third.frame) - NSMidX(card.bounds)) < 1, "under them, in the middle, inside");
            printf("with the third choice, a save waits %d, %.0fx%.0f: the card is %.0f high\n", waits, size.rectValue.size.width, size.rectValue.size.height, card.frame.size.height);
        }
        // A controller is gone: a line at the top left, whole and small, in every size
        for (NSValue *size in @[[NSValue valueWithRect:NSMakeRect(0, 0, 640, 360)], [NSValue valueWithRect:small], [NSValue valueWithRect:NSMakeRect(0, 0, 3840, 2160)]]) {
            NSRect r = size.rectValue; NSView *l = hq_line_view(r, @"Players 2, 3, 4, 5, 6, 7 and 8 lost their controllers"); [l layoutSubtreeIfNeeded]; NSView *pill = l.subviews.firstObject; NSMutableArray<NSString *> *lt = [NSMutableArray new]; texts(l, lt);
            CHECK(lt.count == 1 && NSContainsRect(l.bounds, pill.frame) && fabs(NSMinX(pill.frame) - 64 * hq_scale(r.size)) < 1 && fabs(r.size.height - NSMaxY(pill.frame) - 40 * hq_scale(r.size)) < 1 && pill.frame.size.height <= 48 * hq_scale(r.size), "the line is small and in its corner");
        }

        // What takes the question's place once the answer is Quit: its words whole, and nothing to press
        NSString *closing[] = {@"This takes a few seconds.", @"Smash is trying to finish saving. This takes up to 15 seconds."};
        for (int i = 0; i < 2; i++) for (NSValue *size in @[[NSValue valueWithRect:NSMakeRect(0, 0, 640, 360)], [NSValue valueWithRect:small], [NSValue valueWithRect:NSMakeRect(0, 0, 3840, 2160)]]) {
            NSView *pw = hq_closing_view(size.rectValue, @"Smash is closing", closing[i]); [pw layoutSubtreeIfNeeded]; NSStackView *card = (NSStackView *)card_of(pw);
            CHECK(card.arrangedSubviews.count == 2 && !first_image(pw) && NSContainsRect(pw.bounds, card.frame), "closing: a title and a note in the card, no button");
            for (NSTextField *t in card.arrangedSubviews) { NSRect need = [t.stringValue boundingRectWithSize:NSMakeSize(t.frame.size.width, 1e6) options:NSStringDrawingUsesLineFragmentOrigin attributes:@{NSFontAttributeName: t.font}]; CHECK(t.frame.size.height > 10 && t.frame.size.height + 1 >= need.size.height && NSContainsRect(card.bounds, t.frame), "closing: no line of it is cut"); }
        }

        // A click on the open prompt stays there: the game's view behind it (here a stand-in that counts clicks) gets none, so it makes no touch
        Clicks *game = [[Clicks alloc] initWithFrame:small]; NSView *pc = hq_prompt_view(small, @"Quit Hades?", @"n", @"Quit", @"Cancel", nil, nil, 0);
        [game addSubview:pc]; [pc layoutSubtreeIfNeeded];
        for (int at = 0; at < 2; at++) {   // the dim edge, then the card's middle (the card, a label)
            NSView *hit = [pc hitTest:at ? NSMakePoint(640, 360) : NSMakePoint(10, 10)] ?: pc;
            NSEvent *e = [NSEvent mouseEventWithType:NSEventTypeLeftMouseDown location:NSMakePoint(10, 10) modifierFlags:0 timestamp:0 windowNumber:0 context:nil eventNumber:0 clickCount:1 pressure:1];
            CHECK(e != nil, "a mouse event is made"); if (!e) break;
            [hit mouseDown:e]; [hit mouseDragged:e]; [hit mouseUp:e];
            [hit magnifyWithEvent:e];
        }
        CHECK(game->clicks == 0, "a click or pinch on the prompt does not reach the game's view");

        CAShapeLayer *ring = nil;
        NSView *h = hq_hold_view(small, @"Keep holding to quit", &ring);
        [h layoutSubtreeIfNeeded];
        NSMutableArray<NSString *> *ht = [NSMutableArray new]; texts(h, ht);
        CHECK([ht containsObject:@"Keep holding to quit"], "the hold indicator has its label");
        NSView *pill = h.subviews.firstObject;
        CHECK(NSMaxY(pill.frame) < 720 && NSMaxY(pill.frame) > 600 && fabs(NSMidX(pill.frame) - 640) < 1, "the indicator is at the top, in the middle");
        CHECK(ring && ring.strokeEnd == 0, "the ring starts empty");
        hq_hold_set(ring, 0.6);
        CHECK(fabs(ring.strokeEnd - 0.6) < 1e-6, "the ring follows the hold");

        const char *dir = getenv("DM_HOME_QUIT_CAPTURE");
        if (dir && *dir) {
            for (int waits = 0; waits < 2; waits++) { NSView *pw = hq_prompt_view(tv, waits ? @"Quit Smash without saving?" : @"Quit Smash?", waits ? more : @"Unsaved progress will be lost.", waits ? @"Quit anyway" : @"Quit", @"Cancel", @"b.circle", @"a.circle", waits); hq_prompt_third(pw, @"Controllers", @"y.circle"); capture(pw, tv.size, dir, waits ? "home-quit-third-save-waits.png" : "home-quit-third.png"); }
            capture(hq_line_view(tv, @"Player 3's controller is gone"), tv.size, dir, "gone-line.png");
            capture(hq_prompt_view(tv, @"Quit Super Mario Odyssey?", @"Unsaved progress will be lost.", @"Quit", @"Cancel", @"a.circle", @"b.circle", 0), tv.size, dir, "home-quit-prompt.png");
            // The controller applet's prompt on the same card (front_mac.m, ctrl_prompt.h): Done drawn plain below the minimum, cream once it is met
            capture(hq_card_view(tv, @"2 players wanted", @"Press a button on each controller to join.\nPlayers: 1 of 2", @"Done", @"Cancel", @"a.circle", @"b.circle", 0), tv.size, dir, "ctrl-prompt-waiting.png");
            capture(hq_card_view(tv, @"2 players wanted", @"Press a button on each controller to join.\nPlayers: 2 of 2", @"Done", @"Cancel", @"a.circle", @"b.circle", 1), tv.size, dir, "ctrl-prompt-ready.png");
            CAShapeLayer *r = nil; NSView *hv = hq_hold_view(tv, @"Keep holding to quit", &r); hq_hold_set(r, 0.6);
            capture(hv, tv.size, dir, "home-quit-hold.png");
            capture(hq_prompt_view(tv, @"Quit Smash without saving?", more, @"Quit anyway", @"Cancel", @"b.circle", @"a.circle", 1), tv.size, dir, "home-quit-prompt-save-waits.png");
            capture(hq_prompt_view(tv, @"Quit Smash without saving?", more, @"Quit anyway", @"Cancel", @"return", @"escape", 1), tv.size, dir, "home-quit-prompt-save-waits-keys.png");
            for (int i = 0; i < 2; i++) capture(hq_closing_view(tv, @"Smash is closing", closing[i]), tv.size, dir, i ? "home-quit-closing-save-waits.png" : "home-quit-closing.png");
            capture(hq_prompt_view(tv, @"Quit Super Mario Odyssey?", @"Unsaved progress will be lost.", @"Quit", @"Cancel", @"xmark.circle", @"circle.circle", 0), tv.size, dir, "home-quit-prompt-ps.png");
        }
    }
    printf("t_home_quit_mac: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
