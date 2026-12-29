// Shared Core Haptics output for the Mac and iOS front ends. Configure routes before guest boot.
#pragma once
#import <GameController/GameController.h>
#include "hle_haptics.h"
// No call here waits for a controller: route changes and stops are queued, and the newest one of a player wins. Only the shutdown waits, 250 ms at most.
void dm_haptics_apple_init(void);
void dm_haptics_apple_controller(int player, GCController *controller);
// A match began (1) or ended (0). Controllers' haptic engines start then and stay on during it, so no effect waits for one; otherwise they stop a second after the last effect.
// Any thread; a repeated value costs one atomic exchange, so it may be called every frame.
void dm_haptics_set_in_match(int active);
#if !TARGET_OS_IPHONE
// Two identical HID-rumble pads (DualShock 4, Switch Pro, 8BitDo Ultimate 2, Stadia, Luna) connected together: GameController does not tell which HID device is whose, so neither
// player gets one until it is known, and plays through Core Haptics meanwhile if the pad can. Reporting each button's press edge from both sides settles it: the player whose
// GameController button went down, and the registry entry ID (IORegistryEntryGetRegistryEntryID of IOHIDDeviceGetService) whose HID report showed one. A press seen on one of each
// within 30 ms pairs them, and the last pad left is paired without one. Any thread; next to nothing while no pad waits.
void dm_haptics_apple_pad_pressed(int player);
void dm_haptics_apple_hid_pressed(uint64_t registry_entry);
int dm_haptics_apple_pairing(void);   // whether a player waits for that now
#endif
// A controller GameController does not drive (a Switch 2 controller over Bluetooth, pad_switch2_apple.m): the player's vibration goes to the sink instead of Core Haptics, on the
// rumble queue, with Rumble strength and Rumble cutoff applied (DM_RUMBLE_GAIN, DM_RUMBLE_MIN; amplitudes 0..1). A suspension (focus lost) sends silence. NULL gives the player back.
// The change is queued: the old sink may still be called for a moment after this returns, so a sink must not touch an object the caller frees next.
void dm_haptics_apple_set_sink(int player, void (*sink)(const dm_haptic_state *state));
void dm_haptics_apple_shutdown(void);   // the app is ending: every motor stops, or is told to, within 250 ms. Any thread
#if !TARGET_OS_IPHONE
// The controllers behind a sink get what it notes from a timer on the main queue, which an ending app no longer runs. last writes their silence itself; what it still waits for joins the
// group (rumble_mail.h rumble_mail_finish). Called once, on the main thread, by dm_haptics_apple_shutdown
void dm_haptics_apple_set_last(void (*last)(dispatch_group_t out));
#endif
