// A physical controller's buttons, sticks and player lights, shared by the Mac front end (front_mac.m) and the iOS gamepad (DmGamepad.m). GameController names most pads' face
// buttons by position, as on an Xbox pad (buttonA bottom, buttonB right, buttonX left, buttonY top), but a Nintendo pad's by their printed labels (buttonA is the right
// button, marked A): a Switch Pro Controller (or a pad that presents itself as one) and Joy-Con (productCategory "Nintendo Switch Joy-Con (L)", "(R)", "(L/R)").
// The Switch's layout is right A, bottom B, top X, left Y, so a Nintendo pad maps name for name and any other pad by position, or name for name too with DM_PAD_LETTERS (dm_input.h). Checked with a Pro Controller on the Mac
// and on iOS (PR #650). Open: a single Joy-Con held sideways is matched too and has not been tried; if GameController keeps its labels there instead of turning them
// with the controller, its face buttons come out a quarter turn off.
#pragma once
#import <GameController/GameController.h>
#include <stdint.h>
#include "dm_input.h"
#include "trigger_hyst.h"

static inline int dm_pad_labelled(GCController *c) {
    NSString *k = c.productCategory;
    return [k isEqualToString:@"Switch Pro Controller"] || [k containsString:@"Joy-Con"];
}
// DM_BTN_A / B / X / Y of the pad's pressed face buttons
static inline uint64_t dm_pad_face(GCExtendedGamepad *g) {
    GCControllerButtonInput *a = g.buttonA, *b = g.buttonB, *x = g.buttonX, *y = g.buttonY;
    // by position: right A, bottom B, top X, left Y; with DM_PAD_LETTERS, by the letters GameController names them by, as an Xbox pad's (dm_input.h)
    if (!dm_pad_labelled(g.controller) && !dm_pad_letters()) { GCControllerButtonInput *t = a; a = b; b = t; t = x; x = y; y = t; }
    return (a.isPressed ? DM_BTN_A : 0) | (b.isPressed ? DM_BTN_B : 0) | (x.isPressed ? DM_BTN_X : 0) | (y.isPressed ? DM_BTN_Y : 0);
}
// Every button of the pad as the Switch's. prev: what this returned for the report before (0 at first), for the triggers: pressed from 25 % of the way, let go below 18 % (trigger_hyst.h), so a finger resting near
// one point does not flicker Smash's shield. (Some pads' triggers rest above 0, an Xbox pad's at about 0.06 with isPressed true, so isPressed is not asked: PR #2504)
static inline uint64_t dm_pad_trigger_bits(float left, float right, uint64_t prev) {
    return (dm_trigger_digital(left, (prev & DM_BTN_ZL) != 0) ? DM_BTN_ZL : 0) | (dm_trigger_digital(right, (prev & DM_BTN_ZR) != 0) ? DM_BTN_ZR : 0);
}
static inline uint64_t dm_pad_buttons(GCExtendedGamepad *g, uint64_t prev) {
    uint64_t m = dm_pad_face(g) | dm_pad_trigger_bits(g.leftTrigger.value, g.rightTrigger.value, prev);
    #define K(btn, bit) if (btn.isPressed) m |= bit
    K(g.leftShoulder, DM_BTN_L); K(g.rightShoulder, DM_BTN_R);
    K(g.buttonMenu, DM_BTN_PLUS); K(g.buttonOptions, DM_BTN_MINUS); K(g.leftThumbstickButton, DM_BTN_LS); K(g.rightThumbstickButton, DM_BTN_RS);   // nil on pads without them: not pressed
    K(g.dpad.left, DM_BTN_LEFT); K(g.dpad.up, DM_BTN_UP); K(g.dpad.right, DM_BTN_RIGHT); K(g.dpad.down, DM_BTN_DOWN);
    #undef K
    return m;
}
// The same of one of the input states GameController keeps in order for a queue of its own (GCDevicePhysicalInput, pad_gc_mac.h). labelled: dm_pad_labelled of its controller, asked once.
// home: whether its Home button is down. axes: left x, y, right x, y as GameController has them (-1..1)
API_AVAILABLE(macos(14.0), ios(17.0))
static inline uint64_t dm_pad_state_buttons(id<GCDevicePhysicalInputState> s, int labelled, uint64_t prev, int *home, float axes[4]) {
    GCPhysicalInputElementCollection<GCInputButtonName, id<GCButtonElement>> *b = s.buttons; GCPhysicalInputElementCollection<GCInputDirectionPadName, id<GCDirectionPadElement>> *d = s.dpads;
    #define DOWN(name) (b[name].pressedInput.isPressed)
    const int place = !labelled && !dm_pad_letters();   // as dm_pad_face
    uint64_t m = dm_pad_trigger_bits(b[GCInputLeftTrigger].pressedInput.value, b[GCInputRightTrigger].pressedInput.value, prev);
    if (DOWN(GCInputButtonA)) m |= place ? DM_BTN_B : DM_BTN_A;
    if (DOWN(GCInputButtonB)) m |= place ? DM_BTN_A : DM_BTN_B;
    if (DOWN(GCInputButtonX)) m |= place ? DM_BTN_Y : DM_BTN_X;
    if (DOWN(GCInputButtonY)) m |= place ? DM_BTN_X : DM_BTN_Y;
    if (DOWN(GCInputLeftShoulder)) m |= DM_BTN_L;
    if (DOWN(GCInputRightShoulder)) m |= DM_BTN_R;
    if (DOWN(GCInputButtonMenu)) m |= DM_BTN_PLUS;
    if (DOWN(GCInputButtonOptions)) m |= DM_BTN_MINUS;
    if (DOWN(GCInputLeftThumbstickButton)) m |= DM_BTN_LS;
    if (DOWN(GCInputRightThumbstickButton)) m |= DM_BTN_RS;
    *home = DOWN(GCInputButtonHome);
    #undef DOWN
    id<GCDirectionPadElement> pad = d[GCInputDirectionPad], left = d[GCInputLeftThumbstick], right = d[GCInputRightThumbstick];
    m |= (pad.left.isPressed ? DM_BTN_LEFT : 0) | (pad.up.isPressed ? DM_BTN_UP : 0) | (pad.right.isPressed ? DM_BTN_RIGHT : 0) | (pad.down.isPressed ? DM_BTN_DOWN : 0);
    axes[0] = left.xAxis.value; axes[1] = left.yAxis.value; axes[2] = right.xAxis.value; axes[3] = right.yAxis.value;
    return m;
}
// Player lights for player p (0-based). GameController's playerIndex (a Switch Pro Controller's LEDs, a DualSense's) has only players 1-4; a PlayStation pad's light bar has a colour for each of the eight: the
// console's own four, then orange, cyan, white and yellow. A free controller (p < 0) clears the index and dims the bar. Returns whether a light shows the player. The last app to set a
// controller's index wins: one that remaps controllers can set its own over this
static inline int dm_pad_light_color(int p, float rgb[3]) {
    static const float bar[8][3] = {{0, 0.1f, 1}, {1, 0, 0}, {0, 1, 0}, {1, 0, 0.6f}, {1, 0.3f, 0}, {0, 0.8f, 0.8f}, {1, 1, 1}, {1, 0.85f, 0}}, none[3] = {0.05f, 0.05f, 0.1f};
    for (int i = 0; i < 3; i++) rgb[i] = p >= 0 && p < 8 ? bar[p][i] : none[i];
    return p >= 0 && p < 8;
}
static inline int dm_pad_lights(GCController *c, int p) {
    if (!c) return 0;
    int lit = p >= 0 && p < 4;
    c.playerIndex = lit ? (GCControllerPlayerIndex)p : GCControllerPlayerIndexUnset;
    if (@available(macOS 11.0, iOS 14.0, *)) {
        GCDeviceLight *bar = c.light;   // nil on every pad without a colour light. After the index, which can set a colour itself
        if (bar) { float rgb[3]; lit |= dm_pad_light_color(p, rgb); bar.color = [[GCColor alloc] initWithRed:rgb[0] green:rgb[1] blue:rgb[2]]; }
    }
    return lit;
}
