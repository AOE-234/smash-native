// Nintendo Switch 2 controllers (Pro Controller 2, Joy-Con 2, the GameCube controller) over Bluetooth LE, shared by the Mac and iOS front ends as haptics_apple.m is: the CoreBluetooth transport
// (pad_switch2_apple.m) turns each controller's reports into a pad, and the front end gives a pad a player slot through dm_switch2_front. switch2_proto.h is the protocol.
//
// Off unless DM_SW2=1 (the "Switch 2 controllers" setting): with it off no Bluetooth client is created, so no permission prompt appears. The app's Info.plist needs
// NSBluetoothAlwaysUsageDescription (tools/make_app.sh writes it); without it macOS ends the process at the first scan, so this stays off without it.
//
// Pairing happens in the game: hold Sync on a controller until its player lights sweep. On the Mac the host then bonds it to this Mac (switch2_proto.h, Bonding), and from then on
// a press of any button wakes it toward this Mac and it connects without Sync. A controller woken for another host (a nearby Switch 2) is left alone and nothing is written to it.
// Where this host's address cannot be known (iOS) a controller in pairing mode is used without bonding: a press of a button brings it back for as long as the app is open (s2_advert_use), and it needs Sync again after that.
// The feedback is the controller's player LEDs and a log line.
//
// A pad is one player: a Pro Controller 2 (or the GameCube controller, which plays as one), a left and a right Joy-Con 2 together, or one Joy-Con 2 held sideways. Two Joy-Cons that connect pair up, each with the partner it last played with, or, new here,
// with the one waiting longest (s2_half_pick); a pair stays one, held upright, when one of the two drops off; holding SL and SR on one of a
// pair for three seconds makes it a player of its own, and holding L on a left one alone and R on a right one alone together for three seconds pairs them (switch2_proto.h,
// s2_gesture). Each Joy-Con also reports its own buttons, stick and sensor to the npad layer (dm_joy_attach, dm_joy_set, dm_motion_set_joy), which shows the game a pair as one
// JoyDual npad or two single ones as it asks; a game that supports no Joy-Con style reads the pad as a Pro Controller. Motion comes from the Pro Controller 2's
// sensor, the right Joy-Con's of a pair (DM_SW2_MOTION_SIDE=L for the left) or the single Joy-Con's, as the game's six-axis sensor of that player (dm_motion_set_hid).
// DM_SW2_HOST=aa:bb:cc:dd:ee:ff names this Mac's Bluetooth address when it cannot be read; DM_SW2_VERBOSE=1 logs the first report of each second; DM_SW2_MAP=a,b,c,d,e,f and
// DM_SW2_GYRO_DPS=<degrees per second per count> adjust the motion axes and scale (switch2_proto.h s2_motion). On a Pro Controller 2, pairing, buttons, sticks and Home are checked on hardware; its motion map and scale are not measured.
#pragma once
#include <dispatch/dispatch.h>
#include "switch2_proto.h"
#include "input_map.h"
#include "hle_haptics.h"

typedef struct s2_pad { s2_pad_state st; int alone, wired; char name[48];   // alone: split off by the player (SL + SR held), not a pair that lost a half (st.pair); wired: a controller of it is on a cable
    struct s2_pad *next; } s2_pad;

// The front end's side. All calls come on the main queue.
typedef struct {
    int (*attach)(s2_pad *p);    // a new pad: take it a player slot (player() then names it). 1: kept, with a player or waiting for its first button press (DM_PAD_PRESS_TO_JOIN:
                                 // player() is -1 until read() gives it one); 0: no free player, and the controller is let go
    void (*detach)(s2_pad *p);   // the pad's last controller went: it is already off the list and is freed after the call
    void (*read)(s2_pad *p);     // the pad's state changed
    int (*player)(s2_pad *p);    // 0-based player, -1 without one
    int (*blocked)(void);        // the game takes no controller input now (focus lost, the Home quit prompt open); NULL: never
    const pad_map *padmap;       // optional DM_PAD_MAP (input_map.h): resolves GL / GR on separate Joy-Con device states (dm_joy_set); NULL leaves them unassigned
    int (*scan_rest)(void);      // (until dm_switch2_set_scan_hint is first called) nobody is looking for a new controller now (a match is being played with the controllers there are): the scan may stop, which leaves the air to them; NULL: never
} dm_switch2_front;

int dm_switch2_start(const dm_switch2_front *front);   // 1: started; 0: Bluetooth is off (DM_SW2 is not 1, or the Info.plist has no Bluetooth usage description); controllers on a cable work either way
void dm_switch2_active(int on);                         // focus lost (0): the sensors stop driving the game's; back (1): they continue
s2_pad *dm_switch2_pads(void);                          // the pads, a list through next
// Rumble: the sink for a player whose pad is a Switch 2 controller (dm_haptics_apple_set_sink(player, dm_switch2_rumble)). The game's two full-key motors, left and right, reach the
// pad's controllers as s2_rumble_pick says: every value the game sets plays once, in its own 5 ms sample (switch2_proto.h, Rumble timing), three to a packet every 15 ms while they
// buzz, then a few packets of silence (a write without response can be lost).
void dm_switch2_rumble(const dm_haptic_state *state);
void dm_switch2_rumble_last(dispatch_group_t out);   // the app is ending: every one of them that buzzed is sent silence, now or, when Bluetooth takes nothing now, within 200 ms; out hears when (main thread)
int dm_switch2_asking(void);                            // started, and macOS's Bluetooth question is still open
int dm_switch2_bluetooth(void);                         // what macOS last said: 0 on, not known or not used here, 1 switched off, 2 not allowed for this app
// What the front end knows about who is looking for a controller, for the Bluetooth scan (s2_scan_plan): listening takes air time from the Bluetooth controllers that are playing. Call it whenever one of
// the three changes, or as often as is handy (the same values again cost nothing). in_match: a match is being played, with no box over it that is about controllers or quitting; guide_open: the controller
// guide or the controller prompt is up; active_pad_count: every controller there is, of any kind. Until the first call the scan goes by scan_rest alone, as it did before. Main thread (another one's call is passed on to it)
void dm_switch2_set_scan_hint(int in_match, int guide_open, int active_pad_count);

// ---- Controllers on a cable (pad_switch2_usb_mac.h) ----
// Another transport's controller, once it has been started up: from here on a controller like any other, on the same pads, with the same players, pairing, gestures, motion, lights and rumble. Main queue
typedef struct {
    void (*command)(void *ctx, uint8_t cmd, uint8_t sub, const uint8_t *payload, size_t n);   // send a command (lights, features); must not wait
    void (*rumble)(void *ctx, const s2_haptic a[3], const s2_haptic b[3]);                    // the next 15 ms, both actuators; must not wait
} s2_wired_ops;
// A controller that is still connected over Bluetooth (the same serial number) hands its player over to its cable. NULL: no free player. The handle is good until dm_switch2_wired_detach
void *dm_switch2_wired_attach(const s2_wired_info *info, const s2_wired_ops *ops, void *ctx);
void dm_switch2_wired_report(void *handle, const uint8_t *common, size_t n, uint64_t at_ns);   // a common report without its ID (s2_usb_common), and when it reached this Mac (now_ns's clock)
void dm_switch2_wired_detach(void *handle);
