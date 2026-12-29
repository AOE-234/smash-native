// The Switch 2 controllers' Bluetooth side (pad_switch2_apple.m) with a made-up Bluetooth: it is switched off with a controller in the hand, a connection that never comes up times out while a newer one of the
// same controller is under way, what the scan hears of other people's devices stays off the main thread, the scan's pauses, the GameCube controller from its advertisement to its rumble, the write that keeps a link up (also when its answer is late), and a controller that comes back while
// this Mac's address is unknown. The protocol itself has t_switch2.c
#import <Foundation/Foundation.h>
#import <CoreBluetooth/CoreBluetooth.h>
#include <stdarg.h>
#include <stdio.h>
static int checks, fails;
#define CHECK(c, msg) do { checks++; if (!(c)) { fails++; fprintf(stderr, "FAIL: %s (line %d)\n", msg, __LINE__); } } while (0)
// The clock, and what waits for it: blocks for later run when step() comes to them; for the main queue in main_run()
static uint64_t g_now = 1000000000ull;
static NSMutableArray *g_later, *g_main;
static void fake_after(uint64_t due, dispatch_queue_t q, dispatch_block_t b) { (void)q; [g_later addObject:@[@(due), [b copy]]]; }
static uint64_t fake_time(dispatch_time_t w, int64_t d) { (void)w; return g_now + (uint64_t)d; }
static void fake_async(dispatch_queue_t q, dispatch_block_t b) { if (q == dispatch_get_main_queue()) [g_main addObject:[b copy]]; else b(); }
static void main_run(void) { while (g_main.count) { dispatch_block_t b = g_main[0]; [g_main removeObjectAtIndex:0]; b(); } }
static void step(double s) {
    g_now += (uint64_t)(s * 1e9);
    for (NSUInteger i = 0; i < g_later.count; ) { NSArray *x = g_later[i]; if ([x[0] unsignedLongLongValue] > g_now) { i++; continue; } [g_later removeObjectAtIndex:i]; ((dispatch_block_t)x[1])(); i = 0; }
    main_run();
}
// macOS's answer about Bluetooth, and how often it is asked for (each time a question to another program)
static CBManagerAuthorization g_auth = CBManagerAuthorizationNotDetermined; static int g_auth_reads;
@interface FakeManager : NSObject @end
@implementation FakeManager
+ (CBManagerAuthorization)authorization { g_auth_reads++; return g_auth; }
@end
#define CBManager FakeManager
#define dispatch_after fake_after
#define dispatch_time fake_time
#define dispatch_async fake_async
#include "../pad_switch2_apple.m"
#undef dispatch_after
#undef dispatch_time
#undef dispatch_async
uint64_t now_ns(void) { return g_now; }
uint32_t dm_player_npad(int p) { return (uint32_t)p; }
uint32_t dm_joy_npad(int p, int right) { (void)right; return (uint32_t)p; }
void dm_joy_attach(int p, uint32_t s) { (void)p; (void)s; }
static int g_order[8], g_norder; static void did(int what) { if (g_norder < 8) g_order[g_norder++] = what; }   // 1: a Joy-Con's buttons to the game, 2: motion
void dm_joy_set(int p, int s, uint64_t b, int32_t x, int32_t y) { (void)p; (void)s; (void)b; (void)x; (void)y; did(1); }
void dm_joy_colors(int p, int s, const uint8_t *c) { (void)p; (void)s; (void)c; }
void dm_joy_mouse(int p, int s, int32_t x, int32_t y, uint32_t f) { (void)p; (void)s; (void)x; (void)y; (void)f; }
static int g_mouse; int dm_joy_mouse_wanted(void) { return g_mouse; }
void dm_motion_set_hid(int p, const float a[3], const float r[3], uint64_t t) { (void)p; (void)a; (void)r; (void)t; did(2); }
void dm_motion_set_joy(int p, int s, const float a[3], const float r[3], uint64_t t) { (void)p; (void)s; (void)a; (void)r; (void)t; did(2); }
void dm_motion_clear_hid(int p) { (void)p; }
void dm_motion_clear_joy(int p, int s) { (void)p; (void)s; }

@interface Dev : NSObject   // a controller
@property NSUUID *identifier; @property (weak) id delegate; @property NSInteger state; @property BOOL canSendWriteWithoutResponse; @property int writes;
// One made with initPid: answers as a real one does. sent: what it was sent on the command channel, @[when, bytes]; mute: it hears but does not answer; crossed: how often it was sent something while a command waited for its answer
@property int pid, mute, crossed; @property NSArray *services; @property NSMutableArray<NSArray *> *sent; @property NSMutableArray<NSData *> *buzz, *owes; @property uint64_t asked; @property uint32_t ms;
@end
@interface Chr : NSObject
@property CBUUID *UUID; @property NSData *value;
@end
@implementation Chr
@end
@interface Svc : NSObject
@property NSArray<Chr *> *characteristics;
@end
@implementation Svc
@end
@implementation Dev
- (instancetype)init { if ((self = [super init])) _identifier = [NSUUID UUID]; return self; }
- (instancetype)initPid:(int)pid {
    if (!(self = [self init])) return nil;
    _pid = pid; _state = CBPeripheralStateConnected; _canSendWriteWithoutResponse = YES; _sent = [NSMutableArray new]; _buzz = [NSMutableArray new]; _owes = [NSMutableArray new];
    const char *id[] = {S2_UUID_INPUT, S2_UUID_CMD_WR, S2_UUID_CMD_RSP, pid == S2_PID_GAMECUBE ? S2_UUID_VIB_GAMECUBE : pid == S2_PID_PRO ? S2_UUID_VIB_PRO : S2_UUID_VIB_JOYCON_R};
    NSMutableArray *a = [NSMutableArray new]; for (int i = 0; i < 4; i++) { Chr *c = [Chr new]; c.UUID = [CBUUID UUIDWithString:@(id[i])]; [a addObject:c]; }
    Svc *s = [Svc new]; s.characteristics = a; _services = @[s]; return self;
}
- (Chr *)ch:(int)i { return ((Svc *)_services[0]).characteristics[(NSUInteger)i]; }
- (CBPeripheral *)me { return (CBPeripheral *)(id)self; }
- (void)discoverServices:(id)x { (void)x; if (_services) [_delegate peripheral:self.me didDiscoverServices:nil]; }
- (void)discoverCharacteristics:(id)x forService:(id)s { (void)x; [_delegate peripheral:self.me didDiscoverCharacteristicsForService:s error:nil]; }
- (void)setNotifyValue:(BOOL)on forCharacteristic:(id)c { (void)on; if (_services) [_delegate peripheral:self.me didUpdateNotificationStateForCharacteristic:c error:nil]; }
- (void)give:(NSData *)d on:(Chr *)c { c.value = d; [_delegate peripheral:self.me didUpdateValueForCharacteristic:(CBCharacteristic *)(id)c error:nil]; }
- (void)answer { _asked = 0; if (!_owes.count) return; NSData *a = _owes[0]; [_owes removeObjectAtIndex:0]; [self give:a on:[self ch:2]]; }
- (void)writeValue:(NSData *)d forCharacteristic:(id)c type:(NSInteger)t {
    (void)t; _writes++; if (!_services) return;
    if (c == [self ch:3]) { [_buzz addObject:d]; return; }
    CHECK(c == [self ch:1], "commands on the command channel"); const uint8_t *b = d.bytes; [_sent addObject:@[@(g_now), d]];
    if (_asked && g_now - _asked < 2000000000ull) _crossed++;
    uint8_t r[16 + 0x80] = {b[0], 1, 1, b[3]}; size_t n = 8;
    if (b[0] == S2_CMD_MEMORY) {
        uint8_t len = b[8], *q = r + 16; uint32_t at = s2_u32(b + 12); memcpy(r + 8, b + 8, 8); n = 16u + len; memset(q, 0xff, len);
        if (at == S2_ADDR_INFO) { memset(q, 0, len); memcpy(q + 2, "TESTSERIAL0001", 14); q[18] = 0x7e; q[19] = 0x05; q[20] = (uint8_t)_pid; q[21] = (uint8_t)(_pid >> 8); }
        if (at == S2_ADDR_STICK1 || at == S2_ADDR_STICK2) {   // dead zone 160; the first stick rests at 2000, 2100, the second at 1900, 2200; 1500 of travel every way
            uint32_t dead = 160 | 160 << 12, rest = at == S2_ADDR_STICK1 ? 2000 | 2100 << 12 : 1900 | 2200 << 12, far = 1500 | 1500 << 12; memset(q, 0, len); q[0] = 1; memcpy(q + 7, &dead, 3); memcpy(q + 0x28, &rest, 3); memcpy(q + 0x2b, &far, 3); memcpy(q + 0x2e, &far, 3);
        }
    }
    [_owes addObject:[NSData dataWithBytes:r length:n]]; _asked = g_now; if (!_mute) [self answer];   // (the lights are answered as every command is)
}
- (void)report:(uint32_t)b sticks:(const int[4])s l:(int)l r:(int)r {
    uint8_t d[63] = {0}; _ms += 15; g_now += 15000000ull; b |= 0xE0000000u; const uint32_t p = (uint32_t)s[0] | (uint32_t)s[1] << 12, q = (uint32_t)s[2] | (uint32_t)s[3] << 12; const int16_t gyro = _ms / 15 & 1 ? 200 : -200;   // (never at rest: nothing learned, nothing kept)
    memcpy(d, &_ms, 4); memcpy(d + 4, &b, 4); memcpy(d + 10, &p, 3); memcpy(d + 13, &q, 3); memcpy(d + 0x36, &gyro, 2); d[0x3C] = (uint8_t)l; d[0x3D] = (uint8_t)r; [self give:[NSData dataWithBytes:d length:63] on:[self ch:0]]; main_run();
}
- (int)sent:(int)cmd since:(NSUInteger)from { int n = 0; for (NSUInteger i = from; i < _sent.count; i++) n += ((const uint8_t *)[_sent[i][1] bytes])[0] == cmd; return n; }
@end
@interface Radio : NSObject
@property NSInteger state; @property int scans, stops, listening, connects, cancels;
@end
@implementation Radio
- (void)scanForPeripheralsWithServices:(id)s options:(id)o { (void)s; (void)o; _scans++; _listening = 1; }
- (void)stopScan { _stops++; _listening = 0; }
- (void)connectPeripheral:(id)p options:(id)o { (void)p; (void)o; _connects++; }
- (void)cancelPeripheralConnection:(id)p { (void)p; _cancels++; }
@end
static int g_detached; static s2_pad *g_lent;
static int f_attach(s2_pad *p) { g_lent = p; return 1; }
static void f_detach(s2_pad *p) { if (p == g_lent) { g_detached++; g_lent = NULL; } }
static int f_player(s2_pad *p) { return p == g_lent ? 0 : -1; }
static int g_rest; static int f_rest(void) { return g_rest; }
static NSDictionary *advert(int vid) { uint8_t a[26] = {0x53, 0x05}; a[5] = (uint8_t)vid; a[6] = (uint8_t)(vid >> 8); a[7] = (uint8_t)S2_PID_PRO; a[8] = (uint8_t)(S2_PID_PRO >> 8); memcpy(a + 12, g_host, 6); return @{CBAdvertisementDataManufacturerDataKey: [NSData dataWithBytes:a length:sizeof a]}; }
#define P(d) ((CBPeripheral *)(id)(d))
static const uint8_t CONSOLE[6] = {9, 8, 7, 6, 5, 4};
static S2Session *heard(S2Ear *ear, Dev *p, const uint8_t *host) {   // it advertises (host NULL: Sync held) and, if this Mac wants it, connects and is set up
    uint8_t a[26] = {0x53, 0x05}; a[5] = 0x7e; a[6] = 0x05; a[7] = (uint8_t)p.pid; a[8] = (uint8_t)(p.pid >> 8); if (host) memcpy(a + 12, host, 6);
    step(4); [ear centralManager:g_central didDiscoverPeripheral:P(p) advertisementData:@{CBAdvertisementDataManufacturerDataKey: [NSData dataWithBytes:a length:sizeof a]} RSSI:@-40]; main_run();
    if (g_sessions[p.identifier]) { [ear centralManager:g_central didConnectPeripheral:P(p)]; main_run(); } return g_sessions[p.identifier];
}
static void dropped(S2Ear *ear, Dev *p) { [ear centralManager:g_central didDisconnectPeripheral:P(p) error:nil]; main_run(); }

static void t_gamecube(S2Ear *ear) {
    Dev *g = [[Dev alloc] initPid:S2_PID_GAMECUBE]; uint64_t m; int32_t st[4]; static const int rest[4] = {2000, 2100, 1900, 2200};
    CHECK(!heard(ear, g, CONSOLE), "a GameCube controller waking for a console is left alone");
    S2Session *s = heard(ear, g, NULL); CHECK(s.live && s.model == S2_PID_GAMECUBE && s.pid == S2_PID_PRO && g_lent && !strcmp(g_lent->name, "GameCube Controller"), "Sync held: it plays, under its own name"); if (!s.live) return;
    CHECK([g sent:S2_CMD_PAIR since:0] == 4 && [g sent:S2_CMD_LEDS since:0] == 1 && !g.crossed, "bonded, its light on, one command at a time"); { const uint8_t *l = [g.sent.lastObject[1] bytes]; CHECK(l[0] == S2_CMD_LEDS && l[8] == s2_led_pattern[0], "player 1's light"); }
    dropped(ear, g); CHECK(!g_pads, "it drops off"); g.sent = [NSMutableArray new]; s = heard(ear, g, g_host); CHECK(s.live && g_lent && ![g sent:S2_CMD_PAIR since:0], "a press brings it back"); if (!s.live) return;
    static const struct { uint32_t raw; uint64_t is; } b[] = {{S2_A, DM_BTN_A}, {S2_B, DM_BTN_B}, {S2_X, DM_BTN_X}, {S2_Y, DM_BTN_Y}, {S2_ZR, DM_BTN_R}, {S2_ZL, DM_BTN_L}, {S2_PLUS, DM_BTN_PLUS}, {S2_UP, DM_BTN_UP}, {S2_DOWN, DM_BTN_DOWN}, {S2_LEFT, DM_BTN_LEFT},
        {S2_RIGHT, DM_BTN_RIGHT}, {S2_L, DM_BTN_ZL}, {S2_R, DM_BTN_ZR}, {S2_C, 0}, {S2_HOME, 0}, {S2_CAPTURE, 0}, {0, 0}};
    for (size_t i = 0; i < sizeof b / sizeof *b; i++) { [g report:b[i].raw sticks:rest l:36 r:40]; CHECK(s2_pad_input(&g_lent->st, &m, st) && m == b[i].is && !st[0] && !st[1] && !st[2] && !st[3] && !!s2_pad_home(&g_lent->st) == (b[i].raw == S2_HOME) && !!s2_pad_capture(&g_lent->st) == (b[i].raw == S2_CAPTURE), "each button, the sticks at rest by their own calibration"); }
    [g report:0 sticks:(const int[4]){3500, 2100, 1900, 700} l:36 r:40]; CHECK(s2_pad_input(&g_lent->st, &m, st) && !m && st[0] == DM_STICK_MAX && !st[1] && !st[2] && st[3] == -DM_STICK_MAX, "the stick and the C-stick, all the way");
    static const struct { int l, r; uint64_t is; } t[] = {{36, 40, 0}, {80, 40, 0}, {90, 40, DM_BTN_ZL}, {74, 40, DM_BTN_ZL}, {60, 100, DM_BTN_ZR}, {232, 232, DM_BTN_ZL | DM_BTN_ZR}, {36, 40, 0}};
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) { [g report:0 sticks:rest l:t[i].l r:t[i].r]; CHECK(s2_pad_input(&g_lent->st, &m, st) && m == t[i].is, "a light pull of L or R"); }
    static dm_haptic_state buzz; buzz.motor[0] = buzz.motor[1] = (dm_vibration){1, 160, 0, 320}; for (int i = 0; i < 20; i++) { dm_switch2_rumble(&buzz); g_now += 15000000ull; [s rumbleTick]; }
    CHECK(g.buzz.count == 20, "a buzz: a packet a tick, on its own channel"); int on = 0; for (NSData *d in g.buzz) { const uint8_t *k = d.bytes; on += k[2] == 1; CHECK(d.length == 33 && !k[0] && (k[1] & 0xF0) == 0x50 && k[2] <= 1 && !k[3] && !k[7], "its motor's own packet"); } CHECK(on >= 18, "nearly always on");
    memset(buzz.motor, 0, sizeof buzz.motor); [g.buzz removeAllObjects]; dm_switch2_rumble(&buzz); for (int i = 0; i < 20; i++) { g_now += 15000000ull; [s rumbleTick]; } int brake = 0; for (NSData *d in g.buzz) brake += ((const uint8_t *)d.bytes)[2] == 2; CHECK(brake == 3 && ((const uint8_t *)g.buzz.lastObject.bytes)[2] == 2, "then braked, three times");
    const NSUInteger n = g.sent.count; for (int i = 0; i < 5; i++) { step(1); [s aliveTick]; main_run(); } CHECK([g sent:S2_CMD_LEDS since:n] == 5 && g.sent.count == n + 5 && !g.crossed, "its link is kept up"); dropped(ear, g); CHECK(!g_pads && !g_sessions.count, "gone");
}
static void t_alive(S2Ear *ear) {
    Dev *j = [[Dev alloc] initPid:S2_PID_JOYCON_R]; S2Session *s = heard(ear, j, g_host); CHECK(s.live, "a Joy-Con 2 plays"); if (!s.live) return;
    NSUInteger n = j.sent.count; [s aliveTick]; CHECK(j.sent.count == n + 1 && [j sent:S2_CMD_LEDS since:n] == 1, "nothing out: the lights are written at once"); main_run();
    // A game asks for the mouse sensor: two commands, which the controller takes its time to answer
    j.mute = 1; g_mouse = 1; n = j.sent.count; step(1); [s aliveTick]; CHECK(j.sent.count == n + 1 && [j sent:S2_CMD_FEATURE since:n] == 1, "the first command, without the lights");
    step(1); [s aliveTick]; CHECK(j.sent.count == n + 1, "a second later it is still out: no lights"); [j answer]; main_run(); CHECK(j.sent.count == n + 2 && [j sent:S2_CMD_FEATURE since:n] == 2, "answered: the second command first");
    [s aliveTick]; CHECK(j.sent.count == n + 2, "that one is out"); [j answer]; main_run(); CHECK(j.sent.count == n + 3 && [j sent:S2_CMD_LEDS since:n] == 1, "answered too: the lights at once, once"); [j answer]; main_run(); step(1); [s aliveTick]; CHECK([j sent:S2_CMD_LEDS since:n] == 2, "and every second again"); [j answer]; main_run(); CHECK(!j.crossed, "never between a command and its answer");
    // The lights and a calibration read lost on the way: the timeout lets the write go
    n = j.sent.count; [s readMemory:9 at:S2_ADDR_STICK1 done:^(NSData *d) { CHECK(!d, "no answer"); }]; step(0.5); [s aliveTick]; CHECK(![j sent:S2_CMD_LEDS since:n], "waiting"); step(1.6); CHECK([j sent:S2_CMD_LEDS since:n] == 1, "given up after two seconds: written then"); [j.owes removeObjectAtIndex:0]; [j answer]; main_run();
    // A controller that answers nothing, with a long line of commands: the link must not go ten seconds without a write
    __block int given = 0; for (int i = 0; i < 20; i++) [s readMemory:9 at:S2_ADDR_STICK1 done:^(NSData *d) { given += !d; }];
    n = j.sent.count; uint64_t lit = g_now, any = g_now, dark = 0, silent = 0; NSUInteger seen = n;
    for (int i = 0; i < 900; i++) {   // (the lights go unanswered too, and take their two seconds each time)
        step(0.1); if (i % 10 == 9) [s aliveTick]; main_run();
        for (; seen < j.sent.count; seen++) { any = g_now; if (((const uint8_t *)[j.sent[seen][1] bytes])[0] == S2_CMD_LEDS) lit = g_now; }
        if (g_now - lit > dark) dark = g_now - lit; if (g_now - any > silent) silent = g_now - any;
    }
    CHECK(given == 20, "every command given up in its turn"); CHECK(dark <= 6100000000ull && silent <= 2200000000ull, "the lights at least every six seconds, something every two"); CHECK([j sent:S2_CMD_LEDS since:n] >= 10 && !j.crossed, "and still never while a command waits");
    j.mute = 0; j.asked = 0; [j.owes removeAllObjects]; step(2.1); g_mouse = 0; n = j.sent.count; [s aliveTick]; dropped(ear, j); NSUInteger k = j.sent.count; [s aliveTick]; CHECK(j.sent.count == k && k == n + 1, "nothing is written once it is gone");
}
// The lights are out twice for two reasons, to keep the link up and because the player changed, and the controller takes its time to answer. An answer says only "the lights", so two of them out at once
// would let the first one's answer end the second
static void t_lights(S2Ear *ear) {
    Dev *j = [[Dev alloc] initPid:S2_PID_JOYCON_R]; S2Session *s = heard(ear, j, g_host); CHECK(s.live, "a Joy-Con 2 plays"); if (!s.live) return;
    __block int lit = 0, read = 0; void (^ask)(void) = ^{ [s readMemory:9 at:S2_ADDR_STICK1 done:^(NSData *d) { read += d != nil; }]; }; void (^late)(double) = ^(double t) { step(t); [j answer]; main_run(); };
    j.mute = 1; step(1);
    // More than three seconds late, and the next in line is the player's own light: one write does for both
    NSUInteger n = j.sent.count; ask(); ask(); [s setLEDs:^{ lit++; }]; [s aliveTick]; CHECK(j.sent.count == n + 1, "a read is out, the rest waits"); late(1.7); CHECK(read == 1 && j.sent.count == n + 2, "the second read"); late(1.7);
    CHECK(read == 2 && [j sent:S2_CMD_LEDS since:n] == 1 && j.sent.count == n + 3 && j.owes.count == 1, "the lights are written once, not twice in a row"); step(1.5); CHECK(!lit, "not answered yet"); late(0.1); CHECK(lit == 1 && !j.owes.count, "ended by its own answer"); step(0.5); CHECK(j.sent.count == n + 3, "and nothing is owed any more");
    // The link's write is out when the player changes: the player's light waits, and the first answer is not taken for its own
    n = j.sent.count; lit = 0; [s aliveTick]; CHECK([j sent:S2_CMD_LEDS since:n] == 1, "the link's write is out"); [s setLEDs:^{ lit++; }]; CHECK(j.sent.count == n + 1, "the player's light waits for its answer"); late(1.2); CHECK(!lit && j.sent.count == n + 2, "that answer ends the link's write, and the light goes out");
    late(1.2); CHECK(lit == 1 && !j.owes.count, "ended by its own answer");
    // Its answer takes longer than the second to the next one
    n = j.sent.count; [s aliveTick]; step(1); [s aliveTick]; CHECK(j.sent.count == n + 1, "no second one while the first is out"); late(0.8); CHECK(j.sent.count == n + 2, "then the second"); late(0.1); CHECK(j.sent.count == n + 2 && !j.owes.count, "and no third");
    // Late, with another command in front of the player's light: the link's write, that command, the light, each after the answer before it
    n = j.sent.count; lit = read = 0; ask(); ask(); ask(); [s setLEDs:^{ lit++; }]; [s aliveTick]; late(1.7); late(1.7); CHECK([j sent:S2_CMD_LEDS since:n] == 1 && j.sent.count == n + 3 && read == 2, "late: the link's write goes in between"); late(1.7); CHECK(!lit && j.sent.count == n + 4 && read == 2, "answered: the third read, not yet the light");
    late(0.5); CHECK(!lit && read == 3 && [j sent:S2_CMD_LEDS since:n] == 2, "then the player's light"); late(0.5); CHECK(lit == 1 && !j.owes.count, "ended by its own answer");
    // The link's write is never answered: given up after two seconds, and the next command goes
    n = j.sent.count; read = 0; [s aliveTick]; ask(); step(1.9); CHECK(j.sent.count == n + 1, "the read waits for it"); step(0.2); CHECK(j.sent.count == n + 2, "but not for ever"); [j.owes removeObjectAtIndex:0]; late(0.1); CHECK(read == 1, "and is answered");
    CHECK(!j.crossed, "never two commands out at once, the lights included"); dropped(ear, j); CHECK(!g_sessions.count && !g_pads, "gone");
}
static void t_known(S2Ear *ear, Radio *radio) {
    g_host_known = 0; Dev *mine = [[Dev alloc] initPid:S2_PID_GAMECUBE], *theirs = [[Dev alloc] initPid:S2_PID_PRO], *half = [[Dev alloc] initPid:S2_PID_PRO]; int c = radio.connects;
    CHECK(!heard(ear, theirs, CONSOLE) && !heard(ear, mine, CONSOLE) && radio.connects == c, "this Mac's address is unknown: a wake is somebody else's");
    S2Session *s = heard(ear, mine, NULL); CHECK(s.live && s.use == S2_ADV_TAKE && ![mine sent:S2_CMD_PAIR since:0], "Sync held: it plays, not bonded"); dropped(ear, mine); CHECK(!g_pads, "it drops off");
    for (int i = 0; i < 2; i++) {
        NSUInteger n = mine.sent.count; s = heard(ear, mine, CONSOLE); CHECK(s.live && g_lent && s.use == S2_ADV_BACK && ![mine sent:S2_CMD_PAIR since:n] && ![mine sent:S2_CMD_INIT_07 since:n], "a press brings it back, without Sync, and still not bonded");
        CHECK(!heard(ear, theirs, CONSOLE) && !theirs.sent.count, "the one nobody played with here is left alone, nothing written to it");
        if (!i) { radio.state = CBManagerStatePoweredOff; [ear centralManagerDidUpdateState:g_central]; main_run(); CHECK(!g_pads, "Bluetooth goes off and comes back"); radio.state = CBManagerStatePoweredOn; [g_delegate scan:g_central]; } else dropped(ear, mine);
    }
    half.mute = 1; s = heard(ear, half, NULL); CHECK(s && !s.live, "one that connects and never answers"); step(25); dropped(ear, half); CHECK(!g_sessions.count && !heard(ear, half, CONSOLE), "has not played: its wake is not taken");
    g_host_known = 1; CHECK(!heard(ear, mine, CONSOLE), "with the address known, a console's wake is the console's, whoever's controller it is"); CHECK(heard(ear, mine, g_host).use == S2_ADV_WAKE, "and this Mac's is this Mac's"); dropped(ear, mine); CHECK(!g_sessions.count && !g_pads, "gone");
}

// A controller in pairing mode that has never played here: only while the controller guide is open. A wake toward this Mac, and one that has played, at any time
static void t_strangers(S2Ear *ear, Radio *radio) {
    const s2_scan_hint was = g_scan_hint;
    for (int known_host = 0; known_host < 2; known_host++) for (int match = 0; match < 2; match++) {
        g_host_known = known_host; Dev *new_ = [[Dev alloc] initPid:S2_PID_PRO]; const int c = radio.connects; dm_switch2_set_scan_hint(match, 0, 1);
        for (int i = 0; i < 5; i++) CHECK(!heard(ear, new_, NULL), "Sync held on a new one, no guide: not taken"); CHECK(radio.connects == c && !new_.sent.count && !g_pads, "nothing is written to it");
        dm_switch2_set_scan_hint(0, 1, 1); S2Session *s = heard(ear, new_, NULL); CHECK(s.live && s.use == (known_host ? S2_ADV_PAIR : S2_ADV_TAKE), "the guide is open: its next word is enough");
        dm_switch2_set_scan_hint(match, 0, 1); CHECK(g_sessions[new_.identifier] == s && s.live, "closed again: it plays on"); dropped(ear, new_);
        s = heard(ear, new_, NULL); CHECK(s.live, "it has played here: Sync brings it back without the guide"); dropped(ear, new_); s = heard(ear, new_, known_host ? g_host : CONSOLE); CHECK(s.live && s.use == (known_host ? S2_ADV_WAKE : S2_ADV_BACK), "and so does a press"); dropped(ear, new_);
        if (known_host) { Dev *old = [[Dev alloc] initPid:S2_PID_JOYCON_R]; s = heard(ear, old, g_host); CHECK(s.live && s.use == S2_ADV_WAKE, "one paired with this Mac on another day wakes as ever"); dropped(ear, old); }
    }
    g_host_known = 1; g_scan_hint = was; CHECK(!g_sessions.count && !g_pads, "all gone"); g_pads = NULL;
}
// More services after Nintendo's, on a controller that takes its time to answer: one handshake, one pad, and nobody is left behind when it goes
static int pads(void) { int n = 0; for (s2_pad *p = g_pads; p; p = p->next) n++; return n; }
static void t_services(S2Ear *ear) {
    for (int more = 0; more < 4; more++) {
        Dev *d = [[Dev alloc] initPid:S2_PID_PRO]; d.mute = 1; NSMutableArray *a = [d.services mutableCopy];
        for (int i = 0; i < more; i++) { Svc *v = [Svc new]; Chr *c = [Chr new]; c.UUID = [CBUUID UUIDWithString:i ? @"1801" : @"1800"]; v.characteristics = @[c]; [a addObject:v]; } d.services = a;
        S2Session *s = heard(ear, d, g_host); for (int i = 0; i < 200 && d.owes.count; i++) { [d answer]; main_run(); }
        CHECK(s.live && pads() == 1 && !d.crossed, "one controller, one pad"); dropped(ear, d); CHECK(!pads(), "no ghost keeps a player"); g_pads = NULL;
    }
}
// L and R held on two halves to join them, and the one that held first has lost its player meanwhile (Reassign Players): the pair is the other one's player, and no report is lost
static void t_join(S2Ear *ear) {
    static const int rest[4] = {2048, 2048, 2048, 2048};
    for (int right = 0; right < 2; right++) {   // which of them has the player at the end
        Dev *dl = [[Dev alloc] initPid:S2_PID_JOYCON_L], *dr = [[Dev alloc] initPid:S2_PID_JOYCON_R]; S2Session *l = heard(ear, dl, g_host), *r = heard(ear, dr, g_host); CHECK(l.pad && l.pad == r.pad, "a pair");
        [r leavePair]; CHECK(l.pad && r.pad && l.pad != r.pad, "two halves"); if (!l.pad || !r.pad) return;
        Dev *one = right ? dl : dr, *two = right ? dr : dl; S2Session *ss = right ? r : l; const uint32_t b1 = right ? S2_L : S2_R, b2 = right ? S2_R : S2_L;
        g_lent = (right ? l : r).pad; for (int i = 0; i < 210; i++) [one report:b1 sticks:rest l:0 r:0];
        g_lent = ss.pad; for (int i = 0; i < 210 && l.pad != r.pad; i++) [two report:b2 sticks:rest l:0 r:0];
        CHECK(l.pad == r.pad && pads() == 1, "one pair again"); CHECK(l.pad && f_player(l.pad) == 0, "still the player");
        uint64_t m; int32_t st[4]; [dl report:S2_L | S2_UP sticks:rest l:0 r:0]; CHECK(g_lent && s2_pad_input(&g_lent->st, &m, st) && (m & DM_BTN_UP), "and its buttons arrive");
        dropped(ear, dl); dropped(ear, dr); CHECK(!g_pads, "both gone"); g_lent = NULL;
    }
}
// A controller that has just joined has sent nothing yet, and its sticks rest until it does: read as 0 they were held down and to the left, and the guide, where the second half of a pair joins, turned a page
static int g_reads, g_pushed; static void f_read(s2_pad *p) { uint64_t m; int32_t st[4]; if (!s2_pad_input(&p->st, &m, st)) return; g_reads++; for (int i = 0; i < 4; i++) g_pushed += st[i] != 0; g_pushed += m != 0; }
static void t_unheard(S2Ear *ear) {
    static const int rest[4] = {2000, 2100, 2000, 2100}, right[4] = {3500, 2100, 3500, 2100};
    void (*was)(s2_pad *) = g_front.read; g_front.read = f_read;
    for (int second = 0; second < 2; second++) {
        Dev *a = [[Dev alloc] initPid:second ? S2_PID_JOYCON_L : S2_PID_JOYCON_R], *b = [[Dev alloc] initPid:second ? S2_PID_JOYCON_R : S2_PID_JOYCON_L];
        S2Session *one = heard(ear, a, g_host); [a report:0 sticks:rest l:0 r:0]; g_reads = g_pushed = 0;
        S2Session *two = heard(ear, b, g_host); CHECK(one.pad && one.pad == two.pad && g_reads && !g_pushed, "the second half of a pair joins: no stick moves");
        [a report:0 sticks:rest l:0 r:0]; CHECK(!g_pushed, "nor with the other half's reports");
        uint64_t m; int32_t st[4]; [b report:0 sticks:right l:0 r:0]; CHECK(s2_pad_input(&two.pad->st, &m, st) && st[second ? 2 : 0] == DM_STICK_MAX && !st[second ? 0 : 2], "its first report counts");
        dropped(ear, a); dropped(ear, b);
    }
    static const int kinds[] = {S2_PID_PRO, S2_PID_GAMECUBE, S2_PID_JOYCON_L, S2_PID_JOYCON_R};
    for (int i = 0; i < 4; i++) { Dev *d = [[Dev alloc] initPid:kinds[i]]; g_pushed = 0; S2Session *s = heard(ear, d, g_host); CHECK(s.live, "it plays"); if (s.live) f_read(s.pad); CHECK(!g_pushed, "alone: at rest too"); dropped(ear, d); }
    // No calibration could be read: the typical one, and its middle
    Dev *d = [[Dev alloc] initPid:S2_PID_PRO]; d.mute = 1; S2Session *s = [[S2Session alloc] initWith:P(d) pid:S2_PID_PRO use:S2_ADV_WAKE]; g_sessions[d.identifier] = s; [s attachPad]; g_pushed = 0; f_read(s.pad); CHECK(!g_pushed, "without a calibration: at rest"); s2_session_closed(s);
    g_front.read = was; CHECK(!g_pads, "all gone");
}
// After Reassign Players nobody is a player until a button is pressed: over Bluetooth the first light burns then (no light only on the cable, t_switch2_usb), and the write that keeps the link up goes on
static void t_waiting_lights(S2Ear *ear) {
    Dev *d = [[Dev alloc] initPid:S2_PID_PRO]; S2Session *s = heard(ear, d, g_host); if (!s.live) { CHECK(0, "it plays"); return; }
    int (^shows)(void) = ^int { NSUInteger n = d.sent.count; step(1); [s aliveTick]; main_run(); const uint8_t *l = [d.sent.lastObject[1] bytes]; return d.sent.count == n + 1 && l[0] == S2_CMD_LEDS ? l[8] : -1; };
    s2_pad *p = g_lent; CHECK(shows() == 0x01, "player 1: the first light"); g_lent = NULL; CHECK(shows() == 0x01 && shows() == 0x01, "no player: the first light over Bluetooth, written every second"); g_lent = p; CHECK(shows() == 0x01, "player 1 again");
    dropped(ear, d);
}
// Five times a second front_mac.m asks whether macOS still waits for an answer: macOS is asked until there is one, and never again
static void t_asking(void) {
    S2Central *was = g_delegate; g_delegate = nil; g_auth_reads = 0; CHECK(!dm_switch2_asking() && !g_auth_reads, "Bluetooth not used: nothing to ask"); g_delegate = was ?: [S2Central new];
    g_auth = CBManagerAuthorizationNotDetermined; for (int i = 0; i < 3; i++) CHECK(dm_switch2_asking() == 1, "the question is open"); CHECK(g_auth_reads == 3, "looked at each time");
    g_auth = CBManagerAuthorizationAllowedAlways; for (int i = 0; i < 10; i++) CHECK(!dm_switch2_asking(), "answered"); CHECK(g_auth_reads == 4, "macOS is not asked again");
    g_delegate = was;
}
static void run_block(void *b) { ((dispatch_block_t)(__bridge_transfer id)b)(); }
static double last_packets(void) {   // the end as dm_haptics_apple_shutdown has it: on the main thread, then 250 ms at most. How long it took, in ms; -1: it was given up
    dispatch_group_t out = dispatch_group_create(); uint64_t t0 = clock_gettime_nsec_np(CLOCK_UPTIME_RAW); dm_switch2_rumble_last(out);
    return dispatch_group_wait(out, dispatch_walltime(NULL, 250 * NSEC_PER_MSEC)) ? -1 : (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - t0) / 1e6;
}
static int loud(NSData *p, int cube) { const uint8_t *b = p.bytes; if (cube) return b[2] != 2; s2_haptic z[3] = {0}; for (int i = 0; i < 3; i++) s2_rumble_limit(&z[i]); uint8_t q[33]; s2_rumble_packet3(q, z, z, b[1] & 15); return memcmp(q, b, 33) != 0; }
// The same while macOS takes no packet: until 60 ms later, or not at all. And a controller that is still, or whose silence is out, costs the end nothing
static void t_last_busy(S2Ear *ear) {
    static dm_haptic_state buzz, still; buzz.motor[0] = buzz.motor[1] = (dm_vibration){1, 160, 1, 320}; static const int pids[] = {S2_PID_GAMECUBE, S2_PID_JOYCON_R};
    for (int k = 0; k < 2; k++) for (int never = 0; never < 2; never++) {
        g_last_rumble = 0; Dev *d = [[Dev alloc] initPid:pids[k]]; S2Session *s = heard(ear, d, g_host); CHECK(s.live, "it plays"); if (!s.live) return;
        for (int i = 0; i < 5; i++) { dm_switch2_rumble(&buzz); g_now += 15000000ull; [s rumbleTick]; } CHECK(d.buzz.count == 5 && loud(d.buzz.lastObject, !k), "it buzzes");
        d.canSendWriteWithoutResponse = NO; __block int early = -1;
        if (!never) dispatch_async_f(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), (__bridge_retained void *)^{ usleep(60000); early = d.buzz.count != 5; d.canSendWriteWithoutResponse = YES; }, run_block);
        double ms = last_packets(); CHECK(never ? ms < 0 || ms >= 200 : ms < 0 || ms >= 60, never ? "the end waits as long as it may" : "the end waits for it, and not too long");   // (on a busy Mac the 200 ms and what follows can pass the 250 ms: given up, with the packet out)
        if (ms < 0) usleep(300000);
        CHECK(d.buzz.count == 6, "Bluetooth is busy as the app ends: the packet still goes"); if (d.buzz.count == 6) CHECK(!loud(d.buzz[5], !k), "and it is silent");
        if (!never) CHECK(early == 0, "not while macOS might drop it");
        d.canSendWriteWithoutResponse = YES; dropped(ear, d);
    }
    g_last_rumble = 0; Dev *d = [[Dev alloc] initPid:S2_PID_JOYCON_R]; S2Session *s = heard(ear, d, g_host); d.canSendWriteWithoutResponse = NO;
    double ms = last_packets(); CHECK(ms >= 0 && ms < 60 && !d.buzz.count, "one that never buzzed: nothing sent, nothing waited for");
    g_last_rumble = 0; d.canSendWriteWithoutResponse = YES; for (int i = 0; i < 5; i++) { dm_switch2_rumble(&buzz); g_now += 15000000ull; [s rumbleTick]; } for (int i = 0; i < 9; i++) { dm_switch2_rumble(&still); g_now += 15000000ull; [s rumbleTick]; }
    NSUInteger n = d.buzz.count; d.canSendWriteWithoutResponse = NO; ms = last_packets(); CHECK(ms >= 0 && ms < 60 && d.buzz.count == n, "one whose three packets of silence are out: the same"); dropped(ear, d); g_last_rumble = 0;
}
// The app quits in the middle of a buzz, and no tick comes any more: one packet each, silent (the GameCube controller's motor braked), whatever its player's rumble still says
static void t_last(S2Ear *ear) {
    static dm_haptic_state buzz; buzz.motor[0] = buzz.motor[1] = (dm_vibration){1, 160, 1, 320}; static const int pids[] = {S2_PID_GAMECUBE, S2_PID_JOYCON_R};
    for (int k = 0; k < 2; k++) {
        g_last_rumble = 0; Dev *d = [[Dev alloc] initPid:pids[k]]; S2Session *s = heard(ear, d, g_host); CHECK(s.live, "it plays"); if (!s.live) return;
        for (int i = 0; i < 5; i++) { dm_switch2_rumble(&buzz); g_now += 15000000ull; [s rumbleTick]; } CHECK(d.buzz.count == 5, "it buzzes"); NSData *loud = d.buzz.lastObject;
        last_packets(); CHECK(d.buzz.count == 6, "the app ends: one more packet"); if (d.buzz.count != 6) return;
        if (k) { [d.buzz addObject:loud]; s2_haptic z[3] = {0}; for (int i = 0; i < 3; i++) s2_rumble_limit(&z[i]); uint8_t q[33]; s2_rumble_packet3(q, z, z, ((const uint8_t *)[d.buzz[5] bytes])[1] & 15); CHECK(!memcmp(q, [d.buzz[5] bytes], 33) && memcmp(q, loud.bytes, 33), "it is silent"); }
        else CHECK(((const uint8_t *)[d.buzz[5] bytes])[2] == 2, "it brakes the motor");
        NSUInteger n = d.buzz.count; for (int i = 0; i < 6; i++) { g_now += 15000000ull; [s rumbleTick]; } CHECK(d.buzz.count == n + 2, "a timer that still runs sends nothing but the rest of the silence"); dropped(ear, d);
    }
}
int main(void) { @autoreleasepool {
    g_later = [NSMutableArray new]; g_main = [NSMutableArray new];
    Radio *radio = [Radio new]; radio.state = CBManagerStatePoweredOn; g_central = (CBCentralManager *)(id)radio; g_sessions = [NSMutableDictionary new]; g_delegate = [S2Central new];
    memset(g_host, 7, 6); g_host_known = 1; g_front = (dm_switch2_front){f_attach, f_detach, NULL, f_player, NULL, NULL, f_rest}; g_air = dispatch_queue_create("air", NULL);
    S2Ear *ear = [S2Ear new];
    [ear centralManagerDidUpdateState:g_central]; CHECK(!radio.scans, "nothing happens on Bluetooth's own queue"); main_run(); CHECK(radio.scans == 1 && radio.listening, "Bluetooth is there: the scan starts");

    // Other people's devices
    Dev *d = [Dev new], *other = [Dev new];
    for (int i = 0; i < 1000; i++) { [ear centralManager:g_central didDiscoverPeripheral:P(other) advertisementData:@{} RSSI:@-80]; [ear centralManager:g_central didDiscoverPeripheral:P(other) advertisementData:advert(0x1234) RSSI:@-80]; }
    CHECK(!g_main.count, "2000 advertisements of other devices: none comes to the main thread");
    for (int i = 0; i < 100; i++) [ear centralManager:g_central didDiscoverPeripheral:P(d) advertisementData:advert(S2_VENDOR_ID) RSSI:@-40];
    CHECK(g_main.count == 1, "a controller's does, not a hundred times over"); main_run(); S2Session *first = g_sessions[d.identifier];
    CHECK(first && radio.connects == 1 && d.delegate && d.delegate != (id)first, "it is being connected, and reports to Bluetooth's queue");

    // A connection that never comes up, and a second one of the same controller before the first one's ten seconds are over
    step(6); s2_session_closed(first); first = nil; [ear centralManager:g_central didDiscoverPeripheral:P(d) advertisementData:advert(S2_VENDOR_ID) RSSI:@-40]; main_run(); S2Session *second = g_sessions[d.identifier]; CHECK(second && radio.connects == 2, "it fails and is tried again");
    step(5); CHECK(g_sessions[d.identifier] == second && !radio.cancels, "the first one's ten seconds do not end the second");
    step(5.1); CHECK(!g_sessions[d.identifier] && radio.cancels == 1, "its own do");

    // Bluetooth is switched off with the controller in the hand. (attachPad: as at the end of the handshake)
    [ear centralManager:g_central didDiscoverPeripheral:P(d) advertisementData:advert(S2_VENDOR_ID) RSSI:@-40]; main_run(); d.state = CBPeripheralStateConnected; S2Session *live = g_sessions[d.identifier]; [live attachPad];
    CHECK(live.live && g_pads && g_lent, "it plays"); step(11); CHECK(g_sessions[d.identifier] == live, "and goes on playing");
    static const CBManagerState gone[] = {CBManagerStatePoweredOff, CBManagerStateResetting, CBManagerStateUnauthorized, CBManagerStateUnknown};
    for (int i = 0; i < 4; i++) {
        if (i) { radio.state = CBManagerStatePoweredOn; [ear centralManagerDidUpdateState:g_central]; step(4); [ear centralManager:g_central didDiscoverPeripheral:P(d) advertisementData:advert(S2_VENDOR_ID) RSSI:@-40]; main_run(); [g_sessions[d.identifier] attachPad]; CHECK(g_pads && g_lent, "back on, and the controller too"); }
        int was = g_detached; radio.state = gone[i]; [ear centralManagerDidUpdateState:g_central]; main_run();
        CHECK(!g_sessions.count && !g_pads && g_detached == was + 1 && !g_rumble_timer, "gone, whatever macOS calls it: the player is free and nothing stays pressed");
        CHECK(dm_switch2_bluetooth() == (i == 0 ? 1 : i == 2 ? 2 : 0), "and the guide can say it: off or not allowed, nothing while macOS is not sure");
    }
    int scans = radio.scans; s2_scan_step(); CHECK(radio.scans == scans, "no scan without Bluetooth");

    // The scan's pauses
    radio.state = CBManagerStatePoweredOn; [ear centralManagerDidUpdateState:g_central]; main_run(); CHECK(!dm_switch2_bluetooth(), "on again: nothing to say"); int stops = radio.stops; for (int i = 0; i < 38; i++) { step(S2_SCAN_S); s2_scan_step(); } CHECK(radio.listening && radio.stops == stops, "the first minute without a pause");
    int on = 0; for (int i = 0; i < 40; i++) { step(S2_SCAN_S); s2_scan_step(); on += radio.listening; } CHECK(on >= 18 && on <= 23, "then half of the time");
    if (radio.listening) s2_scan_step(); CHECK(!radio.listening, "(a pause)"); s2_scan_full(); int paused = radio.stops; CHECK(radio.listening, "something happens to a controller: it listens at once"); for (int i = 0; i < 38; i++) { step(S2_SCAN_S); s2_scan_step(); } CHECK(radio.listening && radio.stops == paused, "and for a minute");

    // A match: the scan rests with everyone there, looks for one that dropped off, and goes on in the menus or with the guide open (scan_rest)
    [g_missing removeAllObjects]; g_rest = 1; s2_scan_step(); CHECK(!radio.listening, "a match is played: no scan, even within its minute"); for (int i = 0; i < 40; i++) { step(S2_SCAN_S); s2_scan_step(); CHECK(!radio.listening, "and none later"); }
    g_rest = 0; s2_scan_step(); CHECK(radio.listening, "back in the menus it listens"); g_rest = 1; s2_scan_step(); CHECK(!radio.listening, "the next match");
    s2_session_closed(g_sessions[d.identifier] ?: [[S2Session alloc] initWith:P(d) pid:S2_PID_JOYCON_R use:S2_ADV_WAKE]); s2_scan_step(); CHECK(radio.listening, "a controller drops off in a match: it listens");
    for (int i = 0; i < 38; i++) { step(S2_SCAN_S); s2_scan_step(); } CHECK(radio.listening, "for a minute"); on = 0; for (int i = 0; i < 40; i++) { step(S2_SCAN_S); s2_scan_step(); on += radio.listening; } CHECK(on >= 18 && on <= 23, "then half of the time, until it is back");
    // It comes back (a right Joy-Con 2 this time): its buttons reach the game before its motion, and its rumble leaves the air alone while Bluetooth is busy
    S2Session *j = [[S2Session alloc] initWith:P(d) pid:S2_PID_JOYCON_R use:S2_ADV_WAKE]; g_sessions[d.identifier] = j; d.state = CBPeripheralStateConnected; d.canSendWriteWithoutResponse = YES; [j attachPad]; step(61); s2_scan_step(); CHECK(j.live && !radio.listening, "back: the scan rests again");
    uint8_t rep[63] = {0}; g_norder = 0; [j report:[NSData dataWithBytes:rep length:sizeof rep]]; CHECK(g_norder >= 2 && g_order[0] == 1 && g_order[1] == 2, "a Joy-Con's buttons first, then its motion");
    [j setValue:@"vib" forKey:@"_vib"]; static dm_haptic_state buzz; buzz.motor[0] = buzz.motor[1] = (dm_vibration){.5f, 160, .5f, 320};
    int (^ticks)(int) = ^(int n) { int w = d.writes; for (int i = 0; i < n; i++) { dm_switch2_rumble(&buzz); g_now += 15000000ull; [j rumbleTick]; } return d.writes - w; };
    CHECK(ticks(20) == 20, "a buzz: a packet a tick"); d.canSendWriteWithoutResponse = NO; int stuck = ticks(40); CHECK(stuck >= 1 && stuck <= 3, "Bluetooth takes none: they are left out, but for one a quarter of a second");
    memset(buzz.motor, 0, sizeof buzz.motor); CHECK(ticks(10) == 0, "the buzz ends meanwhile"); d.canSendWriteWithoutResponse = YES; CHECK(ticks(10) == 3, "and its three packets of silence are still sent");
    g_rest = 0; s2_session_closed(j); CHECK(!g_sessions.count && !g_pads, "all gone"); t_gamecube(ear); t_alive(ear); t_lights(ear); t_known(ear, radio); t_strangers(ear, radio); t_asking(); t_services(ear); t_join(ear); t_unheard(ear); t_waiting_lights(ear); t_last(ear); t_last_busy(ear);
    printf("t_pad_switch2_apple: %d checks, %d failed\n", checks, fails);
} return fails != 0; }
