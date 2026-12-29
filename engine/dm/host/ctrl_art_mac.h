// The controller guide's pictures (ctrl_guide_mac.h): studio renders of the real controllers, one PNG each (assets/guide), and the few plain signs drawn beside them. art_cuts says for each picture where its
// buttons and sticks sit, measured on its pixels: a point as a share of its width and height, a radius as a share of its width. So a ring or a line always meets the part it is about, at any size, and whoever
// replaces a picture has to measure it again (tests/t_osk_view_mac.m compares every one of these with the picture). Flipped views: y grows downward.
// Every picture is read and decoded once, all of them together as the first is asked for, and kept with copies at 1/2, 1/4 and 1/8 of its size: the one drawn is never much larger than its place on the screen.
#pragma once
#import <ImageIO/ImageIO.h>
#import "osk_view_mac.h"
#include "ctrl_guide.h"

#define ART_HEX(h) hq_color(((h) >> 16 & 255) / 255.0, ((h) >> 8 & 255) / 255.0, ((h) & 255) / 255.0, 1)
#define ART_AMBER ART_HEX(0xFFB020)   // the ring around the button to hold, and nothing else
#define ART_LINE box_white(0.12)      // the edge of whatever stands on the page

// ---- Shapes
static NSBezierPath *art_rr(NSRect r, CGFloat rad) { return [NSBezierPath bezierPathWithRoundedRect:r xRadius:rad yRadius:rad]; }
static NSBezierPath *art_disc(NSPoint c, CGFloat r) { return [NSBezierPath bezierPathWithOvalInRect:NSMakeRect(c.x - r, c.y - r, 2 * r, 2 * r)]; }
static void art_edge(NSBezierPath *p, NSColor *c, CGFloat w) { p.lineWidth = w; [c setStroke]; [p stroke]; }
static void art_clip(NSBezierPath *p, void (^in)(void)) { [NSGraphicsContext saveGraphicsState]; [p addClip]; in(); [NSGraphicsContext restoreGraphicsState]; }
static void art_plate(NSRect r, CGFloat rad, NSColor *c) { box_fill(r, rad, c); art_edge(art_rr(NSInsetRect(r, 0.5, 0.5), rad - 0.5), ART_LINE, 1); }   // a panel, or a seat: one color, and its edge on the inside
static void art_rule(NSRect r) { [box_white(0.09) setFill]; NSRectFillUsingOperation(r, NSCompositingOperationSourceOver); }   // the hairline between two things
static CGFloat art_scale(void) { CGAffineTransform t = CGContextGetCTM(NSGraphicsContext.currentContext.CGContext); return sqrt(fabs(t.a * t.d - t.b * t.c)); }   // pixels to a point

// ---- The pictures
enum { ART_J1_PAIR, ART_J1_L, ART_J1_R, ART_J1_RAIL, ART_J2_PAIR, ART_J2_L, ART_J2_R, ART_J2_RAIL, ART_PRO, ART_PRO_TOP, ART_PRO2, ART_PRO2_TOP, ART_XBOX, ART_XBOX_TOP, ART_SONY, ART_PICTURES };
// A Joy-Con of one of the ..._L and ..._R pictures lies on its side, its rail up, so AT_LEFT and the like are the places in the player's hands. AT_PAUSE: +, Menu, Options, the - of a left Joy-Con alone.
// AT_L and AT_R: the shoulder buttons, SL and SR of one on its side; r 0: a line ends on it, not at its rim. Of L and ZL only the one in front can be seen
enum { AT_STICK, AT_RSTICK, AT_RIGHT, AT_BOTTOM, AT_TOP, AT_LEFT, AT_PAUSE, AT_L, AT_R, AT_HOLD, AT_HOME, ART_SPOTS };   // AT_HOLD: the button that connects it; AT_HOME: PS, held with it
typedef struct { double u, v, r; } art_spot;
typedef struct { const char *file; int w, h; art_spot at[ART_SPOTS]; } art_cut;
static const art_cut art_cuts[ART_PICTURES] = {
    [ART_J1_PAIR] = {"joycon1_pair.png", 661, 817, {[AT_STICK] = {.2135, .2595, .0999}, [AT_RSTICK] = {.7840, .5348, .0999}, [AT_RIGHT] = {.8800, .2588, .0473}, [AT_BOTTOM] = {.7840, .3338, .0473}, [AT_TOP] = {.7840, .1838, .0473}, [AT_LEFT] = {.6880, .2588, .0473}, [AT_PAUSE] = {.6645, .1070, .0360}, [AT_L] = {.1250, .0410, 0}, [AT_R] = {.8750, .0410, 0}}},
    [ART_J1_L] = {"joycon1_left_sideways.png", 917, 333, {[AT_STICK] = {.2515, .5100, .0804}, [AT_RIGHT] = {.6040, .5130, .0383}, [AT_BOTTOM] = {.5265, .7240, .0383}, [AT_TOP] = {.5265, .2980, .0383}, [AT_LEFT] = {.4500, .5130, .0383}, [AT_PAUSE] = {.1070, .2455, .0280}, [AT_L] = {.2835, .0140, 0}, [AT_R] = {.6880, .0140, 0}}},
    [ART_J1_R] = {"joycon1_right_sideways.png", 817, 290, {[AT_STICK] = {.4635, .5100, .0808}, [AT_RIGHT] = {.8150, .5100, .0383}, [AT_BOTTOM] = {.7395, .7266, .0383}, [AT_TOP] = {.7395, .2900, .0383}, [AT_LEFT] = {.6645, .5100, .0383}, [AT_PAUSE] = {.8922, .2355, .0285}, [AT_L] = {.3145, .0215, 0}, [AT_R] = {.7305, .0215, 0}}},
    [ART_J1_RAIL] = {"joycon1_rail_sync.png", 1208, 170, {[AT_HOLD] = {.5978, .5235, .0149}}},
    [ART_J2_PAIR] = {"joycon2_pair.png", 652, 840, {[AT_STICK] = {.2090, .2555, .1081}, [AT_RSTICK] = {.7890, .5120, .1081}, [AT_RIGHT] = {.8835, .2548, .0445}, [AT_BOTTOM] = {.7890, .3268, .0445}, [AT_TOP] = {.7890, .1828, .0445}, [AT_LEFT] = {.6925, .2548, .0445}, [AT_PAUSE] = {.6695, .1135, .0350}, [AT_L] = {.1050, .0670, 0}, [AT_R] = {.8950, .0670, 0}}},
    [ART_J2_L] = {"joycon2_left_sideways.png", 1098, 401, {[AT_STICK] = {.2515, .5660, .0826}, [AT_RIGHT] = {.5830, .5660, .0353}, [AT_BOTTOM] = {.5086, .7670, .0353}, [AT_TOP] = {.5086, .3615, .0353}, [AT_LEFT] = {.4351, .5660, .0353}, [AT_PAUSE] = {.1133, .3215, .0260}, [AT_L] = {.2535, .0170, 0}, [AT_R] = {.7465, .0170, 0}}},
    [ART_J2_R] = {"joycon2_right_sideways.png", 840, 286, {[AT_STICK] = {.4875, .5200, .0834}, [AT_RIGHT] = {.8160, .5200, .0346}, [AT_BOTTOM] = {.7440, .7370, .0346}, [AT_TOP] = {.7440, .3010, .0346}, [AT_LEFT] = {.6720, .5200, .0346}, [AT_PAUSE] = {.8865, .2460, .0270}, [AT_L] = {.2500, .0150, 0}, [AT_R] = {.7475, .0150, 0}}},
    [ART_J2_RAIL] = {"joycon2_rail_sync.png", 1105, 264, {[AT_HOLD] = {.7695, .4451, .0132}}},
    [ART_PRO] = {"switch_pro.png", 982, 680, {[AT_STICK] = {.2155, .3085, .0585}, [AT_RSTICK] = {.6350, .5125, .0585}, [AT_RIGHT] = {.8515, .3100, .0390}, [AT_BOTTOM] = {.7720, .4085, .0385}, [AT_TOP] = {.7720, .2100, .0390}, [AT_LEFT] = {.6925, .3085, .0385}, [AT_PAUSE] = {.6280, .1985, .0207}, [AT_L] = {.2050, .0450, 0}, [AT_R] = {.7950, .0450, 0}}},
    [ART_PRO_TOP] = {"switch_pro_top.png", 1176, 343, {[AT_HOLD] = {.3940, .4454, .0167}}},
    [ART_PRO2] = {"switch2_pro.png", 780, 559, {[AT_STICK] = {.2235, .3015, .0774}, [AT_RSTICK] = {.6275, .5080, .0774}, [AT_RIGHT] = {.8455, .3002, .0356}, [AT_BOTTOM] = {.7660, .3982, .0362}, [AT_TOP] = {.7660, .2032, .0362}, [AT_LEFT] = {.6880, .3002, .0356}, [AT_PAUSE] = {.6230, .1935, .0211}, [AT_L] = {.2050, .0450, 0}, [AT_R] = {.7950, .0450, 0}}},
    [ART_PRO2_TOP] = {"switch2_pro_top.png", 1176, 304, {[AT_HOLD] = {.4060, .3297, .0128}}},
    [ART_XBOX] = {"xbox.png", 914, 618, {[AT_STICK] = {.2380, .2830, .0663}, [AT_RSTICK] = {.6345, .5120, .0668}, [AT_RIGHT] = {.8315, .2870, .0360}, [AT_BOTTOM] = {.7625, .3850, .0377}, [AT_TOP] = {.7614, .1860, .0372}, [AT_LEFT] = {.6945, .2834, .0377}, [AT_PAUSE] = {.5739, .2835, .0254}, [AT_L] = {.2200, .0450, 0}, [AT_R] = {.7800, .0450, 0}}},
    [ART_XBOX_TOP] = {"xbox_top.png", 1140, 341, {[AT_HOLD] = {.4186, .6891, .0198}}},
    [ART_SONY] = {"playstation.png", 914, 602, {[AT_STICK] = {.3379, .4900, .0580}, [AT_RSTICK] = {.6605, .4900, .0580}, [AT_RIGHT] = {.8860, .2830, .0340}, [AT_BOTTOM] = {.8140, .3930, .0340}, [AT_TOP] = {.8129, .1725, .0340}, [AT_LEFT] = {.7415, .2830, .0340}, [AT_PAUSE] = {.7365, .1225, .0235}, [AT_L] = {.1850, .0420, 0}, [AT_R] = {.8150, .0420, 0}, [AT_HOLD] = {.2635, .1225, .0235}, [AT_HOME] = {.5000, .4820, .0355}}},
};
enum { ART_LEVELS = 4 };   // whole, 1/2, 1/4, 1/8
static CGImageRef art_kept[ART_PICTURES][ART_LEVELS]; static int art_reads;   // art_reads: how often files were read, for the test
// Where the pictures are: DM_GUIDE_ASSETS (the tests), the app itself, or the project's own folder when a test is started there
static CGImageRef art_read(const char *file) {
    const char *env = getenv("DM_GUIDE_ASSETS"); NSMutableArray<NSString *> *in = [NSMutableArray new]; if (env && *env) [in addObject:@(env)];
    NSString *app = NSBundle.mainBundle.resourcePath; if (app) [in addObject:[app stringByAppendingPathComponent:@"guide"]]; [in addObject:@"assets/guide"];
    for (NSString *d in in) {
        CGImageSourceRef s = CGImageSourceCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:[d stringByAppendingPathComponent:@(file)]], NULL); if (!s) continue;
        CGImageRef i = CGImageSourceCreateImageAtIndex(s, 0, NULL); CFRelease(s); if (i) return i;
    }
    return NULL;
}
static CGImageRef art_redrawn(CGImageRef i, size_t w, size_t h) {   // decoded into memory, at that size
    CGColorSpaceRef rgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB); CGContextRef c = CGBitmapContextCreate(NULL, w, h, 8, 0, rgb, kCGImageAlphaPremultipliedFirst | (CGBitmapInfo)kCGBitmapByteOrder32Little); CGColorSpaceRelease(rgb); if (!c) return NULL;
    CGContextSetInterpolationQuality(c, kCGInterpolationHigh); CGContextDrawImage(c, CGRectMake(0, 0, w, h), i); CGImageRef o = CGBitmapContextCreateImage(c); CGContextRelease(c); return o;
}
static void art_load(void) {
    static dispatch_once_t once; dispatch_once(&once, ^{
        art_reads++;
        dispatch_apply(ART_PICTURES, DISPATCH_APPLY_AUTO, ^(size_t n) { @autoreleasepool {
            CGImageRef i = art_read(art_cuts[n].file); if (!i) return;
            for (int l = 0; l < ART_LEVELS; l++) art_kept[n][l] = art_redrawn(l ? art_kept[n][l - 1] ?: i : i, (size_t)fmax(art_cuts[n].w >> l, 1), (size_t)fmax(art_cuts[n].h >> l, 1)); CGImageRelease(i);
        } }); });
}
static int art_there(int n) { art_load(); return art_kept[n][0] != NULL; }
// A picture in its place: where the whole of it is, in the view's own points, also when only a part of it shows
typedef struct { int n; NSRect r; } art_put;
static art_put art_fit(int n, NSRect box) {   // as large as box allows, in its middle, never stretched
    CGFloat s = fmin(box.size.width / art_cuts[n].w, box.size.height / art_cuts[n].h), w = art_cuts[n].w * s, h = art_cuts[n].h * s; return (art_put){n, NSMakeRect(NSMidX(box) - w / 2, NSMidY(box) - h / 2, w, h)};
}
static art_put art_part(int n, NSRect box, double u, double v, double wide) {   // box shows a part of it: around u, v, and that share of its width
    CGFloat w = box.size.width / wide, h = w * art_cuts[n].h / art_cuts[n].w; return (art_put){n, NSMakeRect(NSMidX(box) - u * w, NSMidY(box) - v * h, w, h)};
}
static NSPoint art_at(art_put p, int spot) { return NSMakePoint(p.r.origin.x + art_cuts[p.n].at[spot].u * p.r.size.width, p.r.origin.y + art_cuts[p.n].at[spot].v * p.r.size.height); }
static CGFloat art_r(art_put p, int spot) { return art_cuts[p.n].at[spot].r * p.r.size.width; }
// 1: the picture itself was drawn. 0: its file is gone, and there is only the plain sign of a controller, which has none of its buttons: no ring and no line may be drawn on it
static int art_draw(art_put p) {
    if (!art_there(p.n)) { box_image(box_symbol(@"gamecontroller.fill", fmin(p.r.size.width, p.r.size.height) * 0.5, box_white(0.80)), NSMakePoint(NSMidX(p.r), NSMidY(p.r))); return 0; }
    CGFloat need = p.r.size.width * art_scale(); int l = 0; while (l + 1 < ART_LEVELS && art_kept[p.n][l + 1] && (art_cuts[p.n].w >> (l + 1)) >= need) l++;
    CGContextRef c = NSGraphicsContext.currentContext.CGContext; CGContextSaveGState(c); CGContextSetInterpolationQuality(c, kCGInterpolationHigh);
    CGContextTranslateCTM(c, p.r.origin.x, NSMaxY(p.r)); CGContextScaleCTM(c, 1, -1); CGContextDrawImage(c, CGRectMake(0, 0, p.r.size.width, p.r.size.height), art_kept[p.n][l]); CGContextRestoreGState(c); return 1;
}
static int art_draw_raised(art_put p, CGFloat k) {   // art_draw with its soft shadow on what it stands on. k: the card's scale, as a shadow is not measured in the view's own points
    [NSGraphicsContext saveGraphicsState]; NSShadow *s = [NSShadow new]; s.shadowColor = hq_color(0, 0, 0, 0.28); s.shadowOffset = NSMakeSize(0, -4 * k); s.shadowBlurRadius = 9 * k; [s set]; int real = art_draw(p); [NSGraphicsContext restoreGraphicsState]; return real;
}
static int art_of(pad_kind k) {   // the picture of a controller as it is held, -1 none
    switch (pad_kind_make(k)) {
    case PAD_JOYCONS: return ART_J1_PAIR; case PAD_JOYCON_L: return ART_J1_L; case PAD_JOYCON_R: return ART_J1_R; case PAD_JOYCONS2: return ART_J2_PAIR; case PAD_JOYCON2_L: return ART_J2_L; case PAD_JOYCON2_R: return ART_J2_R;
    case PAD_PRO: return ART_PRO; case PAD_PRO2: return ART_PRO2; case PAD_XBOX: return ART_XBOX; case PAD_PLAYSTATION: return ART_SONY; default: return -1;
    }
}

// ---- Signs
#define ART_RING 2.5   // the ring's line
static CGFloat art_ring_r(CGFloat button) { return fmax(button + 3 + ART_RING, 11.5); }   // how far out the ring around a button of that radius reaches: 3 points clear of it, 23 across at least
static void art_ring(NSPoint c, CGFloat button, int pale) {   // pale: it is on a white or silver controller, and a dark line sets it off
    CGFloat r = art_ring_r(button) - ART_RING / 2; if (pale) art_edge(art_disc(c, r), ART_HEX(0x101318), ART_RING + 2); art_edge(art_disc(c, r), ART_AMBER, ART_RING);
}
static void art_icon(NSString *name, NSPoint c, CGFloat size, NSColor *col) {   // one of macOS's symbols, all of it in one color
    box_image([[NSImage imageWithSystemSymbolName:name accessibilityDescription:nil] imageWithSymbolConfiguration:[[NSImageSymbolConfiguration configurationWithPointSize:size weight:NSFontWeightMedium] configurationByApplyingConfiguration:[NSImageSymbolConfiguration configurationWithPaletteColors:@[col]]]], c);
}
static void art_bluetooth(NSPoint c, CGFloat h, NSColor *col) {   // the sign itself; macOS has no symbol of it
    NSBezierPath *p = [NSBezierPath bezierPath]; CGFloat x = h * 0.27, y = h * 0.25; [p moveToPoint:NSMakePoint(c.x - x, c.y - y)]; [p lineToPoint:NSMakePoint(c.x + x, c.y + y)]; [p lineToPoint:NSMakePoint(c.x, c.y + h / 2)]; [p lineToPoint:NSMakePoint(c.x, c.y - h / 2)]; [p lineToPoint:NSMakePoint(c.x + x, c.y - y)]; [p lineToPoint:NSMakePoint(c.x - x, c.y + y)];
    p.lineJoinStyle = NSLineJoinStyleRound; p.lineCapStyle = NSLineCapStyleRound; art_edge(p, col, h * 0.075);
}
static void art_plus(NSPoint c, CGFloat r, NSColor *col) { NSBezierPath *p = [NSBezierPath bezierPath]; [p moveToPoint:NSMakePoint(c.x - r, c.y)]; [p lineToPoint:NSMakePoint(c.x + r, c.y)]; [p moveToPoint:NSMakePoint(c.x, c.y - r)]; [p lineToPoint:NSMakePoint(c.x, c.y + r)]; p.lineCapStyle = NSLineCapStyleRound; art_edge(p, col, 2.5); }
// Things of these widths in a row, each as near as it can be to its x: at least gap apart, between lo and hi
static void art_spread(CGFloat *x, const CGFloat *w, int n, CGFloat gap, CGFloat lo, CGFloat hi) {
    for (int pass = 0; pass < 400; pass++) {
        x[0] = fmax(x[0], lo + w[0] / 2); x[n - 1] = fmin(x[n - 1], hi - w[n - 1] / 2);
        for (int i = 1; i < n; i++) { CGFloat miss = (w[i - 1] + w[i]) / 2 + gap - (x[i] - x[i - 1]); if (miss > 0) { x[i - 1] -= miss / 2; x[i] += miss / 2; } }
    }
}
