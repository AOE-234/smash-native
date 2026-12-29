// The live latency meter (hle_latency.c): the numbers of a few presses worked out by hand, presses that must not count, and the files it keeps
#include "../dm.h"
#include <stdarg.h>
#include <stdio.h>
__attribute__((format(printf, 1, 2))) static void test_log(const char *f, ...);
#undef LOG
#define LOG(...) test_log(__VA_ARGS__)
#include "../hle_latency.c"
static int checks, fails;
#define CHECK(c, msg) do { checks++; if (!(c)) { fails++; fprintf(stderr, "FAIL: %s (line %d)\n", msg, __LINE__); } } while (0)
static uint64_t g_now = 5000000000ull; uint64_t now_ns(void) { return g_now; }
static char g_line[2000]; static void test_log(const char *f, ...) { va_list a; va_start(a, f); vsnprintf(g_line, sizeof g_line, f, a); va_end(a); }
#define MS 1000000ull
#define HAS(s) (strstr(g_line, s) != NULL)
static double sec(uint64_t ns) { return (double)ns / 1e9; }
static int count_files(const char *dir) { DIR *d = opendir(dir); int n = 0; for (struct dirent *e; d && (e = readdir(d));) n += session_name(e->d_name); if (d) closedir(d); return n; }
int main(void) {
    char root[900], dir[1100], p[1300]; snprintf(root, sizeof root, "%s/t_latency.XXXXXX", getenv("TMPDIR") ?: "/tmp"); if (!mkdtemp(root)) return 1;
    setenv("DM_ROOT", root, 1); snprintf(dir, sizeof dir, "%s/latency-logs", root); mkdir(dir, 0755);
    for (int i = 0; i < 25; i++) { snprintf(p, sizeof p, "%s/session-202001%02d-000000.log", dir, i + 1); FILE *f = fopen(p, "w"); fputs("old\n", f); fclose(f); }
    snprintf(p, sizeof p, "%s/session-notes.log", dir); { FILE *f = fopen(p, "w"); fputs("mine\n", f); fclose(f); }
    dm_lat_screen("TEST TV", 120, 1); const double T = 1.0 / 120;

    // A press that arrived 2 ms before it was stored, was read 6 ms later, and whose pictures were shown 25 ms and 33 ms after the read; the second one refresh after its target
    uint64_t t0 = g_now; dm_lat_arrived(t0 - 2 * MS, LAT_BLE); dm_lat_press(LAT_PAD, 1); dm_lat_arrived(0, 0);
    g_now += 6 * MS; dm_lat_read(LAT_PAD, 1, 700, 1); double r = sec(g_now);
    dm_lat_shown(700, 1, r + .025, r + .025); dm_lat_shown(700, 0, r + .025, r + .025 + T);
    latency_tick(0);
    CHECK(HAS("TEST TV 120 Hz composited") && HAS("1 presses (Bluetooth LE 1)"), "the screen and what brought the press");
    CHECK(HAS("halfway picture 33.0/33.0/33.0") && HAS("own picture 41.3/41.3/41.3"), "from its arrival to each of its two pictures");
    CHECK(HAS("handling 2.0/2.0/2.0, wait for Smash's read 6.0, read to screen 25.0") && HAS("report times: 1 accepted, 0 rejected;") && !HAS("stick"), "and its parts");
    CHECK(HAS("2 pictures: 1 on target, 1 one refresh late, 0 later; 0 refreshes without a new picture"), "the pictures against their targets");

    // Presses that must not count twice, or at all
    dm_lat_read(LAT_PAD, 1, 701, 1); CHECK(atomic_load(&g_nread) == 1, "a read without a press is none");
    dm_lat_press(LAT_PAD, 0); dm_lat_read(LAT_PAD, 0, 702, 0); dm_lat_read(LAT_PAD, 0, 703, 1); CHECK(atomic_load(&g_nread) == 1, "a press made for an applet is not the game's");
    dm_lat_press(LAT_PAD, 0); g_now += 5 * MS; dm_lat_press(LAT_PAD, 0); g_now += 5 * MS; dm_lat_read(LAT_PAD, 0, 704, 1); CHECK(atomic_load(&g_nread) == 2 && atomic_load(&g_reads[1].d) - atomic_load(&g_reads[1].c) == 10 * MS, "two presses before one read: the first one's time");
    dm_lat_arrived(g_now - 400 * MS, LAT_GAMECONTROLLER); dm_lat_press(LAT_PAD, 2); dm_lat_arrived(0, 0); dm_lat_read(LAT_PAD, 2, 704, 1); CHECK(atomic_load(&g_reads[2].b) == atomic_load(&g_reads[2].c), "a time of another clock is not believed");
    dm_lat_press(LAT_KEYS, 0); g_now += 900 * MS; dm_lat_press(LAT_KEYS, 0); g_now += MS; dm_lat_read(LAT_KEYS, 0, 705, 1); CHECK(atomic_load(&g_reads[3].d) - atomic_load(&g_reads[3].c) == MS, "a press nobody read is forgotten");
    dm_lat_press(-1, 0); dm_lat_press(LAT_PAD, DM_PLAYERS); dm_lat_read(LAT_PATHS, 0, 1, 1); CHECK(atomic_load(&g_nread) == 4, "nothing outside the tables");

    // A frame's pictures come later than the tick; refreshes without a picture; no press waits for ever
    r = sec(g_now); latency_tick(0); CHECK(Q.nwait == 3 && !Q.presses, "read, not shown yet: they wait");
    dm_lat_shown(704, 0, r + .03, r + .03); dm_lat_shown(705, 0, r + .03 + 3 * T, r + .03 + 3 * T); dm_lat_shown(706, 0, 0, 0); g_line[0] = 0; latency_tick(0);
    CHECK(HAS("3 presses (controller 1, GameController 1, keyboard 1)") && !HAS("halfway"), "shown at the next tick, on a screen without halfway pictures");
    CHECK(HAS("2 refreshes without a new picture, 1 never shown"), "the two refreshes between them, and the picture macOS threw away");
    CHECK(HAS("(handling not known, ") && HAS("report times: 0 accepted, 1 rejected (0 missing, 0 later than now, 1 older than 250 ms; the last was off by 400.000 ms)"), "a time refused gives no handling, least of all 0.0, and is counted");
    dm_lat_press(LAT_PAD, 0); dm_lat_read(LAT_PAD, 0, 800, 1); latency_tick(0); g_now += 1500 * MS; latency_tick(0); CHECK(!Q.nwait, "a press whose frame never reached the screen is dropped");

    // Handling's median, p95 and longest, over the reports whose time is known: twenty of 1 ms, one of 9 ms; one with no time, and one from later than now
    for (int i = 0; i < 23; i++) {
        uint64_t f = 810 + (uint64_t)i; dm_lat_arrived(i == 21 ? 0 : i == 22 ? g_now + 3 * MS : g_now - (i == 20 ? 9 : 1) * MS, LAT_GAMECONTROLLER); dm_lat_press(LAT_PAD, 0); dm_lat_arrived(0, 0);
        dm_lat_read(LAT_PAD, 0, f, 1); g_now += 10 * MS; r = sec(g_now); dm_lat_shown(f, 0, r, r); }
    latency_tick(0); CHECK(HAS("23 presses (GameController 23)") && HAS("(handling 1.0/1.0/9.0,") && HAS("21 accepted, 2 rejected (1 missing, 1 later than now, 0 older than 250 ms; the last was off by -3.000 ms)"), "handling as median/p95/max, and why two times were refused");

    // Sticks: from the report that took one from rest to its pictures, once for each time it leaves rest; the gaps between the reports of a movement, not those of a stick held still
    #define STICK(ms, x) do { g_now += (ms) * MS; dm_lat_arrived(g_now - MS, LAT_BLE); dm_latency_stick(LAT_PAD, 3, (x), 0, 0, 0); dm_lat_arrived(0, 0); } while (0)
    uint64_t n0 = atomic_load(&g_nread);
    STICK(8, 300); STICK(8, 200); dm_latency_stick_read(LAT_PAD, 3, 900, 1); CHECK(atomic_load(&g_nread) == n0, "a stick that trembles at rest has not moved");
    STICK(8, 6000); STICK(8, 12000); STICK(24, 20000); STICK(8, 32767);   // it leaves rest with the second one
    dm_latency_stick_read(LAT_PAD, 3, 901, 1); dm_latency_stick_read(LAT_PAD, 3, 902, 1); CHECK(atomic_load(&g_nread) == n0 + 1, "read once, by the first step that sees it");
    r = sec(g_now); dm_lat_shown(901, 1, r + .02, r + .02); dm_lat_shown(901, 0, r + .02 + T, r + .02 + T);
    STICK(200, 32767); STICK(90, 28000); STICK(300, 20000);   // held at the edge, let go of a little, and held again: no gaps
    STICK(8, -32768); STICK(8, 0); g_now += 100 * MS; g_line[0] = 0; latency_tick(0);
    CHECK(HAS("1 sticks moved from rest to the screen: halfway picture 53.0/53.0/53.0, own picture 61.3/61.3/61.3;"), "from its report to each of its pictures");
    CHECK(HAS("11 stick reports, ") && HAS("while moving, the longest gap 24.0 ms;"), "the longest gap of a movement; a stick held still is none");
    CHECK(HAS("no presses") && !HAS("report times"), "a stick is no press, and its times are not a press's");
    n0 = atomic_load(&g_nread); STICK(8, 20000); dm_latency_stick_read(LAT_PAD, 3, 903, 0); CHECK(atomic_load(&g_nread) == n0, "one moved for an applet is not the game's");
    STICK(8, 0); g_now += 60 * MS; STICK(8, INT16_MIN); CHECK(atomic_load(&g_spend[LAT_PAD][3].pub) == g_now, "back at rest it can leave again, the other way as well");
    dm_latency_stick(-1, 0, 0, 0, 0, 0); dm_latency_stick(LAT_PAD, DM_PLAYERS, 0, 0, 0, 0); dm_latency_stick_read(LAT_PATHS, 0, 1, 1); atomic_store(&g_spend[LAT_PAD][3].pub, 0); latency_tick(0);

    // More than the rings hold, and the whole session
    for (int i = 0; i < 3 * SHOWS; i++) dm_lat_shown(1000 + (uint64_t)i / 2, !(i & 1), 100 + i * T, 100 + i * T);
    Q.last_shown = 0; const uint32_t bare = Q.all_bare; latency_tick(1); CHECK(HAS("the whole session: 27 presses") && HAS("8221 pictures, 1 late") && Q.all_bare == bare, "a full ring loses the oldest and nothing else");
    CHECK(HAS(", handling 1.1/1.1/9.0 ms, 3 report times rejected; 1 sticks from rest to their first picture 52.9/52.9/53.0 ms, the longest gap between stick reports 24.0 ms;"), "handling, refused times and sticks of the whole session");

    // A press nobody read for over 50 ms makes room for the next one, whose hand-over can be stored between the two times of the old one: its handling is not known, and is not 584 years
    r = sec(g_now); put(g_reads, READS, &g_nread, 950ull << 8 | READ_TIMED | LAT_USB, g_now, g_now - 60 * MS, g_now); dm_lat_shown(950, 0, r + .02, r + .02); g_line[0] = 0; latency_tick(0);
    CHECK(HAS("1 presses (USB 1)") && HAS("(handling not known,"), "a hand-over from before the report has no handling");
    // Pictures are judged by the screen they were shown on: a smooth 60 Hz evening misses nothing when the window moves to a 120 Hz screen before the line is written
    Q.last_shown = 0; dm_lat_screen("TV", 60, 0); for (int i = 0; i < 600; i++) dm_lat_shown(2000 + (uint64_t)i, 0, 50 + i / 60.0, 50 + i / 60.0);
    dm_lat_screen("MACBOOK", 120, 1); latency_tick(0); CHECK(HAS("MACBOOK 120 Hz") && HAS("600 pictures: 600 on target, 0 one refresh late, 0 later; 0 refreshes without a new picture"), "smooth at 60 Hz, then a 120 Hz screen");
    dm_lat_screen("TV", 60, 0); dm_lat_shown(2700, 0, 61, 61); dm_lat_shown(2701, 0, 61 + 3 / 60.0, 61 + 3 / 60.0); dm_lat_screen("MACBOOK", 120, 1); Q.last_shown = 0; latency_tick(0); CHECK(HAS("; 2 refreshes without a new picture"), "two missed at 60 Hz are still two");

    // More presses in ten seconds than anybody made so far (120): all of them are counted
    for (int i = 0; i < 300; i++) { dm_lat_press(LAT_KEYS, 0); dm_lat_read(LAT_KEYS, 0, 3000 + (uint64_t)i, 1); g_now += 30 * MS; }
    r = sec(g_now); for (int i = 0; i < 300; i++) dm_lat_shown(3000 + (uint64_t)i, 0, r, r);
    g_line[0] = 0; latency_tick(0); CHECK(HAS("300 presses (keyboard 300)"), "300 presses in nine seconds");

    // Its files: 20 with this one, the oldest gone, a stranger's file left alone
    CHECK(Q.file && count_files(dir) == LAT_KEEP, "20 sessions are kept"); snprintf(p, sizeof p, "%s/session-20200106-000000.log", dir); CHECK(access(p, F_OK), "the oldest are gone");
    snprintf(p, sizeof p, "%s/session-20200107-000000.log", dir); CHECK(!access(p, F_OK), "the newer ones are not"); snprintf(p, sizeof p, "%s/session-notes.log", dir); CHECK(!access(p, F_OK), "a file of another name stays");
    unlink(p); { DIR *d = opendir(dir); for (struct dirent *e; (e = readdir(d));) if (session_name(e->d_name)) { snprintf(p, sizeof p, "%s/%s", dir, e->d_name); unlink(p); } closedir(d); } CHECK(!rmdir(dir), "(nothing else was written)"); rmdir(root);
    printf("t_latency: %d checks, %d failed\n", checks, fails); return fails != 0;
}
