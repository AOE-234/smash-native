// The display-link callback's late latch (pure function, shared by Mac / iOS; unit test tests/t_link_latch.c).
// The callback (nvn_mtl.m NvMetalDisplayLinkDelegate) wakes the game's acquire and then takes a frame from the present queue. A game presents a little after its acquire
// returns (Ocarina of Time 1.3 ms later), so the frame it took was the one presented just after the previous callback, which had waited a whole period in the queue: on a
// 60 Hz link about 15 ms of input lag on every frame (issue #2648: 40.3 ms from the game's present to the screen with the link, 31.7 ms without it, on a fixed 120 Hz screen).
// With the latch the callback that woke an acquire waits a short, bounded time for that acquire's present and takes it, so the frame goes out on the tick that woke it.
// Waking the acquire early instead, before the callback, fought macOS: in a window the link delivered callbacks late or skipped them after a present that landed a few ms before
// them, and a lead near half a period cost a whole period (docs/reference/frame-rate.md).
// The latch waits only into an empty queue: it never takes a present over a standing frame (that dropped the standing one). The queue runs empty through the drain
// (nvn_link_drain.h), which counts the frame presented just after a tick as a standing frame when it came early after its wake, and backs off for games whose frames
// sometimes run long: that frame is also the queue's slack.
#pragma once
#include <stdint.h>

#define LINK_LATCH_GIVE_UP 8   // latches in a row that found no present before the callback stops waiting on every tick
#define LINK_LATCH_PROBE 64    // woken callbacks between tries once it stopped (a game that presents late after its wake, or a scene that changed)
#define LINK_LATCH_SKIP_GAP 1.35 // callback interval past this share of a period after a latched present counts as a skipped tick (above 144 Hz virtual-tick 1.25; catches 25 and 33.3 ms slips)
#define LINK_PAUSE_SECS 0.050  // no new present for this long, over several callbacks: the game has paused (a loading screen, a scene change), it is not late (nvn_link_idle_tick)
#define LINK_LOAD_SECS 0.100   // and a pause this long starts a new scene: the timeouts and the drain's backoff of the scene before say nothing about it
#define LINK_LATCH_SKIP_MAX 0.25 // gaps this long or longer (seconds) are pauses or stalls, not a skipped tick caused by the previous latched present

// Actual display-link tick period (seconds) for a link requesting `rate` Hz (30, 60 or 120), with virtual-tick period `vperiod` (> 0 when counting ticks on a higher
// non-multiple screen, link_range), on a screen whose refresh rate is `screen_hz` (0 = unknown) and variable-refresh flag is `screen_vrr`:
// - virtual ticks active (vperiod > 0): counted ticks arrive every vperiod seconds;
// - screen slower than rate (0 < screen_hz < rate, e.g. 48 / 47.95 / 50 Hz on a 60 Hz link): no screen refreshes faster than screen_hz, so ticks arrive every 1 / screen_hz s;
// - fixed-rate non-multiple screen without virtual ticks (vperiod <= 0, !screen_vrr, screen_hz > rate, screen_hz % rate != 0, e.g. DM_LINK_VTICK=0 on 75 / 144 / 165 Hz):
//   the system fires on every ceil(screen_hz / rate)-th physical refresh;
// - otherwise: 1 / rate.
static inline double nvn_link_tick_period(int rate, double vperiod, int screen_hz, int screen_vrr) {
    if (vperiod > 0) return vperiod;
    if (rate <= 0) return 0;
    if (screen_hz > 0 && screen_hz < rate) return 1.0 / (double)screen_hz;
    if (!screen_vrr && screen_hz > rate && screen_hz % rate) return (double)((screen_hz + rate - 1) / rate) / (double)screen_hz;
    return 1.0 / (double)rate;
}

// Whether a screen running at `screen_hz` (0 = unknown) is too slow to pace or FIFO-present frames targeting `target_hz`
// (at most half the target rate, e.g. a 30 Hz AirPlay receiver or 30 Hz HDMI display for a 60 fps game).
// Displays at 47.95 / 48 / 50 Hz keep 1:1 display-link pacing without frame-drop judder, and 30 fps games on a 30 Hz
// display keep 1:1 30 Hz pacing (30 < 2 * 30).
static inline int nvn_screen_too_slow(int target_hz, int screen_hz) {
    return screen_hz > 0 && target_hz >= 2 * screen_hz;
}
// Halfway pictures (DM_INBETWEEN, two pictures a step) want a screen of 120 refreshes a second: two for each of the game's 60 steps. On a slower one (a 60 Hz TV, a 75 or 100 Hz monitor, a MacBook in Low
// Power Mode) a step still waited for two refreshes, and the game ran at 30 to 50 steps a second, in slow motion. There each step gets one picture and one tick instead, and the game its full 60.
// screen_hz as the system gives it, rounded down (119.88 counts); 0 = not known: as asked for
static inline int nvn_halfway_fits(int screen_hz) { return screen_hz <= 0 || screen_hz >= 119; }
static inline int nvn_step_ticks(int screen_hz) { return nvn_halfway_fits(screen_hz) ? 2 : 1; }   // the ticks a 60th of a second has on the link made for it: 2 of a 120 Hz link, 1 of a 60 Hz one
// A 50 or 48 Hz screen cannot give 60 ticks a second either: the host's own clock paces the steps and each refresh shows the newest picture, for a game whose speed is its step count
static inline int nvn_screen_drags(int target_hz, int screen_hz) { return target_hz <= 60 && screen_hz > 0 && screen_hz * 10 < target_hz * 9; }
// macOS, putting each picture together itself, can fall one refresh behind the one it named and stay there for the rest of the run, every picture 8.3 ms late with none missing (DM_LATE_SKIP). since: when
// pictures began to come late without a break (0: they do not), now: both CACurrentMediaTime. 1: leave the next halfway picture's refresh empty, so the one that stands there can go: after a second of it, at
// most once every four seconds, twice as long after each try that did not last, and after five no more until a picture comes on time half a minute or more after the last try
typedef struct { double tried; int tries; } nvn_slip;
static inline int nvn_slip_leave(nvn_slip *s, double now, double since) {
    if (since <= 0) { if (s->tries && now - s->tried > 30) s->tries = 0; return 0; }
    if (now - since < 1 || s->tries >= 5 || (s->tries && now - s->tried < 2 * (double)(1 << s->tries))) return 0;
    s->tried = now; s->tries++; return 1;
}
static inline int nvn_period_hz(double period_s) {
    return period_s > 0 ? (int)(1.0 / period_s + 0.5) : 0;
}

// Seconds the callback waits for the woken acquire's present (cb the callback's time, target_ts the update's targetTimestamp, by which the frame's GPU work must finish,
// both CACurrentMediaTime seconds; period the link's; misses the latches in a row that timed out; woken the callbacks that woke an acquire so far, this one included;
// drain_end: this callback ends a drain into the latch); 0 = take the queued frame at once.
// Up to an eighth of a period before targetTimestamp, so the present still has time to be encoded and committed, and never past an eighth of a period before the next
// callback (cb + period), so a present that does not come cannot hold the callback thread past the next tick where the room is longer than a period (frame latency 2).
// The callback waits only when no frame stands in the queue, so the wait delays no frame: the tick would be empty without it. After LINK_LATCH_GIVE_UP timeouts in a row it
// waits only on every LINK_LATCH_PROBE-th woken callback (counted in woken callbacks, so an acquire of two ticks probes too) and at the end of a drain into the latch.
// nvn_link_latch_reach is that wait's bound from room, the seconds from the callback to its targetTimestamp; the drain's early-present rule (nvn_link_latch_spare) stays
// an eighth of a period inside it, so a present it counts as early is one the latch would have taken, with a margin for the frames after it
static inline double nvn_link_latch_reach(double room, double period) {
    if (period <= 0) return 0;
    double r = room - period / 8, cap = period - period / 8;
    if (r > cap) r = cap;
    return r > 0 ? r : 0;
}
static inline double nvn_link_latch_wait(double cb, double target_ts, double period, unsigned misses, uint64_t woken, int drain_end) {
    if (misses >= LINK_LATCH_GIVE_UP && !drain_end && woken % LINK_LATCH_PROBE) return 0;
    return nvn_link_latch_reach(target_ts - cb, period);
}

// Whether the latch may run for halfway pictures (120 a second). lead: from the callback to the refresh its picture is meant for (targetPresentationTimestamp - cb, seconds).
// With something of macOS's or another app's over the screen macOS puts each picture together itself and calls back three refreshes ahead: a picture that comes 1-2 ms after the callback and is drawn
// 3 ms before it is due reaches the screen. Showing the game directly it calls back two ahead: the same picture is finished just as it is due, macOS throws it away, skips its next calls, and the next
// one comes as late. In one launch, with the latch and with a picture waiting in the queue: 245 of 879 refreshes missed against 2 of 2,457, 102 of 408 against 1 of 3,074, 791 of 3,352 against 466 of
// 4,864 (eight fighters at 4K, Dell S2725QS at 120 Hz, M5 Pro). DM_PRESENT_LATCH=2 brings the latch back there, to compare.
// builtin: a MacBook's own screen keeps the latch with two refreshes as well: 5 refreshes missed in three whole matches of 3,779, and a press shows 7.7 ms sooner than from the queue
static inline int nvn_link_latch_roomy(double lead, double period, int builtin) { return period > 0 && (builtin || lead > 2.25 * period); }   // (seen: 15.6-16.6 ms and 19.6-24.9 ms)

// A game that stands still is not a game that presents late. With halfway pictures every callback that finds the queue empty waits, so one 144 ms stall on the way out of a match (Smash, 24 Dec 2026,
// frame 16367) was counted as eight timeouts in a row, the latch gave up, and the next scenes ran a refresh later than they needed until a drain 9 s on. So a timeout counts once for each present that
// came late, however many callbacks passed without it (nvn_link_latch_missed), and a game that has presented nothing for LINK_PAUSE_SECS is paused: only a callback that wakes an acquire waits for it then,
// so the pictures repeated meanwhile go out on time. The callback thread's own state, one call a callback:
typedef struct {
    uint64_t in;      // the newest present seen
    double dry;       // seconds of callbacks since it came
    double paused;    // the length of a pause that has ended, until the drain has heard of it (nvn_link_drain_resume)
    uint64_t missed;  // 1 + the newest present when a timeout was last counted
} nvn_link_idle;
// in: the newest present queued; gap: seconds since the previous callback; period: the link's. Returns 1 while the game is paused, 2 on the callback that finds it going again, 0 otherwise.
// A gap counts as two periods at most: while the link itself is silent (a covered window) the game waits for it, and that is no pause of the game's
static inline int nvn_link_idle_tick(nvn_link_idle *s, uint64_t in, double gap, double period) {
    if (in != s->in) {
        const double was = s->dry;
        s->in = in; s->dry = 0;
        if (was < LINK_PAUSE_SECS) return 0;
        s->paused = was; return 2;
    }
    if (gap > 0 && period > 0) s->dry += gap < 2 * period ? gap : 2 * period;
    return s->dry >= LINK_PAUSE_SECS;
}
// A latch found no present in time: counted in *misses unless the same present was already missed. Returns 1 when it counted
static inline int nvn_link_latch_missed(nvn_link_idle *s, uint64_t in, unsigned *misses) {
    if (s->missed == in + 1) return 0;
    s->missed = in + 1; ++*misses; return 1;
}

// Runtime health of the latch across callbacks: a latched present whose GPU work finishes after update.targetTimestamp (or causes CAMetalDisplayLink at frame latency 1
// to skip the next 60 Hz callback) leaves the queue empty across the skipped tick, so the next callback latches again and locks the game to 30 fps with zero CPU timeouts
// (issue #3251). Exiting the latch for one tick (skipping the wait and entering give-up) lets the woken present stand in the queue, restores 60 fps slack on the next tick,
// and feeds nvn_link_drain_next's backoff.
typedef struct {
    int prev;              // 1 if the previous callback latched a present
    unsigned skips, clean; // skipped ticks after latched presents, and clean latched ticks since the last skip
} nvn_link_latch_health;

// Called at the start of a display-link callback while the latch is enabled. gap: seconds since the previous callback (<= 0 on the first); period: tick period (seconds);
// late_gpu: 1 if any latched present's GPU completion passed its targetTimestamp since the previous check; fresh_entry: 1 right after a drain into the latch (before
// LINK_LATCH_GIVE_UP frames have held), where a single skipped tick exits at once. Returns 1 when the callback should exit the latch now.
static inline int nvn_link_latch_check(nvn_link_latch_health *h, double gap, double period, int late_gpu, int fresh_entry) {
    if (late_gpu) { h->skips = 0; h->clean = 0; return 1; }
    if (!h->prev) { h->skips = 0; h->clean = 0; return 0; }
    if (period > 0 && gap > LINK_LATCH_SKIP_GAP * period && gap < LINK_LATCH_SKIP_MAX) {
        h->skips++; h->clean = 0;
        if (h->skips >= 2 || fresh_entry) { h->skips = 0; return 1; }
        return 0;
    }
    if (period > 0 && gap > 0 && gap <= LINK_LATCH_SKIP_GAP * period) {
        if (++h->clean >= LINK_LATCH_GIVE_UP) h->skips = 0;
    }
    return 0;
}
