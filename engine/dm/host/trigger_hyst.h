// An analog trigger as a button, for every controller read here: pressed from 25% of its travel, let go below 18%. With one threshold a finger resting near it flickers ZL / ZR (Smash's shield)
// on and off with the trigger's own noise; between the two the button stays as it was. prev_down: whether it was pressed after the report before. Pure, no state of its own.
#pragma once
#include <stdint.h>

#define DM_TRIGGER_PRESS 0.25f
#define DM_TRIGGER_RELEASE 0.18f

static inline int dm_trigger_digital(float val, int prev_down) { return val >= (prev_down ? DM_TRIGGER_RELEASE : DM_TRIGGER_PRESS); }   // val 0..1 (not a number: up)
static inline int dm_trigger_digital_u8(uint8_t val, int prev_down) { return dm_trigger_digital((float)val / 255.f, prev_down); }                                 // down from 64, up from 45
static inline int dm_trigger_digital_u16(uint16_t val, uint16_t max, int prev_down) { return max && dm_trigger_digital((float)val / (float)max, prev_down); }      // max 1023 (Xbox One): down from 256, up from 184
