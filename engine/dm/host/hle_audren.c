// nn::audio's output device: its name, volume, channel count and the signal that it changed. The renderer (nn::audio AudioRenderer), which the engine this came from ran here, is out:
// Smash plays everything through AudioOut (hle_audio.c). Neither its program nor any of its 98 modules asks for a renderer, by name or by service (27 Dec 2026)
#include "hle.h"
#include <stdatomic.h>

static void *gsym(const char *n) { void *p = guest_sym(n); if (!p) die("audio device: missing SDK symbol %s", n); return p; }

// Output device: one logical output, with the current route's channels (the audio device service still goes through IPC; the host answers directly)
enum { DEVNAME = 0x100 };
static void out_devname(char *out) { memset(out, 0, DEVNAME); strlcpy(out, "AudioBuiltInSpeakerOutput", DEVNAME); }
HLE_FORCE("_ZN2nn5audio25ListAudioOutputDeviceNameEPNS0_15AudioDeviceNameEi", "output device list: 1 built-in speaker", int, h_ad_List, char *names, int n) { if (n <= 0 || !names) return 0; out_devname(names); return 1; }
HLE_FORCE("_ZN2nn5audio30GetActiveAudioOutputDeviceNameEPNS0_15AudioDeviceNameE", "active output device: built-in speaker", void, h_ad_Active, char *name) { out_devname(name); }
// The SDK 12 names (Engage): the same service, the same answers
HLE_FORCE("_ZN2nn5audio19ListAudioDeviceNameEPNS0_15AudioDeviceNameEi", "output device list (SDK 12 name): 1 built-in speaker", int, h_ad_List12, char *names, int n) { return h_ad_List(names, n); }
HLE_FORCE("_ZN2nn5audio24GetActiveAudioDeviceNameEPNS0_15AudioDeviceNameE", "active output device (SDK 12 name): built-in speaker", void, h_ad_Active12, char *name) { out_devname(name); }
HLE_FORCE("_ZN2nn5audio41GetActiveAudioDeviceChannelCountForOutputEv", "output channel count: the route's (6 on a six-channel device, else 2)", int, h_ad_Channels, void) { return dm_audio_route(); }
// Device volume: kept and read back (DRAGON QUEST VII Reimagined reads it at boot, main+0xee8edc), not applied: the host's output has the system's own volume
static _Atomic float g_dev_vol = 1.0f;
HLE_FORCE("_ZN2nn5audio26SetAudioDeviceOutputVolumeEPKNS0_15AudioDeviceNameEf", "device volume; kept for the getter, not applied by the host", void, h_ad_SetVol, const char *name, float v) { (void)name; atomic_store(&g_dev_vol, v); }
HLE_FORCE("_ZN2nn5audio26GetAudioDeviceOutputVolumeEPKNS0_15AudioDeviceNameE", "device volume: what the game last set (1.0 at start)", float, h_ad_GetVol, const char *name) { (void)name; return atomic_load(&g_dev_vol); }
// Output volume auto-tune (Switch 2 SDKs, through the audio device service the host does not serve; Donkey Kong Bananza reads it at boot, main+0x57dc7c): kept and read back, off at start
static atomic_uchar g_dev_autotune;
HLE_FORCE("_ZN2nn5audio40SetDeviceOutputVolumeAutoTuneModeEnabledEb", "device volume auto-tune; kept for the getter, not applied by the host", void, h_ad_SetAutoTune, unsigned on) { atomic_store(&g_dev_autotune, on & 1); }
HLE_FORCE("_ZN2nn5audio39IsDeviceOutputVolumeAutoTuneModeEnabledEv", "device volume auto-tune: what the game last set (off at start)", unsigned, h_ad_AutoTune, void) { return atomic_load(&g_dev_autotune); }
// Returns a Result (Metroid Dread's sdk+0x534a0): 0, or 0x499 when the notification is already acquired (a flag the SDK keeps for the process), before which it binds nothing
enum { AD_FREE, AD_BOUND, AD_CHANGING };
static atomic_int g_ad_notify;
static _Atomic uint64_t g_ad_binding, g_ad_switch_binding;
void dm_audio_device_changed(void) {
    hle_signal_system_event_binding(atomic_load(&g_ad_binding));
    hle_signal_system_event_binding(atomic_load(&g_ad_switch_binding));
}
HLE_FORCE("_ZN2nn5audio39AcquireAudioDeviceNotificationForOutputEPNS_2os11SystemEventE", "output device change notification: signaled when the host route changes", Result, h_ad_Notify, void *ev) {
    int expected = AD_FREE;
    if (!atomic_compare_exchange_strong(&g_ad_notify, &expected, AD_CHANGING)) return 0x499;
    dm_audio_route();   // start watching the route before publishing the subscriber
    hle_bind_system_event(ev, 1);   // AutoClear, as the SDK attaches it (Smash's sdk+0x99174): the game's thread never clears it, and with ManualClear it never slept again after the first change
    atomic_store(&g_ad_binding, hle_system_event_binding(ev));
    atomic_store(&g_ad_notify, AD_BOUND);
    return RES_OK;
}
// SDK 21's name of the same call (Splatoon Raiders' main+0x353b4d8; it tests the Result as above). Fire Emblem Fortune's Weave's sdk (SDK 22.2.0) calls it on an audio thread at
// start (main+0xe7b9c): unserved, its user session with aud:u aborted (Result 0xe15). That sdk's version (sdk+0x1f1e00) keeps no per-process flag and attaches the event AutoClear;
// the two differ only on a second acquire (0x499 here), which no game has been seen to make
HLE_FORCE("_ZN2nn5audio36AcquireAudioOutputDeviceNotificationEPNS_2os11SystemEventE", "output device change notification (SDK 21 name): follows the host route", Result, h_ad_Notify21, void *ev) { return h_ad_Notify(ev); }
// Its release (Nintendo Switch Sports Resort, main+0x3af119c). The SDK's (sdk+0x1f2ac0) asks aud:u through the device session coordinator (unserved: it would abort as the acquire did),
// then destroys the event; the game destroys the event itself only if it is still initialized afterwards (main+0x3af11a0). The host destroys the event it bound, which drops the
// binding, and clears the flag so a later acquire binds again; with nothing acquired there is nothing to destroy. Returns nothing (the SDK aborts on a failed release)
HLE_FORCE("_ZN2nn5audio36ReleaseAudioOutputDeviceNotificationEPNS_2os11SystemEventE", "release the output device change notification (SDK 21 name): the event is destroyed",
          void, h_ad_NotifyRelease21, void *ev) {
    int expected = AD_BOUND;
    if (!atomic_compare_exchange_strong(&g_ad_notify, &expected, AD_CHANGING)) return;
    // Keep another acquire out until destruction is complete; it must not publish a binding that this release clears.
    atomic_store(&g_ad_binding, 0);
    static void (*destroy)(void *); if (!destroy) destroy = gsym("_ZN2nn2os18DestroySystemEventEPNS0_15SystemEventTypeE");
    destroy(ev);
    atomic_store(&g_ad_notify, AD_FREE);
}
// SDK 7 names of the two above (Super Mario Odyssey): the device-switch event and the active channel count
HLE_FORCE("_ZN2nn5audio36AcquireAudioDeviceSwitchNotificationEPNS_2os11SystemEventE", "output device switch notification (SDK 7 name): follows the host route", void, h_ad_Notify7, void *ev) {
    dm_audio_route(); hle_bind_system_event(ev, 0);
    atomic_store(&g_ad_switch_binding, hle_system_event_binding(ev));
}
HLE_FORCE("_ZN2nn5audio21GetActiveChannelCountEv", "output channel count (SDK 7 name): the route's", int, h_ad_Channels7, void) { return dm_audio_route(); }
