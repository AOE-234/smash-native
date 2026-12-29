// The output device's "it changed" signal (hle_audren.c): who has it, how often it can be asked for, its release, and an event that was destroyed since
#include "../hle_audren.c"
#include <assert.h>
__thread _Atomic int dm_host_work;

static int acquire_during_destroy;
static uint64_t notify_binding; static int notify_signals;
static char switch_event[64]; static uint64_t switch_binding; static int switch_signals;
static char notify_event[64];   // the output device notification's event (SDK 21+ names)
static int notify_binds, notify_destroys;
static void sdk_destroy_event(void *ev) {
    assert(ev == notify_event);
    if (acquire_during_destroy) assert(h_ad_Notify21(notify_event) == 0x499);
    notify_destroys++; notify_binding = 0;
}
void *guest_sym(const char *name) { return !strcmp(name, "_ZN2nn2os18DestroySystemEventEPNS0_15SystemEventTypeE") ? (void *)sdk_destroy_event : NULL; }
int dm_audio_route(void) { return 2; }
void hle_bind_system_event(void *ev, int ac) {
    if (ev == notify_event) { assert(ac == 1); notify_binds++; notify_binding = 0x7000 + (unsigned)notify_binds; return; }
    assert(ev == switch_event && ac == 0); switch_binding++;
}

int main(void) {
    // The output device notification: a second acquire is refused until a release, which destroys the event as the SDK's does (Nintendo Switch Sports Resort, main+0x3af119c)
    h_ad_NotifyRelease21(notify_event);   // never acquired: nothing to destroy
    assert(notify_destroys == 0);
    assert(h_ad_Notify21(notify_event) == RES_OK);
    assert(h_ad_Notify21(notify_event) == 0x499 && notify_binds == 1);   // the second acquire, before a release, is refused
    dm_audio_device_changed(); assert(notify_signals == 1);
    acquire_during_destroy = 1;
    h_ad_NotifyRelease21(notify_event);
    acquire_during_destroy = 0;
    dm_audio_device_changed(); assert(notify_signals == 1);
    assert(notify_destroys == 1);
    assert(h_ad_Notify21(notify_event) == RES_OK && notify_binds == 2);
    dm_audio_device_changed(); assert(notify_signals == 2);
    h_ad_NotifyRelease21(notify_event);
    assert(notify_destroys == 2);
    switch_binding = 0x8000; h_ad_Notify7(switch_event);
    dm_audio_device_changed(); assert(switch_signals == 1);
    // Destroy/rebind the same storage as an unrelated event: the old audio subscriber cannot signal it.
    switch_binding++;
    dm_audio_device_changed(); assert(switch_signals == 1 && notify_signals == 2);
    h_ad_Notify7(switch_event);
    dm_audio_device_changed(); assert(switch_signals == 2);
    puts("audio output device: one owner of its signal, release, and an event destroyed since passed");
    return 0;
}

uint64_t hle_system_event_binding(void *ev) {
    if (ev == notify_event) return notify_binding;
    if (ev == switch_event) return switch_binding;
    assert(0);
    return 0;
}
int hle_signal_system_event_binding(uint64_t binding) {
    if (!binding) return 0;
    if (binding == notify_binding) { notify_signals++; return 1; }
    if (binding == switch_binding) { switch_signals++; return 1; }
    return 0;
}
