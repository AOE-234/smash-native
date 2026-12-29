// The game's side of the fake-controller suite: the real engine/dm/host/hle_hid.c, inside the stubs its own unit test (tests/t_hid.c) has. See test_controllers.sh
#define main t_hid_main
#include "tests/t_hid.c"
#undef main
#include "test_controllers.h"

tc_pad tc_read(uint32_t id) {
    uint32_t st = h_hid_GetStyle(&id); NpadState s = {0};
    if (st & STYLE_FULLKEY) h_hid_StateFullKey(&s, &id);
    else if (st & STYLE_HANDHELD) h_hid_StateHandheld(&s, &id);
    else if (st & STYLE_JOYDUAL) h_hid_StateJoyDual(&s, &id);
    else if (st & STYLE_JOYLEFT) h_hid_StateJoyLeft(&s, &id);
    else if (st & STYLE_JOYRIGHT) h_hid_StateJoyRight(&s, &id);
    return (tc_pad){s.buttons, s.lx, s.ly, s.rx, s.ry, s.attributes, st};
}
void tc_advance(uint64_t ns) { motion_now += ns; guest_now += ns; }
void tc_reset(int docked) {
    g_mode = docked;
    for (int p = 0; p < DM_PLAYERS; p++) {
        dm_joy_attach(p, 0); dm_motion_clear(p); dm_motion_clear_hid(p);
        for (int s = 0; s < 2; s++) { dm_joy_set(p, s, 0, 0, 0); dm_motion_clear_joy(p, s); atomic_store(&g_joy_latch[p][s], 0); }
        dm_pad_set_player(p, 0, 0, 0, 0, 0); atomic_store(&g_pad_latch[p], 0);
    }
    dm_input_set(0, 0, 0, 0, 0); atomic_store(&g_latch, 0); atomic_store(&g_peek_latch, 0);
    dm_input_hold(0); dm_pad_players(1);
    atomic_store(&g_seats, SEATS_HOME);
    static const uint32_t all[9] = {0, 1, 2, 3, 4, 5, 6, 7, NPAD_HANDHELD};
    h_hid_SetIds(all, 9); h_hid_SetStyles(0x3f); h_hid_HoldType(JOY_HOLD_HORIZONTAL);
}
void tc_vibrate(uint32_t id, float l, float r) {
    uint32_t h[2] = {0}; int n = h_hid_VibHandles(h, 2, &id, h_hid_GetStyle(&id) & 0x1f);
    dm_vibration v[2] = {{l, 160, l, 320}, {r, 160, r, 320}};
    if (n == 1 && (h[0] >> 16 & 1)) v[0] = v[1];
    if (n > 0) h_hid_SendVibs(h, v, n);
}
int tc_gyro_live(uint32_t id) {
    uint32_t st = h_hid_GetStyle(&id), type = st & STYLE_JOYDUAL ? 5 : st & STYLE_JOYLEFT ? 6 : st & STYLE_JOYRIGHT ? 7 : 3;
    uint32_t h = type | id << 8 | (uint32_t)(type == 5 || type == 7) << 16;
    SixAxisState s[1]; memset(s, 0, sizeof s); int n = h_hid_SixStates(s, 1, &h);
    return n > 0 && (fabsf(s[0].gyro[0]) + fabsf(s[0].gyro[1]) + fabsf(s[0].gyro[2])) > 0.02f;
}
