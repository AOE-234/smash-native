// The controller guide (ctrl_guide.h) as a view over the game's: studio pictures of the real controllers (ctrl_art_mac.h) on a calm dark page, with a few words beside each. At the top the pages' tabs between
// the buttons that turn them, then the title; on the first page a seat for every controller there is and how each kind connects, in a column that opens its page when it is clicked; on the others three steps
// on the left, under them how it is held or what else to know, and large on the right the controller with what each button does; at the bottom, on every page in the same place, how to turn the page and Start Playing.
// It speaks of controllers only: the Mac's keys work (front_mac.m ui_typed) but are neither shown nor said. No words are under 20 points of a 720-high view nor under 7 to 1 in contrast, no step says more than six.
// The 20 points are those of a 1280 x 720 window, the size all of it is laid out for: a card of GV_W x GV_H, scaled as a whole, so it looks the same in every window, nothing is ever cut and the outer 5 %
// stay free. A larger window has larger words, a smaller one smaller words: always the largest the card can have there (BoxScrim place).
// VoiceOver reads the whole page as one text and has every tab, column and button as an element it can press; a new page and a controller that comes or goes are said aloud (changed).
// tests/t_osk_view_mac.m draws every page without a game; with `log` set each text, line and picture is noted there, and the test looks for words that overlap, are cut or leave their panel, for lines that
// cross, and whether each line and ring is on the button it is about.
#pragma once
#import "ctrl_art_mac.h"

enum { GV_BACK = CG_PAGES, GV_NEXT, GV_PLAY, GV_ITEMS, GV_CARD = 100 };   // itemAt: a page (its tab, or the column that opens it on the first page), then the two that turn the page and Start Playing. GV_CARD + n: the first page's column n, as an element for VoiceOver
// Where things are, in the card's own points. The tabs, the title and the foot are the same on every page, and what is between them begins and ends at the same heights: nothing jumps as the page turns
enum { GV_W = 1152, GV_H = 640, GV_PAD = 28, GV_TAB_Y = 34, GV_TITLE = 66, GV_TOP = 124, GV_END = 562, GV_FOOT = 574, GV_FOOT_H = 54, GV_RADIUS = 18, GV_SEAT_H = 132,
    GV_WAYS_TOP = 272, GV_LEFT_W = 720, GV_RIGHT_X = 764, GV_RIGHT_W = 360, GV_BAR = 42, GV_STEPS_W = 560, GV_STEPS_H = 238, GV_LOW_TOP = 376, GV_HERO_X = 604, GV_HERO_W = 520 };
_Static_assert(GV_RIGHT_X + GV_RIGHT_W == GV_W - GV_PAD && GV_HERO_X + GV_HERO_W == GV_W - GV_PAD && GV_TOP + GV_STEPS_H < GV_LOW_TOP && GV_TOP + GV_SEAT_H < GV_WAYS_TOP && GV_END < GV_FOOT, "every panel is apart from the next and ends where the page does");
static const CGFloat gv_tab[CG_PAGES] = {158, 309, 460, 619, 776, 946}, gv_column[CG_WAYS] = {118, 298, 478, 658, 854, 1034};   // the middle of each tab, and of each of the first page's columns
enum { GT_BODY, GT_STRONG, GT_QUIET, GT_NAME, GT_HEAD, GT_STEP, GT_LOOKS };   // how words look: what to do; names of things; what is only there to be known; a controller in its seat; over the large controller; a step's number
#define GV_BACKDROP ART_HEX(0x0B0D10)   // the window behind the page
#define GV_SURFACE ART_HEX(0x101318)    // the page, and dark words and numbers' plates
#define GV_EMPTY ART_HEX(0x171A1F)      // a free seat
#define GV_PANEL ART_HEX(0x1B1E24)
#define GV_SEAT ART_HEX(0x25282E)       // a seat someone is in
#define GV_FIRST ART_HEX(0xF5F6F8)      // words, from the brightest
#define GV_SECOND ART_HEX(0xC3C9D2)
#define GV_THIRD ART_HEX(0xB1BAC6)
#define BOX_LETTER 31    // a letter in macOS's circle is then as large as one of 20 points
// Smash's colors of the eight players: a short bar at the top of a seat, and the border of the one used last
static NSColor *guide_player(int p) { static const int c[CG_PLAYERS] = {0xFF5A52, 0x4D9BFF, 0xFFD23F, 0x4FD06B, 0xFF9142, 0x3FD6E8, 0xFF8AC4, 0xB58CFF}; return ART_HEX(c[(p < 1 ? 0 : p - 1) % CG_PLAYERS]); }
@interface GuideBackdrop : NSView @end   // one flat color over the whole window, so nothing of the game shows beside the page
@implementation GuideBackdrop
- (NSView *)hitTest:(NSPoint)p { (void)p; return nil; }
- (void)drawRect:(NSRect)r { [GV_BACKDROP setFill]; NSRectFill(r); }
@end
@interface GuideCard : BoxCard { @public const ctrl_guide *g; }
@property (nonatomic) int letters;   // dm_pad_letters
@property (nonatomic, strong) NSMutableArray<NSDictionary *> *log;
@property (nonatomic, copy) void (^say)(NSString *);   // says something aloud when VoiceOver is on; nil: macOS's announcement
- (void)opened;                      // it is on the screen now
@end
// What VoiceOver can press or read on the card: item -1 the page as a text, else itemAt's, or GV_CARD + n. It asks the card, so it is always as the card is drawn
@interface GuideSpot : NSAccessibilityElement { @public __weak GuideCard *card; int item; } @end
@interface GuideCard () { NSArray<GuideSpot *> *spots; int said_page, said_player, said_n; uint32_t said_mine; pad_kind said_hand; cg_seat said_seats[CG_SEATS]; }
- (int)isMine:(int)n;
- (NSString *)spotLabel:(int)i;
- (NSRect)spotRect:(int)i;
- (NSString *)spoken;
@end
@implementation GuideSpot
- (BOOL)isAccessibilityElement { return YES; }
- (BOOL)isAccessibilityEnabled { return YES; }
- (id)accessibilityParent { return card; }
- (id)accessibilityWindow { return card.window; }
- (id)accessibilityTopLevelUIElement { return card.window; }
- (NSAccessibilityRole)accessibilityRole { return item < 0 ? NSAccessibilityStaticTextRole : item < CG_PAGES ? NSAccessibilityRadioButtonRole : NSAccessibilityButtonRole; }
- (NSAccessibilitySubrole)accessibilitySubrole { return item >= 0 && item < CG_PAGES ? NSAccessibilityTabButtonSubrole : nil; }
- (NSString *)accessibilityLabel { return [card spotLabel:item]; }
- (id)accessibilityValue { return item < 0 ? card.spoken : item < CG_PAGES ? @(self.accessibilitySelected) : nil; }
- (BOOL)isAccessibilitySelected { GuideCard *c = card; return c && c->g && item >= 0 && (item < CG_PAGES ? c->g->page == item : item >= GV_CARD && item < GV_CARD+CG_WAYS && [c isMine:item - GV_CARD]); }
- (NSRect)accessibilityFrame { GuideCard *c = card; return c.window ? NSAccessibilityFrameInView(c, [c spotRect:item]) : NSZeroRect; }
- (BOOL)accessibilityPerformPress { GuideCard *c = card; if (item < 0 || !c.picked) return NO; c.picked(item >= GV_CARD && item < GV_CARD + CG_WAYS && c->g->mode!=CG_CONNECT ? cg_ways[item - GV_CARD].page : item); return YES; }
@end
@implementation GuideCard
- (NSSize)sizeAt:(CGFloat)k in:(NSSize)room { (void)room; return NSMakeSize(GV_W * k, GV_H * k); }
// ---- Where things are, in the card's own points
- (NSRect)place:(int)i {
    if (i == GV_PLAY) return NSMakeRect(GV_W - GV_PAD - 312, GV_FOOT, 312, GV_FOOT_H);
    CGFloat w = i >= CG_PAGES ? 64 : [self wide:@(cg_pages[i].tab) look:GT_STRONG] + 40, x = i == GV_BACK ? 56 : i == GV_NEXT ? GV_W - 56 : gv_tab[i]; return NSMakeRect(x - w / 2, GV_TAB_Y - 19, w, 38);
}
- (NSRect)card:(int)n { CGFloat w = 180; return NSMakeRect(gv_column[n] - w / 2, GV_WAYS_TOP + 38, w, GV_END - GV_BAR - GV_WAYS_TOP - 38); }   // column n of the first page
- (NSRect)seat:(int)c of:(int)n { return n == 4 ? NSMakeRect(GV_PAD + 278 * c, GV_TOP, 262, GV_SEAT_H) : NSMakeRect(GV_PAD + 138 * c, GV_TOP, 130, GV_SEAT_H); }
- (NSRect)scaled:(NSRect)r { CGFloat k = self.k; return NSMakeRect(r.origin.x * k, r.origin.y * k, r.size.width * k, r.size.height * k); }
- (NSRect)itemRect:(int)i { return [self scaled:[self place:i]]; }
- (NSRect)cardRect:(int)n { return [self scaled:[self card:n]]; }
- (int)itemAt:(NSPoint)p {
    for (int i = 0; i < GV_ITEMS; i++) if (NSPointInRect(p, [self itemRect:i])) return i;
    if (g->page == CG_START) for (int i = 0; i < CG_WAYS; i++) if (NSPointInRect(p, [self cardRect:i])) return cg_ways[i].page;
    return -1;
}
// ---- Who is there
// The controller whose buttons are named: the one used last. After a key of the Mac's it is still a controller, the first player's; PAD_KEYBOARD when there is none at all, and then no button is named
- (pad_kind)lead {
    if (g->hand != PAD_KEYBOARD) return g->hand; const cg_seat *best = NULL;
    for (int i = 0; i < g->nseats; i++) { const cg_seat *s = &g->seats[i]; if (!best || (s->player && (!best->player || s->player < best->player))) best = s; } return best ? best->kind : PAD_KEYBOARD;
}
- (int)isMine:(int)n { return g->hand != PAD_KEYBOARD && g->player > 0 && cg_way_of(g->hand) == n; }   // the first page's column n is about the one used last
- (NSString *)title { char s[64]; return @(g->page != CG_START ? cg_pages[g->page].title : cg_title(g, s, sizeof s)); }
- (NSString *)note { char s[64]; return @(g->page == CG_START ? cg_note(g, s, sizeof s) : ""); }
- (pad_kind)shown {   // the controller a page's large picture is of: the one in hand when the page is about it
    static const pad_kind usual[CG_PAGES] = {PAD_PRO, PAD_JOYCON_R, PAD_PRO2, PAD_PRO, PAD_XBOX, PAD_PLAYSTATION}; pad_kind k = self.lead; return g->page == CG_START || cg_page_of(k) != g->page ? usual[g->page] : k;
}
- (NSString *)heading:(pad_kind)k {   // over the controls. A player with other buttons than the game's own is told whose these are
    int c = g->custom; return pad_kind_sideways(k) ? (c ? @"Default controls, sideways" : @"One Joy-Con, sideways") : c ? @"Default controls" : @"Smash controls";
}
// ---- What VoiceOver reads
// A left Joy-Con held sideways: its buttons have only arrows on them, which point another way as it is held, so they go by where they are in the hands, as To start playing has them
- (NSString *)playsLeft:(pad_kind)k {
    return [NSString stringWithFormat:@" The right button attacks. The bottom button performs a special move. The left and top buttons jump. SL grabs, SR shields, %s pauses. In menus, the right button chooses and the bottom button goes back.", pad_spoken(k, self.letters, PG_PLUS)];
}
- (NSString *)plays:(pad_kind)k {   // every button's name and what it does, as the pictures and lines show it
    NSMutableString *s = [NSMutableString string]; int L = self.letters; if (g->custom) [s appendString:@" These are the default controls. Yours have been changed."];
    static const char *const where[4] = {"on the right", "at the bottom", "at the top", "on the left"}; NSString *name[4];
    if (pad_kind_sideways(k)) {
        static const char *const face[4] = {"A", "B", "X", "Y"}; int right = k == PAD_JOYCON_R || k == PAD_JOYCON2_R; for (int b = 0; b < 4; b++) name[b] = @(face[cg_sideways_face(1, b)]);
        [s appendFormat:@" One %s Joy-Con%s alone is held sideways, with SL and SR at the top. The stick moves. There is no second stick: for a smash attack, flick the stick and press the attack button together.", right ? "right" : "left", k == PAD_JOYCON2_L || k == PAD_JOYCON2_R ? " 2" : ""];
        if (!right) { [s appendString:[self playsLeft:k]]; return s; }
    } else {
        for (int b = 0; b < 4; b++) name[b] = @(pad_spoken(k, 0, b));
        if (k == PAD_JOYCONS || k == PAD_JOYCONS2) [s appendString:@" The two Joy-Con are one controller, held upright, one in each hand."];
        [s appendString:@" The left stick moves. The right stick is for a smash attack."];
    }
    int attack = pad_kind_by_letters(k, L) ? PG_B : PG_A, special = attack ^ 1;
    [s appendFormat:@" %@, %s, attacks. %@, %s, is the special move. %@, %s, and %@, %s, jump.", name[attack], where[attack], name[special], where[special], name[PG_X], where[PG_X], name[PG_Y], where[PG_Y]];
    if (pad_kind_sideways(k)) [s appendFormat:@" SL grabs, SR shields, %s pauses.", pad_spoken(k, L, PG_PLUS)];
    else [s appendFormat:@" %s or %s grabs, %s or %s shields, %s pauses.", pad_spoken(k, L, PG_L), pad_spoken(k, L, PG_R), pad_spoken(k, L, PG_ZL), pad_spoken(k, L, PG_ZR), pad_spoken(k, L, PG_PLUS)];
    [s appendFormat:@" In menus, %@, %s, chooses and %@, %s, goes back.", name[attack], where[attack], name[special], where[special]];
    return s;
}
- (NSString *)turns {
    int L = self.letters; pad_kind k = self.lead; NSString *air = g->air ? [NSString stringWithFormat:@" %s.", cg_no_air[g->air - 1]] : @""; if (k == PAD_KEYBOARD) return g->air ? air : [NSString stringWithFormat:@" %s.", cg_foot_none];
    NSString *more = cg_can_again(g) ? [NSString stringWithFormat:@" To reassign players, hold %s for a second.", pad_spoken(k, L, PG_X)] : @"";
    return [[air stringByAppendingString:more] stringByAppendingFormat:@" %s, tap %s or %s. To start playing, press %s.", g->page == CG_START ? "For full steps and controls" : "To turn the page", pad_spoken(k, L, PG_L), pad_spoken(k, L, PG_R), pad_spoken(k, L, PG_PLUS)];
}
- (NSString *)seated {   // everyone there is, one after the other
    NSMutableString *s = [NSMutableString string]; int full = cg_joined(g) >= CG_PLAYERS;
    for (int i = 0; i < g->nseats; i++) { cg_seat e = g->seats[i]; if (e.player) [s appendFormat:@" Player %d: %s.", e.player, cg_name_aloud(e.kind)]; else [s appendFormat:@" %s: %s.", cg_name_aloud(e.kind), full ? "waiting" : "press any button to join"]; }
    if (g->merged && g->nseats > 1) [s appendString:@" All of them play as player 1."]; return s;
}
- (NSString *)wayAloud:(int)n { return [NSString stringWithFormat:@"%s%s", cg_ways[n].aloud, cg_way_end[n >= CG_BY_SETTINGS]]; }
- (NSString *)spoken {   // everything the pictures show, in whole sentences
    if (!g) return @"";
    const cg_page *p = &cg_pages[g->page]; NSMutableString *s = [NSMutableString stringWithFormat:@"%@.", self.title];
    if (g->page == CG_START) {
        if (self.note.length && !g->merged) [s appendFormat:@" %@.", self.note];
        [s appendString:self.seated]; if (!cg_can_again(g)) [s appendFormat:@" %s.", cg_usb_words]; for (int i = 0; i < CG_WAYS; i++) [s appendFormat:@" %s: %s%@.", cg_ways[i].name, cg_way_there(g, i) ? "Connected. " : "", [self wayAloud:i]];
        [s appendString:self.turns]; return s;
    }
    for (int i = 0; i < 3 && p->steps[i]; i++) [s appendFormat:@" Step %d. %s", i + 1, p->steps[i]];
    for (int i = 0; i < 4 && p->rows[i].name; i++) [s appendFormat:@" %s: %@", p->rows[i].name, @(p->rows[i].text)];
    [s appendFormat:@" %s.", cg_usb_words];
    [s appendString:[self plays:self.shown]]; [s appendString:self.turns]; return s;
}
- (NSString *)spotLabel:(int)i {
    if (i < 0) return @"Controller guide"; if (i == GV_BACK) return @"Previous page"; if (i == GV_NEXT) return @"Next page"; if (i == GV_PLAY) return @"Start Playing";
    if (i < GV_CARD) return [NSString stringWithFormat:@"%s%s", cg_pages[i].tab, g->connected & 1u << i ? ", connected" : ""];
    int n = i - GV_CARD; return [NSString stringWithFormat:@"%s. %s%@", cg_ways[n].name, cg_way_there(g, n) ? "Connected. " : "", [self wayAloud:n]];
}
- (NSRect)spotRect:(int)i { return i < 0 ? [self scaled:NSMakeRect(GV_PAD, GV_TITLE, GV_W - 2 * GV_PAD, GV_END - GV_TITLE)] : i >= GV_CARD ? [self cardRect:i - GV_CARD] : [self itemRect:i]; }
- (NSArray *)accessibilityChildren {   // in the order one reads: the page, the tabs between the buttons that turn it, its cards, Start Playing
    if (!g) return @[];
    if (!spots) { NSMutableArray *a = [NSMutableArray new]; for (int i = -1; i < GV_CARD + CG_WAYS; i++) { if (i >= GV_ITEMS && i < GV_CARD) continue; GuideSpot *e = [GuideSpot new]; e->card = self; e->item = i; [a addObject:e]; } spots = a; }
    NSMutableArray *a = [NSMutableArray new]; void (^add)(int) = ^(int i) { for (GuideSpot *e in self->spots) if (e->item == i) [a addObject:e]; };
    add(-1); add(GV_BACK); for (int i = 0; i < CG_PAGES; i++) add(i); add(GV_NEXT); if (g->page == CG_START) for (int i = 0; i < CG_WAYS; i++) add(GV_CARD + i); add(GV_PLAY); return a;
}
- (id)accessibilityHitTest:(NSPoint)p { NSArray<GuideSpot *> *a = self.accessibilityChildren; for (GuideSpot *e in a.reverseObjectEnumerator) if (NSPointInRect(p, e.accessibilityFrame)) return e; return self; }
- (void)aloud:(NSString *)s {   // in its turn: what is being read is not cut off
    if (self.say) { self.say(s); return; }
    NSAccessibilityPostNotificationWithUserInfo(self.window ?: (id)NSApp, NSAccessibilityAnnouncementRequestedNotification, @{NSAccessibilityAnnouncementKey: s, NSAccessibilityPriorityKey: @(NSAccessibilityPriorityMedium)});
}
- (void)noted { said_page = g->page; said_player = g->player; said_hand = g->hand; said_mine = g->mine; said_n = g->nseats; memcpy(said_seats, g->seats, sizeof said_seats); }
- (void)opened { [self noted]; [self aloud:[NSString stringWithFormat:@"Controller guide. %@.%@%@", self.title, g->page == CG_START ? self.seated : @"", self.turns]]; }
static const cg_seat *guide_seat(const cg_seat *s, int n, const void *who) { for (int i = 0; i < n; i++) if (s[i].who == who) return &s[i]; return NULL; }
- (void)changed {   // every controller that comes, goes, joins or becomes another (two Joy-Con joined), by itself: a second one of a kind as well
    [super changed]; if (!g) return;
    NSMutableArray<NSString *> *a = [NSMutableArray new]; int turned = g->page != said_page, named = 0, full = cg_joined(g) >= CG_PLAYERS;
    for (int i = 0; i < said_n; i++) { cg_seat e = said_seats[i]; if (!guide_seat(g->seats, g->nseats, e.who)) [a addObject:e.player ? [NSString stringWithFormat:@"Player %d: %s disconnected.", e.player, cg_name_aloud(e.kind)] : [NSString stringWithFormat:@"%s disconnected.", cg_name_aloud(e.kind)]]; }
    for (int i = 0; i < g->nseats; i++) {
        cg_seat e = g->seats[i]; const cg_seat *was = guide_seat(said_seats, said_n, e.who); if (was && was->kind == e.kind && was->player == e.player) continue;
        const char *came = was ? "" : " connected", *name = cg_name_aloud(e.kind); named |= e.who == g->used && e.player > 0;
        [a addObject:e.player ? [NSString stringWithFormat:@"Player %d: %s%s.", e.player, name, came] : [NSString stringWithFormat:@"%s%s. %s", name, came, full ? CG_FULL "." : "Press any button to join."]];
    }
    if (!named && g->hand != PAD_KEYBOARD && g->player > 0 && (g->player != said_player || g->hand != said_hand || g->mine != said_mine)) [a addObject:[NSString stringWithFormat:@"%s, player %d.", pad_kind_name(g->hand), g->player]];
    if (turned) [a addObject:[NSString stringWithFormat:@"%@. Page %d of %d.", self.title, g->page + 1, CG_PAGES]];
    [self noted]; if (turned) NSAccessibilityPostNotification(self, NSAccessibilityLayoutChangedNotification);
    if (a.count) [self aloud:[a componentsJoinedByString:@" "]];
}
// ---- Words, lines and pictures, each noted for the test
- (NSDictionary *)look:(int)l at:(NSTextAlignment)al {
    static const CGFloat size[GT_LOOKS] = {BOX_SMALL, BOX_SMALL, BOX_SMALL, 22, 26, 22}; NSColor *c = l == GT_BODY || l == GT_STEP ? GV_SECOND : l == GT_QUIET ? GV_THIRD : GV_FIRST; return box_attr(size[l], l == GT_BODY || l == GT_QUIET ? NSFontWeightMedium : NSFontWeightSemibold, c, al, 0);
}
- (CGFloat)wide:(NSString *)s look:(int)l { return ceil([s sizeWithAttributes:[self look:l at:NSTextAlignmentLeft]].width); }
- (void)note:(NSString *)kind text:(NSString *)s ink:(NSRect)r room:(NSRect)room size:(CGFloat)z { [self.log addObject:@{@"kind": kind, @"text": s, @"ink": @(r), @"room": @(room), @"size": @(z)}]; }
// One line of words, its middle at the height y: al says where x is, on its left, in its middle or on its right. room: how wide it may be, 0 when there is nothing beside it
- (NSRect)say:(NSString *)s x:(CGFloat)x y:(CGFloat)y at:(NSTextAlignment)al look:(int)l room:(CGFloat)room { return [self say:s x:x y:y at:al look:l with:[self look:l at:NSTextAlignmentLeft] room:room]; }
- (NSRect)say:(NSString *)s x:(CGFloat)x y:(CGFloat)y at:(NSTextAlignment)al look:(int)l with:(NSDictionary *)a room:(CGFloat)room {
    (void)l; NSSize z = [s sizeWithAttributes:a]; CGFloat w = ceil(z.width), h = ceil(z.height), full = room > 0 ? room : w; CGFloat (^from)(CGFloat) = ^(CGFloat wide) { return al == NSTextAlignmentCenter ? x - wide / 2 : al == NSTextAlignmentRight ? x - wide : x; };
    NSRect ink = NSMakeRect(from(w), y - h / 2, w, h); [s drawAtPoint:ink.origin withAttributes:a]; [self note:@"text" text:s ink:ink room:NSMakeRect(from(full), ink.origin.y, full, h) size:[a[NSFontAttributeName] pointSize]]; return ink;
}
- (NSRect)word:(NSString *)s at:(NSPoint)c { return [self say:s x:c.x y:c.y at:NSTextAlignmentCenter look:GT_STRONG room:0]; }
- (void)panel:(NSRect)r { art_plate(r, GV_RADIUS, GV_PANEL); [self.log addObject:@{@"kind": @"panel", @"ink": @(r)}]; }
- (int)put:(art_put)p in:(NSRect)room { int real = art_draw_raised(p, self.k); [self.log addObject:@{@"kind": @"art", @"ink": @(p.r), @"room": @(room), @"put": [NSData dataWithBytes:&p length:sizeof p]}]; return real; }   // as art_draw: 0 when there are no buttons to point at
- (void)seen:(NSRect)r in:(NSRect)room { [self.log addObject:@{@"kind": @"art", @"ink": @(r), @"room": @(room)}]; }
// The ring around the button to hold: spot of a picture that is in its place
- (void)ring:(int)spot of:(art_put)p { NSPoint c = art_at(p, spot); CGFloat r = art_r(p, spot); art_ring(c, r, p.n == ART_PRO2_TOP || p.n == ART_SONY); [self.log addObject:@{@"kind": @"ring", @"points": @[@(c)], @"r": @(art_ring_r(r)), @"button": @(r), @"spot": @(spot), @"put": [NSData dataWithBytes:&p length:sizeof p]}]; }
- (void)close:(int)n in:(NSRect)box u:(double)u v:(double)v wide:(double)wide spot:(int)spot room:(NSRect)room {   // a close-up: that part of a picture, in a frame of its own, with the ring
    art_put p = art_part(n, box, u, v, wide); __block int real = 0; box_fill(box, 10, GV_SURFACE); art_clip(art_rr(box, 10), ^{ real = art_draw(art_there(n) ? p : (art_put){n, box}); }); art_edge(art_rr(NSInsetRect(box, 0.5, 0.5), 9.5), ART_LINE, 1); [self seen:box in:room]; [self.log addObject:@{@"kind": @"close", @"ink": @(box)}]; if (real) [self ring:spot of:p];
}
// The thin line from a button to what it does, through n points. to: the word it leads to. A darker one under it keeps it visible on a white controller
- (void)lead:(const NSPoint *)p n:(int)n to:(NSString *)s from:(int)spot of:(art_put)on {
    NSBezierPath *b = [NSBezierPath bezierPath]; NSMutableArray *pts = [NSMutableArray new]; for (int i = 0; i < n; i++) { if (i) [b lineToPoint:p[i]]; else [b moveToPoint:p[i]]; [pts addObject:@(p[i])]; }
    b.lineJoinStyle = NSLineJoinStyleRound; b.lineCapStyle = NSLineCapStyleRound; art_edge(b, hq_color(0.04, 0.05, 0.06, 0.55), 4); art_edge(b, GV_FIRST, 1.5); [self.log addObject:@{@"kind": @"line", @"text": s, @"points": pts, @"spot": @(spot), @"put": [NSData dataWithBytes:&on length:sizeof on]}];
}
static NSPoint guide_rim(NSPoint c, CGFloat r, NSPoint to) { CGFloat dx = to.x - c.x, dy = to.y - c.y, d = hypot(dx, dy); return d > 0 ? NSMakePoint(c.x + dx / d * r, c.y + dy / d * r) : c; }   // where a line from c to to leaves a round button
// A button by what is printed on it: a word in an outline, all of them in one look and size ("ZL", "LB", "SR"), or the sign itself in its circle (+, the three lines of Menu)
- (NSImage *)cap:(NSString *)glyph { return [glyph hasPrefix:@"="] ? box_cap([glyph substringFromIndex:1], BOX_SMALL, GV_FIRST) : box_symbol(glyph, 26, GV_FIRST); }
- (NSString *)capOf:(int)b kind:(pad_kind)k {   // L, R, ZL and ZR as printed, + or its like as its sign
    if (b == PG_PLUS && pad_kind_sideways(k)) return *pad_glyph(k, 0, PG_PLUS) ? @(pad_glyph(k, 0, PG_PLUS)) : @(pad_glyph(k, 0, PG_MINUS)); return b == PG_PLUS ? @(pad_glyph(k, 0, b)) : [@"=" stringByAppendingString:@(pad_spoken(k, 0, b))];
}
- (void)print:(NSString *)glyph at:(NSPoint)c does:(NSString *)does { NSImage *i = [self cap:glyph]; box_image(i, c); [self.log addObject:@{@"kind": @"cap", @"text": does, @"cap": glyph, @"ink": @(NSMakeRect(c.x - i.size.width / 2, c.y - i.size.height / 2, i.size.width, i.size.height))}]; }
// The button that turns the page to the left or right, its middle at c (in 0: x is its left side), drawn on whole pixels, so its outline is sharp on a TV too; a plain arrow at the top when there is no controller. How wide it is
- (CGFloat)turner:(int)b x:(CGFloat)x mid:(CGFloat)y centered:(int)in {
    pad_kind k = self.lead; if (k == PAD_KEYBOARD) { art_icon(b == PG_L ? @"chevron.left" : @"chevron.right", NSMakePoint(x, y), 20, GV_THIRD); return 20; }
    NSString *w = [[self capOf:b kind:k] substringFromIndex:1]; NSDictionary *a = [self look:GT_STRONG at:NSTextAlignmentLeft]; NSSize t = [w sizeWithAttributes:a]; CGFloat px = 1 / art_scale(), line = fmax(round(1.5 / px), 1) * px, wide = ceil(fmax(t.width + 16, 34)), high = 30; if (in) x -= wide / 2;
    CGContextRef q = NSGraphicsContext.currentContext.CGContext; NSRect d = CGContextConvertRectToDeviceSpace(q, NSMakeRect(x, y - high / 2, wide, high)); d = NSMakeRect(round(d.origin.x), round(d.origin.y), round(d.size.width), round(d.size.height)); NSRect r = CGContextConvertRectToUserSpace(q, d);
    art_edge(art_rr(NSInsetRect(r, line / 2, line / 2), 8), GV_THIRD, line); [w drawAtPoint:NSMakePoint(NSMidX(r) - t.width / 2, NSMidY(r) - t.height / 2) withAttributes:a]; [self.log addObject:@{@"kind": @"turner", @"text": w, @"ink": @(d), @"at": @(r)}]; return wide;
}
// ---- The left side of a controller's page
- (void)ghost:(NSString *)s at:(NSPoint)c { CGFloat w = [self wide:s look:GT_BODY]; NSRect r = NSMakeRect(c.x - w / 2 - 16, c.y - 18, w + 32, 36); art_edge(art_rr(NSInsetRect(r, 0.5, 0.5), 17.5), box_white(0.30), 1); [self say:s x:c.x y:c.y at:NSTextAlignmentCenter look:GT_BODY room:0]; [self.log addObject:@{@"kind": @"ghost", @"ink": @(r)}]; }   // what a button of the Mac's says: an outline, as there is nothing to press here
- (void)steps {
    NSRect r = NSMakeRect(GV_PAD, GV_TOP, GV_STEPS_W, GV_STEPS_H); [self panel:r]; static const CGFloat mid[3] = {106, 308, 510}, wide[3] = {156, 248, 156}; const CGFloat y = 222; int page = g->page;
    for (int i = 0; i < 3; i++) {
        [self say:[NSString stringWithFormat:@"%d", i + 1] x:mid[i] y:151 at:NSTextAlignmentCenter look:GT_STEP room:0]; if (i) art_rule(NSMakeRect(mid[i] - wide[i] / 2, r.origin.y + 18, 1, r.size.height - 36));
        for (int l = 0; l < 2; l++) [self say:@(cg_pages[page].say[i][l]) x:mid[i] y:292 + 25 * l at:NSTextAlignmentCenter look:l ? GT_BODY : GT_STRONG room:wide[i] - 6];
    }
    NSPoint a = NSMakePoint(mid[0], y), c = NSMakePoint(mid[2], y);
    if (page == CG_JOYCON || page == CG_PRO || page == CG_SWITCH2) [self ghost:@"Allow" at:a];
    else { int two = page == CG_PLAYSTATION; if (two) art_icon(@"cable.connector.slash", NSMakePoint(a.x - 28, y), 34, GV_FIRST); art_icon(@"power", NSMakePoint(a.x + 28 * two, y), 38, GV_FIRST); [self seen:NSMakeRect(a.x - 24 - 28 * two, y - 24, 48 + 56 * two, 48) in:r]; }
    if (page == CG_SWITCH2) { art_icon(@"checkmark", c, 38, GV_FIRST); [self seen:NSMakeRect(c.x - 24, c.y - 24, 48, 48) in:r]; } else if(page==CG_XBOX)[self ghost:@"Connect" at:c]; else { art_icon(@"clock",c,38,GV_FIRST); [self seen:NSMakeRect(c.x-24,c.y-24,48,48) in:r]; }
    NSRect one = NSMakeRect(mid[1] - 116, y - 46, 232, 92), up = NSMakeRect(mid[1] - 116, y - 50, 232, 47), low = NSOffsetRect(up, 0, 53);
    if (page == CG_JOYCON) [self close:ART_J1_RAIL in:one u:0.555 v:0.5 wide:0.355 spot:AT_HOLD room:r];
    else if (page == CG_PRO) [self close:ART_PRO_TOP in:one u:0.47 v:0.46 wide:0.42 spot:AT_HOLD room:r];
    else if (page == CG_XBOX) [self close:ART_XBOX_TOP in:one u:0.46 v:0.56 wide:0.34 spot:AT_HOLD room:r];
    else if (page == CG_SWITCH2) { [self close:ART_J2_RAIL in:up u:0.68 v:0.43 wide:0.60 spot:AT_HOLD room:r]; [self close:ART_PRO2_TOP in:low u:0.5 v:0.34 wide:0.56 spot:AT_HOLD room:r]; }
    else [self both:NSMakeRect(mid[1] - 116, y - 46, 232, 92) half:102 wide:0.17 room:r];
}
- (void)both:(NSRect)v half:(CGFloat)w wide:(double)wide room:(NSRect)r {   // PlayStation has no button of its own to connect: two on its front held together, each in a close-up
    NSRect a = NSMakeRect(v.origin.x, v.origin.y, w, v.size.height), b = NSMakeRect(NSMaxX(v) - w, v.origin.y, w, v.size.height); art_spot c = art_cuts[ART_SONY].at[AT_HOLD], h = art_cuts[ART_SONY].at[AT_HOME];
    [self close:ART_SONY in:a u:h.u v:h.v wide:wide spot:AT_HOME room:r]; [self close:ART_SONY in:b u:c.u v:c.v wide:wide spot:AT_HOLD room:r]; art_plus(NSMakePoint(NSMidX(v), NSMidY(v)), 6, GV_FIRST); [self.log addObject:@{@"kind": @"plus", @"points": @[@(mid_(v))]}];
}
static NSPoint mid_(NSRect r) { return NSMakePoint(NSMidX(r), NSMidY(r)); }
- (void)modes:(int)two {   // one player with both Joy-Con, or two with one each
    for (int m = 0; m < 2; m++) {
        NSRect r = NSMakeRect(GV_PAD + 287 * m, GV_LOW_TOP, 273, GV_END - GV_LOW_TOP); CGFloat x = NSMidX(r), y = r.origin.y; [self panel:r]; [self say:@(cg_modes[m][0]) x:x y:y + 23 at:NSTextAlignmentCenter look:GT_STRONG room:r.size.width - 24];
        if (!m) [self put:art_fit(two ? ART_J2_PAIR : ART_J1_PAIR, NSMakeRect(x - 100, y + 41, 200, 85)) in:r]; else for (int s = 0; s < 2; s++) [self put:art_fit((two ? ART_J2_L : ART_J1_L) + s, NSMakeRect(x - 122 + 126 * s, y + 43, 118, 80)) in:r];
        for (int l = 0; l < 2; l++) [self say:@(cg_modes[m][l + 1]) x:x y:y + 140 + 24 * l at:NSTextAlignmentCenter look:l ? GT_QUIET : GT_BODY room:r.size.width - 24];
    }
}
- (void)know {   // the other controllers: a cable instead, the next time, and what else there is
    NSRect r = NSMakeRect(GV_PAD, GV_LOW_TOP, GV_STEPS_W, GV_END - GV_LOW_TOP); const cg_row *w = cg_pages[g->page].rows; int more = w[2].name != NULL; CGFloat top = r.origin.y + (more ? 28 : 82); [self panel:r];
    for (int i = 0; i < 2; i++) {
        CGFloat x = r.origin.x + 24 + 280 * i; if (i) art_rule(NSMakeRect(x - 24, r.origin.y + 18, 1, more ? 100 : r.size.height - 36));
        if (!more) { NSPoint c = NSMakePoint(x + (i ? 9 : 14), r.origin.y + 43); if (i) art_bluetooth(c, 30, GV_FIRST); else art_icon(@"cable.connector", c, 24, GV_FIRST); [self seen:NSMakeRect(x, c.y - 16, 28, 32) in:r]; }
        [self say:@(w[i].name) x:x y:top at:NSTextAlignmentLeft look:GT_STRONG room:240]; NSArray<NSString *> *l = guide_lines(@(w[i].text), [self look:GT_BODY at:NSTextAlignmentLeft], 240); for (NSUInteger n = 0; n < l.count; n++) [self say:l[n] x:x y:top + 29 + 25 * n at:NSTextAlignmentLeft look:GT_BODY room:240];
    }
    if (more) { CGFloat y = r.origin.y + 157; art_rule(NSMakeRect(r.origin.x + 18, r.origin.y + 130, r.size.width - 36, 1)); NSRect n = [self say:@(w[2].name) x:r.origin.x + 24 y:y at:NSTextAlignmentLeft look:GT_STRONG room:0]; [self say:@(w[2].text) x:NSMaxX(n) + 14 y:y at:NSTextAlignmentLeft look:GT_BODY room:0]; }
}
static NSArray<NSString *> *guide_lines(NSString *s, NSDictionary *a, CGFloat wide) {   // words in lines no wider than that, each sentence on a line of its own
    NSMutableArray<NSString *> *l = [NSMutableArray new]; for (NSString *w in [s componentsSeparatedByString:@" "]) { NSString *t = l.count ? [NSString stringWithFormat:@"%@ %@", l.lastObject, w] : w; if (l.count && ![l.lastObject hasSuffix:@"."] && [t sizeWithAttributes:a].width <= wide) l[l.count - 1] = t; else [l addObject:w]; } return l;
}
// ---- The right side: the controller, large, and what its buttons do
- (void)menus:(NSRect)r kind:(pad_kind)k {   // in the menus one button chooses and one goes back
    CGFloat y = NSMaxY(r) - 27, x = r.origin.x + 20; art_rule(NSMakeRect(x, NSMaxY(r) - 53, r.size.width - 40, 1)); int yes = pad_kind_by_letters(k, self.letters) ? PG_B : PG_A; x = NSMaxX([self say:@"In menus" x:x y:y at:NSTextAlignmentLeft look:GT_QUIET room:0]) + 28;
    for (int i = 0; i < 2; i++) { int b = i ? yes ^ 1 : yes; NSImage *im = box_glyph(@(pad_glyph(k, 0, b)), BOX_LETTER, GV_FIRST); box_image(im, NSMakePoint(x + im.size.width / 2, y)); x = NSMaxX([self say:i ? @"Back" : @"Choose" x:x + im.size.width + 8 y:y at:NSTextAlignmentLeft look:GT_STRONG room:0]) + 30; }
}
- (void)jumps:(NSPoint)a and:(NSPoint)b r:(CGFloat)r {   // around the two that jump
    NSBezierPath *p = [NSBezierPath bezierPath]; CGFloat t = atan2(b.y - a.y, b.x - a.x) * 180 / M_PI; [p appendBezierPathWithArcWithCenter:a radius:r startAngle:t + 90 endAngle:t + 270]; [p appendBezierPathWithArcWithCenter:b radius:r startAngle:t + 270 endAngle:t + 450]; [p closePath]; art_edge(p, hq_color(0.04, 0.05, 0.06, 0.55), 4); art_edge(p, GV_FIRST, 1.5);
}
- (void)sideways:(NSRect)r kind:(pad_kind)k {
    int right = k == PAD_JOYCON_R || k == PAD_JOYCON2_R; art_put p = art_fit(art_of(k), NSMakeRect(r.origin.x + 20, GV_TOP + 128, 480, 174)); int real = [self put:p in:r]; CGFloat lo = r.origin.x + 14, hi = NSMaxX(r) - 14, up = 189, cap = 216, low = 472;
    // Above it: what SL, SR and + (or -) do, under each word the button's own sign, and a line down to it
    static const int spot[2][3] = {{AT_PAUSE, AT_L, AT_R}, {AT_L, AT_R, AT_PAUSE}}, pg[2][3] = {{PG_PLUS, PG_L, PG_R}, {PG_L, PG_R, PG_PLUS}}; CGFloat x[4], w[4];
    for (int i = 0; i < 3; i++) { x[i] = art_at(p, spot[right][i]).x; w[i] = fmax([self wide:guide_does(pg[right][i]) look:GT_STRONG], [self cap:[self capOf:pg[right][i] kind:k]].size.width); } art_spread(x, w, 3, 14, lo, hi);
    for (int i = 0; i < 3; i++) { NSString *s = guide_does(pg[right][i]); int at = spot[right][i]; [self word:s at:NSMakePoint(x[i], up)]; [self print:[self capOf:pg[right][i] kind:k] at:NSMakePoint(x[i], cap) does:s]; NSPoint c = art_at(p, at), from = NSMakePoint(x[i], cap + 18), l[2] = {guide_rim(c, art_r(p, at), from), from}; if (real) [self lead:l n:2 to:s from:at of:p]; }
    // Under it: the stick and the four buttons, two of which jump
    NSPoint t = art_at(p, AT_TOP), f = art_at(p, AT_LEFT); CGFloat around = art_r(p, AT_TOP) + 3.5; if (real) [self jumps:t and:f r:around]; NSString *s[4] = {@"Move", @"Jump", @(cg_does(PG_B, k, self.letters)), @(cg_does(PG_A, k, self.letters))}; static const int from[4] = {AT_STICK, AT_LEFT, AT_BOTTOM, AT_RIGHT};
    for (int i = 0; i < 4; i++) { x[i] = art_at(p, from[i]).x; w[i] = [self wide:s[i] look:GT_STRONG]; } art_spread(x + 1, w + 1, 3, 16, x[0] + w[0] / 2 + 16, hi);
    for (int i = 0; i < 4; i++) { [self word:s[i] at:NSMakePoint(x[i], low)]; NSPoint c = art_at(p, from[i]), to = NSMakePoint(x[i], low - 16), l[2] = {guide_rim(c, i == 1 ? around : art_r(p, from[i]), to), to}; if (real) [self lead:l n:2 to:s[i] from:from[i] of:p]; }
}
static NSString *guide_does(int b) { return b == PG_PLUS ? @"Pause" : b == PG_L ? @"Grab" : @"Shield"; }   // SL, SR and + of one Joy-Con
- (void)whole:(NSRect)r kind:(pad_kind)k {   // a controller for two hands; a pair of Joy-Con is one
    int pair = k == PAD_JOYCONS || k == PAD_JOYCONS2; art_put p = art_fit(art_of(k), NSMakeRect(r.origin.x + 20, GV_TOP + 118, 390, 230)); int real = [self put:p in:r]; CGFloat lo = r.origin.x + 14, hi = NSMaxX(r) - 14, up = 189, cap = 216, bar = 237;
    // Above it: the two shoulder buttons of each side, which stand one behind the other, so one line for both; Pause between them
    static const int pg[2][2] = {{PG_ZL, PG_L}, {PG_R, PG_ZR}}; CGFloat w[2][2], x[3], all[3]; const CGFloat gap = 12; NSString *pause = [self capOf:PG_PLUS kind:k];
    for (int s = 0; s < 2; s++) { for (int i = 0; i < 2; i++) w[s][i] = fmax([self wide:s == i ? @"Shield" : @"Grab" look:GT_STRONG], [self cap:[self capOf:pg[s][i] kind:k]].size.width); all[2 * s] = w[s][0] + gap + w[s][1]; x[2 * s] = art_at(p, s ? AT_R : AT_L).x; }
    CGFloat cw = fmax([self cap:pause].size.width / 2 - 12, 0); x[1] = art_at(p, AT_PAUSE).x; all[1] = fmax([self wide:@"Pause" look:GT_STRONG], [self cap:pause].size.width); if (pair) { x[0] -= 40; x[2] += 40; } art_spread(x, all, 3, 16, lo, hi);
    for (int s = 0; s < 2; s++) {
        CGFloat a = x[2 * s] - all[2 * s] / 2; NSPoint c[2] = {{a + w[s][0] / 2, cap}, {a + all[2 * s] - w[s][1] / 2, cap}}; int spot = s ? AT_R : AT_L;
        for (int i = 0; i < 2; i++) { NSString *does = s == i ? @"Shield" : @"Grab"; [self word:does at:NSMakePoint(c[i].x, up)]; [self print:[self capOf:pg[s][i] kind:k] at:c[i] does:does]; }
        NSPoint b = art_at(p, spot), on = NSMakePoint(fmin(fmax(b.x, c[0].x), c[1].x), bar), l[2] = {b, on}, l2[2] = {{c[0].x, bar}, {c[1].x, bar}}; if (real) [self lead:l n:2 to:@"Shield" from:spot of:p];
        if (!real) continue; NSBezierPath *u = [NSBezierPath bezierPath]; [u moveToPoint:NSMakePoint(l2[0].x, bar - 4)]; [u lineToPoint:l2[0]]; [u lineToPoint:l2[1]]; [u lineToPoint:NSMakePoint(l2[1].x, bar - 4)]; u.lineJoinStyle = NSLineJoinStyleRound; u.lineCapStyle = NSLineCapStyleRound; art_edge(u, GV_FIRST, 1.5); [self.log addObject:@{@"kind": @"both", @"points": @[@(l2[0]), @(l2[1])], @"spot": @(spot)}];
    }
    NSPoint m = art_at(p, AT_PAUSE), e = NSMakePoint(fmin(fmax(m.x, x[1] - cw), x[1] + cw), cap + 18), l[2] = {guide_rim(m, art_r(p, AT_PAUSE), e), e}; [self word:@"Pause" at:NSMakePoint(x[1], up)]; [self print:pause at:NSMakePoint(x[1], cap) does:@"Pause"]; if (real) [self lead:l n:2 to:@"Pause" from:AT_PAUSE of:p];
    // On the right: the four buttons, two of which jump, each on a level line to its word
    NSPoint t = art_at(p, AT_TOP), f = art_at(p, AT_LEFT), a = art_at(p, AT_RIGHT); CGFloat around = art_r(p, AT_TOP) + 3.5, col = fmin(NSMaxX(p.r) + 38, NSMaxX(r) - 92), step = pair ? 24 : 32; if (real) [self jumps:t and:f r:around]; NSString *s[3] = {@"Jump", @(cg_does(PG_A, k, self.letters)), @(cg_does(PG_B, k, self.letters))}; static const int from[3] = {AT_TOP, AT_RIGHT, AT_BOTTOM};
    for (int i = 0; i < 3; i++) { NSPoint c = art_at(p, from[i]); CGFloat y = a.y + step * (i - 1), rad = i ? art_r(p, from[i]) : around, dy = y - c.y; NSPoint q[2] = {{c.x + sqrt(fmax(rad * rad - dy * dy, 0)), y}, {col - 8, y}}; if (real) [self lead:q n:2 to:s[i] from:from[i] of:p]; [self say:s[i] x:col y:y at:NSTextAlignmentLeft look:GT_STRONG room:0]; }
    // The sticks: beside a pair of Joy-Con, under any other
    NSPoint ls = art_at(p, AT_STICK), rs = art_at(p, AT_RSTICK); CGFloat rl = art_r(p, AT_STICK), rr = art_r(p, AT_RSTICK);
    if (pair) {
        CGFloat to = NSMinX(p.r) - 22; NSPoint q[2] = {{ls.x - rl, ls.y}, {to + 8, ls.y}}, z[2] = {{rs.x + rr, rs.y}, {col - 8, rs.y}}; if (real) [self lead:q n:2 to:@"Move" from:AT_STICK of:p]; [self say:@"Move" x:to y:ls.y at:NSTextAlignmentRight look:GT_STRONG room:0]; if (real) [self lead:z n:2 to:@"Smash attack" from:AT_RSTICK of:p]; [self say:@"Smash attack" x:col y:rs.y at:NSTextAlignmentLeft look:GT_STRONG room:0];
    } else {
        CGFloat y = NSMaxY(p.r) + 20; NSPoint q[2] = {{ls.x, ls.y + rl}, {ls.x, y - 15}}, z[2] = {{rs.x, rs.y + rr}, {rs.x, y - 15}}; if (real) [self lead:q n:2 to:@"Move" from:AT_STICK of:p]; [self word:@"Move" at:NSMakePoint(ls.x, y)]; if (real) [self lead:z n:2 to:@"Smash attack" from:AT_RSTICK of:p]; [self word:@"Smash attack" at:NSMakePoint(rs.x, y)];
    }
}
- (void)hero {
    NSRect r = NSMakeRect(GV_HERO_X, GV_TOP, GV_HERO_W, GV_END - GV_TOP); pad_kind k = self.shown; [self panel:r]; [self say:[self heading:k] x:r.origin.x + 20 y:GV_TOP + 30 at:NSTextAlignmentLeft look:GT_HEAD room:r.size.width - 40];
    if (pad_kind_sideways(k)) [self sideways:r kind:k]; else [self whole:r kind:k]; [self menus:r kind:k];
}
// ---- The first page
- (void)picture:(pad_kind)k in:(NSRect)w {   // one controller in its seat, as it is held; one of an unknown make is a plain sign
    int n = art_of(k); if (n >= 0) { [self put:art_fit(n, w) in:w]; return; }
    NSImage *i = box_symbol(@"gamecontroller.fill", w.size.height * 0.60, GV_SECOND); NSPoint o = mid_(w); box_image(i, o); [self seen:NSMakeRect(o.x - i.size.width / 2, o.y - i.size.height / 2, i.size.width, i.size.height) in:w];
}
// Everyone there is: four places, or eight narrower ones. A free place has only its number, none when every controller is player 1; who waits has no number yet. The one used last has a border of its player's color
- (void)seats {
    int at[CG_PLAYERS], n = cg_places(g, at), wide = n == 4;
    for (int c = 0; c < n; c++) {
        NSRect r = [self seat:c of:n]; CGFloat x = r.origin.x, y = r.origin.y, w = r.size.width, m = NSMidX(r); int free_ = at[c] < 0; cg_seat s = free_ ? (cg_seat){0} : g->seats[at[c]]; int last = !free_ && s.player && s.who == g->used, waits = !free_ && !s.player;
        [self.log addObject:@{@"kind": @"seat", @"ink": @(r), @"player": @(free_ ? -1 : s.player), @"used": @(last)}];
        if (free_) { box_fill(r, 16, GV_EMPTY); if (!g->merged) [self say:[NSString stringWithFormat:@"P%d", c + 1] x:m y:NSMidY(r) at:NSTextAlignmentCenter look:GT_QUIET room:0]; continue; }
        art_plate(r, 16, GV_SEAT); if (last) art_edge(art_rr(NSInsetRect(r, 0.75, 0.75), 15.25), guide_player(s.player), 1.5); if (!waits) { [guide_player(s.player) setFill]; NSRectFill(NSMakeRect(m - 18, y, 36, 3)); }
        // Its number, or Join, on a dark plate
        NSString *num = waits ? @(cg_join_word) : [NSString stringWithFormat:@"P%d", s.player]; NSDictionary *a = box_attr(wide ? 22 : BOX_SMALL, waits ? NSFontWeightSemibold : NSFontWeightBold, waits ? GV_SECOND : NSColor.whiteColor, NSTextAlignmentLeft, 0); NSSize z = [num sizeWithAttributes:a]; CGFloat pw = wide || waits ? 54 : 48;
        NSRect pill = wide ? NSMakeRect(x + 14, y + 14, pw, 34) : NSMakeRect(m - pw / 2, y + 7, pw, 29); box_fill(pill, pill.size.height / 2, GV_SURFACE); NSPoint o = NSMakePoint(NSMidX(pill) - z.width / 2, NSMidY(pill) - z.height / 2); [num drawAtPoint:o withAttributes:a]; [self note:@"chip" text:num ink:NSMakeRect(o.x, o.y, z.width, z.height) room:pill size:[a[NSFontAttributeName] pointSize]];
        [self picture:s.kind in:wide ? pad_kind_sideways(s.kind) ? NSMakeRect(x + 78, y + 8, 162, 88) : NSMakeRect(x + 70, y + 8, 178, 88) : NSMakeRect(x + 8, y + 39, 114, waits ? 35 : 57)];
        if (wide) [self say:waits ? @(cg_wait_words[0][0]) : @(cg_name(s.kind)) x:x + 159 y:y + 112 at:NSTextAlignmentCenter look:waits ? GT_BODY : GT_NAME room:178];
        else if (waits) for (int l = 0; l < 2; l++) [self say:@(cg_wait_words[1][l]) x:m y:y + 89 + 24 * l at:NSTextAlignmentCenter look:GT_BODY room:w - 12]; else [self say:@(cg_name(s.kind)) x:m y:y + 113 at:NSTextAlignmentCenter look:GT_STRONG room:w - 8];
    }
}
- (void)way:(int)n in:(NSRect)panel {   // one column: its kind, the whole controller, the edge with the button that connects it, and what to do
    static const int front[CG_WAYS] = {ART_J1_PAIR, ART_PRO, ART_XBOX, ART_SONY, ART_J2_PAIR, ART_PRO2}, edge[CG_WAYS] = {ART_J1_RAIL, ART_PRO_TOP, ART_XBOX_TOP, -1, ART_J2_RAIL, ART_PRO2_TOP}; CGFloat x = gv_column[n]; NSString *name = @(cg_ways[n].name);
    NSRect r = [self say:name x:x y:324 at:NSTextAlignmentCenter look:GT_STRONG room:130]; if (cg_way_there(g, n)) { NSPoint c = NSMakePoint(NSMaxX(r) + 15, 324); art_icon(@"checkmark", c, 15, NSColor.whiteColor); [self seen:NSMakeRect(c.x - 9, c.y - 9, 18, 18) in:panel]; [self.log addObject:@{@"kind": @"there", @"text": name}]; }
    [self put:art_fit(front[n], NSMakeRect(x - 73, 340, 146, 60)) in:panel]; NSRect v = NSMakeRect(x - 81, 406, 162, 54);
    if (edge[n] < 0) [self both:v half:70 wide:0.17 room:panel]; else { art_put p = art_fit(edge[n], v); if ([self put:p in:panel]) [self ring:AT_HOLD of:p]; }
    for (int i = 0; i < 2; i++) [self say:@(i ? cg_ways[n].where : cg_ways[n].act) x:x y:476 + 24 * i at:NSTextAlignmentCenter look:i ? GT_BODY : GT_STRONG room:176];
}
- (void)third {   // on the right of the title: new places for everyone, over a running game, or that a cable needs none of this
    const CGFloat y = GV_TITLE + 28, x = GV_W - GV_PAD; NSImage *i = cg_can_again(g) ? [self topButton] : nil; if (!i) { [self say:@(cg_usb_words) x:x y:y at:NSTextAlignmentRight look:GT_QUIET room:0]; return; }
    NSRect w = [self say:@(cg_again_word) x:x y:y at:NSTextAlignmentRight look:GT_STRONG room:0]; NSPoint c = NSMakePoint(w.origin.x - 10 - i.size.width / 2, y); box_image(i, c); [self.log addObject:@{@"kind": @"third", @"ink": @(NSMakeRect(c.x - i.size.width / 2, c.y - i.size.height / 2, i.size.width, i.size.height))}];
}
- (NSImage *)topButton { pad_kind k = self.lead; return k == PAD_KEYBOARD ? nil : box_button(g->hand == PAD_KEYBOARD ? @[@"", @"", @(pad_glyph(k, self.letters, PG_X))] : self.symbols, BOX_X, BOX_LETTER, GV_FIRST); }
- (void)start {
    [self seats];
    for (int own = 0; own < 2; own++) {   // the Mac's Bluetooth settings, and by itself
        NSRect p = own ? NSMakeRect(GV_RIGHT_X, GV_WAYS_TOP, GV_RIGHT_W, GV_END - GV_WAYS_TOP) : NSMakeRect(GV_PAD, GV_WAYS_TOP, GV_LEFT_W, GV_END - GV_WAYS_TOP); [self panel:p]; [self say:@(cg_group[own]) x:p.origin.x + 18 y:294 at:NSTextAlignmentLeft look:GT_QUIET room:0];
        for (int i = own ? CG_BY_SETTINGS : 0; i < (own ? CG_WAYS : CG_BY_SETTINGS); i++) [self way:i in:p];
        art_rule(NSMakeRect(p.origin.x + 18, GV_END - GV_BAR, p.size.width - 36, 1)); [self say:@(cg_finish[own]) x:NSMidX(p) y:GV_END - GV_BAR / 2.0 at:NSTextAlignmentCenter look:GT_BODY room:p.size.width - 36];
    }
}
// ---- The card
- (void)drawRect:(NSRect)dirty {
    (void)dirty; if (!g) return;
    [self.log removeAllObjects]; int first = g->page == CG_START; pad_kind k = self.lead; [NSGraphicsContext saveGraphicsState]; NSAffineTransform *t = [NSAffineTransform transform]; [t scaleBy:self.k]; [t concat]; box_fill(NSMakeRect(0, 0, GV_W, GV_H), 28, GV_SURFACE);
    // The tabs, between the buttons that turn the page
    for (int i = 0; i < CG_PAGES; i++) {
        NSRect r = [self place:i]; int on = i == g->page; if (on) box_fill(r, 19, NSColor.whiteColor); NSMutableDictionary *a = [[self look:GT_STRONG at:NSTextAlignmentLeft] mutableCopy]; a[NSForegroundColorAttributeName] = on ? GV_SURFACE : GV_THIRD; [self say:@(cg_pages[i].tab) x:gv_tab[i] y:GV_TAB_Y at:NSTextAlignmentCenter look:GT_STRONG with:a room:r.size.width];
    }
    for (int e = 0; e < 2; e++) { NSRect r = [self place:e ? GV_NEXT : GV_BACK]; [self turner:e ? PG_R : PG_L x:NSMidX(r) mid:GV_TAB_Y centered:1]; }
    // The title, what there is to add to it, and that a cable needs none of this
    NSString *title = self.title, *note = self.note; NSDictionary *big = box_attr(40, NSFontWeightBold, GV_FIRST, NSTextAlignmentLeft, 0); NSSize z = [title sizeWithAttributes:big]; NSRect tr = NSMakeRect(GV_PAD, GV_TITLE + 24 - z.height / 2, ceil(z.width), ceil(z.height)); [title drawAtPoint:tr.origin withAttributes:big]; [self note:@"title" text:title ink:tr room:tr size:40];
    if (note.length) [self say:note x:NSMaxX(tr) + 20 y:GV_TITLE + 28 at:NSTextAlignmentLeft look:GT_BODY room:0]; [self third];
    if (first) [self start]; else { [self steps]; if (g->page == CG_JOYCON || g->page == CG_SWITCH2) [self modes:g->page == CG_SWITCH2]; else [self know]; [self hero]; }
    // The foot. One or the other, tapped: nothing like the two that are held together to join or part two Joy-Con
    CGFloat y = GV_FOOT + GV_FOOT_H / 2.0, at = GV_PAD; if (g->air) { NSImage *i = box_symbol(@"exclamationmark.triangle.fill", 22, ART_AMBER); box_image(i, NSMakePoint(at + i.size.width / 2, y)); [self say:@(cg_no_air[g->air - 1]) x:at + i.size.width + 10 y:y at:NSTextAlignmentLeft look:GT_STRONG room:0]; }
    else if (k == PAD_KEYBOARD) [self say:@(cg_foot_none) x:at y:y at:NSTextAlignmentLeft look:GT_QUIET room:0];
    else for (id s in @[@"Tap", @(PG_L), @"or", @(PG_R), @(cg_foot[first])]) at = ([s isKindOfClass:NSNumber.class] ? at + [self turner:[s intValue] x:at mid:y centered:0] : NSMaxX([self say:s x:at y:y at:NSTextAlignmentLeft look:GT_QUIET room:0])) + 9;
    NSRect play=[self place:GV_PLAY]; box_fill(play,27,NSColor.whiteColor);
    NSDictionary *pl=box_attr(24,NSFontWeightSemibold,GV_SURFACE,NSTextAlignmentLeft,0);
    NSString *say=@"Start Playing"; NSSize sz=[say sizeWithAttributes:pl];
    NSImage *yes=k==PAD_KEYBOARD?nil:box_glyph(@(pad_glyph(k,0,CG_CLOSE(k)==DM_BTN_MINUS?PG_MINUS:PG_PLUS)),BOX_LETTER,GV_SURFACE);
    CGFloat x=NSMidX(play)-(sz.width+(yes?yes.size.width+16:0))/2;
    if(yes) { box_image(yes,NSMakePoint(x+yes.size.width/2,y)); x+=yes.size.width+16; }
    [say drawAtPoint:NSMakePoint(x,y-sz.height/2) withAttributes:pl];
    [self.log addObject:@{@"kind":@"play",@"text":say,@"buttons":@(yes!=nil),@"ink":@(NSMakeRect(x,y-sz.height/2,sz.width,sz.height))}];
    [NSGraphicsContext restoreGraphicsState];
}
@end
// Over bounds; g stays the caller's and is drawn as it is. pick: a click on itemAt's item
static BoxScrim *guide_view(NSRect bounds, const ctrl_guide *g, NSArray *symbols, int letters, void (^pick)(int)) {
    GuideCard *c = [[GuideCard alloc] initWithFrame:NSZeroRect]; c->g = g; c.symbols = symbols; c.letters = letters; c.picked = pick;
    c.accessibilityElement = YES; c.accessibilityRole = NSAccessibilityGroupRole; c.accessibilityLabel = @"Controller guide";   // what it says is in its children
    BoxScrim *v = box_scrim(bounds, c, @"Controller guide"); GuideBackdrop *b = [[GuideBackdrop alloc] initWithFrame:v.bounds]; b.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable; [v addSubview:b positioned:NSWindowBelow relativeTo:c]; return v;
}
