// How long a press takes from the controller to the screen, measured while the game is played (hle_latency.c; DM_LATENCY=0 turns it off). Four moments of a press are noted: its report reached this Mac
// (dm_lat_arrived), the front end gave it to the game's side (dm_lat_press), Smash read it (dm_lat_read), and the pictures of the step that read it were on the screen (dm_lat_shown). The hooks only store
// a few numbers, without a lock, memory of their own or a file: they are called on the game's thread, the input thread and the screen's. A quiet thread puts them together every ten seconds.
// A stick is measured the same way (dm_latency_stick): from the report that took it from rest to the pictures of the step that read it (both sticks count as one: a second stick moved while the first is out is not measured), and the longest time between two reports while it was moving, which
// a pointer or a walk shows as a hitch whatever the screen does.
// Smash's own time from reading a press to the fighter moving (a jump's crouch, a menu's animation) is the game's and is not in these numbers.
// Everyone but hle_latency.c has these as do-nothing stand-ins, so a unit test needs nothing of it
#pragma once
#include <mach/mach_time.h>
#include <stdint.h>
enum { LAT_HID = 1, LAT_GAMECONTROLLER, LAT_BLE, LAT_USB, LAT_KEYBOARD, LAT_SCRIPT, LAT_KINDS };   // what brought the press (0: the caller did not say)
enum { LAT_KEYS, LAT_SCRIPTED, LAT_PAD, LAT_JOY_L, LAT_JOY_R, LAT_PATHS };   // the way it takes to the game (hle_hid.c)
#define LAT_BUTTONS 0x0f00ffffull   // the buttons that count as a press: not a stick's, which dm_latency_stick follows
#define LAT_STICK_REST 4915    // of 32767: a stick is at rest within 15 % of its middle, on both axes,
#define LAT_STICK_OUT 8192     // and has been moved from there once an axis passes 25 %
#define LAT_STICK_MOVE 328     // a report that takes an axis 1 % or further belongs to a movement
#define LAT_STICK_EDGE 31000   // a movement ends at rest and at the edge, where a stick is let go or held; most controllers report changes only, so what follows is a thumb's pause and no gap
#define LAT_STICK_HELD_MS 100  // anywhere else two reports further apart than this: held still between them. (A shorter stop in mid-travel cannot be told from a gap, so the longest one is an upper bound)
#ifdef DM_LATENCY_OWNER
#define LAT_WEAK(decl) decl;
#else
#define LAT_WEAK(decl) __attribute__((weak)) decl {}
#endif
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-parameter"
// The time macOS puts on a HID report (mach ticks) on now_ns's clock
static inline uint64_t lat_ticks_ns(uint64_t ticks) { static mach_timebase_info_data_t tb; if (!tb.denom) mach_timebase_info(&tb); return ticks * tb.numer / tb.denom; }
// How to use these from a controller's driver or the front end, on the thread that handles the report, in this order:
//   dm_lat_arrived(ns, kind);                                  // the report's own time and how it came (LAT_BLE, LAT_USB ...: the transport is the kind)
//   dm_latency_stick(LAT_PAD, player, lx, ly, rx, ry);         // each report, before the state is stored, with what the sticks say (-32768..32767); LAT_JOY_L / LAT_JOY_R: a lone Joy-Con, the other stick 0, 0
//   dm_pad_set_player(...);                                    // stores the state; hle_hid.c calls dm_lat_press by itself
//   dm_lat_arrived(0, 0);
// and where the game's side copies a player's sticks into what Smash reads, each time: dm_latency_stick_read(path, player, dm_guest_frame(), game).
// A driver that has no time for a report passes its kind and 0: the press then counts from here on, and the line says so instead of a handling of 0.0 ms.
// Without a dm_latency_stick call anywhere the lines say nothing of sticks
LAT_WEAK(void dm_lat_arrived(uint64_t ns, int kind))             // this thread handles a report that arrived then (now_ns's clock); 0, 0: done with it
LAT_WEAK(void dm_lat_press(int path, int player))                // before the state with a newly pressed button is stored
LAT_WEAK(void dm_lat_read(int path, int player, uint64_t frame, int game))   // after the game's side took a press off this path; game 0: the game does not get it (an applet is in front)
LAT_WEAK(void dm_latency_stick(int path, int player, int32_t lx, int32_t ly, int32_t rx, int32_t ry))   // a report's sticks, moved or not
LAT_WEAK(void dm_latency_stick_read(int path, int player, uint64_t frame, int game))   // the game's side read the sticks of this path for that frame; game 0: the game does not get them
LAT_WEAK(void dm_lat_shown(uint64_t frame, int halfway, double target, double shown))   // a picture of that frame reached the screen (seconds, CACurrentMediaTime); shown 0: macOS never showed it
LAT_WEAK(void dm_lat_screen(const char *name, int hz, int composited))   // the window's screen now
#pragma clang diagnostic pop
