// The views of the on-screen keyboard, the host's dialogs and the controller guide (osk_view_mac.h, host_dialog_mac.h, ctrl_guide_mac.h), built without a game, a controller or a visible window: the card stays inside
// windows from small to 4K, a click on every key and choice reaches that one and no other place does anything, the game's view behind gets no click, long and broken texts.
// DM_OSK_CAPTURE=<folder> also draws them over a stand-in picture into PNG files there, DM_GUIDE_CAPTURE=<folder> the controller guide's pages
// at 1280 x 720 and as a Retina screen shows the same, a few of them as a 4K one does. The guide's pictures are read from DM_GUIDE_ASSETS, or from assets/guide where the test is started;
// every part also starts itself once more where there are none (guide_missing).
#import "../host_dialog_mac.h"
#import "../ctrl_players_mac.h"
#include <stdio.h>
static int checks, fails;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; fprintf(stderr, "FAIL (line %d): ", __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)
static const int32_t still[4];

@interface Game : NSView { @public int clicks; } @end   // the game's view behind: counts the clicks that reach it
@implementation Game
- (void)mouseDown:(NSEvent *)e { (void)e; clicks++; }
- (void)mouseUp:(NSEvent *)e { (void)e; clicks++; }
- (void)drawRect:(NSRect)r { (void)r; [[[NSGradient alloc] initWithColors:@[hq_color(0.20, 0.42, 0.62, 1), hq_color(0.42, 0.62, 0.30, 1), hq_color(0.86, 0.74, 0.42, 1)]] drawInRect:self.bounds angle:-70]; }
@end
static NSWindow *g_w; static Game *g_v;
static void window(NSSize s) {
    g_w = [[NSWindow alloc] initWithContentRect:NSMakeRect(-100000, -100000, s.width, s.height) styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO]; g_w.releasedWhenClosed = NO;
    g_v = [[Game alloc] initWithFrame:NSMakeRect(0, 0, s.width, s.height)]; g_v.wantsLayer = YES; g_w.contentView = g_v;
}
static NSBitmapImageRep *draw(const char *name) {   // draws the window's view; with DM_OSK_CAPTURE set also into <name>.png
    NSBitmapImageRep *rep = [g_v bitmapImageRepForCachingDisplayInRect:g_v.bounds]; [g_v cacheDisplayInRect:g_v.bounds toBitmapImageRep:rep];
    const char *dir = getenv("DM_OSK_CAPTURE");
    if (dir && *dir && name) [[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:[NSString stringWithFormat:@"%s/%s.png", dir, name] atomically:YES];
    return rep;
}
static void click(BoxScrim *v, NSPoint in_card) {   // through the window's own hit test, as a real click
    NSPoint p = [v.card convertPoint:in_card toView:nil];
    NSView *hit = [g_v hitTest:[g_v.superview ?: g_v convertPoint:p fromView:nil]];
    for (int up = 0; up < 2; up++) {
        NSEvent *e = [NSEvent mouseEventWithType:up ? NSEventTypeLeftMouseUp : NSEventTypeLeftMouseDown location:p modifierFlags:0 timestamp:0 windowNumber:g_w.windowNumber context:nil eventNumber:0 clickCount:1 pressure:1];
        if (up) [hit mouseUp:e]; else [hit mouseDown:e];
    }
}
static NSPoint mid(NSRect r) { return NSMakePoint(NSMidX(r), NSMidY(r)); }

// ---- The controller guide's pages
// Who is there: cg_hands and cg_roster as front_mac.m gives them. used: whose button was pressed last, -1 none of theirs (a key of the Mac's)
static const char g_ids[CG_SEATS], g_keys;
static void guide_party(ctrl_guide *g, const cg_seat *s, int n, int used, int merged) {
    cg_seat t[CG_SEATS]; uint32_t there = 0; for (int i = 0; i < n; i++) { t[i] = s[i]; if (!t[i].who) t[i].who = g_ids + i; if (!t[i].there) t[i].there = cg_there(t[i].kind); there |= t[i].there; }
    if (used < 0) cg_hands(g, PAD_KEYBOARD, 1, there, 0); else cg_hands(g, t[used].kind, t[used].player, there, t[used].there); cg_roster(g, t, n, used < 0 ? &g_keys : t[used].who, merged);
}
// The same by the kind in hand and the bits of what is there: one controller for each bit, the one in hand first
static void guide_as(ctrl_guide *g, int page, pad_kind hand, int player, uint32_t connected) {
    static const pad_kind usual[CG_PAGES + 1] = {PAD_KEYBOARD, PAD_JOYCONS, PAD_PRO2, PAD_PRO, PAD_XBOX, PAD_PLAYSTATION, PAD_GENERIC}; cg_seat s[CG_SEATS]; int n = 0, next = 1; uint32_t mine = cg_there(hand) & connected; g->page = page;
    if (hand != PAD_KEYBOARD) s[n++] = (cg_seat){g_ids + hand, hand, player, mine};
    for (int i = 1; i <= CG_PAGES; i++) if (connected & ~mine & 1u << i) { if (next == player && hand != PAD_KEYBOARD) next++; s[n++] = (cg_seat){g_ids + usual[i], usual[i], next++, 1u << i}; }
    guide_party(g, s, n, hand == PAD_KEYBOARD ? -1 : 0, 0); g->connected = connected; g->mine = mine;
}
static BoxScrim *guide_put(ctrl_guide *g, int letters, void (^pick)(int)) {
    NSMutableArray *y = [NSMutableArray new]; for (int i = 0; i < PG_N; i++) [y addObject:@(pad_glyph(g->hand, letters, i))];
    BoxScrim *o = guide_view(g_v.bounds, g, y, letters, pick); [g_v addSubview:o]; return o;
}
static int guide_count(GuideCard *c, NSString *words) { int n = 0; for (NSDictionary *d in c.log) n += [d[@"text"] isEqual:words] && [d[@"kind"] isEqual:@"text"]; return n; }
static CGFloat side_of(NSPoint a, NSPoint b, NSPoint p) { return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x); }
static int cross(NSPoint a, NSPoint b, NSPoint c, NSPoint d) { return side_of(a, b, c) * side_of(a, b, d) < 0 && side_of(c, d, a) * side_of(c, d, b) < 0; }
static int through(NSPoint a, NSPoint b, NSRect r) {   // a line and a box
    if (NSPointInRect(a, r) || NSPointInRect(b, r)) return 1;
    NSPoint p[4] = {{NSMinX(r), NSMinY(r)}, {NSMaxX(r), NSMinY(r)}, {NSMaxX(r), NSMaxY(r)}, {NSMinX(r), NSMaxY(r)}}; for (int i = 0; i < 4; i++) if (cross(a, b, p[i], p[(i + 1) % 4])) return 1; return 0;
}
// How a color's light compares with that of the surface it is on, with what shows through it (WCAG 2)
static double light(NSColor *c, NSColor *on) {
    CGFloat p[4], q[4]; [[c colorUsingColorSpace:NSColorSpace.sRGBColorSpace] getRed:&p[0] green:&p[1] blue:&p[2] alpha:&p[3]]; [[on colorUsingColorSpace:NSColorSpace.sRGBColorSpace] getRed:&q[0] green:&q[1] blue:&q[2] alpha:&q[3]]; double l = 0;
    for (int i = 0; i < 3; i++) { double v = p[i] * p[3] + q[i] * (1 - p[3]); l += (const double[]){0.2126, 0.7152, 0.0722}[i] * (v <= 0.04045 ? v / 12.92 : pow((v + 0.055) / 1.055, 2.4)); } return l;
}
static double contrast(NSColor *c, NSColor *on) { double a = light(c, on), b = light(on, on); return (fmax(a, b) + 0.05) / (fmin(a, b) + 0.05); }
// The view as a screen with px pixels a point shows it
static NSBitmapImageRep *shot(int px) {
    NSBitmapImageRep *r = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:(NSInteger)g_v.bounds.size.width * px pixelsHigh:(NSInteger)g_v.bounds.size.height * px bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:0 bitsPerPixel:0];
    r.size = g_v.bounds.size; [g_v cacheDisplayInRect:g_v.bounds toBitmapImageRep:r]; return r;
}
static double px_light(const uint8_t *p) { double l = 0; for (int i = 0; i < 3; i++) { double v = p[i] / 255.0; l += (const double[]){0.2126, 0.7152, 0.0722}[i] * (v <= 0.04045 ? v / 12.92 : pow((v + 0.055) / 1.055, 2.4)); } return l; }
// The contrast of words as they came out: in the pixels of ink, the color there is most of against the one farthest from it
static double drawn_contrast(GuideCard *c, NSBitmapImageRep *r, int px, NSRect ink) {
    NSRect a = [c convertRect:[c scaled:ink] toView:g_v]; int x0 = (int)ceil(NSMinX(a) * px), x1 = (int)floor(NSMaxX(a) * px), top = (int)ceil((g_v.bounds.size.height - NSMaxY(a)) * px), low = (int)floor((g_v.bounds.size.height - NSMinY(a)) * px), n[256] = {0}; double sum[256] = {0}, lo = 1, hi = 0;
    for (int y = top; y < low; y++) for (int x = x0; x < x1; x++) { double l = px_light(r.bitmapData + y * r.bytesPerRow + x * 4); int b = (int)lround(sqrt(l) * 255); n[b]++; sum[b] += l; lo = fmin(lo, l); hi = fmax(hi, l); }
    int most = 0; for (int i = 1; i < 256; i++) if (n[i] > n[most]) most = i; if (!n[most]) return 0; double on = sum[most] / n[most]; return fmax((hi + 0.05) / (on + 0.05), (on + 0.05) / (lo + 0.05));
}
// The light of the pixel at p, in the card's units, and its red, green and blue
static double pixel(GuideCard *c, NSBitmapImageRep *r, int px, NSPoint p, int rgb[3]) {
    NSPoint a = [c convertPoint:NSMakePoint(p.x * c.k, p.y * c.k) toView:g_v]; int x = (int)floor(a.x * px), y = (int)floor((g_v.bounds.size.height - a.y) * px); if (x < 0 || y < 0 || x >= r.pixelsWide || y >= r.pixelsHigh) return 0;
    const uint8_t *q = r.bitmapData + y * r.bytesPerRow + x * 4; if (rgb) for (int i = 0; i < 3; i++) rgb[i] = q[i]; return px_light(q);
}
static double apart(double a, double b) { return (fmax(a, b) + 0.05) / (fmin(a, b) + 0.05); }
static int near_color(const int c[3], NSColor *want, int by) { CGFloat p[4]; [[want colorUsingColorSpace:NSColorSpace.sRGBColorSpace] getRed:&p[0] green:&p[1] blue:&p[2] alpha:&p[3]]; for (int i = 0; i < 3; i++) if (abs(c[i] - (int)lround(p[i] * 255)) > by) return 0; return 1; }
static double least[2] = {99, 99}, ringed[2] = {48, 0};   // the lowest contrast seen of words, of the dark words on yellow; of the players' numbers, in a row of 4 and of 8; ringed: of 48 places around a ring how many stand out 3 to 1 at least, and how far a ring is off its button at most
static double low(int i, double v) { least[i] = fmin(least[i], v); return v; }
static art_put put_of(NSDictionary *d) { art_put p = {0}; [d[@"put"] getBytes:&p length:sizeof p]; return p; }
#define INK(d) [(d)[@"ink"] rectValue]
// ---- The pictures: every one is there, as large as it is said to be, read once and never stretched, and every button and stick is where art_cuts has it: a ring of its radius around that point is a steeper
// edge in the picture than the same ring moved a little to any side, and the picture has no hole there. r 0: the line ends on the part itself
static double cut_edge(const uint8_t *px, size_t row, int w, int h, double x, double y, double r) {
    double sum = 0; for (int i = 0; i < 72; i++) { double a = i * M_PI / 36, v[2]; for (int o = 0; o < 2; o++) { int q = (int)lround(x + cos(a) * (r + (o ? 1.8 : -1.8))), z = (int)lround(y + sin(a) * (r + (o ? 1.8 : -1.8))); q = q < 0 ? 0 : q >= w ? w - 1 : q; z = z < 0 ? 0 : z >= h ? h - 1 : z; const uint8_t *p = px + (size_t)z * row + (size_t)q * 4; v[o] = 0.0722 * p[0] + 0.7152 * p[1] + 0.2126 * p[2]; } sum += fabs(v[1] - v[0]); } return sum / 72;
}
static void guide_pictures(void) {
    CHECK(!art_read("no such picture.png"), "a file that is not there"); int round_ = 0; for (int n = 0; n < ART_PICTURES; n++) {
        const art_cut *c = &art_cuts[n]; CHECK(art_there(n), "%s is there", c->file); if (!art_there(n)) continue; CGImageRef i = art_kept[n][0]; int w = (int)CGImageGetWidth(i), h = (int)CGImageGetHeight(i); CGImageRef own = art_read(c->file); CHECK(w == c->w && h == c->h && (int)CGImageGetWidth(own) == w && (int)CGImageGetHeight(own) == h && CGImageGetAlphaInfo(own) != kCGImageAlphaNone && CGImageGetAlphaInfo(own) != kCGImageAlphaNoneSkipLast, "%s is %d x %d, and clear around the controller", c->file, w, h); CGImageRelease(own);
        for (int l = 1; l < ART_LEVELS; l++) CHECK(art_kept[n][l] && (int)CGImageGetWidth(art_kept[n][l]) == c->w >> l, "%s at 1/%d", c->file, 1 << l);
        art_put p = art_fit(n, NSMakeRect(7, 11, 300, 90)); CHECK(fabs(p.r.size.width / p.r.size.height - (double)w / h) < 1e-6 && NSContainsRect(NSMakeRect(6.99, 10.99, 300.02, 90.02), p.r) && fabs(NSMidX(p.r) - 157) < 1e-6, "%s keeps its shape", c->file);
        NSData *d = CFBridgingRelease(CGDataProviderCopyData(CGImageGetDataProvider(i))); const uint8_t *px = d.bytes; size_t row = CGImageGetBytesPerRow(i); CHECK(px[3] == 0 && px[(w - 1) * 4 + 3] == 0, "%s: its corners are clear", c->file);
        for (int s = 0; s < ART_SPOTS; s++) {
            art_spot a = c->at[s]; if (!a.u) continue; double x = a.u * w, y = a.v * h, rad = a.r * w; CHECK(px[(size_t)y * row + (size_t)x * 4 + 3] > 240, "%s: part %d is on the controller", c->file, s);
            if (s != AT_PAUSE && s != AT_HOME && !(n == ART_SONY && s == AT_HOLD) && rad > 0) {   // the round ones
                round_++; double here = cut_edge(px, row, w, h, x, y, rad), off = fmax(4, rad * 0.22), most = 0; for (int e = 0; e < 8; e++) most = fmax(most, cut_edge(px, row, w, h, x + off * cos(e * M_PI / 4), y + off * sin(e * M_PI / 4), rad)); CHECK(here > most, "%s: part %d is not quite there: %.1f, and %.1f beside it", c->file, s, here, most); }
            for (int e = 0; rad > 0 && e < 24; e++) for (int in = 1; in < 5; in++) { int q = (int)(x + rad * in / 5 * cos(e * M_PI / 12)), z = (int)(y + rad * in / 5 * sin(e * M_PI / 12)); CHECK(px[(size_t)z * row + (size_t)q * 4 + 3] > 240, "%s: part %d has a hole", c->file, s); }
        }
    }
    CHECK(round_ == 6 * 6 + 4 * 5 + 5, "%d round parts", round_); CHECK(art_reads == 1, "the files are read once: %d", art_reads);
    CHECK(art_ring_r(2) == 11.5 && fabs(art_ring_r(10) - 15.5) < 1e-9, "a ring is 23 across at least and 3 clear of its button");
}
// None of the words that only those who know controllers understand, and nothing of the Mac's keyboard, anywhere it is shown or read aloud
static const char *const never[] = {"pair", "sync", "input", "HID", "dual", "merge", "bumper", "slot", "keyboard", "keycap", "escape", "Esc", "Return", "arrow", "shift", "spacebar", "command", "control key", "\u2318", "\u2190", "\u2192", "(null)", "  ", "..", NULL};
static void guide_clean(GuideCard *c) {
    NSMutableArray<NSString *> *all = [NSMutableArray arrayWithObject:c.spoken]; for (NSDictionary *d in c.log) { if ([d[@"text"] length]) [all addObject:d[@"text"]]; if ([d[@"cap"] length]) [all addObject:d[@"cap"]]; } for (GuideSpot *e in c.accessibilityChildren) [all addObject:e.accessibilityLabel];
    for (NSString *s in all) for (const char *const *w = never; *w; w++) CHECK(!pad_name_has(s.UTF8String, *w), "'%s' in: %s", *w, s.UTF8String);
}
static void guide_layout(GuideCard *c, int page, pad_kind kind, int letters) {
    #define AT "page %d, %s, letters %d: "
    #define WHERE page, pad_kind_name(kind), letters
    NSMutableDictionary<NSString *, NSMutableArray<NSDictionary *> *> *by = [NSMutableDictionary new]; for (NSDictionary *d in c.log) { if (!by[d[@"kind"]]) by[d[@"kind"]] = [NSMutableArray new]; [by[d[@"kind"]] addObject:d]; }
    #define ALL(k) (by[@k] ?: [NSMutableArray new])
    int none = c.lead == PAD_KEYBOARD, rgb[3]; NSBitmapImageRep *px = shot(2); guide_clean(c);
    NSMutableArray<NSDictionary *> *words = [NSMutableArray arrayWithArray:ALL("text")]; [words addObjectsFromArray:ALL("chip")]; [words addObjectsFromArray:ALL("title")]; [words addObjectsFromArray:ALL("cap")]; [words addObjectsFromArray:ALL("play")]; CHECK(ALL("text").count > 12 && ALL("art").count >= 4 && by[@"panel"].count > 1, AT "it is drawn", WHERE);
    for (NSDictionary *t in words) {
        const char *s = [t[@"text"] UTF8String]; NSRect ink = INK(t); int cap = t[@"cap"] != nil; if (t[@"room"]) CHECK([t[@"size"] doubleValue] >= 20 && NSWidth(ink) <= NSWidth([t[@"room"] rectValue]) + 0.01, AT "'%s' is %.0f points, %.0f wide in %.0f", WHERE, s, [t[@"size"] doubleValue], NSWidth(ink), NSWidth([t[@"room"] rectValue]));
        for (NSDictionary *u in words) if (u != t) CHECK(!NSIntersectsRect(NSInsetRect(ink, 0.5, 3), INK(u)), AT "'%s' and '%s' overlap", WHERE, s, [u[@"text"] UTF8String]); for (NSDictionary *a in ALL("art")) CHECK(!NSIntersectsRect(NSInsetRect(ink, 0.5, 3), INK(a)), AT "'%s' is over a picture", WHERE, s);
        int in = NSMaxY(ink) < GV_TOP + 1 || NSMinY(ink) > GV_END; for (NSDictionary *p in ALL("panel")) in |= NSContainsRect(NSInsetRect(INK(p), 4, 3), ink); CHECK(in && NSContainsRect(NSMakeRect(GV_PAD - 1, 12, GV_W - 2 * GV_PAD + 2, GV_H - 24), ink), AT "'%s' is on nothing", WHERE, s);
        if (!letters && !cap) { double k = drawn_contrast(c, px, 2, ink); CHECK(low([t[@"kind"] isEqual:@"play"] ? 1 : 0, k) >= 7, AT "'%s' has a contrast of %.2f", WHERE, s, k); }
    }
    for (NSString *k in @[@"art", @"close"]) for (NSDictionary *a in by[k]) { NSRect room = a[@"room"] ? [a[@"room"] rectValue] : NSMakeRect(0, 0, GV_W, GV_H); CHECK(NSContainsRect(NSInsetRect(room, -0.01, -0.01), INK(a)), AT "a picture leaves its place", WHERE); if (a[@"put"]) { art_put p = put_of(a); CHECK(fabs(p.r.size.width * art_cuts[p.n].h - p.r.size.height * art_cuts[p.n].w) < 0.5, AT "%s is stretched", WHERE, art_cuts[p.n].file); } }
    for (NSUInteger i = 0; i < ALL("art").count; i++) for (NSUInteger j = 0; j < i; j++) CHECK(!NSIntersectsRect(INK(by[@"art"][i]), INK(by[@"art"][j])), AT "two pictures overlap", WHERE);
    int positions=0;
    for(int i=0;i<c->g->nseats;i++)if(c->g->seats[i].player)
        positions|=1<<pad_kind_by_letters(c->g->seats[i].kind,letters);
    // The top and the foot: in the same place on every page, naming the buttons of a controller, or none when there is none
    CHECK(ALL("title").count == 1 && NSMinX(INK(by[@"title"][0])) == GV_PAD && fabs(NSMidY(INK(by[@"title"][0])) - GV_TITLE - 24) < 1 && ALL("play").count == 1 && [by[@"play"][0][@"buttons"] intValue] == (positions==1 || positions==2), AT "one title, one PLAY", WHERE);
    CHECK(guide_count(c,@"Other controllers")==1 && guide_count(c,@"Back")>=1, AT "help footer",WHERE);
    CHECK((int)ALL("turner").count == (none ? 0 : 4), AT "the buttons that turn the page, twice", WHERE);
    for (NSDictionary *d in ALL("turner")) { NSRect r = INK(d); CHECK(r.origin.x == round(r.origin.x) && r.origin.y == round(r.origin.y) && r.size.width == round(r.size.width) && r.size.height == round(r.size.height), AT "on whole pixels", WHERE); CHECK([d[@"text"] isEqual:@(pad_spoken(c.lead, 0, PG_L))] || [d[@"text"] isEqual:@(pad_spoken(c.lead, 0, PG_R))], AT "'%s' turns the page", WHERE, [d[@"text"] UTF8String]); for (NSDictionary *t in words) CHECK(!NSIntersectsRect([d[@"at"] rectValue], INK(t)), AT "'%s' is over a button", WHERE, [t[@"text"] UTF8String]); }
    for (int i = 1; i < CG_PAGES; i++) { NSRect r = [c place:i]; CHECK(NSMidX(r) == gv_tab[i] && guide_count(c, @(cg_pages[i].tab)) >= 1, AT "tab %d", WHERE, i); pixel(c, px, 2, NSMakePoint(r.origin.x + 9, NSMidY(r)), rgb); CHECK(near_color(rgb, i == page ? NSColor.whiteColor : GV_SURFACE, 4), AT "tab %d is %d, %d, %d", WHERE, i, rgb[0], rgb[1], rgb[2]); }
    // Flat, calm surfaces: the window, the page, the panels
    const uint8_t *corner = px.bitmapData + 40 * px.bytesPerRow + 40 * 4; CHECK(near_color((int[]){corner[0], corner[1], corner[2]}, GV_BACKDROP, 3), AT "the window behind is %d, %d, %d", WHERE, corner[0], corner[1], corner[2]); pixel(c, px, 2, NSMakePoint(8, 300), rgb); CHECK(near_color(rgb, GV_SURFACE, 3), AT "the page is %d, %d, %d", WHERE, rgb[0], rgb[1], rgb[2]); CGFloat top = 1e9, end = 0;
    for (NSDictionary *p in ALL("panel")) { NSRect k = INK(p); top = fmin(top, NSMinY(k)); end = fmax(end, NSMaxY(k)); for (NSDictionary *q in ALL("panel")) if (p != q) CHECK(!NSIntersectsRect(k, INK(q)), AT "two panels overlap", WHERE); pixel(c, px, 2, NSMakePoint(NSMinX(k) + 5, NSMidY(k)), rgb); CHECK(near_color(rgb, GV_PANEL, 4), AT "a panel is %d, %d, %d", WHERE, rgb[0], rgb[1], rgb[2]); } CHECK(top == GV_TOP && end == GV_END, AT "its panels are from %.0f to %.0f", WHERE, top, end);
    // The rings: which buttons, each around its own and clear of it, amber all the way around, and easy to tell from what is beside it on nearly all of it
    static const int hold[CG_PAGES][8] = {{-1}, {ART_J1_RAIL, -1}, {ART_J2_RAIL, ART_PRO2_TOP, -1}, {ART_PRO_TOP, -1}, {ART_XBOX_TOP, -1}, {ART_SONY, ART_SONY, -1}}; int n = 0; while (hold[page][n] >= 0) n++; CHECK((int)ALL("ring").count == n, AT "%d rings", WHERE, (int)ALL("ring").count);
    for (NSDictionary *d in ALL("ring")) {
        art_put p = put_of(d); NSPoint o = [d[@"points"][0] pointValue], a = art_at(p, [d[@"spot"] intValue]); double R = [d[@"r"] doubleValue], b = [d[@"button"] doubleValue], off = hypot(a.x - o.x, a.y - o.y); ringed[1] = fmax(ringed[1], off); int known = 0, amber = 0, clear = 0; for (int i = 0; i < n; i++) known |= hold[page][i] == p.n; CHECK(known && off < 0.01 && R >= 11.5 && R - ART_RING - b >= 2.99, AT "the ring on %s: %.2f off, %.1f clear", WHERE, art_cuts[p.n].file, off, R - ART_RING - b);
        NSRect view = NSZeroRect; for (NSDictionary *e in ALL("close")) if (NSPointInRect(o, INK(e))) view = INK(e); if (view.size.width > 0) CHECK(NSContainsRect(view, NSMakeRect(o.x - R, o.y - R, 2 * R, 2 * R)), AT "the ring stays in its close-up", WHERE);
        for (int i = 0; i < 48; i++) { double t = i * M_PI / 24, v = pixel(c, px, 2, NSMakePoint(o.x + cos(t) * (R - 1.25), o.y + sin(t) * (R - 1.25)), rgb), in = pixel(c, px, 2, NSMakePoint(o.x + cos(t) * (R - ART_RING - 0.7), o.y + sin(t) * (R - ART_RING - 0.7)), NULL), out = pixel(c, px, 2, NSMakePoint(o.x + cos(t) * (R + 0.7), o.y + sin(t) * (R + 0.7)), NULL); amber += near_color(rgb, ART_AMBER, 60); double k = fmax(apart(v, in), apart(v, out)); clear += k >= 3; } ringed[0] = fmin(ringed[0], clear); CHECK(amber >= 46 && clear >= 44, AT "the ring on %s: %d of 48 amber, %d clear", WHERE, art_cuts[p.n].file, amber, clear);
    }
    CHECK((int)ALL("plus").count == (page == CG_PLAYSTATION), AT "PS and Create together", WHERE); CHECK((int)ALL("ghost").count == (page!=CG_PLAYSTATION && page!=CG_XBOX), AT "what the Mac's button says: %d", WHERE, (int)ALL("ghost").count); for (NSDictionary *d in ALL("ghost")) CHECK([c itemAt:mid([c scaled:INK(d)])] < 0, AT "it is nothing to press", WHERE);
    for (int i = 0; i < 3; i++) for (int l = 0; l < 2; l++) CHECK(guide_count(c, @(cg_pages[page].say[i][l])) == 1, AT "step %d", WHERE, i + 1); int cards = page == CG_JOYCON || page == CG_SWITCH2; for (int m = 0; m < 2; m++) for (int l = 0; l < 3; l++) CHECK(guide_count(c, @(cg_modes[m][l])) == cards, AT "one or two players", WHERE); if (!cards) for (int i = 0; i < 4 && cg_pages[page].rows[i].name; i++) CHECK(guide_count(c, @(cg_pages[page].rows[i].name)) == 1, AT "'%s'", WHERE, cg_pages[page].rows[i].name);
    if (cards) { int seen[3] = {0}; for (NSDictionary *d in ALL("art")) if (d[@"put"] && NSMaxX(INK(d)) < GV_HERO_X) for (int i = 0; i < 3; i++) seen[i] += put_of(d).n == (const int[2][3]){{ART_J1_PAIR, ART_J1_L, ART_J1_R}, {ART_J2_PAIR, ART_J2_L, ART_J2_R}}[page == CG_SWITCH2][i]; CHECK(seen[0] == 1 && seen[1] == 1 && seen[2] == 1, AT "its own kind of Joy-Con in the two cards", WHERE); }
    // The large controller, and the lines from its buttons
    pad_kind k = c.shown; int side = pad_kind_sideways(k), big = 0; art_put p = {0}; for (NSDictionary *a in ALL("art")) if (a[@"put"] && NSMinX(INK(a)) > GV_HERO_X) { p = put_of(a); big++; } CHECK(big == 1 && p.n == art_of(k) && cg_page_of(k) == page && (cg_page_of(kind) != page || k == kind), AT "the controller in hand", WHERE);
    int swapped = letters && k!=PAD_PS3 && (pad_kind_make(k) == PAD_XBOX || pad_kind_make(k) == PAD_PLAYSTATION); struct { NSString *does; int spot, count; } want[] = {{swapped ? @"Special" : @"Attack", AT_RIGHT, 1}, {swapped ? @"Attack" : @"Special", AT_BOTTOM, 1}, {@"Move", AT_STICK, 1}, {@"Pause", AT_PAUSE, 1}, {@"Jump", side ? AT_LEFT : AT_TOP, 1}, {side ? @"Grab" : @"Shield", AT_L, 1}, {@"Shield", AT_R, 1}, {@"Smash attack", AT_RSTICK, !side}};
    int lines = 0; for (size_t i = 0; i < sizeof want / sizeof *want; i++) { int found = 0; for (NSDictionary *l in ALL("line")) if ([l[@"text"] isEqual:want[i].does] && [l[@"spot"] intValue] == want[i].spot) { found++; NSPoint a = [l[@"points"][0] pointValue], b = art_at(p, want[i].spot); double far = hypot(a.x - b.x, a.y - b.y), rim = art_r(p, want[i].spot) + (want[i].spot == (side ? AT_LEFT : AT_TOP) ? 3.5 : 0); CHECK(fabs(far - rim) < 0.05, AT "the line to '%s' begins %.2f from the button's middle, its rim is at %.2f", WHERE, want[i].does.UTF8String, far, rim); } lines += found; CHECK(found == want[i].count, AT "'%s' has %d lines", WHERE, want[i].does.UTF8String, found); } CHECK(lines == (int)ALL("line").count, AT "and there are no others", WHERE);
    for (NSDictionary *l in ALL("line")) {
        NSArray<NSValue *> *q = l[@"points"]; const char *s = [l[@"text"] UTF8String]; NSPoint e = q.lastObject.pointValue; int spot = [l[@"spot"] intValue], ends = 0; CHECK(NSPointInRect(e, NSMakeRect(GV_HERO_X, GV_TOP, GV_HERO_W, GV_END - GV_TOP)), AT "the line to '%s' stays in its panel", WHERE, s);
        for (NSDictionary *t in words) if ([t[@"text"] isEqual:l[@"text"]]) ends |= NSPointInRect(e, NSInsetRect(INK(t), -13, -13)); for (NSDictionary *b in ALL("both")) if ([b[@"spot"] intValue] == spot) ends |= fabs(e.y - [b[@"points"][0] pointValue].y) < 0.01 && e.x > [b[@"points"][0] pointValue].x - 0.01 && e.x < [b[@"points"][1] pointValue].x + 0.01; CHECK(ends, AT "the line to '%s' reaches it", WHERE, s);
        for (NSUInteger i = 1; i < q.count; i++) { NSPoint a = q[i - 1].pointValue, b = q[i].pointValue; for (NSDictionary *t in words) CHECK(!through(a, b, NSInsetRect(INK(t), 0, t[@"cap"] ? 1 : 3)), AT "the line to '%s' runs through '%s'", WHERE, s, [t[@"text"] UTF8String]); for (NSDictionary *m in ALL("line")) if (m != l) { NSArray<NSValue *> *o = m[@"points"]; for (NSUInteger j = 1; j < o.count; j++) CHECK(!cross(a, b, o[j - 1].pointValue, o[j].pointValue), AT "the lines to '%s' and '%s' cross", WHERE, s, [m[@"text"] UTF8String]); }
            for (int o = 0; o < ART_SPOTS; o++) if (o != spot && art_cuts[p.n].at[o].r > 0 && o != AT_HOLD) { NSPoint m = art_at(p, o); double dx = b.x - a.x, dy = b.y - a.y, t = fmax(0, fmin(1, ((m.x - a.x) * dx + (m.y - a.y) * dy) / (dx * dx + dy * dy))), gap = hypot(a.x + t * dx - m.x, a.y + t * dy - m.y) - art_r(p, o); CHECK(gap > 0 || (spot == AT_TOP && o == AT_LEFT) || (spot == AT_LEFT && o == AT_TOP), AT "the line to '%s' runs over button %d", WHERE, s, o); } }
    }
    // Both shoulder buttons of a side are named by what is printed on them, those of the left hand on the left
    static const struct { int b, left; const char *does; } hand[2][5] = {{{PG_ZL, 1, "Shield"}, {PG_L, 1, "Grab"}, {PG_R, 0, "Grab"}, {PG_ZR, 0, "Shield"}, {PG_PLUS, -1, "Pause"}}, {{PG_L, -1, "Grab"}, {PG_R, -1, "Shield"}, {PG_PLUS, -1, "Pause"}, {-1, 0, NULL}, {-1, 0, NULL}}}; int caps = 0;
    for (int i = 0; i < 5 && hand[side][i].does; i++) { NSString *is = [c capOf:hand[side][i].b kind:k]; int found = 0; for (NSDictionary *q in ALL("cap")) if ([q[@"cap"] isEqual:is] && [q[@"text"] isEqual:@(hand[side][i].does)]) { found++; if (hand[side][i].left >= 0) CHECK((NSMidX(INK(q)) < NSMidX(p.r)) == hand[side][i].left, AT "%s is on its side", WHERE, is.UTF8String); } caps += found; CHECK(found == 1, AT "%s %s", WHERE, is.UTF8String, hand[side][i].does); } CHECK(caps == (int)ALL("cap").count && caps == (side ? 3 : 5), AT "%d buttons are named", WHERE, caps);
}
// The pictures for a review, into DM_GUIDE_CAPTURE's folder, at 1280 x 720 and as a Retina screen shows the same window: the first page with everyone who may be there, and the other pages
static void guide_save(NSBitmapImageRep *r, const char *dir, const char *screen, const char *name) { CHECK(([[r representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:[NSString stringWithFormat:@"%s/r11-%s-%s.png", dir, screen, name] atomically:YES]), "%s is written", name); }
static void guide_captures(ctrl_guide *g) {
    const char *dir = getenv("DM_GUIDE_CAPTURE"); int save = dir && *dir; static const char *const large[] = {"05-switch2", "07-xbox-default", "08-playstation"};
    static const struct { const char *name; int page; pad_kind hand; int letters; } more[] = {{"03-joycon-left", CG_JOYCON, PAD_JOYCON_L, 0}, {"03b-joycon-pair", CG_JOYCON, PAD_JOYCONS, 0}, {"04-joycon-right", CG_JOYCON, PAD_JOYCON_R, 0}, {"05-switch2", CG_SWITCH2, PAD_PRO2, 0}, {"05b-switch2-pair", CG_SWITCH2, PAD_JOYCONS2, 0}, {"05c-switch2-left", CG_SWITCH2, PAD_JOYCON2_L, 0}, {"05d-switch2-right", CG_SWITCH2, PAD_JOYCON2_R, 0},
        {"06-switch-pro", CG_PRO, PAD_PRO, 0}, {"07-xbox-default", CG_XBOX, PAD_XBOX, 0}, {"07b-xbox-alt", CG_XBOX, PAD_XBOX, 1}, {"08-playstation", CG_PLAYSTATION, PAD_PLAYSTATION, 0}, {"08b-playstation-alt", CG_PLAYSTATION, PAD_PLAYSTATION, 1}, {"09-xbox-none", CG_XBOX, PAD_KEYBOARD, 0}};
    // px 3: a window over all of a 4K screen, 1920 x 1080 points of 2 pixels each
    for (int px = 1; px <= (save ? 3 : 1); px++) { window(px == 3 ? NSMakeSize(1920, 1080) : NSMakeSize(1280, 720)); for (size_t i = 0; i < sizeof more / sizeof *more; i++) {
        int m=(int)i; guide_as(g,more[m].page,more[m].hand,1,cg_there(more[m].hand)); const char *name=more[m].name;
        int want = px < 3; for (size_t n = 0; n < sizeof large / sizeof *large; n++) want |= !strcmp(name, large[n]); if (!want) continue;
        int letters = more[m].letters; BoxScrim *o = guide_put(g, letters, nil); if (px == 1) { GuideCard *c = (GuideCard *)o.card; c.log = [NSMutableArray new]; draw(NULL); guide_layout(c, g->page, g->hand, letters); c.log = nil; }
        if (save) { NSBitmapImageRep *r = shot(px == 3 ? 2 : px); if (px == 3) CHECK(r.pixelsWide == 3840 && r.pixelsHigh == 2160, "%s in 4K is %ld x %ld", name, (long)r.pixelsWide, (long)r.pixelsHigh); guide_save(r, dir, px == 1 ? "720p" : px == 2 ? "retina" : "4k", name); } [o removeFromSuperview];
    } }
}

// Each round of the long loops lets go of its windows and pictures (@autoreleasepool): kept to the end they took more than 6 GB
static const NSSize sizes[] = {{640, 360}, {960, 540}, {1280, 720}, {1512, 982}, {1920, 1080}, {3840, 2160}, {720, 900}};
static void guide_pages(int part, int of) {   // every `of`th of the long loops, from `part` on
    // The controller guide: every page in every window, a click on each tab, on L, R, Back and PLAY
    static ctrl_guide g; cg_open(&g, 0, still); int turn = 0; __block int got = -1, times = 0; void (^take)(int) = ^(int i) { got = i; times++; };
    for (size_t n = 0; n < sizeof sizes / sizeof *sizes; n++) for (int p = 1; p < CG_PAGES; p++) for (int kd = 0; kd < PAD_KINDS; kd += n == 2 ? 1 : 4) @autoreleasepool {
        if (turn++ % of != part) continue;
        window(sizes[n]); guide_as(&g, p, (pad_kind)kd, 1 + kd % 8, cg_there((pad_kind)kd)); BoxScrim *o = guide_put(&g, kd & 1, take); GuideCard *c = (GuideCard *)o.card;
        CHECK(NSContainsRect(NSInsetRect(o.bounds, o.bounds.size.width * 0.049, o.bounds.size.height * 0.05), c.frame), "page %d keeps to the safe part of a %.0fx%.0f window", p, sizes[n].width, sizes[n].height);
        for (int i = 1; i < GV_ITEMS; i++) { got = -1; click(o, mid([c itemRect:i])); CHECK(got == i && NSContainsRect(c.bounds, [c itemRect:i]), "a click on item %d took %d", i, got); for (int j = 1; j < i; j++) CHECK(!NSIntersectsRect([c itemRect:i], [c itemRect:j]), "items %d and %d are apart", i, j); }
        times = 0; click(o, NSMakePoint((GV_PAD + 201) * c.k, (GV_TOP + 40) * c.k)); click(o, NSMakePoint((GV_PAD + 300) * c.k, (GV_END - 20) * c.k)); click(o, NSMakePoint((GV_W - 90) * c.k, (GV_TITLE + 24) * c.k)); click(o, NSMakePoint(-5, -5)); CHECK(!times && !g_v->clicks, "a click elsewhere does nothing");
        draw(NULL); [o removeFromSuperview];
    }
    // What is on each page, whoever holds what: guide_layout looks at every word, line and picture of it. Then every controller at once, for the longest row of tabs, and a second player's
    window(NSMakeSize(1280, 720));
    for (int p = 1; p < CG_PAGES; p++) for (int kd = 0; kd < PAD_KINDS; kd++) for (int letters = 0; letters < 2; letters++) for (int with = 0; with < 3; with++) @autoreleasepool {
        if (turn++ % of != part) continue;
        uint32_t mine = cg_there((pad_kind)kd); guide_as(&g, p, (pad_kind)kd, with == 1 ? 0 : 1 + 7 * (with == 2), with == 2 ? (1u << CG_PAGES) - 2 : mine);
        BoxScrim *o = guide_put(&g, letters, take); GuideCard *c = (GuideCard *)o.card; c.log = [NSMutableArray new]; draw(NULL); guide_layout(c, p, (pad_kind)kd, letters); [o removeFromSuperview];
    }
}
static int has(NSString *s, const char *part) { return [s rangeOfString:@(part)].location != NSNotFound; }
static GuideSpot *spot(GuideCard *c, int item) { for (GuideSpot *e in c.accessibilityChildren) if (e->item == item) return e; return nil; }
// What VoiceOver gets: the whole page in words, every tab, card and button as something it can press, and what changes said aloud
static void guide_aloud(void) {
    static ctrl_guide g; cg_open(&g, 0, still); __block int got = -1; NSMutableArray<NSString *> *said = [NSMutableArray new]; window(NSMakeSize(1280, 720));
    static const struct { int page; pad_kind k; int letters; const char *must[16]; } say[] = {
        {CG_JOYCON, PAD_JOYCONS, 0, {"The two Joy-Con are one controller, held upright", "The left stick moves", "The right stick is for a smash attack", "A, on the right, attacks", "B, at the bottom, is the special move", "X, at the top, and Y, on the left, jump", "L or R grabs, ZL or ZR shields, Plus pauses", "Repeat for the other Joy-Con", "the SR button on a left one, the SL button on a right one", "Tap L or R for other controllers.", "Press A to play."}},
        {CG_JOYCON, PAD_JOYCON_L, 0, {"One left Joy-Con alone is held sideways, with SL and SR at the top", "The stick moves", "for a smash attack, flick the stick", "The right button attacks. The bottom button performs a special move. The left and top buttons jump.", "SL grabs, SR shields, Minus pauses", "In menus, the right button chooses and the bottom button goes back.", "the SR button on a left one", "Tap SL or SR for other controllers.", "Press the right button to play."}},
        {CG_JOYCON, PAD_JOYCON_R, 0, {"One right Joy-Con alone is held sideways", "X, on the right, attacks. A, at the bottom, is the special move. Y, at the top, and B, on the left, jump", "SL grabs, SR shields, Plus pauses", "the SL button on a right one"}},
        {CG_SWITCH2, PAD_JOYCON2_L, 0, {"One left Joy-Con 2 alone is held sideways", "The right button attacks. The bottom button performs a special move. The left and top buttons jump.", "SL grabs, SR shields, Minus pauses", "Press the right button to play."}},
        {CG_SWITCH2, PAD_JOYCONS2, 0, {"Repeat for the other Joy-Con", "The two Joy-Con are one controller", "or on the top edge of a Pro Controller 2", "L or R grabs, ZL or ZR shields, Plus pauses"}},
        {CG_SWITCH2, PAD_JOYCON2_R, 0, {"One right Joy-Con 2 alone is held sideways", "SL grabs, SR shields, Plus pauses"}}, {CG_SWITCH2, PAD_PRO2, 0, {"The right stick is for a smash attack", "Repeat for the other Joy-Con", "ZL or ZR shields"}}, {CG_PRO, PAD_PRO, 0, {"The left stick moves", "A, on the right, attacks", "L or R grabs, ZL or ZR shields, Plus pauses"}},
        {CG_XBOX, PAD_XBOX, 0, {"B, on the right, attacks. A, at the bottom, is the special move. Y, at the top, and X, on the left, jump", "LB or RB grabs, LT or RT shields, Menu pauses", "B, on the right, chooses and A, at the bottom, goes back", "Tap LB or RB for other controllers.", "Press B to play."}}, {CG_XBOX, PAD_XBOX, 1, {"A, at the bottom, attacks. B, on the right, is the special move", "A, at the bottom, chooses", "Press A to play."}},
        {CG_PLAYSTATION, PAD_PLAYSTATION, 0, {"unplugged and off", "hold the PS button for ten seconds", "On a PS5 controller, hold PS and Create together", "On a PS4 controller, hold PS and Share together", "Circle, on the right, attacks. Cross, at the bottom", "Triangle, at the top, and Square, on the left, jump", "L1 or R1 grabs, L2 or R2 shields, Options pauses", "Tap L1 or R1"}},
        {CG_XBOX, PAD_X360, 0, {"LB or RB grabs, LT or RT shields, Start pauses"}}, {CG_PLAYSTATION, PAD_PS4, 0, {"L2 or R2 shields, Options pauses"}}, {CG_PLAYSTATION, PAD_PS3, 0, {"L2 or R2 shields, Start pauses"}},
        {CG_PRO, PAD_KEYBOARD, 0, {"Connect a Switch Pro. Step 1.", "The left stick moves", "goes back."}}};
    for (size_t i = 0; i < sizeof say / sizeof *say; i++) {
        guide_as(&g, say[i].page, say[i].k, 1, cg_there(say[i].k)); BoxScrim *o = guide_put(&g, say[i].letters, nil); GuideCard *c = (GuideCard *)o.card; GuideSpot *page = spot(c, -1); NSString *v = page.accessibilityValue;
        CHECK([page.accessibilityRole isEqual:NSAccessibilityStaticTextRole] && v.length > 200, "the page as a text"); for (int j = 0; j < 16 && say[i].must[j]; j++) CHECK(has(v, say[i].must[j]), "%s, page %d: '%s' is not in: %s", pad_kind_name(say[i].k), say[i].page, say[i].must[j], v.UTF8String);
        CHECK((say[i].k != PAD_JOYCON_L && say[i].k != PAD_JOYCON2_L) || !has(v, "arrow"), "%s: a left Joy-Con's arrows are named: %s", pad_kind_name(say[i].k), v.UTF8String); CHECK(!has(v, "long button") && !has(v, "  ") && !has(v, "..") && !has(v, "(null)"), "%s, page %d: %s", pad_kind_name(say[i].k), say[i].page, v.UTF8String); [o removeFromSuperview];
    }
    for(int page=1;page<CG_PAGES;page++) for(int air=1;air<=2;air++) {
        guide_as(&g,page,PAD_XBOX,1,cg_there(PAD_XBOX));cg_air(&g,air);
        BoxScrim *o=guide_put(&g,0,nil); GuideCard *c=(GuideCard *)o.card;
        CHECK(has(c.spoken,cg_no_air[air-1]),"Bluetooth instructions"); [o removeFromSuperview];
    }
    cg_air(&g,0);
    // The elements: what they are, what they are called, where they are, what a press does
    for (int page = 1; page < CG_PAGES; page++) {
        guide_as(&g, page, PAD_XBOX, 2, 1u << CG_XBOX | 1u << CG_JOYCON); BoxScrim *o = guide_put(&g, 0, ^(int i) { got = i; }); GuideCard *c = (GuideCard *)o.card; NSArray *all = c.accessibilityChildren;
        CHECK([c.accessibilityRole isEqual:NSAccessibilityGroupRole] && (int)all.count == GV_ITEMS, "page %d: %d elements", page, (int)all.count); CHECK([o.accessibilityChildren containsObject:c], "the card is under the box");
        for (GuideSpot *e in all) {
            int i = e->item; NSRect want = [g_w convertRectToScreen:[c convertRect:[c spotRect:i] toView:nil]], is = e.accessibilityFrame; CHECK(fabs(NSMinX(want) - NSMinX(is)) < 1.01 && fabs(NSMinY(want) - NSMinY(is)) < 1.01 && fabs(NSWidth(want) - NSWidth(is)) < 2.01 && NSWidth(is) > 20, "element %d is where it is drawn", i);
            CHECK(e.isAccessibilityElement && e.accessibilityParent == c && e.accessibilityLabel.length, "element %d is there and has a name", i); if (i < 0) { CHECK(!e.accessibilityPerformPress, "the text is no button"); continue; }
            CHECK([c accessibilityHitTest:mid(is)] == e, "the pointer over element %d finds it", i); got = -1; CHECK(e.accessibilityPerformPress && got == i, "a press on element %d took %d", i, got);
            CHECK([e.accessibilityRole isEqual:i < CG_PAGES ? NSAccessibilityRadioButtonRole : NSAccessibilityButtonRole] && e.isAccessibilitySelected == (i < CG_PAGES && i == page), "element %d: its role, and selected or not", i); if (i < CG_PAGES) CHECK([e.accessibilitySubrole isEqual:NSAccessibilityTabButtonSubrole] && [e.accessibilityValue intValue] == (i == page), "tab %d", i);
        }
        CHECK([spot(c, CG_XBOX).accessibilityLabel isEqual:@"Xbox, connected"] && [spot(c, CG_PRO).accessibilityLabel isEqual:@"Switch Pro"] && [spot(c, GV_BACK).accessibilityLabel isEqual:@"Previous controller"] && [spot(c, GV_NEXT).accessibilityLabel isEqual:@"Next controller"] && [spot(c, GV_PLAY).accessibilityLabel isEqual:@"PLAY"], "their names");
        CHECK(!spot(c,0) && !spot(c,GV_CARD) && spot(c,GV_DONE),"only the five tabs and direct buttons");
        CHECK(spot(c, GV_PLAY) == spot(c, GV_PLAY), "the same element each time"); [o removeFromSuperview];
    }
    guide_as(&g,CG_XBOX,PAD_XBOX,1,cg_there(PAD_XBOX));
    BoxScrim *o=guide_put(&g,0,nil); GuideCard *c=(GuideCard *)o.card;
    c.say=^(NSString *words){[said addObject:words];}; [c opened]; [said removeAllObjects];
    [c changed]; CHECK(!said.count,"no repeated announcement");
    g.page=CG_SWITCH2; [c changed]; CHECK([said.lastObject hasPrefix:c.title],"new help title");
    cg_seat both[2]={g.seats[0],{.who=g_ids+15,.kind=PAD_XBOX,.player=2}};
    guide_party(&g,both,2,0,0); [c changed]; CHECK([said.lastObject isEqual:@"Xbox connected."],"second Xbox");
    guide_party(&g,both,1,0,0); [c changed]; CHECK([said.lastObject isEqual:@"Xbox disconnected."],"one Xbox gone");
    g.custom=1; CHECK(has(c.spoken,"Yours have been changed"),"custom controls"); [o removeFromSuperview];
}
// ---- With the pictures gone: every page still has all its words and a plain sign of a controller in each picture's place, and nothing points at buttons that are not there: no amber ring, no line, no outline
static NSRect sign_of(NSRect r) { NSSize z = box_symbol(@"gamecontroller.fill", fmin(r.size.width, r.size.height) * 0.5, box_white(0.80)).size; return NSMakeRect(NSMidX(r) - z.width / 2, NSMidY(r) - z.height / 2, z.width, z.height); }
static int amber_in(NSBitmapImageRep *r) { int n = 0; for (NSInteger y = 0; y < r.pixelsHigh * 4 / 5; y++) for (NSInteger x = 0; x < r.pixelsWide; x++) { const uint8_t *q = r.bitmapData + y * r.bytesPerRow + x * 4; n += near_color((int[]){q[0], q[1], q[2]}, ART_AMBER, 12); } return n; }
// Of the points of r, one apart: how many are another color than the surface they are on, on the sign and beside it (its shadow reaches 13 points out)
static void marks_in(GuideCard *c, NSBitmapImageRep *px, NSRect r, NSColor *on, int n[2]) {
    NSRect sign = sign_of(r), by = NSInsetRect(sign, -14, -14); n[0] = n[1] = 0; for (CGFloat y = NSMinY(r) + 2; y < NSMaxY(r) - 2; y++) for (CGFloat x = NSMinX(r) + 2; x < NSMaxX(r) - 2; x++) { int rgb[3]; NSPoint p = NSMakePoint(x, y); int in = NSPointInRect(p, sign); if (!in && NSPointInRect(p, by)) continue; pixel(c, px, 2, p, rgb); n[!in] += !near_color(rgb, on, 6); }
}
static void guide_without(int part, int of) {   // in a process of its own, where no picture can be read; every `of`th page and controller, from `part` on
    static const int boxes[CG_PAGES] = {0, 1, 2, 1, 1, 2};   // the close-ups on each page
    static ctrl_guide g; cg_open(&g, 0, still); window(NSMakeSize(1280, 720)); const char *dir = getenv("DM_GUIDE_CAPTURE"); for (int n = 0; n < ART_PICTURES; n++) CHECK(!art_there(n), "%s is there", art_cuts[n].file);
    int turn = 0; for (int page = 1; page < CG_PAGES; page++) for (int kd = 0; kd < PAD_KINDS; kd++) @autoreleasepool {
        if (turn++ % of != part) continue;
        guide_as(&g, page, (pad_kind)kd, 1, cg_there((pad_kind)kd)); BoxScrim *o = guide_put(&g, 0, nil); GuideCard *c = (GuideCard *)o.card; c.log = [NSMutableArray new]; draw(NULL); NSBitmapImageRep *px = shot(2); int close = 0, large = 0, n[2]; const char *k = pad_kind_name((pad_kind)kd);
        for (NSDictionary *d in c.log) {
            for (NSString *no in @[@"ring", @"line", @"both"]) CHECK(![d[@"kind"] isEqual:no], "page %d, %s: a %s, and no picture under it", page, k, no.UTF8String);
            int is = [d[@"kind"] isEqual:@"close"], big = d[@"put"] && NSMinX(INK(d)) > GV_HERO_X; if (!is && !big) continue; close += is; large += big;
            marks_in(c, px, is ? NSInsetRect(INK(d), 4, 4) : INK(d), is ? GV_SURFACE : GV_PANEL, n); CHECK(n[0] > 40 && !n[1], "page %d, %s: %d points of the sign in its %s, %d beside it", page, k, n[0], is ? "close-up" : "place", n[1]);
        }
        CHECK(close == boxes[page] && large == 1, "page %d, %s: %d close-ups, %d large", page, k, close, large); int amber = amber_in(px); CHECK(!amber, "page %d, %s: %d amber pixels", page, k, amber); guide_clean(c);
        for (int i = 0; i < 3; i++) for (int l = 0; l < 2; l++) CHECK(guide_count(c, @(cg_pages[page].say[i][l])) == 1, "page %d: step %d is still there", page, i + 1);
        if (dir && *dir && kd == PAD_XBOX && page == CG_XBOX) guide_save(shot(1), dir, "720p", "missing-fallback"); [o removeFromSuperview];
    }
}
static void guide_missing(const char *me, int part, int of) {   // the pictures are read once in a process, so this needs another: started in /, where there is no assets/guide either
    if (!part) { static ctrl_guide g; cg_open(&g, 0, still); window(NSMakeSize(1280, 720)); guide_as(&g, CG_XBOX, PAD_XBOX, 1, 1u << CG_XBOX); BoxScrim *o = guide_put(&g, 0, nil); CHECK(amber_in(shot(2)) > 100, "with its picture there is a ring, and amber_in sees it"); [o removeFromSuperview]; }
    NSTask *t = [NSTask new]; t.executableURL = [NSURL fileURLWithPath:@(me)].absoluteURL; t.arguments = @[@"missing", @(part).stringValue, @(of).stringValue]; NSMutableDictionary *e = [NSProcessInfo.processInfo.environment mutableCopy]; e[@"DM_GUIDE_ASSETS"] = @"/nonexistent"; const char *dir = getenv("DM_GUIDE_CAPTURE"); if (dir && *dir) e[@"DM_GUIDE_CAPTURE"] = [NSURL fileURLWithPath:@(dir)].path;
    t.environment = e; t.currentDirectoryURL = [NSURL fileURLWithPath:@"/"]; NSError *why = nil; int ran = [t launchAndReturnError:&why]; CHECK(ran, "started again: %s", why.description.UTF8String); if (!ran) return; [t waitUntilExit]; CHECK(t.terminationReason == NSTaskTerminationReasonExit && !t.terminationStatus, "without its pictures: exit %d", t.terminationStatus);
}
static void the_keyboard(void) {
    __block int got = -1, times = 0; void (^take)(int) = ^(int i) { got = i; times++; };
    static swkbd_osk q; NSString *longinfo = [@"" stringByPaddingToLength:900 withString:@"Words from the game that go on and on. " startingAtIndex:0];
    for (size_t n = 0; n < sizeof sizes / sizeof *sizes; n++) @autoreleasepool {
        window(sizes[n]);
        for (int l = 0; l < 2; l++) {
            osk_open(&q, NULL, 0, 10, 1, 0, still);
            BoxScrim *v = osk_view(g_v.bounds, &q, @"Name your Mii", l ? longinfo : @"", @"Name", nil, take); [g_v addSubview:v]; OskCard *c = (OskCard *)v.card;
            CHECK(NSContainsRect(v.bounds, c.frame), "the keyboard is inside a %.0fx%.0f window", sizes[n].width, sizes[n].height);
            for (int i = 0; i < OSK_KEYS; i++) { got = -1; click(v, mid([c keyRect:i])); CHECK(got == i, "a click on key %d took key %d", i, got); CHECK(NSContainsRect(c.bounds, [c keyRect:i]), "key %d is on the card", i); }
            times = 0; click(v, NSMakePoint(4, 4)); click(v, NSMakePoint(-5, -5)); CHECK(!times && !g_v->clicks, "a click beside the keys does nothing, and the game's view gets none");
            draw(NULL); [v removeFromSuperview];
        }
    }
    // It follows its window
    window(NSMakeSize(1280, 720)); osk_open(&q, NULL, 0, 10, 0, 0, still); BoxScrim *v = osk_view(g_v.bounds, &q, @"Name", @"", @"", nil, take); [g_v addSubview:v];
    NSSize was = v.card.frame.size; [g_w setContentSize:NSMakeSize(1920, 1080)]; CHECK(v.card.frame.size.width > was.width * 1.4 && fabs(NSMidX(v.card.frame) - 960) < 2, "a larger window has a larger card in its middle");

    // What it shows changes with the state: every page of keys, the caret at the end of a long text, each note
    window(NSMakeSize(1920, 1080)); uint16_t text[600]; for (int i = 0; i < 600; i++) text[i] = (uint16_t)('a' + i % 26);
    osk_open(&q, (uint16_t[]){'M', 'a', 'r', 'i', 'o'}, 5, 10, 3, 0, still);
    v = osk_view(g_v.bounds, &q, @"Name your Mii", @"Up to 10 characters.", @"Name", nil, take); [g_v addSubview:v]; NSBitmapImageRep *a = draw("keyboard");
    q.shift = 2; v.card.needsDisplay = YES; NSBitmapImageRep *b = draw("keyboard-caps"); CHECK(![a.TIFFRepresentation isEqual:b.TIFFRepresentation], "Caps shows");
    q.focus = OSK_CHARS + 4; v.card.needsDisplay = YES; b = draw(NULL); q.symbols = 1; v.card.needsDisplay = YES; NSBitmapImageRep *s = draw("keyboard-symbols"); CHECK(![s.TIFFRepresentation isEqual:b.TIFFRepresentation], "the page of symbols shows"); [v removeFromSuperview];
    osk_open(&q, NULL, 0, 10, 3, 0, still); osk_ok(&q); v = osk_view(g_v.bounds, &q, @"", @"", @"Ruleset name", @[@"xmark.circle", @"circle.circle", NSNull.null, @"no.such.symbol"], take); [g_v addSubview:v]; a = draw("keyboard-too-short"); q.note = 0; v.card.needsDisplay = YES; b = draw(NULL); CHECK(![a.TIFFRepresentation isEqual:b.TIFFRepresentation], "the note that the text is too short shows"); [v removeFromSuperview];
    osk_open(&q, text, 600, 0, 0, 0, still); v = osk_view(g_v.bounds, &q, @"A long text", @"", @"", nil, take); [g_v addSubview:v]; a = draw("keyboard-long"); q.caret = 599; v.card.needsDisplay = YES; b = draw(NULL); CHECK(![a.TIFFRepresentation isEqual:b.TIFFRepresentation], "a long text goes along with the caret"); [v removeFromSuperview];
}
static void the_boxes(void) {
    __block int got = -1, times = 0; void (^take)(int) = ^(int i) { got = i; times++; };
    static swkbd_osk q; NSString *longinfo = [@"" stringByPaddingToLength:900 withString:@"Words from the game that go on and on. " startingAtIndex:0];
    CHECK(box_button(nil, BOX_A, 20, NSColor.whiteColor).size.width > 0 && box_button(@[@"no.such.symbol"], BOX_A, 20, NSColor.whiteColor).size.width > 0, "a button without a symbol of its own is the plain letter");
    for (int i = 0; i < BOX_BUTTONS; i++) CHECK(box_symbol(box_plain[i], 20, NSColor.whiteColor).size.width > 0, "macOS has the plain symbol %s", box_plain[i].UTF8String);
    for (NSString *s in @[@"chevron.left", @"chevron.right", @"shift", @"shift.fill", @"capslock.fill"]) CHECK(box_symbol(s, 20, NSColor.whiteColor).size.width > 0, "macOS has %s", s.UTF8String);

    // The dialogs
    static host_dialog d; front_user u[8]; for (int i = 0; i < 8; i++) { u[i] = (front_user){.slot = i, .open = !i}; snprintf(u[i].nickname, sizeof u[i].nickname, "Player %d", i + 1); }
    memcpy(u[1].nickname, "\xe5\xa4\xaa\xe9\x83\x8e", 7); memcpy(u[2].nickname, "A\xe5\xa4", 4);
    NSArray<NSString *> *names = host_dialog_users(u, 8, 1, 1);
    CHECK(names.count == 10 && [names[0] isEqual:@"Player 1 (user 1) - in use"] && [names[1] isEqual:@"\u592a\u90ce (user 2)"] && [names[2] isEqual:@" (user 3)"] && [names[8] isEqual:@"Add user"] && [names[9] isEqual:@"Skip"], "the users' lines");
    CHECK((int)host_dialog_users(u, 2, 0, 1).count == hd_user_choices(2, 0, 1) && [box_string("\xC3\x28") isEqual:@""] && [box_string(NULL) isEqual:@""] && [box_string("%s%n") isEqual:@"%s%n"], "broken text is empty, the rest is taken as it is");
    for (size_t n = 0; n < sizeof sizes / sizeof *sizes; n++) for (int kind = 0; kind < 9; kind++) @autoreleasepool {
        static NSString *const unsaved[3][2] = {   // front_mac.m front_save_failed
            {@"Not enough space to save", @"This Mac is out of space, so Smash cannot save yet. Quitting now loses everything played since your last save.\n\nFree up space before you play on: until then the screen can stay black. After that Smash saves on its own. Your earlier save is safe."},
            {@"Smash cannot save yet", @"macOS is not letting Smash save yet. Quitting now loses everything played since your last save.\n\nYou can keep playing, and Smash will keep trying to save on its own. Your earlier save is safe. If this keeps happening, check your drive."},
            {@"Smash could not save", @"Smash could not keep the progress it just tried to save. Your earlier save is safe.\n\nQuit Smash and open it again."}};
        window(sizes[n]); BoxScrim *s; int choices = kind == 2 ? 10 : kind >= 3 ? 1 : 2;
        if (kind == 2) { hd_open_users(&d, u, 8, 1, 1, 0, still); s = host_dialog_view(g_v.bounds, &d, @"Choose a user", @"Choose who will play. Each user keeps separate progress.", names, YES, @"Cancel", nil, take); }
        else if (kind == 3) { hd_open(&d, 1, 0, 0, 0, 0, still); s = host_dialog_view(g_v.bounds, &d, @"The GPU stopped running Super Smash Bros. Ultimate", @"After a GPU error, macOS stopped running the game's GPU work, so nothing more can be drawn and the game quits. You can open it again. The details are in \u201clast run.log\u201d in ~/Library/Application Support/Smash Couch. Opening Smash again moves it to \u201clast crash.log\u201d instead of erasing it.", @[@"Quit"], NO, nil, nil, take); }
        else if (kind == 4) { hd_open(&d, 1, 0, 0, 0, 0, still); s = host_dialog_view(g_v.bounds, &d, @"Smash needs an update for this version of macOS", @"The game's graphics were made for an earlier macOS, and this one does not accept them. Your saves are safe. Smash has to be rebuilt for this macOS before it can start.", @[@"Quit"], NO, nil, nil, take); }
        else if (kind == 5) { hd_open(&d, 1, 0, 0, 0, 0, still); s = host_dialog_view(g_v.bounds, &d, @"This copy of Smash cannot start on this Mac", @"The app holds no finished graphics for this kind of Mac, or they were not copied with it. Your saves are safe. Copy the whole app again, or have Smash rebuilt for this Mac.", @[@"Quit"], NO, nil, nil, take); }
        else if (kind >= 6) { hd_open_notice(&d, 0, still); s = host_dialog_view(g_v.bounds, &d, unsaved[kind - 6][0], unsaved[kind - 6][1], @[@"OK"], NO, nil, nil, take); }
        else { hd_open_error(&d, 0, still); s = host_dialog_view(g_v.bounds, &d, @"Error code 2162-0001", kind ? longinfo : @"Save data is damaged.", @[@"OK", @"Quit Super Smash Bros. Ultimate"], NO, @"OK", nil, take); }
        [g_v addSubview:s]; DlgCard *c = (DlgCard *)s.card;
        CHECK(NSContainsRect(s.bounds, c.frame), "dialog %d is inside a %.0fx%.0f window", kind, sizes[n].width, sizes[n].height);
        if (kind >= 3 && sizes[n].height >= 540) CHECK(c.noteHeight + 1 >= box_height(c.note, [c noteLook:c.k], (DLG_W - 2 * DLG_PAD) * c.k), "dialog %d: every word is there in a %.0fx%.0f window", kind, sizes[n].width, sizes[n].height);
        for (int i = 0; i < choices; i++) { got = -1; click(s, mid([c choiceRect:i])); CHECK(got == i && NSContainsRect(c.bounds, [c choiceRect:i]), "a click on choice %d of dialog %d took %d", i, kind, got); }
        times = 0; click(s, NSMakePoint(4, 4)); CHECK(!times && !g_v->clicks, "a click beside the choices does nothing");
        char name[32]; snprintf(name, sizeof name, "dialog-%d", kind); draw(sizes[n].width == 1920 ? name : NULL);
    }
    // A couch in front of a 4K desktop that is not scaled: three times the size of a 720-high view, where 2 was the most before
    CHECK(hq_scale(NSMakeSize(3840, 2160)) == 3 && hq_scale(NSMakeSize(1920, 1080)) == 1.5 && hq_scale(NSMakeSize(640, 360)) == 1 && hq_scale(NSMakeSize(7680, 4320)) == 3, "the scale goes to 3");
    CHECK(BOX_SMALL >= 20, "the smallest text");
    // Every look of words on every surface the guide has under them, an active row's as well; the keyboard's dimmest words on its card; the dark words on cream. The colors are the ones that are drawn
    CHECK(fabs(contrast(NSColor.whiteColor, NSColor.blackColor) - 21) < 0.01 && fabs(contrast(NSColor.blackColor, NSColor.blackColor) - 1) < 0.01, "the measure itself"); GuideCard *looks = [[GuideCard alloc] initWithFrame:NSZeroRect];
    for (int l = 0; l < GT_LOOKS; l++) for (NSColor *on in @[HQ_BACKGROUND, HQ_SURFACE, GV_SURFACE, GV_PANEL]) { double r = contrast([looks look:l at:NSTextAlignmentLeft][NSForegroundColorAttributeName], on); CHECK(r >= 7.0, "look %d: contrast %.1f", l, r); }
    CHECK(contrast(box_white(0.62), HQ_SURFACE) >= 7.0 && contrast(HQ_BACKGROUND, HQ_CREAM) >= 7.0, "contrast %.1f, %.1f", contrast(box_white(0.62), HQ_SURFACE), contrast(HQ_BACKGROUND, HQ_CREAM));
    CHECK(contrast(NSColor.whiteColor,GV_SURFACE)>=18 && contrast(ART_HEX(0xffd328),GV_SURFACE)>=7,"help tabs and PLAY contrast");
    // Every kind of controller has pictures macOS knows, and its line of hints fits the keyboard's card at full size
    for (int kd = 0; kd < PAD_KINDS; kd++) for (int letters = 0; letters < 2; letters++) @autoreleasepool {
        NSMutableArray *y = [NSMutableArray new]; for (int i = 0; i < PG_N; i++) { NSString *g = @(pad_glyph((pad_kind)kd, letters, i)); [y addObject:g]; CHECK(!g.length || box_glyph(g, 20, NSColor.whiteColor).size.width > 0, "macOS has %s", g.UTF8String); CHECK(!*pad_play_glyph((pad_kind)kd, letters, i) || box_glyph(@(pad_play_glyph((pad_kind)kd, letters, i)), 20, NSColor.whiteColor).size.width > 0, "and in play"); }
        CHECK([y[PG_L] length] && [y[PG_R] length] && [y[PG_A] length] && [y[PG_B] length], "and shows how to turn the page and close the guide");
        window(NSMakeSize(1280, 720)); osk_open(&q, (uint16_t[]){'a'}, 1, 10, 0, 0, still);
        BoxScrim *o = osk_view(g_v.bounds, &q, @"Name", @"", @"", y, take); [g_v addSubview:o]; o.card.hand = (pad_kind)kd;
        if(kd!=PAD_KEYBOARD) {
            NSArray *hints=((OskCard *)o.card).hints;
            CHECK([hints[1][0][1] intValue]==PG_X && [hints[2][0] intValue]==PG_Y,"keyboard hints use Smash X and Y");
        }
        for (int e = 0; e < 2; e++) { CGFloat need = box_hints_at(y, ((OskCard *)o.card).hints, NSZeroRect, 1, 1, 0); CHECK(need <= OSK_UNITS * OSK_VIEW_UNIT, "%s: the hints need %.0f", pad_kind_name((pad_kind)kd), need); if (!e) { char name[40]; snprintf(name, sizeof name, "keyboard-pad-%d", kd); draw(letters ? NULL : name); osk_erase(&q, -1); } }
        [o removeFromSuperview];
    }
}

// Every page of the guide is drawn for every controller, which takes a minute with the sanitizers. `t_osk_view_mac 1 3` does the second third of the pages, with the pictures and without them, so that three can run at once.
// Each block of the rest belongs to one part: with ten parts to four of them, so that no part is much longer than another
// Include translucent edges, text and an odd width to exercise row padding.
static void player_pixels(void) {
    NSSize size=NSMakeSize(273.5,136);
    void (^paint)(void)=^{
        csQuad(csA(csGold(),.65),12,0,248,0,218,136,0,136);
        csWord(@"Controls",110,68,32,180,.5,csInk());
    };
    id reference=csRaster(size,2,NO,paint), live=csRaster(size,2,YES,paint);
    BOOL shared=live && CFGetTypeID((__bridge CFTypeRef)live)==IOSurfaceGetTypeID();
    CHECK(reference && shared,"shared artwork");
    if(!reference || !shared)return;
    CGImageRef image=(__bridge CGImageRef)reference;
    IOSurfaceRef surface=(__bridge IOSurfaceRef)live;
    size_t w=CGImageGetWidth(image),h=CGImageGetHeight(image);
    BOOL format=IOSurfaceGetWidth(surface)==w && IOSurfaceGetHeight(surface)==h &&
        IOSurfaceGetPixelFormat(surface)=='BGRA' && IOSurfaceGetBytesPerRow(surface)>=4*w;
    CHECK(format,"BGRA dimensions");
    CFPropertyListRef color=IOSurfaceCopyValue(surface,kIOSurfaceColorSpace);
    CGColorSpaceRef space=color?CGColorSpaceCreateWithPropertyList(color):NULL;
    CHECK(space && CFEqual(space,CGImageGetColorSpace(image)),"sRGB color space");
    if(color)CFRelease(color);
    if(space)CGColorSpaceRelease(space);
    if(!format)return;
    CFDataRef pixels=CGDataProviderCopyData(CGImageGetDataProvider(image));
    BOOL locked=IOSurfaceLock(surface,kIOSurfaceLockReadOnly,NULL)==kIOReturnSuccess;
    BOOL same=pixels && locked;
    for(size_t y=0;same && y<h;y++)
        same=!memcmp(CFDataGetBytePtr(pixels)+y*CGImageGetBytesPerRow(image),
                     (uint8_t *)IOSurfaceGetBaseAddress(surface)+y*IOSurfaceGetBytesPerRow(surface),4*w);
    if(locked)IOSurfaceUnlock(surface,kIOSurfaceLockReadOnly,NULL);
    if(pixels)CFRelease(pixels);
    CHECK(same,"identical raster pixels");
}
static void player_stage(void) {
    player_pixels();
    static ctrl_guide g;
    cg_open(&g,0,still);
    cg_pad pads[8]={0};
    for(int i=0;i<8;i++) pads[i]=(cg_pad){.who=&g_ids[i],.kind=i,.player=i+1};
    pads[0].kind=PAD_XBOX; pads[0].axes[0]=18000;
    g.hand=PAD_XBOX;
    BoxScrim *v=players_view(NSMakeRect(0,0,1280,720),&g,@[],0,nil);
    PlayerCard *c=(PlayerCard *)v.card; c.say=^(NSString *s){(void)s;}; [c opened]; [c layoutSubtreeIfNeeded];
    CHECK([c.spoken isEqual:@"Controllers. Turn on a controller."] && !spot(c,GV_PLAY),"empty");
    pads[0].waiting=1; pads[0].player=0; cg_meet(&g,8,pads,1); [c changed];
    CHECK(has(c.spoken,"Press a button") && !spot(c,GV_CONTROLS) && !spot(c,GV_PLAY),"wake before showing actions");
    g.lost=1; cg_meet(&g,9,pads,0); [c changed];
    CHECK(has(c.spoken,"turn back on") && spot(c,GV_PLAY),"last pad lost");
    g.lost=0; pads[0].waiting=0; pads[0].player=1; cg_meet(&g,10,pads,8); cg_meet(&g,11,pads,8); [c changed];
    NSDate *deadline=[NSDate dateWithTimeIntervalSinceNow:8];
    while(c.stage.pending && deadline.timeIntervalSinceNow>0)
        [NSRunLoop.mainRunLoop runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:.01]];
    CHECK(!c.stage.pending && c.stage.root.sublayers.count>20 && NSWidth(c.bounds)==1280,"live stage, eight players");
    CHECK(c.accessibilityChildren.count==4 && has(c.spoken,"8 controllers ready") && !has(c.spoken,"Player"),"lineup without names or numbers");
    for(int i=0;i<3;i++) {
        int item=(int[]){GV_CONTROLS,GV_CONNECT,GV_PLAY}[i]; NSRect r=[c spotRect:item];
        CHECK(NSContainsRect(c.bounds,r) && [c itemAt:mid(r)]==item,"direct button %d",item);
    }
    // No run-loop turn between these changes. The cold layout cannot be
    // ready yet, but the old layout must still track the stick and sweep.
    CSPlayer first={.seat=1,.age=1,.kind=PAD_XBOX,.lx=.5};
    [c.stage show:&first count:1 page:CG_LINEUP time:12 arrival:0 start:-1];
    NSArray *before=[c.stage.root.sublayers valueForKey:@"position"];
    first.lx=-.5;
    [c.stage show:&first count:1 page:CG_LINEUP time:12 arrival:0 start:-1];
    CHECK(c.stage.pending && ![before isEqual:[c.stage.root.sublayers valueForKey:@"position"]],"moving stick during reflow");
    [c.stage show:&first count:1 page:CG_LINEUP time:12 arrival:0 start:.2];
    CALayer *sweep=c.stage.root.sublayers.lastObject;
    CGFloat from=sweep.position.x;
    [c.stage show:&first count:1 page:CG_LINEUP time:12 arrival:0 start:.3];
    CHECK(c.stage.pending && sweep.zPosition>0 && sweep.position.x>from,"sweep during reflow");
    g.mode=CG_TEST; g.owner=pads[7].who; [c changed];
    CHECK(has(c.spoken,"Controls.") && !spot(c,GV_PLAY) && spot(c,GV_DONE),"only Back in Controls");
    g.mode=CG_CONNECT; g.radio=(pair_display){.count=1,.state=PAIR_TRYING,.kind=PAD_PRO}; [c changed];
    CHECK(!spot(c,GV_SETUP) && has(c.spoken,"Connecting Switch Pro") && has(c.spoken,"more help"),"connection");
    for(int i=GV_CARD;i<GV_CARD+6;i++)CHECK([c itemAt:mid([c spotRect:i])]==i && spot(c,i),"card %d",i);
    g.radio.setup=1; [c changed];
    CHECK([c itemAt:mid([c spotRect:GV_SETUP])]==GV_SETUP && has(c.spoken,"one-time setup"),"one setup row");
    g.radio.setup=0; g.radio.manual=1; [c changed];
    CHECK(!spot(c,GV_SETUP) && has(c.spoken,cg_manual),"manual click");
    g.radio=(pair_display){.setup=1}; [c changed];
    CHECK(has(c.spoken,cg_hint[0]) && has(c.spoken,cg_hint_end[0]),"first Xbox instructions");
    g.radio.state=PAIR_FAILED; g.radio.kind=PAD_XBOX; [c changed];
    CHECK(has(c.spoken,cg_retry) && !has(c.spoken,cg_hint[0]),"failed Xbox");
    g.radio.kind=PAD_PLAYSTATION; [c changed]; CHECK(has(c.spoken,cg_ps_retry),"failed PlayStation before switching card");
    g.mode=CG_LINEUP; g.radio=(pair_display){0}; [c changed];
    cg_go(&g,CG_XBOX); [c changed]; CHECK(c.canvas.hidden && NSWidth(c.bounds)==1152,"help card");
    cg_go(&g,CG_NONE); [c changed]; CHECK(!c.canvas.hidden && NSWidth(c.bounds)==1280,"back to players");
    [v setFrameSize:NSMakeSize(3840,2160)]; [c layoutSubtreeIfNeeded];
    CHECK(NSWidth(c.bounds)==3840 && NSWidth(c.stage.root.frame)==3840,"4K canvas");
}
int main(int argc, char **argv) { @autoreleasepool {
    int missing = argc > 1 && !strcmp(argv[1], "missing"); argc -= missing; char **a = argv + missing;
    int part = argc > 2 ? atoi(a[1]) : 0, of = argc > 2 ? atoi(a[2]) : 1; if (part < 0 || part >= of) return 2;
    [NSApplication sharedApplication]; [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
    if(argc==2 && !strcmp(argv[1],"players-only")) {
        player_stage(); printf("Controller screen: %d checks, %d failed\n",checks,fails); return fails!=0;
    }
    if (missing) { guide_without(part, of); printf("t_osk_view_mac (without the guide's pictures): %d checks, %d failed\n", checks, fails); return fails != 0; }
    if (part == 0) { guide_pictures(); player_stage(); the_keyboard(); }
    if (part == 1 % of) guide_aloud();
    if (part == 2 % of) { static ctrl_guide g; cg_open(&g, 0, still); guide_captures(&g); }
    if (part == 3 % of) the_boxes();
    guide_missing(argv[0], part, of);
    guide_pages(part, of); CHECK(art_reads == 1, "the pictures are still read once: %d", art_reads);
    printf("lowest contrasts: words %.2f, words on yellow %.2f, rings stand out on %.0f of 48 places at least and are %.3f off their buttons at most\n", least[0], least[1], ringed[0], ringed[1]); printf("t_osk_view_mac (part %d of %d): %d checks, %d failed\n", part + 1, of, checks, fails);
} return fails != 0; }
