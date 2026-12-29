// CoreBluetooth transport for Switch 2 controllers, shared by the Mac and iOS front ends (pad_switch2_apple.h says what it does; switch2_proto.h is the protocol).
// Everything runs on the main queue, where the front ends' own pad callbacks run, but for one thing: Bluetooth itself reports to a queue of its own (g_air). The scan hears every
// advertisement of every device around, hundreds a second where many people live, and all but a Switch 2 controller's end there (S2Ear), not on the thread that draws and reads input
#import "pad_switch2_apple.h"
#import <CoreBluetooth/CoreBluetooth.h>
#import <TargetConditionals.h>
#if TARGET_OS_OSX
#import <IOBluetooth/IOBluetooth.h>   // IOBluetoothHostController: this Mac's own Bluetooth address, which a bonded controller wakes toward
#endif
#include "dm.h"
#include "latency.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include <unistd.h>
#include <os/lock.h>

static dm_switch2_front g_front;
static s2_pad *g_pads;
static int g_verbose, g_motion_right = 1, g_motion = 1, g_active = 1, g_joy = 1;   // g_joy: each Joy-Con reported on its own (not with DM_PAD_MERGE)
static float g_gyro = S2_GYRO_RAD;
static int8_t g_map[6];
static int g_map_set;               // DM_SW2_MAP overrides the per-layout maps
static uint8_t g_host[6];           // this host's Bluetooth address, little endian, as a bonded controller's wake advertisement carries it
static int g_host_known;

s2_pad *dm_switch2_pads(void) { return g_pads; }

// Rumble: each player's values as the game sets them, with their times (s2_rumble_log), written by the rumble queue (dm_switch2_rumble) and read by the main queue's tick. Every
// 15 ms each controller sends a packet of the next three 5 ms slots (switch2_proto.h, Rumble timing), the last one ending S2_RUMBLE_LAG_NS before the tick
static s2_rumble_log g_rlog[DM_PLAYERS];
static os_unfair_lock g_rlog_lock = OS_UNFAIR_LOCK_INIT;
static int g_last_rumble;   // the app is ending: silence from now on (dm_switch2_rumble_last)
#define S2_ALIVE_LATE_NS 3000000000ull   // the lights that keep a link up (pump)
#define S2_RUMBLE_TICK_S 0.015
#define S2_RUMBLE_LAG_NS 5000000ull   // so a late tick (the timer's own jitter) still finds every value of its slots
void dm_switch2_rumble(const dm_haptic_state *st) {
    if (!st || st->player < 0 || st->player >= DM_PLAYERS) return;
    s2_haptic m[2];
    for (int k = 0; k < 2; k++) { const dm_vibration *v = &st->motor[k]; m[k] = s2_haptic_from(v->amplitude_low, v->frequency_low, v->amplitude_high, v->frequency_high); }
    uint64_t t = now_ns();
    os_unfair_lock_lock(&g_rlog_lock); s2_rumble_log_add(&g_rlog[st->player], t, m); os_unfair_lock_unlock(&g_rlog_lock);
}
static dispatch_source_t g_rumble_timer;
static struct { uint64_t last, maxgap, ticks, sent, busy, t0; } g_rstat;   // DM_SW2_VERBOSE: the rumble tick's spacing and the packets sent, each second
static dispatch_source_t s2_every(double s, double leeway, dispatch_block_t b) {
    dispatch_source_t t = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    dispatch_source_set_timer(t, dispatch_time(DISPATCH_TIME_NOW, (int64_t)(s * NSEC_PER_SEC)), (uint64_t)(s * NSEC_PER_SEC), (uint64_t)(leeway * NSEC_PER_SEC));
    dispatch_source_set_event_handler(t, b); dispatch_resume(t);
    return t;
}
// One sample as the console treats it before coding: both bands scaled so that they add up to at most 0.98 (switch2_proto.h s2_rumble_cap)
static void s2_rumble_limit(s2_haptic *v) { float lo = v->lf_amp / 1023.f, hi = v->hf_amp / 1023.f; s2_rumble_cap(&lo, &hi); v->lf_amp = s2_amp_code(lo); v->hf_amp = s2_amp_code(hi); }

@interface S2Command : NSObject
@property (nonatomic) uint8_t cmd, sub; @property (nonatomic, copy) NSData *payload; @property (nonatomic, copy) void (^done)(NSData *);
@end
@implementation S2Command
@end

@interface S2Session : NSObject <CBPeripheralDelegate>
@property (nonatomic, strong) CBPeripheral *peripheral;   // nil: on a cable (wired)
@property (nonatomic, strong) NSUUID *key;                // its place in g_sessions: the peripheral's identifier, or one of its own on a cable
@property (nonatomic, readonly) BOOL wired;
@property (nonatomic) uint16_t pid;                       // what it plays as: the GameCube controller is a Pro Controller 2
@property (nonatomic, readonly) uint16_t model;           // what it is
@property (nonatomic) int use;      // S2_ADV_PAIR, S2_ADV_TAKE, S2_ADV_WAKE or S2_ADV_BACK: why it was connected
@property (nonatomic) s2_pad *pad;
@property (nonatomic) BOOL live;
@end

static NSMutableDictionary<NSUUID *, S2Session *> *g_sessions;
static CBCentralManager *g_central;
static void s2_session_closed(S2Session *s);
static dispatch_queue_t g_air;   // what Bluetooth reports to; nil: whoever calls the delegates does so on the main queue (tests)
static id<CBPeripheralDelegate> s2_ear(S2Session *s);
static void s2_scan_full(void);
static NSMutableSet<NSUUID *> *g_missing;   // controllers that dropped off and have not come back (s2_scan_want)
static NSMutableSet<NSUUID *> *g_known;     // controllers that have played over Bluetooth since the app opened (s2_advert_use)
static void s2_rumble_timer(void);

static const char *s2_kind(uint16_t pid) { return pid == S2_PID_PRO ? "Pro Controller 2" : pid == S2_PID_GAMECUBE ? "GameCube Controller" : pid == S2_PID_JOYCON_L ? "Joy-Con 2 (L)" : "Joy-Con 2 (R)"; }
static s2_dev *s2_dev_of(s2_pad *p, uint16_t pid) { return pid == S2_PID_PRO ? &p->st.pro : pid == S2_PID_JOYCON_L ? &p->st.left : &p->st.right; }
static int s2_pad_empty(const s2_pad *p) { return !p->st.pro.have && !p->st.left.have && !p->st.right.have; }
static int s2_player(s2_pad *p) { return p && g_front.player ? g_front.player(p) : -1; }
// The player lights' number (from 0): the npad the game has this Joy-Con on (follows game splits and SwapNpadAssignment; written every second). -1: nobody's yet (s2_lights)
static int s2_shown(s2_pad *p, uint16_t pid) {
    int pl = s2_player(p); if (pl < 0) return -1;
    uint32_t id = pid == S2_PID_PRO ? dm_player_npad(pl) : dm_joy_npad(pl, pid == S2_PID_JOYCON_R);
    return id < 8 ? (int)id : 0;
}
// Nobody's yet: no light on a cable; over Bluetooth the first light, until a real controller has shown that it stays connected with none
static uint8_t s2_lights(int shown, BOOL wired) { return shown < 0 && wired ? 0 : s2_led_pattern[MAX(shown, 0)]; }
static int s2_blocked(void) { return !g_active || (g_front.blocked && g_front.blocked()); }
// Which Joy-Cons a pad holds, to the npad layer (dm_joy_attach): a Pro Controller 2 is 0. A pair stays both while one has dropped off (s2_pad_state.pair): told of one side only, the npad layer would
// show the game a single Joy-Con, which the game turns sideways. The missing one has nothing pressed and its sensor lies flat (hle_hid.c), and it goes on where it was when it is back
static void s2_sync_sides(s2_pad *p) {
    int pl = g_joy ? s2_player(p) : -1; if (pl < 0) return;
    const s2_dev *half[2] = {&p->st.left, &p->st.right};
    for (int s = 0; s < 2; s++) if (half[s]->have) dm_joy_colors(pl, s, half[s]->colored ? half[s]->rgb : NULL);
    dm_joy_attach(pl, p->st.pro.have ? 0 : (uint32_t)((p->st.left.have || p->st.pair ? 1 : 0) | (p->st.right.have || p->st.pair ? 2 : 0) | DM_JOY_2 | (p->alone ? DM_JOY_ALONE : 0)));
}
static void s2_joy_release(int pl, int side) { if (g_joy && pl >= 0) { dm_joy_set(pl, side, 0, 0, 0); dm_motion_clear_joy(pl, side); } }
static void s2_pad_unlink(s2_pad *p) { s2_pad **link = &g_pads; while (*link && *link != p) link = &(*link)->next; if (*link) *link = p->next; }
// Which Joy-Con 2s play together, by their ids (s2_half_pick), both ways round, kept in the preferences from one evening to the next once the front end has started
static NSMutableDictionary<NSString *, NSString *> *g_partners;
static BOOL g_partners_keep;
static void s2_partners_set(NSString *a, NSString *b) {
    if (!a.length || !b.length || [a isEqualToString:b] || ([g_partners[a] isEqualToString:b] && [g_partners[b] isEqualToString:a])) return;
    if (!g_partners) g_partners = [NSMutableDictionary new];
    for (NSString *x in @[a, b]) { NSString *was = g_partners[x]; if (was) [g_partners removeObjectForKey:was]; }   // whoever either played with before is free again
    g_partners[a] = b; g_partners[b] = a;
    if (g_partners_keep) [NSUserDefaults.standardUserDefaults setObject:g_partners forKey:@"sw2.partners"];
}
static NSString *s2_half_id(s2_pad *p);
static void s2_pad_marks(s2_pad *p);
static s2_pad *s2_pad_for(uint16_t pid, NSString *who) {   // a Joy-Con joins a pad that has the other one alone (not split off by SL + SR) and is its to join (s2_half_pick); anything else starts a pad
    if (pid != S2_PID_PRO) {
        enum { MAX = 16 }; s2_pad *pad[MAX]; int n = 0;
        for (s2_pad *p = g_pads; p; p = p->next)
            if (n < MAX && !p->alone && !p->st.pro.have && (pid == S2_PID_JOYCON_L ? p->st.right.have && !p->st.left.have : p->st.left.have && !p->st.right.have)) pad[n++] = p;
        s2_half half[MAX]; s2_pad *oldest[MAX]; NSMutableArray *ids = [NSMutableArray new];   // ids: keeps the strings half points at
        for (int i = 0; i < n; i++) {   // the list has the newest first
            oldest[i] = pad[n - 1 - i]; NSString *is = s2_half_id(oldest[i]), *with = is ? g_partners[is] : nil;
            if (is) [ids addObject:is]; if (with) [ids addObject:with];
            half[i] = (s2_half){is.UTF8String, with.UTF8String};
        }
        int k = s2_half_pick(half, n, who.UTF8String, who ? g_partners[who].UTF8String : NULL);
        if (k >= 0) return oldest[k];
    }
    s2_pad *p = calloc(1, sizeof *p); if (!p) return NULL;
    snprintf(p->name, sizeof p->name, "%s", pid == S2_PID_PRO ? "Pro Controller 2" : "Joy-Con 2");
    p->next = g_pads; g_pads = p;
    return p;
}

@implementation S2Session {
    CBCharacteristic *_wr, *_rsp, *_inp; id<CBPeripheralDelegate> _ear;   // _ear: hands what the controller sends from Bluetooth's queue to the main one (a peripheral does not keep its delegate)
    NSMutableArray<S2Command *> *_queue;
    BOOL _pending; uint8_t _pendingCmd; NSUInteger _seq; void (^_cb)(NSData *);
    s2_cal _cal[2];
    dispatch_source_t _tick; uint64_t _reports; BOOL _handshaken; s2_rest _rest;
    s2_clock _clk; uint64_t _lost; char _serial[15]; uint64_t _restSaved; int _colored; uint8_t _rgb[9];   // sample times from the controller's clock; the serial its learned gyro offset is kept under; its colours (s2_info_colors)
    uint64_t _busySince;   // since when Bluetooth has not taken a rumble packet (s2_rumble_goes)
    CBCharacteristic *_vib; uint8_t _vseq; int _offLeft; s2_rumble_cursor _rcur;   // _rcur: where this controller is in its player's rumble log
    // The console's own command path (switch2_proto.h): its vibration + command channel and its side report. _viaVc: the first command got no answer on _wr before any reply
    // came back, so commands go to _vc from then on, and the side report gives its buttons, stick and motion (_sm: the last orientation of its compact motion)
    CBCharacteristic *_vc, *_side; BOOL _viaVc, _replied; s2_side_motion _sm;
    int _player;   // the player at the last read (playerSync): a pad waiting for its first button press (DM_PAD_PRESS_TO_JOIN) gets one later
    int16_t _mouseX, _mouseY; BOOL _mouseSeen, _mouseOn;   // the mouse sensor's counters at the last report; _mouseOn: it is turned on (features)
    s2_hold _hold;   // the choosing gesture this Joy-Con holds now (s2_gesture)
    uint32_t _ivLogged;   // the report interval last logged
    const s2_wired_ops *_ops; void *_ctx; uint64_t _wiredTs; int _wiredShown;   // on a cable: what sends for it, its last sample's time, the player its lights last showed (-1: none; -2: not written yet)
    NSString *_name;
    s2_cube_trigger _trig; int _owed;   // the GameCube controller's triggers, and what its motor is owed over Bluetooth (s2_cube_motor)
    BOOL _heard;   // its answers are asked for
    uint64_t _aliveOwed;   // since when the write that keeps the link up is due, 0: it is not (aliveTick)
}
- (void)dealloc { if (_tick) dispatch_source_cancel(_tick); [self saveRest]; }
// How it is known to its partner: its serial number, else what Bluetooth calls it
- (NSString *)ident { return s2_serial_usable(_serial) ? @(_serial) : _peripheral.identifier.UUIDString; }   // nil: on a cable without a usable serial number
- (BOOL)wired { return _ops != NULL; }
- (void)is:(uint16_t)pid { _model = pid; _pid = pid == S2_PID_GAMECUBE ? S2_PID_PRO : pid; }
- (instancetype)initWired:(const s2_wired_info *)w ops:(const s2_wired_ops *)ops ctx:(void *)ctx {
    if (!(self = [super init])) return nil;
    _key = [NSUUID UUID]; [self is:w->pid]; _use = S2_ADV_WAKE; _ops = ops; _ctx = ctx; _name = @(w->name); _queue = [NSMutableArray new]; _wiredShown = -2;
    memcpy(_serial, w->serial, sizeof _serial); _serial[sizeof _serial - 1] = 0; memcpy(_cal, w->cal, sizeof _cal); _colored = w->colored; memcpy(_rgb, w->rgb, sizeof _rgb);
    if (![self keptRest] && w->gyro_known) { memcpy(_rest.bias, w->gyro, sizeof _rest.bias); _rest.have = 1; }
    return self;
}
- (instancetype)initWith:(CBPeripheral *)p pid:(uint16_t)pid use:(int)use {
    if ((self = [super init])) { _peripheral = p; _key = p.identifier; [self is:pid]; _use = use; _ear = s2_ear(self); p.delegate = _ear ?: self; _queue = [NSMutableArray new]; s2_cal_default(&_cal[0]); s2_cal_default(&_cal[1]); }
    return self;
}
- (void)begin {
    [_peripheral discoverServices:nil];
    __weak S2Session *w = self;   // a controller that connects but never finishes the handshake is dropped
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 20 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{ S2Session *s = w; if (s && !s->_handshaken) [s fail:@"handshake timed out"]; });
}
- (void)fail:(NSString *)why {
    LOG("[sw2] %s: %s", s2_kind(_model), why.UTF8String);
    if (_ops) { s2_session_closed(self); return; }
    [g_central cancelPeripheralConnection:_peripheral];   // didDisconnect cleans up; a session that never connected is dropped there too
    if (!_live) s2_session_closed(self);
}
- (void)teardown {
    if (_tick) { dispatch_source_cancel(_tick); _tick = nil; }
    if (_pad) {
        s2_pad *p = _pad; _pad = NULL;
        int player = s2_player(p);
        s2_dev *d = s2_dev_of(p, _pid); memset(d, 0, sizeof *d);
        if (player >= 0) dm_motion_clear_hid(player);
        if (_pid != S2_PID_PRO) s2_joy_release(player, _pid == S2_PID_JOYCON_R);
        if (s2_pad_empty(p)) {
            if (player >= 0 && g_joy) dm_joy_attach(player, 0);
            s2_pad_unlink(p);
            if (g_front.detach) g_front.detach(p);
            free(p);
        } else {   // the other half plays on, upright as before (s2_pad_state.pair)
            LOG("[sw2] %s is gone: the other Joy-Con of the pair plays on as it was held (SL + SR for three seconds: sideways, on its own)", s2_kind(_model));
            s2_pad_marks(p); s2_sync_sides(p); if (g_front.read) g_front.read(p);
        }
    }
}
// ---- commands: one in flight (the controller has one reply channel) ----
- (void)send:(uint8_t)cmd sub:(uint8_t)sub payload:(const uint8_t *)pl len:(size_t)n done:(void (^)(NSData *))done {
    if (_ops) { _ops->command(_ctx, cmd, sub, pl, n); if (done) done([NSData data]); return; }
    S2Command *c = [S2Command new]; c.cmd = cmd; c.sub = sub; c.payload = [NSData dataWithBytes:pl length:n]; c.done = done;
    [_queue addObject:c]; [self pump];
}
- (size_t)frameCmd:(uint8_t *)out cap:(size_t)cap cmd:(uint8_t)cmd sub:(uint8_t)sub payload:(const uint8_t *)pl len:(size_t)n {
    return _viaVc ? s2_command_vc(out, cap, cmd, sub, pl, n) : s2_command(out, cap, cmd, sub, pl, n);
}
- (void)pump {
    CBCharacteristic *ch = _viaVc ? _vc : _wr;
    if (_pending) return;
    if (_aliveOwed && (!_queue.count || now_ns() - _aliveOwed >= S2_ALIVE_LATE_NS)) [self keepAlive];
    if (!_queue.count || !ch) return;
    S2Command *c = _queue.firstObject; [_queue removeObjectAtIndex:0];
    uint8_t f[S2_VC_PREFIX + 8 + 255]; size_t n = [self frameCmd:f cap:sizeof f cmd:c.cmd sub:c.sub payload:c.payload.bytes len:c.payload.length];
    if (!n) { if (c.done) c.done(nil); [self pump]; return; }
    if (c.cmd == S2_CMD_LEDS) _aliveOwed = 0;   // whoever asked for the lights: this write keeps the link up
    _pending = YES; _pendingCmd = c.cmd; _cb = c.done; NSUInteger mine = ++_seq; uint8_t id = c.cmd;
    __weak S2Session *w = self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
        S2Session *s = w; if (!s || !s->_pending || s->_seq != mine) return;
        if (!s->_viaVc && !s->_replied && s->_vc && s->_pid != S2_PID_PRO) {   // no answer to the first command on the shared channel: resend on the console's channel and take its side report
            LOG("[sw2] %s: command 0x%02x got no answer on the command channel: commands go to the vibration + command channel, as the console sends them", s2_kind(s->_model), id);
            s->_viaVc = YES; s->_pending = NO; s->_cb = nil; [s->_queue insertObject:c atIndex:0];
            if (s->_side) [s->_peripheral setNotifyValue:YES forCharacteristic:s->_side];
            [s pump]; return;
        }
        s->_pending = NO; void (^d)(NSData *) = s->_cb; s->_cb = nil;
        if (d) { LOG("[sw2] %s: command 0x%02x timed out", s2_kind(s->_model), id); d(nil); }   // (the write that keeps the link up has nobody waiting for its answer, and the next one is a second away)
        [s pump];
    });
    [_peripheral writeValue:[NSData dataWithBytes:f length:n] forCharacteristic:ch type:CBCharacteristicWriteWithoutResponse];
}
// The write that keeps the link up: a controller hangs up after about ten seconds without one from the host, so the lights are written once a second. Never between a command and its answer (the
// controller has one reply channel): it waits until no command is out or in line, and goes after that answer, or its timeout (pump). In a long line of commands it goes between two of them once it is
// S2_ALIVE_LATE_NS late. A command is given up after two seconds, so there are never more than six from one of these writes to the next, and every command is a write of its own.
// It is a command like any other, and the next one waits for its answer: an answer names only its command, so of two writes of the lights that are out at once, the first one's answer would end the second.
// Where the next command in line writes the lights anyway, that one does it
- (void)aliveTick {
    if (!_aliveOwed) _aliveOwed = now_ns();
    if (!_mouseOn && [self features] != S2_FEATURES) [self mouseOn];
    [self pump];
}
- (void)keepAlive {
    if (!_pad) { _aliveOwed = 0; return; }
    if (_queue.firstObject.cmd == S2_CMD_LEDS) return;
    uint8_t l[4] = {s2_lights(s2_shown(_pad, _pid), self.wired), 0, 0, 0};
    S2Command *c = [S2Command new]; c.cmd = S2_CMD_LEDS; c.sub = S2_SUB_LEDS_SET; c.payload = [NSData dataWithBytes:l length:4];
    [_queue insertObject:c atIndex:0];   // (pump sends it now)
}
- (void)readMemory:(uint8_t)len at:(uint32_t)addr done:(void (^)(NSData *))done {
    uint8_t p[8]; s2_memory_payload(p, len, addr);
    [self send:S2_CMD_MEMORY sub:S2_SUB_MEMORY_READ payload:p len:8 done:^(NSData *r) {
        done(r.length >= S2_REPLY_DATA + len && ((const uint8_t *)r.bytes)[8] == len ? [r subdataWithRange:NSMakeRange(S2_REPLY_DATA, len)] : nil);
    }];
}
- (void)readCal:(int)slot done:(void (^)(void))done {   // the stick's factory block (its parameters and calibration), then the user's calibration (s2_cal_from_flash), the second stick's from either of its two places (s2_cal_user2)
    __weak S2Session *w = self;
    uint32_t user = slot ? S2_ADDR_USER_STICK2 : S2_ADDR_USER_STICK1, factory = slot ? S2_ADDR_STICK2 : S2_ADDR_STICK1;
    [self readMemory:S2_STICK_BLOCK at:factory done:^(NSData *f) {
        S2Session *s = w; if (!s) return;
        [s readMemory:slot ? S2_USER_STICK2_SPAN : S2_USER_CAL at:user done:^(NSData *u) {
            S2Session *s2 = w; if (!s2) return;
            s2_cal *c = &s2->_cal[slot];
            const uint8_t *own = slot ? s2_cal_user2(u.bytes, u.length) : u.bytes;
            int from = s2_cal_from_flash(f.bytes, f.length, own, own ? S2_USER_CAL * (u.length >= S2_USER_CAL) : 0, c);
            LOG("[sw2] %s: stick %d calibration from the %s, dead zone %.1f %% of its travel (%s)", s2_kind(s2->_model), slot, from == 2 ? "user's" : from ? "factory's" : "typical values",
                s2_cal_dead_share(c) * 100, s2_cal_dead_own(c) > 0 ? "its own" : "the default");
            done();
        }];
    }];
}
- (void)setLEDs:(void (^)(void))done {
    int p = s2_shown(_pad, _pid); _wiredShown = p; uint8_t pl[4] = {s2_lights(p, self.wired), 0, 0, 0};
    [self send:S2_CMD_LEDS sub:S2_SUB_LEDS_SET payload:pl len:4 done:^(NSData *r) { (void)r; if (done) done(); }];
}
// After the front end's read(): it may have given the pad a player at its first button press (DM_PAD_PRESS_TO_JOIN), and the pad's Joy-Con styles and player lights follow
- (void)playerSync {
    int player = s2_player(_pad); if (player == _player) return;
    _player = player;
    _rcur = (s2_rumble_cursor){0};
    if (player >= 0) { s2_sync_sides(_pad); [self setLEDs:nil]; }
}
- (void)handshake {
    __weak S2Session *w = self;
    [self readMemory:0x40 at:S2_ADDR_INFO done:^(NSData *info) {
        S2Session *s = w; if (!s) return;
        uint16_t vid, pid; char serial[15];
        if (!info || !s2_info_parse(info.bytes, info.length, &vid, &pid, serial) || vid != S2_VENDOR_ID) { [s fail:@"the controller did not answer the identity read"]; return; }
        if (pid != s->_model) LOG("[sw2] advertised 0x%04x but identifies as 0x%04x", s->_model, pid);
        [s is:pid]; pid = s->_pid; memcpy(s->_serial, serial, sizeof s->_serial);
        for (S2Session *o in g_sessions.allValues) if (o.wired && [s twin:o]) { [s fail:@"it is plugged in, and plays over its cable"]; [g_missing removeObject:s->_key]; return; }
        if (pid != S2_PID_PRO) {
            s->_colored = s2_info_colors(info.bytes, info.length, s->_rgb);
            if (s->_colored) LOG("[sw2] %s: colours body #%02x%02x%02x, buttons #%02x%02x%02x, accent #%02x%02x%02x", s2_kind(pid), s->_rgb[0], s->_rgb[1], s->_rgb[2], s->_rgb[3], s->_rgb[4], s->_rgb[5], s->_rgb[6], s->_rgb[7], s->_rgb[8]);
            else LOG("[sw2] %s: no colours in its memory, the usual ones are shown", s2_kind(pid));
        }
        void (^calibrate0)(void) = ^{ S2Session *a = w; if (!a) return;
            if (a->_viaVc) {   // a controller that needed the console's channel keeps no stick calibration in its memory (its blocks read as filler, and its stick drifted with them)
                s2_cal_default(&a->_cal[0]); s2_cal_default(&a->_cal[1]);
                LOG("[sw2] %s: its stored stick calibration is not used (the controller keeps none): typical values", s2_kind(a->_model));
                [a finish]; return;
            }
            [a readCal:0 done:^{ S2Session *b = w; if (!b) return;
                void (^next)(void) = ^{ S2Session *c = w; if (!c) return; [c finish]; };
                if (b->_pid == S2_PID_PRO) [b readCal:1 done:next]; else next();
            }];
        };
        void (^calibrate)(void) = ^{ S2Session *a = w; if (!a) return; [a seedRest:calibrate0]; };
        void (^afterBond)(void) = ^{ S2Session *a = w; if (!a) return; [a clearShipment:calibrate]; };
        if (s->_use == S2_ADV_PAIR) [s bond:afterBond]; else afterBond();
    }];
}
// The gyro offset before the controller has lain still for a second (s2_rest): the one learned for this controller in an earlier session, kept under its serial number,
// else its factory offset where that matches the rest offset (s2_gyro_cal_usable), else none until it rests. Either way s2_rest keeps refining it
- (BOOL)keptRest {
    NSString *key = [NSString stringWithFormat:@"sw2.gyroOffset.%s", _serial];
    NSArray *kept = _serial[0] ? [NSUserDefaults.standardUserDefaults arrayForKey:key] : nil;
    if (kept.count == 3) {
        for (int i = 0; i < 3; i++) _rest.bias[i] = [kept[i] floatValue];
        _rest.have = 1;
        LOG("[sw2] %s: gyro offset %.1f, %.1f, %.1f counts, as learned in an earlier session", s2_kind(_model), _rest.bias[0], _rest.bias[1], _rest.bias[2]);
        return YES;
    }
    return NO;
}
- (void)seedRest:(void (^)(void))done {
    if ([self keptRest]) { done(); return; }
    __weak S2Session *w = self;
    [self readMemory:0x10 at:S2_ADDR_GYRO_CAL done:^(NSData *d) {
        S2Session *s = w; if (!s) return;
        float off[3];
        if (d && s2_gyro_cal_parse(d.bytes, d.length, off)) {
            if (s2_gyro_cal_usable(s->_pid)) {
                memcpy(s->_rest.bias, off, sizeof off); s->_rest.have = 1;
                LOG("[sw2] %s: gyro offset %.1f, %.1f, %.1f counts, from its factory calibration", s2_kind(s->_model), off[0], off[1], off[2]);
            } else LOG("[sw2] %s: factory gyro offset %.1f, %.1f, %.1f counts not used for this controller; it is learned once the controller rests", s2_kind(s->_model), off[0], off[1], off[2]);
        } else LOG("[sw2] %s: no usable factory gyro offset; it is learned once the controller rests", s2_kind(s->_model));
        done();
    }];
}
- (void)saveRest {
    if (!_serial[0] || !_rest.have) return;
    [NSUserDefaults.standardUserDefaults setObject:@[@(_rest.bias[0]), @(_rest.bias[1]), @(_rest.bias[2])] forKey:[NSString stringWithFormat:@"sw2.gyroOffset.%s", _serial]];
}
// Sync is held on this controller (its advertisement named no host): give it this host's address and fresh keys, as the console does (switch2_proto.h, Bonding)
- (void)bond:(void (^)(void))done {
    __weak S2Session *w = self;
    uint8_t host[S2_PAIR_HOST_LEN], k1[16], k2[16], key1[S2_PAIR_KEY_LEN], key2[S2_PAIR_KEY_LEN], last = 0;
    arc4random_buf(k1, sizeof k1); arc4random_buf(k2, sizeof k2);
    s2_pair_host_payload(host, g_host); s2_pair_key_payload(key1, k1); s2_pair_key_payload(key2, k2);
    NSData *z = [NSData dataWithBytes:&last length:1], *h = [NSData dataWithBytes:host length:sizeof host], *a = [NSData dataWithBytes:key1 length:sizeof key1], *b = [NSData dataWithBytes:key2 length:sizeof key2];
    void (^step)(NSData *, const char *, void (^)(void)) = ^(NSData *r, const char *what, void (^next)(void)) {
        S2Session *s = w; if (!s) return;
        if (!r) { LOG("[sw2] %s: pairing stopped at %s (no answer): it plays now, but needs Sync again next time", s2_kind(s->_model), what); done(); return; }
        next();
    };
    [self send:S2_CMD_PAIR sub:S2_SUB_PAIR_HOST payload:h.bytes len:h.length done:^(NSData *r1) { step(r1, "the host address", ^{
        S2Session *s = w; if (!s) return;
        [s send:S2_CMD_PAIR sub:S2_SUB_PAIR_KEY1 payload:a.bytes len:a.length done:^(NSData *r2) { step(r2, "the first key", ^{
            S2Session *t = w; if (!t) return;
            [t send:S2_CMD_PAIR sub:S2_SUB_PAIR_KEY2 payload:b.bytes len:b.length done:^(NSData *r3) { step(r3, "the second key", ^{
                S2Session *u = w; if (!u) return;
                [u send:S2_CMD_PAIR sub:S2_SUB_PAIR_DONE payload:z.bytes len:z.length done:^(NSData *r4) { step(r4, "the last step", ^{
                    S2Session *v = w; if (!v) return;
                    LOG("[sw2] %s paired with this Mac: from now on a press of any of its buttons connects it, no Sync needed", s2_kind(v->_model));
                    done();
                }); }];
            }); }];
        }); }];
    }); }];
}
// A factory-new controller that has never paired with a Switch 2 console ships with 00 00 00 00 at S2_ADDR_SHIPMENT and ignores button presses while asleep, even after
// bonding (switch2_proto.h, s2_shipment_active). Send the console's BLE init commands (0x07/0x01, then 0x16/0x01 if still set) and re-read 0x1FD000 after each, never
// issuing a raw flash erase. Skipped on _viaVc (third-party controllers with filler memory) and S2_ADV_TAKE and S2_ADV_BACK (unbonded).
- (void)clearShipment:(void (^)(void))done {
    if (_viaVc || (_use != S2_ADV_PAIR && _use != S2_ADV_WAKE)) { done(); return; }
    __weak S2Session *w = self;
    [self readMemory:S2_SHIPMENT_CHECK at:S2_ADDR_SHIPMENT done:^(NSData *d) {
        S2Session *s = w; if (!s) return;
        if (!d || !s2_shipment_active(d.bytes, d.length)) { done(); return; }
        LOG("[sw2] %s: factory shipping mode is set at 0x%06x: sending console BLE init", s2_kind(s->_model), S2_ADDR_SHIPMENT);
        [s send:S2_CMD_INIT_07 sub:S2_SUB_INIT payload:NULL len:0 done:^(NSData *r1) {
            (void)r1; S2Session *t = w; if (!t) return;
            [t readMemory:S2_SHIPMENT_CHECK at:S2_ADDR_SHIPMENT done:^(NSData *v1) {
                S2Session *u = w; if (!u) return;
                if (v1 && s2_shipment_cleared(v1.bytes, v1.length)) {
                    LOG("[sw2] %s: cleared factory shipping mode (0x%06x via 0x07/0x01): button presses now wake it", s2_kind(u->_model), S2_ADDR_SHIPMENT);
                    done(); return;
                }
                [u send:S2_CMD_INIT_16 sub:S2_SUB_INIT payload:NULL len:0 done:^(NSData *r2) {
                    (void)r2; S2Session *v = w; if (!v) return;
                    [v readMemory:S2_SHIPMENT_CHECK at:S2_ADDR_SHIPMENT done:^(NSData *v2) {
                        S2Session *z = w; if (!z) return;
                        if (v2 && s2_shipment_cleared(v2.bytes, v2.length))
                            LOG("[sw2] %s: cleared factory shipping mode (0x%06x via 0x16/0x01): button presses now wake it", s2_kind(z->_model), S2_ADDR_SHIPMENT);
                        else if (v2 && v2.length >= 4) {
                            const uint8_t *b = v2.bytes;
                            LOG("[sw2] %s: factory shipping mode at 0x%06x did not clear (%02x %02x %02x %02x): button presses may not wake it until paired with a Switch 2 console",
                                s2_kind(z->_model), S2_ADDR_SHIPMENT, b[0], b[1], b[2], b[3]);
                        } else
                            LOG("[sw2] %s: factory shipping mode at 0x%06x could not be re-read: button presses may not wake it until paired with a Switch 2 console",
                                s2_kind(z->_model), S2_ADDR_SHIPMENT);
                        done();
                    }];
                }];
            }];
        }];
    }];
}
// The features this controller reports: a Joy-Con 2's mouse sensor too once the game reads the sensors (dm_joy_mouse_wanted; the Pro Controller 2 has none), as the console
// turns it on only for a game that uses it. Once on, it stays on while the controller is connected
- (uint8_t)features {
    if (_pid != S2_PID_PRO && dm_joy_mouse_wanted()) _mouseOn = YES;
    return _mouseOn ? S2_FEATURES | S2_FEATURE_MOUSE : S2_FEATURES;
}
// The game set up the mouse sensors after this controller connected: the handshake's two feature commands again, with the sensor's bit
- (void)mouseOn {
    __weak S2Session *w = self;
    uint8_t fe[4] = {S2_FEATURES | S2_FEATURE_MOUSE, 0, 0, 0};
    [self send:S2_CMD_FEATURE sub:S2_SUB_FEATURE_SET payload:fe len:4 done:^(NSData *r1) {
        (void)r1; S2Session *s = w; if (!s) return;
        uint8_t on[4] = {S2_FEATURES | S2_FEATURE_MOUSE, 0, 0, 0};
        [s send:S2_CMD_FEATURE sub:S2_SUB_FEATURE_ENABLE payload:on len:4 done:^(NSData *r2) { S2Session *t = w; if (t) LOG("[sw2] %s: mouse sensor %s", s2_kind(t->_model), r2 ? "on" : "not turned on (no answer)"); }];
    }];
}
- (void)finish {
    __weak S2Session *w = self;
    uint8_t feat = [self features];
    uint8_t pl[4] = {feat, 0, 0, 0};
    [self send:S2_CMD_FEATURE sub:S2_SUB_FEATURE_SET payload:pl len:4 done:^(NSData *r1) {
        S2Session *s = w; if (!s) return; (void)r1;
        uint8_t on[4] = {feat, 0, 0, 0};
        [s send:S2_CMD_FEATURE sub:S2_SUB_FEATURE_ENABLE payload:on len:4 done:^(NSData *r2) {
            S2Session *t = w; if (!t) return;
            if (!r2) { [t fail:@"enabling the features was refused"]; return; }
            [t attachPad];
        }];
    }];
}
// The same controller, over another way
- (BOOL)twin:(S2Session *)o { return o != self && o->_pid == _pid && s2_serial_usable(_serial) && !strcmp(o->_serial, _serial); }
// Plugged in while it plays over Bluetooth: its pad, and so its player, goes on over the cable, and the Bluetooth connection is let go
- (s2_pad *)takeOver {
    if (!_ops) return NULL;
    for (S2Session *o in g_sessions.allValues) {
        if (o->_ops || ![self twin:o]) continue;
        s2_pad *p = o->_pad; o->_pad = NULL; o->_live = NO;
        LOG("[sw2] %s: plugged in, its cable takes over from Bluetooth", s2_kind(_model));
        [g_central cancelPeripheralConnection:o->_peripheral]; o->_peripheral.delegate = nil;
        [o teardown]; [g_sessions removeObjectForKey:o->_key];
        return p;
    }
    return NULL;
}
static NSString *s2_half_id(s2_pad *p) {   // the id of the one Joy-Con a pad has
    for (S2Session *s in g_sessions.allValues) if (s->_pad == p && s->_live) return [s ident];
    return nil;
}
// After a controller came to a pad or left it: whether it is a pair now (once one it stays one until it is split, s2_pad_state.pair), who plays with whom from now on, and whether one is on a cable
static void s2_pad_marks(s2_pad *p) {
    NSString *l = nil, *r = nil; p->wired = 0;
    for (S2Session *s in g_sessions.allValues) if (s->_pad == p) { if (s->_ops) p->wired = 1; if (s->_pid == S2_PID_JOYCON_L) l = [s ident]; else if (s->_pid == S2_PID_JOYCON_R) r = [s ident]; }
    if (p->st.left.have && p->st.right.have) { p->st.pair = 1; s2_partners_set(l, r); }
}
- (void)attachPad {
    s2_pad *p = [self takeOver]; BOOL taken = p != NULL;
    if (!p) p = s2_pad_for(_pid, [self ident]);
    if (!p) { [self fail:@"out of memory"]; return; }
    BOOL fresh = s2_pad_empty(p); if (fresh && _name) snprintf(p->name, sizeof p->name, "%s", _name.UTF8String);
    else if (fresh && _model == S2_PID_GAMECUBE) snprintf(p->name, sizeof p->name, "%s", s2_kind(_model));
    s2_dev *d = s2_dev_of(p, _pid); memset(d, 0, sizeof *d);
    d->have = 1; d->pid = _pid; d->cal[0] = _cal[0]; d->cal[1] = _cal[1]; d->colored = _colored; memcpy(d->rgb, _rgb, sizeof d->rgb); s2_dev_rest(d);
    _pad = p; _live = YES; _handshaken = YES; [g_missing removeObject:_key];
    s2_pad_marks(p);
    s2_rumble_timer();
    if (fresh) {
        if (!g_front.attach || !g_front.attach(p)) { LOG("[sw2] %s: no free player, not used", s2_kind(_model)); [self fail:@"all players are taken"]; return; }
    } else if (g_front.read) g_front.read(p);
    if (!_ops) { if (!g_known) g_known = [NSMutableSet new]; [g_known addObject:_key]; }
    s2_sync_sides(p);
    _player = s2_player(p);
    if (_player < 0) LOG("[sw2] %s connected: a player once a button is pressed%s", s2_kind(_model), fresh || taken ? "" : " (joined the Joy-Con already there)");
    else LOG("[sw2] %s connected: player %d%s", s2_kind(_model), _player + 1, fresh || taken ? "" : " (joined the Joy-Con already there)");
    [self setLEDs:nil];
    if (_ops) {   // a cable needs no keeping alive: its lights are written when they change
        __weak S2Session *c = self;
        _tick = s2_every(1.0, 0.1, ^{ [c wiredTick]; });
        return;
    }
    if (!_viaVc) [_peripheral setNotifyValue:YES forCharacteristic:_inp];
    __weak S2Session *w = self;
    if (_tick) dispatch_source_cancel(_tick);
    _tick = s2_every(1.0, 0.1, ^{ [w aliveTick]; });
}
- (void)wiredTick {
    int shown = s2_shown(_pad, _pid);
    if (shown != _wiredShown) [self setLEDs:nil];
    if (!_mouseOn && [self features] != S2_FEATURES) [self mouseOn];
}
// Every 15 ms: this controller's share of the player's motors (s2_rumble_pick) over its next three 5 ms slots (switch2_proto.h, Rumble timing).
// A buzz ends with three packets of silence, since one write without response can be lost
- (void)rumbleTick {
    if (!_live || !_pad || (!_vib && !_ops)) return;
    int pl = s2_player(_pad);
    s2_haptic a[3], b[3]; int on = 0;
    if (pl >= 0 && pl < DM_PLAYERS && !g_last_rumble) {
        const s2_dev *dev = s2_dev_of(_pad, _pid); unsigned motors = s2_rumble_motors(&_pad->st, dev);
        s2_rumble_resync(&_rcur, now_ns(), S2_RUMBLE_LAG_NS);
        for (int k = 0; k < 3; k++) {
            os_unfair_lock_lock(&g_rlog_lock); s2_rumble_slot(&g_rlog[pl], &_rcur, motors); os_unfair_lock_unlock(&g_rlog_lock);
            s2_rumble_pick(&_pad->st, dev, _rcur.now, &a[k], &b[k]);
            s2_rumble_limit(&a[k]); s2_rumble_limit(&b[k]);
            on |= s2_haptic_on(&a[k]) || s2_haptic_on(&b[k]);
        }
    } else {
        _rcur = (s2_rumble_cursor){0};
        memset(a, 0, sizeof a); memset(b, 0, sizeof b);
    }
    if (on) _offLeft = 3; else if (_offLeft <= 0) return;
    if (_ops) { if (!on) _offLeft--; g_rstat.sent++; _ops->rumble(_ctx, a, b); return; }
    BOOL ready = _peripheral.canSendWriteWithoutResponse; if (!ready) g_rstat.busy++;
    if (!s2_rumble_goes(now_ns(), ready, &_busySince)) return;   // (a packet of silence that is left out is still to be sent)
    if (!on) _offLeft--;
    uint8_t pk[33]; size_t n = _model == S2_PID_GAMECUBE ? s2_cube_packet(pk, a, b, _vseq++, &_owed) : s2_rumble_packet3(pk, a, b, _vseq++);
    g_rstat.sent++;
    [_peripheral writeValue:[NSData dataWithBytes:pk length:n] forCharacteristic:_vib type:CBCharacteristicWriteWithoutResponse];
}
// The app is ending and no tick comes any more: the packet of silence. When macOS takes none now, it may drop one written anyway (writeValue:forCharacteristic:type:), so that one waits until it does, away
// from the main thread. macOS's answer can stay "no" (s2_rumble_goes), so after 200 ms it goes out all the same. out hears of it (dm_haptics_apple_shutdown waits 250 ms). 20 ms more: a write is handed to
// Bluetooth's own program, and this one must not be gone before that
#define S2_LAST_WAIT_NS 200000000ull
- (void)rumbleLast:(dispatch_group_t)out {
    int left = _offLeft; [self rumbleTick];
    if (!_live || !_vib || _ops || left <= 0) return;   // it did not buzz, or its cable has the packet
    CBPeripheral *to = _peripheral; CBCharacteristic *vib = _vib; NSData *owed = nil;
    if (_offLeft == left) {
        const s2_haptic z[3] = {0}; uint8_t pk[33]; size_t n = _model == S2_PID_GAMECUBE ? s2_cube_packet(pk, z, z, _vseq++, &_owed) : s2_rumble_packet3(pk, z, z, _vseq++);
        owed = [NSData dataWithBytes:pk length:n]; _offLeft--;
    }
    dispatch_group_async(out, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        if (owed) {
            uint64_t t0 = clock_gettime_nsec_np(CLOCK_UPTIME_RAW); while (!to.canSendWriteWithoutResponse && clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - t0 < S2_LAST_WAIT_NS) usleep(2000);
            [to writeValue:owed forCharacteristic:vib type:CBCharacteristicWriteWithoutResponse];
        }
        usleep(20000);
    });
}
// A Joy-Con's side report as the common report (s2_side_to_common): its buttons, its stick and its motion; the clock is the host's, as the side report has no millisecond clock
- (void)sideReport:(NSData *)d {
    uint8_t out[63];
    if (!s2_side_to_common(d.bytes, d.length, _pid == S2_PID_JOYCON_R, (uint32_t)(now_ns() / 1000000ull), g_gyro, &_sm, out)) return;
    [self take:out len:sizeof out at:0];
}
- (void)report:(NSData *)d { [self take:d.bytes len:d.length at:0]; }
// A common report. at: when it came, on a cable, where one comes every 4 ms on the bus's own clock and none waits for a radio, so that is its sample's time; over Bluetooth 0 (s2_clock)
- (void)take:(const uint8_t *)b len:(size_t)len at:(uint64_t)at {
    s2_report r; if (!_pad || !s2_report_parse(b, len, &r)) return;
    if (_model == S2_PID_GAMECUBE) { if (!_ops) r.buttons = s2_cube_buttons(r.buttons); s2_cube_triggers(&_trig, &r); }   // (on a cable s2_usb_common has seen to its buttons)
    s2_dev *dev = s2_dev_of(_pad, _pid); dev->r = r; _reports++;
    unsigned lost = 0, second = S2_USB_HZ; uint64_t ts;   // second: the reports of one
    if (_ops) ts = _wiredTs = at > _wiredTs ? at : _wiredTs + 1000;
    else { ts = s2_clock_sample(&_clk, r.clock_ms, now_ns(), &lost); second = s2_clock_reports(&_clk, 1000); }
    _lost += lost;
    uint32_t iv = s2_clock_interval(&_clk);
    if (_clk.iv && (iv + 2 < _ivLogged || iv > _ivLogged + 2)) { _ivLogged = iv; LOG("[sw2] %s: a report every %u ms (%u a second)", s2_kind(_model), iv, 1000 / iv); }
    int had = _rest.have; float was[3] = {_rest.bias[0], _rest.bias[1], _rest.bias[2]};
    if (_ops || _clk.iv) { _rest.need = (int)second; s2_rest_update(&_rest, r.raw); }   // from the second report: a second of rest is counted at the link's rate
    if (_rest.have && (!had || was[0] != _rest.bias[0] || was[1] != _rest.bias[1] || was[2] != _rest.bias[2]) && ts - _restSaved > 30000000000ull) { [self saveRest]; _restSaved = ts; }
    if (g_verbose && (_reports - 1) % second == 0) {   // the first report of each second
        // The bytes the parser does not read (0x18..0x2F around the battery, and past the sensor at 0x3C), in hex: whether a report carries more than one IMU sample, or the
        // sensor's own timestamp, is not known yet (the report has room for one 12-byte sample at 0x30)
        char hex[3 * 0x50 + 1] = ""; size_t o = 0;
        for (size_t i = 0x18; i < len && o + 4 < sizeof hex; i++) if (i < 0x30 || i >= 0x3C) o += (size_t)snprintf(hex + o, sizeof hex - o, "%s%02x", i == 0x3C ? " | " : "", b[i]);
        LOG("[sw2] %s: clock %u ms, %llu reports lost so far; buttons 0x%08x sticks %u,%u %u,%u accel %d,%d,%d gyro %d,%d,%d battery %u mV mouse %d,%d %u,%u; %zu bytes, 0x18..0x2f %s", s2_kind(_model), r.clock_ms, (unsigned long long)_lost, r.buttons, r.lx, r.ly, r.rx, r.ry, r.raw[0], r.raw[1], r.raw[2], r.raw[3], r.raw[4], r.raw[5], r.battery_mv, r.mouse_x, r.mouse_y, r.mouse_q, r.mouse_s, len, hex);
    }
    [self playerSync];   // notice a slot cleared outside read() (front_mac.m Reassign Players) before read() assigns one again
    if (g_front.read) g_front.read(_pad);
    int player = s2_player(_pad), blocked = s2_blocked();
    [self playerSync];
    int right = _pid == S2_PID_JOYCON_R, joy = _pid != S2_PID_PRO && g_joy && player >= 0;
    if (joy && !blocked) {   // the Joy-Con's own buttons and stick, in its own frame, to the game before anything else: the sensors below take a lock the game's thread may hold
        int32_t st[2]; s2_joy_stick(dev, right, st);
        uint64_t jb = s2_joy_buttons(r.buttons, right);
        jb = g_front.padmap ? pad_map_apply_back(g_front.padmap, jb) : (jb & ~(DM_BTN_GL | DM_BTN_GR));
        dm_latency_stick(right ? LAT_JOY_R : LAT_JOY_L, player, st[0], st[1], 0, 0);
        dm_joy_set(player, right, jb, st[0], st[1]);
    }
    if (g_motion && !blocked && player >= 0 && s2_pad_motion_dev(&_pad->st, g_motion_right) == dev) {
        const int8_t *map = g_map_set ? g_map : s2_pad_map(&_pad->st, dev);
        float acc[3], rot[3]; s2_motion(r.raw, map, _rest.have ? _rest.bias : NULL, g_gyro, acc, rot);
        dm_motion_set_hid(player, acc, rot, ts);
    }
    if (!joy) return;
    if (!blocked) {   // its sensor, in its own frame too (upright: the pair's map)
        if (g_motion) { float acc[3], rot[3]; s2_motion(r.raw, g_map_set ? g_map : s2_map_pair, _rest.have ? _rest.bias : NULL, g_gyro, acc, rot); dm_motion_set_joy(player, right, acc, rot, ts); }
        // The mouse sensor, once it is on and reporting: the movement since the last report, none while lifted (the counters drift with no surface under them)
        if (_mouseOn && s2_mouse_present(&r)) {
            int on = s2_mouse_on_surface(&r);
            int32_t dx = _mouseSeen && on ? s2_mouse_delta(r.mouse_x, _mouseX) : 0, dy = _mouseSeen && on ? s2_mouse_delta(r.mouse_y, _mouseY) : 0;
            dm_joy_mouse(player, right, dx, dy, DM_JOYMOUSE_CONNECTED | (on ? DM_JOYMOUSE_ON_SURFACE : 0));
        }
    }
    _mouseSeen = _mouseOn && s2_mouse_present(&r); _mouseX = r.mouse_x; _mouseY = r.mouse_y;
    [self gesture:r.buttons right:right];
}
// SL + SR held on a Joy-Con of a pair: it plays alone. L on a left one alone and R on a right one alone, held together: they pair (switch2_proto.h, s2_gesture)
- (void)restGesture { s2_hold_rest(&_hold, _hold.kind); }
- (void)gesture:(uint32_t)b right:(int)right {
    s2_pad *p = _pad; int paired = s2_pad_paired(&p->st);
    const int kind = s2_gesture(b, right, paired); if (!g_active) { s2_hold_rest(&_hold, kind); return; }
    if (!s2_hold_update(&_hold, kind, now_ns()) || _hold.done) return;
    if (_hold.kind == S2_GESTURE_SPLIT) { _hold.done = 1; [self leavePair]; return; }
    for (S2Session *o in g_sessions.allValues) {   // the partner: the other side, alone, holding its own L or R as long
        if (o == self || !o->_live || !o->_pad || o->_pid == _pid || o->_pid == S2_PID_PRO || s2_pad_paired(&o->_pad->st)) continue;
        if (o->_hold.kind != S2_GESTURE_JOIN || o->_hold.done || now_ns() - o->_hold.since < S2_GESTURE_NS) continue;
        _hold.done = o->_hold.done = 1;
        int ps = s2_player(_pad), po = s2_player(o->_pad);   // the one with the later player (or none) moves into the other's pad
        S2Session *mover = (ps < 0 ? DM_PLAYERS : ps) > (po < 0 ? DM_PLAYERS : po) ? self : o, *stay = mover == self ? o : self;
        [mover joinPadOf:stay];
        return;
    }
}
- (void)leavePair {
    s2_pad *old = _pad; int was = s2_player(old), side = _pid == S2_PID_JOYCON_R;
    if (!old->st.left.have || !old->st.right.have) {   // the other one dropped off before: this one keeps the player, and is held sideways from now on
        old->st.pair = 0; old->alone = 1; s2_sync_sides(old); if (g_front.read) g_front.read(old);
        LOG("[sw2] %s plays alone now (SL + SR held)", s2_kind(_model));
        return;
    }
    s2_pad *p = calloc(1, sizeof *p); if (!p) return;
    snprintf(p->name, sizeof p->name, "%s", "Joy-Con 2");
    p->alone = 1; old->alone = 1; old->st.pair = 0;
    s2_dev *d = s2_dev_of(old, _pid), *nd = s2_dev_of(p, _pid); *nd = *d; memset(d, 0, sizeof *d);
    s2_joy_release(was, side); s2_sync_sides(old); if (g_front.read) g_front.read(old);
    p->next = g_pads; g_pads = p; _pad = p;
    if (!g_front.attach || !g_front.attach(p)) {   // no free player: back into the pair
        LOG("[sw2] %s: no free player to play alone, it stays in the pair", s2_kind(_model));
        s2_pad_unlink(p); *d = *nd; _pad = old; old->alone = 0; old->st.pair = 1; free(p); s2_sync_sides(old); return;
    }
    s2_pad_marks(old); s2_pad_marks(p); s2_sync_sides(p); _player = s2_player(p);
    if (g_front.read) g_front.read(p);
    [self playerSync];   // waiting for a press, the held SL + SR are that press: read() made it a player just now
    if (_player < 0) LOG("[sw2] %s plays alone once a button is pressed (SL + SR held); the other Joy-Con stays player %d", s2_kind(_model), was + 1);
    else LOG("[sw2] %s plays alone now: player %d (SL + SR held); the other Joy-Con stays player %d", s2_kind(_model), _player + 1, was + 1);
    [self setLEDs:nil];
}
- (void)joinPadOf:(S2Session *)stay {
    s2_pad *old = _pad, *into = stay->_pad; int was = s2_player(old), side = _pid == S2_PID_JOYCON_R;
    s2_dev *d = s2_dev_of(old, _pid), *nd = s2_dev_of(into, _pid); *nd = *d; memset(d, 0, sizeof *d);
    s2_joy_release(was, side);
    if (was >= 0) { dm_motion_clear_hid(was); if (g_joy) dm_joy_attach(was, 0); }
    s2_pad_unlink(old); if (g_front.detach) g_front.detach(old); free(old);
    into->alone = 0;
    _pad = into; s2_pad_marks(into); s2_sync_sides(into); if (g_front.read) g_front.read(into);
    LOG("[sw2] %s and %s play as one pair now: player %d (L + R held)", s2_kind(stay->_model), s2_kind(_model), s2_player(into) + 1);
    [self setLEDs:nil];
}
// ---- CBPeripheralDelegate ----
- (void)peripheral:(CBPeripheral *)p didDiscoverServices:(NSError *)e {
    if (e) { [self fail:[NSString stringWithFormat:@"service discovery: %@", e.localizedDescription]]; return; }
    for (CBService *s in p.services) [p discoverCharacteristics:nil forService:s];
}
- (void)peripheral:(CBPeripheral *)p didDiscoverCharacteristicsForService:(CBService *)s error:(NSError *)e {
    if (e) { [self fail:[NSString stringWithFormat:@"characteristic discovery: %@", e.localizedDescription]]; return; }
    CBUUID *wr = [CBUUID UUIDWithString:@S2_UUID_CMD_WR], *rs = [CBUUID UUIDWithString:@S2_UUID_CMD_RSP], *in = [CBUUID UUIDWithString:@S2_UUID_INPUT];
    CBUUID *vr = [CBUUID UUIDWithString:@S2_UUID_VIB_JOYCON_R], *vl = [CBUUID UUIDWithString:@S2_UUID_VIB_JOYCON_L], *vp = [CBUUID UUIDWithString:@S2_UUID_VIB_PRO], *vg = [CBUUID UUIDWithString:@S2_UUID_VIB_GAMECUBE];
    CBUUID *vcr = [CBUUID UUIDWithString:@S2_UUID_VC_JOYCON_R], *vcl = [CBUUID UUIDWithString:@S2_UUID_VC_JOYCON_L];
    CBUUID *sr = [CBUUID UUIDWithString:@S2_UUID_SIDE_JOYCON_R], *sl = [CBUUID UUIDWithString:@S2_UUID_SIDE_JOYCON_L];
    for (CBCharacteristic *c in s.characteristics) {
        if ([c.UUID isEqual:wr]) _wr = c; else if ([c.UUID isEqual:rs]) _rsp = c; else if ([c.UUID isEqual:in]) _inp = c;
        else if ([c.UUID isEqual:vr] || [c.UUID isEqual:vl] || [c.UUID isEqual:vp] || [c.UUID isEqual:vg]) _vib = c;
        else if ([c.UUID isEqual:vcr] || [c.UUID isEqual:vcl]) _vc = c;
        else if ([c.UUID isEqual:sr] || [c.UUID isEqual:sl]) _side = c;
    }
    if (_wr && _rsp && _inp && !_heard) { _heard = YES; [p setNotifyValue:YES forCharacteristic:_rsp]; }   // once a connection: every service that comes after this one would start another handshake, and each makes a pad
}
- (void)peripheral:(CBPeripheral *)p didUpdateNotificationStateForCharacteristic:(CBCharacteristic *)c error:(NSError *)e {
    if (e) { [self fail:[NSString stringWithFormat:@"notifications: %@", e.localizedDescription]]; return; }
    if (c == _rsp && !_live) [self handshake];
}
- (void)peripheral:(CBPeripheral *)p didUpdateValueForCharacteristic:(CBCharacteristic *)c error:(NSError *)e {
    if (!e) [self value:c.value of:c];
}
- (void)value:(NSData *)v of:(CBCharacteristic *)c {
    if (!v.length) return;
    if (c == _inp) { if (!_viaVc) [self report:v]; return; }
    if (c == _side) { if (_viaVc && _pid != S2_PID_PRO) [self sideReport:v]; return; }
    if (c == _rsp && _pending && s2_reply_is(v.bytes, v.length, _pendingCmd)) {
        _replied = YES; _pending = NO; void (^d)(NSData *) = _cb; _cb = nil;
        if (d) d(v);
        [self pump];
    }
}
- (void)peripheral:(CBPeripheral *)p didModifyServices:(NSArray<CBService *> *)invalidated { (void)invalidated; [self fail:@"the controller reset the link"]; }
@end

static void s2_session_closed(S2Session *s) {
    [s teardown]; if (!g_missing) g_missing = [NSMutableSet new]; if (!s.wired) [g_missing addObject:s.key];
    if (g_sessions[s.key] == s) { s.peripheral.delegate = nil; [g_sessions removeObjectForKey:s.key]; }   // (not a newer one of the same controller)
    s2_rumble_timer(); s2_scan_full();
}

// The scan listens all the time for the first minute, and for a minute after anything was heard from, or happened to, a Switch 2 controller; then every other second and a half, since listening takes
// air time from the controllers, headphones and mice that are connected, and not at all while a match is played with everyone there (s2_scan_want). A controller that wakes in a pause is heard at the end of it (it goes on for some seconds).
// That is without the front end's word; with it (dm_switch2_set_scan_hint) the scan goes by what is on the screen and who plays (s2_scan_plan)
#define S2_SCAN_S 1.5
#define S2_SCAN_FULL_NS 60000000000ull
static int g_scanning; static uint64_t g_scan_full; static dispatch_source_t g_scan_timer;
static void s2_scan_on(CBCentralManager *c) { [c scanForPeripheralsWithServices:nil options:@{CBCentralManagerScanOptionAllowDuplicatesKey: @YES}]; }   // a controller's wake is advertised for a short while: every advertisement counts
static int g_no_air;   // dm_switch2_bluetooth
int dm_switch2_bluetooth(void) { return g_no_air; }
static s2_scan_hint g_scan_hint; static uint64_t g_scan_pulse;
static int s2_half_waits(void) {   // one Joy-Con is there without its other half, and not because its player split it off. In the menus only: whoever starts a match with one Joy-Con plays with one
    for (s2_pad *p = g_pads; p; p = p->next) if (!p->alone && !p->st.pro.have && p->st.left.have != p->st.right.have) return 1;
    return 0;
}
static void s2_scan_step(void) {
    if (g_central.state != CBManagerStatePoweredOn) return;
    int rest, on; uint64_t next = (uint64_t)(S2_SCAN_S * NSEC_PER_SEC);
    if (g_scan_hint.set) { rest = g_scan_hint.in_match; on = s2_scan_plan(&g_scan_hint, now_ns(), g_scan_full, g_missing.count > 0 || (!rest && s2_half_waits()), &g_scan_pulse, &next); }
    else { rest = g_front.scan_rest && g_front.scan_rest(); on = s2_scan_want(now_ns(), g_scan_full, g_scanning, rest, g_missing.count > 0); }
    if (g_scan_timer) dispatch_source_set_timer(g_scan_timer, dispatch_time(DISPATCH_TIME_NOW, (int64_t)next), next, next < NSEC_PER_SEC ? NSEC_PER_SEC / 50 : NSEC_PER_SEC / 5);   // (a pulse ends on time)
    static int rested; if (rested != (rest && !on)) { rested = rest && !on; LOG("[sw2] the scan for controllers %s", rested ? "rests while a match is played" : "goes on"); }
    if (on == g_scanning) return;
    g_scanning = on; if (on) s2_scan_on(g_central); else [g_central stopScan];
}
static void s2_scan_full(void) { g_scan_full = now_ns() + S2_SCAN_FULL_NS; if (g_scan_timer && !g_scanning) s2_scan_step(); }
void dm_switch2_set_scan_hint(int in_match, int guide_open, int active_pad_count) {
    if (!NSThread.isMainThread) { dispatch_async(dispatch_get_main_queue(), ^{ dm_switch2_set_scan_hint(in_match, guide_open, active_pad_count); }); return; }
    s2_scan_hint h = {1, in_match != 0, guide_open != 0, active_pad_count > 0 ? active_pad_count : 0};
    int same = g_scan_hint.set && g_scan_hint.in_match == h.in_match && g_scan_hint.guide_open == h.guide_open && !g_scan_hint.pads == !h.pads;
    g_scan_hint = h; if (!same) s2_scan_step();
}

@interface S2Central : NSObject <CBCentralManagerDelegate>
@end
@implementation S2Central {
    NSMutableDictionary<NSUUID *, NSNumber *> *_tried;   // a controller whose connection failed is not tried again at every advertisement
    NSMutableSet<NSUUID *> *_told, *_strangers;                       // a controller in pairing mode that cannot be paired is logged once
}
- (void)scan:(CBCentralManager *)c {
    g_scan_full = now_ns() + S2_SCAN_FULL_NS; if (g_air && !g_scan_timer) g_scan_timer = s2_every(S2_SCAN_S, 0.2, ^{ s2_scan_step(); });
    s2_scan_step();
    LOG("[sw2] Switch 2 controllers: press a button on a paired one; to pair one, hold its Sync button until the player lights sweep");
}
- (void)centralManagerDidUpdateState:(CBCentralManager *)c {
    g_no_air = c.state == CBManagerStatePoweredOff ? 1 : c.state == CBManagerStateUnauthorized ? 2 : 0;
    if (c.state == CBManagerStatePoweredOn) {
#if TARGET_OS_OSX
        static BOOL asked;
        if (!g_host_known && !asked) {   // this Mac's address, from the Bluetooth host controller once the app may use Bluetooth (off the main queue: the first call can take seconds); the scan starts after it
            asked = YES; __weak CBCentralManager *wc = c;
            dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
                const char *addr = IOBluetoothHostController.defaultController.addressAsString.UTF8String;   // "aa-bb-cc-dd-ee-ff"
                unsigned a[6]; BOOL ok = addr && sscanf(addr, "%x%*c%x%*c%x%*c%x%*c%x%*c%x", &a[0], &a[1], &a[2], &a[3], &a[4], &a[5]) == 6 && (a[0] | a[1] | a[2] | a[3] | a[4] | a[5]);
                uint8_t le[6]; for (int i = 0; i < 6; i++) le[i] = ok ? (uint8_t)a[5 - i] : 0;
                NSData *leData = [NSData dataWithBytes:le length:6];
                dispatch_async(dispatch_get_main_queue(), ^{
                    if (ok) { memcpy(g_host, leData.bytes, 6); g_host_known = 1; }
                    else LOG("[sw2] this Mac's Bluetooth address could not be read: controllers are used without pairing (DM_SW2_HOST=aa:bb:cc:dd:ee:ff names it)");
                    CBCentralManager *cm = wc; if (cm && cm.state == CBManagerStatePoweredOn) [self scan:cm];
                });
            });
            return;
        }
#endif
        [self scan:c];
        return;
    }
    // Off, reset or taken away: macOS forgets every connection without a word about any of them. They end here, or a controller would keep its player, and what it held down, for good
    g_scanning = 0; [_tried removeAllObjects];
    for (S2Session *s in g_sessions.allValues) if (!s.wired) { LOG("[sw2] %s disconnected: Bluetooth is not there any more", s2_kind(s.model)); s2_session_closed(s); }
    if (c.state == CBManagerStateUnauthorized) LOG("[sw2] Bluetooth is not allowed for this app (System Settings > Privacy & Security > Bluetooth)");
    else if (c.state == CBManagerStatePoweredOff) LOG("[sw2] Bluetooth is off");
}
- (void)centralManager:(CBCentralManager *)c didDiscoverPeripheral:(CBPeripheral *)p advertisementData:(NSDictionary<NSString *, id> *)ad RSSI:(NSNumber *)rssi {
    NSData *d = ad[CBAdvertisementDataManufacturerDataKey];
    if (d.length < 18 || s2_u16(d.bytes) != S2_COMPANY_ID || g_sessions[p.identifier]) return;
    s2_advert a; if (!s2_advert_parse((const uint8_t *)d.bytes + 2, d.length - 2, &a)) return;
    const BOOL known = [g_known containsObject:p.identifier]; int use = s2_advert_use(&a, g_host_known ? g_host : NULL, known);
    if (!_tried) { _tried = [NSMutableDictionary new]; _told = [NSMutableSet new]; }
    if (use == S2_ADV_IGNORE) {   // waking toward another host (a Switch 2 nearby): not touched, logged once
        if (![_told containsObject:p.identifier]) { [_told addObject:p.identifier]; LOG("[sw2] a %s woke for another host: left alone (hold its Sync button to pair it with this Mac)", s2_kind(a.pid)); }
        return;
    }
    if (!s2_advert_welcome(use, known, &g_scan_hint)) {   // logged once; as soon as the guide is open its next word is taken
        if (!_strangers) _strangers = [NSMutableSet new]; if (![_strangers containsObject:p.identifier]) { [_strangers addObject:p.identifier]; LOG("[sw2] a new %s in pairing mode: taken only while the controller guide is open", s2_kind(a.pid)); }
        return;
    }
    uint64_t now = now_ns(); NSNumber *last = _tried[p.identifier]; if (last && now - last.unsignedLongLongValue < 3000000000ull) return;
    _tried[p.identifier] = @(now);
    if (use == S2_ADV_TAKE && ![_told containsObject:p.identifier]) {
        [_told addObject:p.identifier];
        LOG("[sw2] this host's Bluetooth address is not known: the %s is used without pairing: a press of a button brings it back while the app is open, and it needs Sync again after that", s2_kind(a.pid));
    }
    S2Session *s = [[S2Session alloc] initWith:p pid:a.pid use:use];
    g_sessions[p.identifier] = s; s2_scan_full();
    LOG("[sw2] %s %s (rssi %d), connecting", use == S2_ADV_WAKE || use == S2_ADV_BACK ? "woke:" : "pairing:", s2_kind(a.pid), rssi.intValue);
#if TARGET_OS_OSX
    NSDictionary *opts = @{@"kCBConnectOptionRequiresLowLatency": @YES};   // the 15 ms connection interval (switch2_proto.h, sample times), not macOS's default 30 ms
#else
    NSDictionary *opts = nil;   // untested with this private option on iOS
#endif
    [c connectPeripheral:p options:opts];
    __weak CBCentralManager *wc = c; __weak S2Session *ws = s;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 10 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
        S2Session *t = ws; if (!t || g_sessions[t.peripheral.identifier] != t) return;   // gone since, and perhaps another one of the same controller is connecting now, with its own ten seconds
        if (t.peripheral.state != CBPeripheralStateConnected) { LOG("[sw2] connecting timed out"); [wc cancelPeripheralConnection:t.peripheral]; s2_session_closed(t); }
    });
}
- (void)centralManager:(CBCentralManager *)c didConnectPeripheral:(CBPeripheral *)p { [g_sessions[p.identifier] begin]; }
- (void)centralManager:(CBCentralManager *)c didFailToConnectPeripheral:(CBPeripheral *)p error:(NSError *)e {
    LOG("[sw2] connect failed: %s", e.localizedDescription.UTF8String ?: "unknown");
    S2Session *s = g_sessions[p.identifier]; if (s) s2_session_closed(s);
}
- (void)centralManager:(CBCentralManager *)c didDisconnectPeripheral:(CBPeripheral *)p error:(NSError *)e {
    S2Session *s = g_sessions[p.identifier]; if (!s) return;
    LOG("[sw2] %s disconnected%s%s", s2_kind(s.model), e ? ": " : "", e ? e.localizedDescription.UTF8String : "");
    s2_session_closed(s);
}
@end

void dm_switch2_active(int on) {
    g_active = on;
    if (!on) for (S2Session *s in g_sessions.allValues) [s restGesture];
    if (!on) for (s2_pad *p = g_pads; p; p = p->next) { int pl = s2_player(p); if (pl >= 0) { dm_motion_clear_hid(pl); s2_joy_release(pl, 0); s2_joy_release(pl, 1); } }
}

static S2Central *g_delegate;
// What Bluetooth calls, on its own queue: on to the main one in the same order, a controller's report with the bytes it came with. An advertisement goes on only when it is a Switch 2 controller's
@interface S2Ear : NSObject <CBCentralManagerDelegate, CBPeripheralDelegate>
@property (nonatomic, weak) S2Session *session;
@end
#define S2_MAIN(...) dispatch_async(dispatch_get_main_queue(), ^{ __VA_ARGS__; })
@implementation S2Ear { NSMutableDictionary<NSUUID *, NSNumber *> *_heard; }
- (void)centralManagerDidUpdateState:(CBCentralManager *)c { S2_MAIN([g_delegate centralManagerDidUpdateState:c]); }
- (void)centralManager:(CBCentralManager *)c didDiscoverPeripheral:(CBPeripheral *)p advertisementData:(NSDictionary<NSString *, id> *)ad RSSI:(NSNumber *)rssi {
    NSData *d = ad[CBAdvertisementDataManufacturerDataKey]; s2_advert a;
    if (d.length < 18 || s2_u16(d.bytes) != S2_COMPANY_ID || !s2_advert_parse((const uint8_t *)d.bytes + 2, d.length - 2, &a)) return;
    uint64_t now = now_ns(); NSNumber *last = _heard[p.identifier]; if (last && now - last.unsignedLongLongValue < 100000000ull) return;   // ten times a second is plenty
    if (!_heard || _heard.count > 64) _heard = [NSMutableDictionary new]; _heard[p.identifier] = @(now);
    S2_MAIN([g_delegate centralManager:c didDiscoverPeripheral:p advertisementData:ad RSSI:rssi]);
}
- (void)centralManager:(CBCentralManager *)c didConnectPeripheral:(CBPeripheral *)p { S2_MAIN([g_delegate centralManager:c didConnectPeripheral:p]); }
- (void)centralManager:(CBCentralManager *)c didFailToConnectPeripheral:(CBPeripheral *)p error:(NSError *)e { S2_MAIN([g_delegate centralManager:c didFailToConnectPeripheral:p error:e]); }
- (void)centralManager:(CBCentralManager *)c didDisconnectPeripheral:(CBPeripheral *)p error:(NSError *)e { S2_MAIN([g_delegate centralManager:c didDisconnectPeripheral:p error:e]); }
- (void)peripheral:(CBPeripheral *)p didDiscoverServices:(NSError *)e { __weak S2Session *s = _session; S2_MAIN([s peripheral:p didDiscoverServices:e]); }
- (void)peripheral:(CBPeripheral *)p didDiscoverCharacteristicsForService:(CBService *)v error:(NSError *)e { __weak S2Session *s = _session; S2_MAIN([s peripheral:p didDiscoverCharacteristicsForService:v error:e]); }
- (void)peripheral:(CBPeripheral *)p didUpdateNotificationStateForCharacteristic:(CBCharacteristic *)c error:(NSError *)e { __weak S2Session *s = _session; S2_MAIN([s peripheral:p didUpdateNotificationStateForCharacteristic:c error:e]); }
- (void)peripheral:(CBPeripheral *)p didUpdateValueForCharacteristic:(CBCharacteristic *)c error:(NSError *)e { (void)p; if (e) return; NSData *v = c.value; const uint64_t at = now_ns(); __weak S2Session *s = _session; S2_MAIN(dm_lat_arrived(at, LAT_BLE); [s value:v of:c]; dm_lat_arrived(0, 0)); }
- (void)peripheral:(CBPeripheral *)p didModifyServices:(NSArray<CBService *> *)gone { __weak S2Session *s = _session; S2_MAIN([s peripheral:p didModifyServices:gone]); }
@end
static id<CBPeripheralDelegate> s2_ear(S2Session *s) { if (!g_air) return nil; S2Ear *e = [S2Ear new]; e.session = s; return e; }
static void s2_central_start(void) {
    static S2Ear *ear; ear = [S2Ear new];   // (the manager does not keep it)
    g_air = dispatch_queue_create("switch 2 controllers", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0));
    g_central = [[CBCentralManager alloc] initWithDelegate:ear queue:g_air options:nil];
}
// The rumble tick runs while a controller is connected (attachPad starts it, s2_session_closed stops it with the last one), not for the whole game
static void s2_rumble_timer(void) {
    BOOL any = NO; for (S2Session *s in g_sessions.allValues) if (s.live) { any = YES; break; }
    if (!any) { if (g_rumble_timer) dispatch_source_cancel(g_rumble_timer); g_rumble_timer = nil; return; }
    if (g_rumble_timer) return;
    memset(&g_rstat, 0, sizeof g_rstat);
    g_rumble_timer = s2_every(S2_RUMBLE_TICK_S, 0.001, ^{
        uint64_t now = now_ns();
        if (g_rstat.last && now - g_rstat.last > g_rstat.maxgap) g_rstat.maxgap = now - g_rstat.last;
        g_rstat.last = now; g_rstat.ticks++;
        for (S2Session *s in g_sessions.allValues) [s rumbleTick];
        if (!g_rstat.t0) g_rstat.t0 = now;
        if (now - g_rstat.t0 >= 1000000000ull) {
            if (g_verbose && g_rstat.sent) LOG("[sw2] rumble: %llu ticks (longest gap %.1f ms), %llu packets, %llu while Bluetooth was not ready", (unsigned long long)g_rstat.ticks, g_rstat.maxgap / 1e6, (unsigned long long)g_rstat.sent, (unsigned long long)g_rstat.busy);
            g_rstat.ticks = g_rstat.sent = g_rstat.busy = g_rstat.maxgap = 0; g_rstat.t0 = now;
        }
    });
}

void dm_switch2_rumble_last(dispatch_group_t out) { g_last_rumble = 1; for (S2Session *s in g_sessions.allValues) [s rumbleLast:out]; }

// A controller on a cable (pad_switch2_apple.h)
void *dm_switch2_wired_attach(const s2_wired_info *info, const s2_wired_ops *ops, void *ctx) {
    if (!info || !ops) return NULL;
    if (!g_sessions) g_sessions = [NSMutableDictionary new];
    S2Session *s = [[S2Session alloc] initWired:info ops:ops ctx:ctx];
    g_sessions[s.key] = s; [s attachPad];
    if (!s.pad) return NULL;
    return (void *)CFBridgingRetain(s);
}
void dm_switch2_wired_report(void *handle, const uint8_t *common, size_t n, uint64_t at_ns) {
    if (!handle) return;
    dm_lat_arrived(at_ns, LAT_USB); [(__bridge S2Session *)handle take:common len:n at:at_ns]; dm_lat_arrived(0, 0);
}
void dm_switch2_wired_detach(void *handle) {
    if (!handle) return;
    S2Session *s = CFBridgingRelease(handle);
    LOG("[sw2] %s unplugged", s2_kind(s.model)); s2_session_closed(s);
}

static void s2_settings(void) {
    const char *e;
    e = getenv("DM_SW2_VERBOSE"); g_verbose = e && atoi(e);
    e = getenv("DM_PAD_MERGE"); g_joy = !(e && atoi(e));   // merged, every pad is player 1: no pad holds a game's Joy-Cons apart
    e = getenv("DM_SW2_MOTION"); g_motion = !e || atoi(e);
    e = getenv("DM_SW2_MOTION_SIDE"); g_motion_right = !(e && (e[0] == 'L' || e[0] == 'l'));
    e = getenv("DM_SW2_MAP"); if (e && !(g_map_set = s2_map_parse(e, g_map))) LOG("[sw2] DM_SW2_MAP is not six numbers of 1..6 (signs allowed), like -1,-2,-3,4,5,6: using the built-in maps");
    e = getenv("DM_SW2_GYRO_DPS"); if (e && atof(e) > 0) g_gyro = (float)atof(e) * 3.14159265358979323846f / 180.f;
}
int dm_switch2_start(const dm_switch2_front *front) {
    g_front = *front; s2_settings();   // a cable needs these too, with Bluetooth off
    if (!g_sessions) g_sessions = [NSMutableDictionary new];
    NSDictionary *kept = [NSUserDefaults.standardUserDefaults dictionaryForKey:@"sw2.partners"]; g_partners = [NSMutableDictionary new]; g_partners_keep = YES;
    for (id a in kept) if ([a isKindOfClass:NSString.class] && [kept[a] isKindOfClass:NSString.class]) g_partners[a] = kept[a];
    const char *e = getenv("DM_SW2"); if (!e || !atoi(e)) return 0;   // off by default: no Bluetooth client, so no permission prompt
    if (![NSBundle.mainBundle objectForInfoDictionaryKey:@"NSBluetoothAlwaysUsageDescription"]) {
        LOG("[sw2] Switch 2 controllers are off: this app's Info.plist has no NSBluetoothAlwaysUsageDescription");
        return 0;
    }
    g_delegate = [S2Central new];
    unsigned v[6]; char sep; e = getenv("DM_SW2_HOST");
    if (e && sscanf(e, "%x%c%x%c%x%c%x%c%x%c%x", &v[0], &sep, &v[1], &sep, &v[2], &sep, &v[3], &sep, &v[4], &sep, &v[5]) == 11) { for (int i = 0; i < 6; i++) g_host[i] = (uint8_t)v[5 - i]; g_host_known = 1; }
    s2_central_start();   // its callbacks come on to the main queue (S2Ear), where the front end's run. On the Mac this Mac's address is read once Bluetooth is allowed (centralManagerDidUpdateState)
    return 1;
}
// macOS is asking whether the app may use Bluetooth, and nobody has answered yet: the game does not go full screen over the question (front_mac.m)
// Main thread, five times a second while the game is full screen, and each look is a question to another program: an answer stays one while the app runs, so after it nothing is asked
int dm_switch2_asking(void) {
    static int answered; if (answered || !g_delegate) return 0;
    answered = CBManager.authorization != CBManagerAuthorizationNotDetermined; return !answered;
}
