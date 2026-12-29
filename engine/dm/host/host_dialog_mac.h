// The host's dialogs (host_dialog.h) as a view over the game's, or in a window of its own once the GPU is lost: a heading, words and the choices, side by side (the error's OK and
// Quit) or one under the other (the users). The pieces are the on-screen keyboard's (osk_view_mac.h); tests/t_osk_view_mac.m draws them without a game.
#pragma once
#import "osk_view_mac.h"
#include "host_dialog.h"

enum { DLG_W = 760, DLG_PAD = 40, DLG_ROW = 48, DLG_BUTTON = 60, DLG_HINTS = 66 };
@interface DlgCard : BoxCard { @public const host_dialog *d; }
@property (nonatomic, copy) NSString *title, *note, *back;   // back: what B does, nil when it is not worth a word
@property (nonatomic, copy) NSArray<NSString *> *choices;
@property (nonatomic) BOOL list;                              // one under the other
@property (nonatomic) CGFloat noteHeight;
@end
@implementation DlgCard
- (NSDictionary *)titleLook:(CGFloat)k { return box_attr(32 * k, NSFontWeightBold, NSColor.whiteColor, NSTextAlignmentCenter, 1); }
- (NSDictionary *)noteLook:(CGFloat)k { return box_attr(22 * k, NSFontWeightRegular, box_white(0.72), NSTextAlignmentCenter, 1); }
- (CGFloat)titleHeight:(CGFloat)k { return fmin(box_height(self.title, [self titleLook:k], (DLG_W - 2 * DLG_PAD) * k), 110 * k); }
- (CGFloat)choicesHeight:(CGFloat)k { return self.list ? self.choices.count * DLG_ROW * k : DLG_BUTTON * k; }
- (NSSize)sizeAt:(CGFloat)k in:(NSSize)room {   // a long message is cut where the window ends, before the choices
    CGFloat rest = 32 * k + [self titleHeight:k] + 12 * k + 24 * k + [self choicesHeight:k] + DLG_HINTS * k;
    self.noteHeight = fmax(fmin(box_height(self.note, [self noteLook:k], (DLG_W - 2 * DLG_PAD) * k), room.height - rest), self.note.length ? 24 * k : 0);
    return NSMakeSize(DLG_W * k, rest + self.noteHeight);
}
- (NSRect)choiceRect:(int)i {
    CGFloat k = self.k, top = self.bounds.size.height - DLG_HINTS * k - [self choicesHeight:k], n = self.choices.count;
    if (self.list) return NSInsetRect(NSMakeRect(DLG_PAD * k, top + i * DLG_ROW * k, (DLG_W - 2 * DLG_PAD) * k, DLG_ROW * k), 0, 3 * k);
    CGFloat gap = 16 * k, w = n > 1 ? ((DLG_W - 2 * DLG_PAD) * k - (n - 1) * gap) / n : 300 * k, x = (self.bounds.size.width - n * w - (n - 1) * gap) / 2;
    return NSMakeRect(x + i * (w + gap), top, w, DLG_BUTTON * k);
}
- (int)itemAt:(NSPoint)p { for (int i = 0; i < (int)self.choices.count; i++) if (NSPointInRect(p, [self choiceRect:i])) return i; return -1; }
- (id)accessibilityValue { return d && d->focus < (int)self.choices.count ? self.choices[(NSUInteger)d->focus] : @""; }
- (void)drawRect:(NSRect)dirty {
    (void)dirty; if (!d) return;
    CGFloat k = self.k, x = DLG_PAD * k, w = (DLG_W - 2 * DLG_PAD) * k, y = 32 * k, th = [self titleHeight:k];
    box_card(self.bounds, k);
    box_text(self.title ?: @"", NSMakeRect(x, y, w, th), [self titleLook:k]); y += th + 12 * k;
    box_text(self.note ?: @"", NSMakeRect(x, y, w, self.noteHeight), [self noteLook:k]);
    for (int i = 0; i < (int)self.choices.count; i++) {
        NSRect r = [self choiceRect:i]; int on = i == d->focus;
        box_fill(r, 12 * k, on ? HQ_CREAM : BOX_KEY);
        box_line(self.choices[(NSUInteger)i], NSInsetRect(r, 16 * k, 0), box_attr(22 * k, NSFontWeightSemibold, on ? HQ_BACKGROUND : box_white(0.92), NSTextAlignmentCenter, 0));
    }
    NSMutableArray *h = [NSMutableArray arrayWithObject:@[@(BOX_A), self.choices.count > 1 ? @"Select" : self.choices.firstObject ?: @""]]; if (self.back) [h addObject:@[@(BOX_B), self.back]];
    box_hints(self.symbols, h, NSMakeRect(x, self.bounds.size.height - 52 * k, w, 36 * k), k);
}
@end
static BoxScrim *host_dialog_view(NSRect bounds, const host_dialog *d, NSString *title, NSString *note, NSArray<NSString *> *choices, BOOL list, NSString *back, NSArray *symbols, void (^pick)(int)) {
    DlgCard *c = [[DlgCard alloc] initWithFrame:NSZeroRect]; c->d = d; c.title = title; c.note = note; c.choices = choices; c.list = list; c.back = back; c.symbols = symbols; c.picked = pick;
    return box_scrim(bounds, c, title);
}
// The user choice's lines (host_dialog.h hd_user_choices). A user's number tells equal names apart; one the game has open can still be chosen
static NSArray<NSString *> *host_dialog_users(const front_user *u, int count, int create, int skip) {
    NSMutableArray<NSString *> *a = [NSMutableArray new];
    for (int i = 0; i < count; i++) [a addObject:[NSString stringWithFormat:@"%@ (user %d)%@", box_string(u[i].nickname), u[i].slot + 1, u[i].open ? @" - in use" : @""]];
    if (create) [a addObject:@"Add user"];
    if (skip) [a addObject:@"Skip"];
    return a;
}
