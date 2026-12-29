// Shared by the two halves of the fake-controller suite (test_controllers.sh says what it is)
#pragma once
#include <stdint.h>
#include "hle_haptics.h"
typedef struct { uint64_t buttons; int32_t lx, ly, rx, ry; uint32_t attributes, style; } tc_pad;   // style 0: no controller there
enum { TC_FULLKEY = 1, TC_DUAL = 4, TC_LEFT = 8, TC_RIGHT = 16 };
tc_pad tc_read(uint32_t npad);                                 // what the game's own read of this controller number returns (its press latch is used up, as in the game)
void tc_reset(int docked);                                     // the hid layer as Smash Ultimate sets it up at its start: styles 0x3f, players 1-8 and handheld, Joy-Cons sideways
void tc_advance(uint64_t ns);                                  // the clock both halves share
void tc_vibrate(uint32_t npad, float left, float right);       // the game's rumble call, on the handles it asks for
int tc_gyro_live(uint32_t npad);                               // whether live motion reaches the game
