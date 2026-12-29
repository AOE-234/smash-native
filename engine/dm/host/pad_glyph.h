// What is printed on a controller's buttons, and which controller was used last, so every box over the game (the controller guide, the on-screen keyboard, the dialogs, the quit prompt) names the button
// the player has under the thumb. Pure, so tests/t_ctrl_guide.c checks every kind of controller without one; front_mac.m finds the kind and osk_view_mac.h draws the pictures.
// Smash goes by a button's place: the right one is A (choose), the bottom one B (back), the top one X, the left one Y (pad_apple.h dm_pad_face). On an Xbox controller those read B, A, Y, X, on a
// PlayStation one circle, cross, triangle, square. One Joy-Con held sideways has no letter that reads right, and a pad of an unknown make may have any: those show the place itself.
// DM_PAD_LETTERS=1 (dm_input.h) goes by an Xbox pad's letters instead, so there the picture for A is the button printed A.
// What a controller is and what its buttons are called are two things: one GameController lists without saying what it is (MFi and the like) is PAD_GENERIC, whose buttons are called as an Xbox pad's, the
// most common letters, but which nothing takes for an Xbox controller. PAD_OTHER is a pad of an unknown make read from its own reports.
#pragma once
#include <stdint.h>
#include <string.h>
#include <strings.h>
#include "dm_input.h"

typedef enum { PAD_PRO, PAD_JOYCONS, PAD_JOYCON_L, PAD_JOYCON_R, PAD_PRO2, PAD_JOYCONS2, PAD_JOYCON2_L, PAD_JOYCON2_R, PAD_XBOX, PAD_PLAYSTATION, PAD_X360, PAD_PS4, PAD_PS3, PAD_GENERIC, PAD_OTHER, PAD_KEYBOARD, PAD_KINDS } pad_kind;
enum { PG_A, PG_B, PG_X, PG_Y, PG_L, PG_R, PG_PLUS, PG_MINUS, PG_LS, PG_RS, PG_ZL, PG_ZR, PG_N };   // PG_LS, PG_RS: the sticks pressed in

static inline int pad_kind_sideways(pad_kind k) { return k == PAD_JOYCON_L || k == PAD_JOYCON_R || k == PAD_JOYCON2_L || k == PAD_JOYCON2_R; }
// The older Xbox and PlayStation controllers are their make's in everything but what is printed on the two buttons in the middle
static inline pad_kind pad_kind_make(pad_kind k) { return k == PAD_X360 ? PAD_XBOX : k == PAD_PS4 || k == PAD_PS3 ? PAD_PLAYSTATION : k; }
static inline const char *pad_middle(pad_kind k, int b) {   // those two on them: '=' and the word. NULL: any other button or controller
    if (b != PG_PLUS && b != PG_MINUS) return NULL;
    return k == PAD_X360 ? (b == PG_PLUS ? "=Start" : "=Back") : k == PAD_PS4 ? (b == PG_PLUS ? "=Options" : "=Share") : k == PAD_PS3 ? (b == PG_PLUS ? "=Start" : "=Select") : NULL;
}
static inline int pad_kind_by_letters(pad_kind k, int letters) { k = pad_kind_make(k); return letters && (k == PAD_XBOX || k == PAD_PLAYSTATION || k == PAD_GENERIC || k == PAD_OTHER); }   // dm_pad_letters() has a say in these
// The button at the place Smash reads as b, as printed: a symbol of macOS's, or a word to be drawn as a key when it starts with '='. "": this controller has no such button
static inline const char *pad_glyph(pad_kind k, int letters, int b) {
    static const char *const nintendo[PG_N] = {"a.circle", "b.circle", "x.circle", "y.circle", "l.button.roundedbottom.horizontal", "r.button.roundedbottom.horizontal", "plus.circle", "minus.circle",
        "l.joystick.press.down", "r.joystick.press.down", "zl.button.roundedtop.horizontal", "zr.button.roundedtop.horizontal"};
    static const char *const xbox[PG_N] = {"b.circle", "a.circle", "y.circle", "x.circle", "lb.button.roundedbottom.horizontal", "rb.button.roundedbottom.horizontal", "line.3.horizontal.circle", "rectangle.on.rectangle.circle",
        "l.joystick.press.down", "r.joystick.press.down", "lt.button.roundedtop.horizontal", "rt.button.roundedtop.horizontal"};
    static const char *const sony[PG_N] = {"circle.circle", "xmark.circle", "triangle.circle", "square.circle", "l1.button.roundedbottom.horizontal", "r1.button.roundedbottom.horizontal", "=Options", "=Create",
        "l.joystick.press.down", "r.joystick.press.down", "l2.button.roundedtop.horizontal", "r2.button.roundedtop.horizontal"};
    static const char *const place[PG_N] = {"circle.grid.cross.right.filled", "circle.grid.cross.down.filled", "circle.grid.cross.up.filled", "circle.grid.cross.left.filled", "=L", "=R", "=Start", "=Select",
        "l.joystick.press.down", "r.joystick.press.down", "=ZL", "=ZR"};
    static const char *const keys[PG_N] = {"=Return", "=Esc", "delete.left", "space", "arrow.left", "arrow.right", "=Return", "=Esc", "shift", "", "", ""};   // in a box; pad_play_glyph has the keys of the game itself
    if (b < 0 || b >= PG_N) return "";
    if (pad_middle(k, b)) return pad_middle(k, b);
    k = pad_kind_make(k);
    if (pad_kind_by_letters(k, letters) && b <= PG_Y) b ^= 1;   // A and B, X and Y trade places
    if (pad_kind_sideways(k)) {
        int left = k == PAD_JOYCON_L || k == PAD_JOYCON2_L;
        return b == PG_L ? "=SL" : b == PG_R ? "=SR" : b == PG_LS ? "=Stick" : b == PG_PLUS ? (left ? "" : "plus.circle") : b == PG_MINUS ? (left ? "minus.circle" : "") : b <= PG_Y ? place[b] : "";
    }
    return k == PAD_XBOX || k == PAD_GENERIC ? xbox[b] : k == PAD_PLAYSTATION ? sony[b] : k == PAD_OTHER ? place[b] : k == PAD_KEYBOARD ? keys[b] : nintendo[b];
}
// The same while Smash is played: the keyboard's keys are letters then (front_mac.m's key map)
static inline const char *pad_play_glyph(pad_kind k, int letters, int b) {
    static const char *const keys[PG_N] = {"=J", "=K", "=U", "=I", "=Q", "=E", "=Return", "=Tab", "=F", "=G", "=Z", "=C"};
    return k == PAD_KEYBOARD && b >= 0 && b < PG_N ? keys[b] : pad_glyph(k, letters, b);
}
// The same buttons in words, to be read aloud: "A", "Circle", "ZL", "Menu". One Joy-Con held sideways has its own names for the four on its face (ctrl_guide.h cg_sideways_face)
static inline const char *pad_spoken(pad_kind k, int letters, int b) {
    static const char *const nintendo[PG_N] = {"A", "B", "X", "Y", "L", "R", "Plus", "Minus", "the left stick", "the right stick", "ZL", "ZR"};
    static const char *const xbox[PG_N] = {"B", "A", "Y", "X", "LB", "RB", "Menu", "View", "the left stick", "the right stick", "LT", "RT"};
    static const char *const sony[PG_N] = {"Circle", "Cross", "Triangle", "Square", "L1", "R1", "Options", "Create", "the left stick", "the right stick", "L2", "R2"};
    static const char *const place[PG_N] = {"the right button", "the bottom button", "the top button", "the left button", "L", "R", "Start", "Select", "the left stick", "the right stick", "ZL", "ZR"};
    static const char *const keys[PG_N] = {"Return", "Escape", "Delete", "Space", "the left arrow key", "the right arrow key", "Return", "Escape", "Shift", "", "", ""};
    if (b < 0 || b >= PG_N) return "";
    if (pad_middle(k, b)) return pad_middle(k, b) + 1;
    k = pad_kind_make(k);
    if (pad_kind_by_letters(k, letters) && b <= PG_Y) b ^= 1;
    if (pad_kind_sideways(k)) return b == PG_L ? "SL" : b == PG_R ? "SR" : b == PG_PLUS || b == PG_MINUS ? (k == PAD_JOYCON_L || k == PAD_JOYCON2_L ? "Minus" : "Plus") : b == PG_LS ? "the stick" : b <= PG_Y ? place[b] : "";
    return k == PAD_XBOX || k == PAD_GENERIC ? xbox[b] : k == PAD_PLAYSTATION ? sony[b] : k == PAD_OTHER ? place[b] : k == PAD_KEYBOARD ? keys[b] : nintendo[b];
}
// Whether the printed X sits where Smash reads Y (and the printed Y, or the triangle, where it reads X): the on-screen keyboard's X deletes and its Y types a space, by what is printed (swkbd_osk.h osk_labels)
static inline int pad_swaps_xy(pad_kind k, int letters) { k = pad_kind_make(k); return (k == PAD_XBOX || k == PAD_GENERIC || k == PAD_PLAYSTATION) && !letters; }
static inline const char *pad_kind_name(pad_kind k) {
    static const char *const name[PAD_KINDS] = {"Switch Pro Controller", "Joy-Con", "Left Joy-Con", "Right Joy-Con", "Switch 2 Pro Controller", "Joy-Con 2", "Left Joy-Con 2", "Right Joy-Con 2", "Xbox controller", "PlayStation controller", "Xbox controller", "PlayStation controller", "PlayStation controller", "Controller", "Controller", "Keyboard"};
    return k >= 0 && k < PAD_KINDS ? name[k] : "Controller";
}

static inline int pad_name_has(const char *name, const char *part) { size_t n = strlen(part); for (; name && *name; name++) if (!strncasecmp(name, part, n)) return 1; return 0; }
// A controller of GameController's, by its product category. One it does not know better is PAD_GENERIC, never an Xbox controller
static inline pad_kind pad_kind_of_category(const char *category) {
    if (pad_name_has(category, "Joy-Con (L/R)")) return PAD_JOYCONS;
    if (pad_name_has(category, "Joy-Con (L)")) return PAD_JOYCON_L;
    if (pad_name_has(category, "Joy-Con (R)")) return PAD_JOYCON_R;
    if (pad_name_has(category, "Joy-Con")) return PAD_JOYCONS;
    if (pad_name_has(category, "Switch Pro")) return PAD_PRO;
    if (pad_name_has(category, "DualShock")) return PAD_PS4;   // GameController knows no older one
    return pad_name_has(category, "DualSense") || pad_name_has(category, "PlayStation") ? PAD_PLAYSTATION : pad_name_has(category, "Xbox") ? PAD_XBOX : PAD_GENERIC;
}
// A pad read from its USB or Bluetooth reports. nintendo: it speaks Nintendo's protocol or has the Switch's own order of buttons (pad_hid.h)
static inline pad_kind pad_kind_of_usb(int vid, const char *name, int nintendo) {
    if (nintendo || vid == 0x057e) return PAD_PRO;
    if (pad_name_has(name, "box 360")) return PAD_X360;
    if (vid == 0x045e || pad_name_has(name, "xbox") || pad_name_has(name, "x-box")) return PAD_XBOX;
    if (pad_name_has(name, "PS4") || pad_name_has(name, "dualshock 4")) return PAD_PS4;
    if (pad_name_has(name, "PS3") || pad_name_has(name, "dualshock 3")) return PAD_PS3;
    if (vid == 0x054c || pad_name_has(name, "playstation") || pad_name_has(name, "dualshock") || pad_name_has(name, "dualsense") || pad_name_has(name, "PS5")) return PAD_PLAYSTATION;
    return pad_name_has(name, "switch") || pad_name_has(name, "joy-con") ? PAD_PRO : PAD_OTHER;
}
// A device as macOS lists it, by the entry it has for as long as it is connected (front_mac.m pad_devs); kind: PAD_KINDS for one that is not known to be a controller
typedef struct { uint64_t id; pad_kind kind; } pad_dev;
static inline pad_kind pad_dev_kind(int vid, int pid, const char *name) { return vid == 0x057e && pid == 0x2006 ? PAD_JOYCON_L : vid == 0x057e && pid == 0x2007 ? PAD_JOYCON_R : pad_kind_of_usb(vid, name, 0); }
// Whether a controller of GameController's may be that device: of the same make, or one of the two does not say what it is
static inline int pad_dev_may_be(pad_kind dev, pad_kind k) {
    if (dev == PAD_KINDS) return 0;
    dev = pad_kind_make(dev); k = pad_kind_make(k);
    int joycon = dev == PAD_JOYCON_L || dev == PAD_JOYCON_R;
    return dev == PAD_OTHER || k == PAD_GENERIC || dev == k || (joycon && k == PAD_JOYCONS);
}

// ---- The controller used last: the one with the newest press. A button that stays down, or a stick lying against something, takes the pictures from nobody
typedef struct { const void *last; struct { const void *who; uint64_t was, edges; uint32_t n; } seen[24]; int next; } pad_last;   // was: its buttons at its last report; n: how often one of them went down
// who's buttons as they are now, on every report of it; 1 when a button of it has just gone down, which makes it the last one used
static inline int pad_last_press(pad_last *l, const void *who, uint64_t buttons) {
    int n = (int)(sizeof l->seen / sizeof l->seen[0]), i = 0; if (!who) return 0;
    while (i < n && l->seen[i].who != who) i++;
    if (i == n) { i = l->next; l->next = (i + 1) % n; l->seen[i].who = who; l->seen[i].edges = l->seen[i].was = 0; l->seen[i].n = 0; }
    l->seen[i].edges |= buttons & ~l->seen[i].was;
    int fresh = (buttons & ~l->seen[i].was) != 0; l->seen[i].was = buttons;
    if (fresh) { l->last = who; l->seen[i].n++; }
    return fresh;
}
// How often a button of who's has gone down so far, and what it holds now
static inline uint32_t pad_last_count(const pad_last *l, const void *who, uint64_t *held) {
    for (size_t i = 0; i < sizeof l->seen / sizeof l->seen[0]; i++) if (who && l->seen[i].who == who) { *held = l->seen[i].was; return l->seen[i].n; }
    *held = 0; return 0;
}

static inline uint64_t pad_last_edges(pad_last *l, const void *who) {
    for (size_t i = 0; i < sizeof l->seen / sizeof l->seen[0]; i++) if (l->seen[i].who == who) {
        uint64_t edges = l->seen[i].edges; l->seen[i].edges = 0; return edges;
    }
    return 0;
}
