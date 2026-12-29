// The on-screen keyboard (swkbd_osk.h) as a view over the game's: the quit prompt's dark card and cream accent (home_quit_mac.h) in the game's own window, so it needs no window
// level of its own in full screen. One view draws the whole card from the keyboard's state and passes a click on a key on; tests/t_osk_view_mac.m draws it without a game.
// host_dialog_mac.h draws its choices with the same pieces.
#pragma once
#import "home_quit_mac.h"
#include "swkbd_osk.h"
#include "pad_glyph.h"

// ---- Pieces both cards draw with (flipped views: y grows downward) ----
#define BOX_KEY hq_color(0.18, 0.18, 0.195, 1)
#define BOX_KEY_SIDE hq_color(0.135, 0.135, 0.148, 1)
#define BOX_WARN hq_color(1, 0.62, 0.42, 1)
static NSColor *box_white(double a) { return [NSColor colorWithWhite:1 alpha:a]; }
// Text of the game's or a player's files: UTF-8, taken as it is; empty when it is not valid
static NSString *box_string(const char *s) { return (s ? [NSString stringWithUTF8String:s] : nil) ?: @""; }
// The buttons of the controller in hand, in pad_glyph.h's order: a symbol's name, a word to draw as a key ("=SL"), or @"" for a button it does not have; without a list the plain letter in a circle
enum { BOX_A = PG_A, BOX_B = PG_B, BOX_X = PG_X, BOX_Y = PG_Y, BOX_L = PG_L, BOX_R = PG_R, BOX_PLUS = PG_PLUS, BOX_MINUS = PG_MINUS, BOX_LS = PG_LS, BOX_BUTTONS = PG_LS + 1 };
static NSString *const box_plain[BOX_BUTTONS] = {@"a.circle", @"b.circle", @"x.circle", @"y.circle", @"l.circle", @"r.circle", @"plus.circle", @"minus.circle", @"l.joystick.press.down"};
static NSImage *box_symbol(NSString *name, CGFloat size, NSColor *c) {
    NSImageSymbolConfiguration *k = [NSImageSymbolConfiguration configurationWithPointSize:size weight:NSFontWeightMedium];
    return [[NSImage imageWithSystemSymbolName:name accessibilityDescription:nil] imageWithSymbolConfiguration:[k configurationByApplyingConfiguration:[NSImageSymbolConfiguration configurationWithHierarchicalColor:c]]];
}
static NSImage *box_cap(NSString *word, CGFloat size, NSColor *c) {   // a word in an outline, for a button macOS has no picture of
    NSDictionary *a = @{NSFontAttributeName: [NSFont systemFontOfSize:size weight:NSFontWeightSemibold], NSForegroundColorAttributeName: c}; NSSize t = [word sizeWithAttributes:a];
    NSSize s = NSMakeSize(fmax(ceil(t.width) + size * 0.7, size * 1.5), ceil(size * 1.42));
    return [NSImage imageWithSize:s flipped:NO drawingHandler:^BOOL(NSRect r) {
        CGFloat line = fmax(size * 0.085, 1); NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(r, line / 2, line / 2) xRadius:size * 0.36 yRadius:size * 0.36]; p.lineWidth = line; [c setStroke]; [p stroke];
        [word drawAtPoint:NSMakePoint((s.width - t.width) / 2, (s.height - t.height) / 2) withAttributes:a]; return YES; }];
}
static NSImage *box_glyph(NSString *g, CGFloat size, NSColor *c) { return [g hasPrefix:@"="] ? box_cap([g substringFromIndex:1], size * 0.86, c) : g.length ? box_symbol(g, size, c) : nil; }
static NSImage *box_button(NSArray *symbols, int b, CGFloat size, NSColor *c) {
    id s = (NSUInteger)b < symbols.count ? symbols[(NSUInteger)b] : nil;
    if ([s isKindOfClass:NSString.class] && ![s length]) return nil;   // this controller has none
    return ([s isKindOfClass:NSString.class] ? box_glyph(s, size, c) : nil) ?: box_symbol(box_plain[b], size, c);
}
static void box_image(NSImage *i, NSPoint mid) {
    NSSize s = i.size; [i drawInRect:NSMakeRect(mid.x - s.width / 2, mid.y - s.height / 2, s.width, s.height) fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1 respectFlipped:YES hints:nil];
}
static NSDictionary *box_attr(CGFloat size, NSFontWeight w, NSColor *c, NSTextAlignment al, int wrap) {
    NSMutableParagraphStyle *p = [NSMutableParagraphStyle new]; p.alignment = al; p.lineBreakMode = wrap ? NSLineBreakByWordWrapping : NSLineBreakByTruncatingTail; if (wrap) p.lineHeightMultiple = 1.08;
    return @{NSFontAttributeName: [NSFont systemFontOfSize:size weight:w], NSForegroundColorAttributeName: c, NSParagraphStyleAttributeName: p};
}
static CGFloat box_height(NSString *s, NSDictionary *a, CGFloat w) {
    return s.length ? ceil([s boundingRectWithSize:NSMakeSize(w, 1e5) options:NSStringDrawingUsesLineFragmentOrigin | NSStringDrawingUsesFontLeading attributes:a].size.height) : 0;
}
static void box_text(NSString *s, NSRect r, NSDictionary *a) { [s drawWithRect:r options:NSStringDrawingUsesLineFragmentOrigin | NSStringDrawingUsesFontLeading | NSStringDrawingTruncatesLastVisibleLine attributes:a context:nil]; }
static void box_line(NSString *s, NSRect r, NSDictionary *a) {   // one line, in the middle of r's height
    CGFloat h = ceil([s sizeWithAttributes:a].height); box_text(s, NSMakeRect(r.origin.x, r.origin.y + floor((r.size.height - h) / 2), r.size.width, h), a);
}
static void box_fill(NSRect r, CGFloat radius, NSColor *c) { [c setFill]; [[NSBezierPath bezierPathWithRoundedRect:r xRadius:radius yRadius:radius] fill]; }
// The line of what each button does, centered: a button (BOX_A ...), or several that do the same, and the word. Buttons the controller does not have are left out, and so is a word with none left.
// Words and pictures keep their size (BOX_SMALL, what is still read from a couch) and only the gaps give way; a line too long all the same gets smaller. draw 0: only its width at full size
#define BOX_SMALL 20
static CGFloat box_hints_at(NSArray *symbols, NSArray<NSArray *> *hints, NSRect r, CGFloat k, CGFloat wide, int draw) {
    NSDictionary *a = box_attr(BOX_SMALL * k, NSFontWeightMedium, box_white(0.80), NSTextAlignmentLeft, 0);
    CGFloat w = 0, in = 7 * k, least = 14 * k; NSMutableArray<NSArray<NSImage *> *> *im = [NSMutableArray new]; NSMutableArray<NSString *> *words = [NSMutableArray new];
    for (NSArray *h in hints) {
        NSMutableArray<NSImage *> *row = [NSMutableArray new];
        for (NSNumber *b in [h[0] isKindOfClass:NSArray.class] ? h[0] : @[h[0]]) { NSImage *i = box_button(symbols, b.intValue, 24 * k, box_white(0.92)); if (i) { [row addObject:i]; w += i.size.width + in; } }
        if (row.count) { [im addObject:row]; [words addObject:h[1]]; w += ceil([h[1] sizeWithAttributes:a].width) + 2; }
    }
    CGFloat gaps = words.count > 1 ? words.count - 1 : 0, need = w + gaps * least;
    if (!draw) return need;
    if (need > r.size.width && wide > 0) return box_hints_at(symbols, hints, r, k * r.size.width / need * 0.99, 0, 1);
    CGFloat gap = gaps ? fmin((r.size.width - w) / gaps, 30 * k) : 0, x = NSMidX(r) - (w + gaps * gap) / 2;
    for (NSUInteger n = 0; n < words.count; n++) {
        for (NSImage *i in im[n]) { box_image(i, NSMakePoint(x + i.size.width / 2, NSMidY(r))); x += i.size.width + in; }
        CGFloat t = ceil([words[n] sizeWithAttributes:a].width) + 2; box_line(words[n], NSMakeRect(x, r.origin.y, t, r.size.height), a); x += t + gap;
    }
    return need;
}
static void box_hints(NSArray *symbols, NSArray<NSArray *> *hints, NSRect r, CGFloat k) { box_hints_at(symbols, hints, r, k, 1, 1); }
// The card's look, its border too
static void box_card(NSRect r, CGFloat k) {
    box_fill(r, 28 * k, HQ_SURFACE);
    NSBezierPath *p = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect(r, 0.5, 0.5) xRadius:28 * k yRadius:28 * k]; [box_white(0.10) setStroke]; [p stroke];
}

// The dimmed game behind a card that stays in the middle and in proportion as the window changes; clicks beside the card go nowhere (HqScrim)
@interface BoxCard : HqScrim
@property (nonatomic, copy) NSArray *symbols;           // the controller's buttons (BOX_A ...)
@property (nonatomic) pad_kind hand;                    // and what it is: a keyboard has other hints
@property (nonatomic, copy) void (^picked)(int i);      // a click on key or choice i
@property (nonatomic) CGFloat k;                        // points per point of a 720-high view
- (NSSize)sizeAt:(CGFloat)k in:(NSSize)room;            // the card's size at scale k
- (int)itemAt:(NSPoint)p;                               // the key or choice there, -1 none
- (void)changed;                                        // what it draws has changed
@end
@implementation BoxCard
- (BOOL)isFlipped { return YES; }
- (NSSize)sizeAt:(CGFloat)k in:(NSSize)room { (void)k; return room; }
- (int)itemAt:(NSPoint)p { (void)p; return -1; }
- (void)changed { self.needsDisplay = YES; }
- (void)mouseDown:(NSEvent *)e { int i = [self itemAt:[self convertPoint:e.locationInWindow fromView:nil]]; if (i >= 0 && self.picked) self.picked(i); }
@end
@interface BoxScrim : HqScrim
@property (nonatomic) BoxCard *card;
@end
@implementation BoxScrim
- (void)place {
    NSSize s = self.bounds.size, room = NSMakeSize(floor(s.width * 0.90), floor(s.height * 8 / 9));   // a TV may cut its picture's edges: nothing to read in the outer 5 %
    CGFloat k = hq_scale(s);
    NSSize c = [self.card sizeAt:k in:room];
    for (int i = 0; i < 4 && (c.width > room.width || c.height > room.height) && c.width > 0; i++) { k *= fmin(room.width / c.width, room.height / c.height); c = [self.card sizeAt:k in:room]; }   // a small window: a smaller card
    self.card.k = k;
    self.card.frame = NSMakeRect(floor((s.width - c.width) / 2), floor((s.height - c.height) / 2), ceil(c.width), ceil(c.height));
    self.card.needsDisplay = YES;
}
- (void)setFrameSize:(NSSize)s { [super setFrameSize:s]; [self place]; }
@end
static BoxScrim *box_scrim(NSRect bounds, BoxCard *card, NSString *label) {
    BoxScrim *v = [[BoxScrim alloc] initWithFrame:bounds]; v.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    v.wantsLayer = YES; v.layer.backgroundColor = [NSColor colorWithWhite:0 alpha:0.6].CGColor;
    v.card = card; [v addSubview:card]; [v place];
    v.accessibilityElement = YES; v.accessibilityRole = NSAccessibilityGroupRole; v.accessibilityLabel = label;
    return v;
}

// ---- The keyboard ----
enum { OSK_VIEW_UNIT = 76, OSK_VIEW_ROW = 60, OSK_VIEW_PAD = 28, OSK_VIEW_FIELD = 64 };
@interface OskCard : BoxCard { @public const swkbd_osk *q; }
@property (nonatomic, copy) NSString *title, *info, *guide;   // the game's: heading, further words, what an empty field shows
@end
@implementation OskCard
- (CGFloat)titleHeight:(CGFloat)k { return self.title.length ? 44 * k : 0; }
- (NSDictionary *)infoLook:(CGFloat)k { return box_attr(BOX_SMALL * k, NSFontWeightRegular, box_white(0.72), NSTextAlignmentCenter, 1); }
- (CGFloat)infoHeight:(CGFloat)k { return self.info.length ? fmin(box_height(self.info, [self infoLook:k], OSK_UNITS * OSK_VIEW_UNIT * k), 80 * k) + 12 * k : 0; }
- (CGFloat)keysTop:(CGFloat)k { return 22 * k + [self titleHeight:k] + [self infoHeight:k] + OSK_VIEW_FIELD * k + 12 * k; }
- (NSSize)sizeAt:(CGFloat)k in:(NSSize)room { (void)room; return NSMakeSize((OSK_UNITS * OSK_VIEW_UNIT + 2 * OSK_VIEW_PAD) * k, [self keysTop:k] + OSK_ROWS * OSK_VIEW_ROW * k + 58 * k); }
- (NSRect)keyRect:(int)i {
    osk_key e = osk_key_at(i); CGFloat k = self.k;
    return NSInsetRect(NSMakeRect((OSK_VIEW_PAD + e.x * OSK_VIEW_UNIT) * k, [self keysTop:k] + e.row * OSK_VIEW_ROW * k, e.w * OSK_VIEW_UNIT * k, OSK_VIEW_ROW * k), 3 * k, 3 * k);
}
- (int)itemAt:(NSPoint)p { for (int i = 0; i < OSK_KEYS; i++) if (NSPointInRect(p, [self keyRect:i])) return i; return -1; }
- (NSString *)text { return q->len ? [NSString stringWithCharacters:q->text length:(NSUInteger)q->len] : @""; }
- (id)accessibilityValue { return self.text; }
- (void)drawField:(NSRect)r {
    CGFloat k = self.k, in = 16 * k, line = 34 * k;
    box_fill(r, 12 * k, hq_color(0.045, 0.045, 0.05, 1));
    // What a letter key types now: abc, Abc for one capital, ABC until it is turned off
    NSRect badge = NSMakeRect(NSMaxX(r) - 12 * k - 72 * k, NSMidY(r) - 19 * k, 72 * k, 38 * k);
    box_fill(badge, 10 * k, q->shift ? HQ_CREAM : BOX_KEY); box_line(@(osk_shift_name(q)), badge, box_attr(BOX_SMALL * k, NSFontWeightSemibold, q->shift ? HQ_BACKGROUND : box_white(0.80), NSTextAlignmentCenter, 0));
    r.size.width = NSMinX(badge) - r.origin.x;
    // How full it is, and why a press did nothing. Without a limit from the game only the note
    NSString *count = q->max < OSK_TEXT_MAX ? [NSString stringWithFormat:@"%d / %d", q->len, q->max] : @"";
    if (q->note == OSK_NOTE_SHORT) count = [NSString stringWithFormat:@"At least %d", q->min]; else if (q->note == OSK_NOTE_FULL && !count.length) count = @"Full";
    NSDictionary *ca = box_attr(BOX_SMALL * k, NSFontWeightMedium, q->note ? BOX_WARN : box_white(0.62), NSTextAlignmentRight, 0);
    CGFloat cw = count.length ? ceil([count sizeWithAttributes:ca].width) + 4 : 0;
    box_line(count, NSMakeRect(NSMaxX(r) - in - cw, r.origin.y, cw, r.size.height), ca);
    // The text, moved so that the caret is always in sight
    NSRect f = NSMakeRect(r.origin.x + in, r.origin.y, r.size.width - 2 * in - (cw ? cw + in : 0), r.size.height);
    NSMutableDictionary *ta = [box_attr(30 * k, NSFontWeightRegular, NSColor.whiteColor, NSTextAlignmentLeft, 0) mutableCopy]; [ta removeObjectForKey:NSParagraphStyleAttributeName];
    NSString *t = self.text; CGFloat at = [[t substringToIndex:(NSUInteger)q->caret] sizeWithAttributes:ta].width, off = at > f.size.width - 3 * k ? at - (f.size.width - 3 * k) : 0;
    [NSGraphicsContext saveGraphicsState]; NSRectClip(NSInsetRect(f, -2 * k, 0));
    if (!t.length) box_line(self.guide ?: @"", NSOffsetRect(f, 6 * k, 0), box_attr(24 * k, NSFontWeightRegular, box_white(0.62), NSTextAlignmentLeft, 0));
    CGFloat h = [t sizeWithAttributes:ta].height; [t drawAtPoint:NSMakePoint(f.origin.x - off, NSMidY(f) - h / 2) withAttributes:ta];
    box_fill(NSMakeRect(f.origin.x + at - off, NSMidY(f) - line / 2, 3 * k, line), 1 * k, HQ_CREAM);
    [NSGraphicsContext restoreGraphicsState];
}
- (void)drawKey:(int)i {
    static NSString *const word[] = {[OSK_DELETE] = @"Delete", [OSK_CANCEL] = @"Cancel", [OSK_DONE] = @"Done", [OSK_SPACE] = @"Space"};
    osk_key e = osk_key_at(i); NSRect r = [self keyRect:i]; CGFloat k = self.k; int on = i == q->focus;
    int off = e.kind == OSK_DONE && !osk_can_ok(q), lit = (e.kind == OSK_SHIFT && q->shift) || (e.kind == OSK_SYMBOLS && q->symbols);
    NSColor *fg = on ? HQ_BACKGROUND : lit ? HQ_CREAM : box_white(0.92); if (off) fg = [fg colorWithAlphaComponent:0.35];
    box_fill(r, 10 * k, on ? HQ_CREAM : e.kind == OSK_CHAR ? BOX_KEY : BOX_KEY_SIDE);
    NSString *s = nil, *sym = nil;
    switch (e.kind) {
    case OSK_CHAR: { uint16_t c = (uint16_t)osk_char(q, i); s = [NSString stringWithCharacters:&c length:1]; break; }
    case OSK_LEFT: sym = @"chevron.left"; break;
    case OSK_RIGHT: sym = @"chevron.right"; break;
    case OSK_SHIFT: sym = q->shift == 2 ? @"capslock.fill" : q->shift ? @"shift.fill" : @"shift"; break;
    case OSK_SYMBOLS: s = q->symbols ? @"abc" : @"#+="; break;
    default: s = word[e.kind];
    }
    if (sym) box_image(box_symbol(sym, 23 * k, fg), NSMakePoint(NSMidX(r), NSMidY(r)));
    else box_line(s, r, box_attr((e.kind == OSK_CHAR ? 28 : 21) * k, e.kind == OSK_CHAR ? NSFontWeightRegular : NSFontWeightSemibold, fg, NSTextAlignmentCenter, 0));
}
- (NSArray<NSArray *> *)hints {
    if (self.hand == PAD_KEYBOARD) return @[@[@(BOX_X), @"Delete"], @[@[@(BOX_L), @(BOX_R)], @"Cursor"], @[@(BOX_PLUS), @"Done"], @[@(BOX_MINUS), @"Cancel"]];
    int del = q->swap ? BOX_Y : BOX_X, space = q->swap ? BOX_X : BOX_Y;
    return @[@[@(BOX_A), @"Type"], @[q->len ? @[@(BOX_B), @(del)] : @(del), @"Delete"], @[@(space), @"Space"], @[@(BOX_LS), @"Shift"], @[@[@(BOX_L), @(BOX_R)], @"Cursor"], @[@(BOX_PLUS), @"Done"],
             @[q->len ? @(BOX_MINUS) : @[@(BOX_B), @(BOX_MINUS)], @"Cancel"]];
}
- (void)drawRect:(NSRect)dirty {
    (void)dirty; if (!q) return;
    CGFloat k = self.k, w = OSK_UNITS * OSK_VIEW_UNIT * k, x = OSK_VIEW_PAD * k, y = 22 * k;
    box_card(self.bounds, k);
    box_line(self.title ?: @"", NSMakeRect(x, y, w, [self titleHeight:k] - 4 * k), box_attr(32 * k, NSFontWeightBold, NSColor.whiteColor, NSTextAlignmentCenter, 0)); y += [self titleHeight:k];
    CGFloat ih = [self infoHeight:k]; if (ih) box_text(self.info, NSMakeRect(x, y, w, ih - 12 * k), [self infoLook:k]); y += ih;
    [self drawField:NSMakeRect(x + 3 * k, y, w - 6 * k, OSK_VIEW_FIELD * k)];
    for (int i = 0; i < OSK_KEYS; i++) [self drawKey:i];
    box_hints(self.symbols, [self hints], NSMakeRect(x, self.bounds.size.height - 50 * k, w, 36 * k), k);
}
@end
// Over bounds; q stays the caller's and is drawn as it is whenever the card needs it. press: a click on key i
static BoxScrim *osk_view(NSRect bounds, const swkbd_osk *q, NSString *title, NSString *info, NSString *guide, NSArray *symbols, void (^press)(int)) {
    OskCard *c = [[OskCard alloc] initWithFrame:NSZeroRect]; c->q = q; c.title = title; c.info = info; c.guide = guide; c.symbols = symbols; c.picked = press;
    return box_scrim(bounds, c, title.length ? title : @"Keyboard");
}
