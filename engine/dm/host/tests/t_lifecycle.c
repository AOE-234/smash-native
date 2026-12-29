// The exit a stop signal asks for (hle_lifecycle.c): _exit runs no exit handler, so the controllers are told to stop on the way. Once, before the end, and beside the graphics' drain: a controller that
// does not answer (dm_haptics_apple_shutdown gives up after 250 ms; 800 here, so that a busy Mac cannot blur it) must not make the exit longer than the drain does.
// The limit lies under two naps one after the other (1600 ms), which no try can beat; a busy Mac only adds, so the shortest of five counts. The order has to be right in every one
#include "../hle.h"
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
static int out_fd; static int nap_ms;
static void said(char c) { (void)!write(out_fd, &c, 1); }
uint64_t now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
void hlecount_flush(void) {} void dm_rec_finish(void) {}
void dm_audio_suspend(int on) { (void)on; } void dm_gfx_quit_begin(void) {}
void dm_gfx_suspend(int on) { (void)on; usleep((useconds_t)nap_ms * 1000); said('d'); }
void dm_gfx_quit(int ms) { (void)ms; said('a'); }
void dm_haptics_apple_shutdown(void) { said('r'); usleep((useconds_t)nap_ms * 1000); said('R'); }
void dm_term_install(void);
int main(void) {
    int bad = 0;
    for (int slow = 0; slow < 2; slow++) for (int try = 1;; try++) {
        int fd[2]; char got[16] = ""; if (pipe(fd)) return 1;
        uint64_t t = now_ns(); pid_t pid = fork(); if (pid < 0) return 1;
        if (!pid) { close(fd[0]); out_fd = fd[1]; nap_ms = slow ? 800 : 0; alarm(10); dm_term_install(); kill(getpid(), SIGTERM); for (;;) pause(); }
        close(fd[1]); size_t n = 0; for (ssize_t k; n < sizeof got - 1 && (k = read(fd[0], got + n, sizeof got - 1 - n)) > 0;) n += (size_t)k;
        got[n] = 0; close(fd[0]); int st; if (waitpid(pid, &st, 0) != pid) return 1;
        double ms = (double)(now_ns() - t) / 1e6; const char *r = strchr(got, 'r'), *R = strchr(got, 'R'), *a = strchr(got, 'a');
        int ok = WIFEXITED(st) && !WEXITSTATUS(st) && r && r == strrchr(got, 'r') && a && R && R < a, late = ms >= 1400;
        if (ok && late && try < 5) { printf("try %d: %.0f ms, once more\n", try, ms); continue; }
        ok = ok && !late;
        printf("%s: a stop signal, %s: rumble stopped %s, exit code %d, %.0f ms (%s)\n", ok ? "PASS" : "FAIL", slow ? "a controller that does not answer" : "every controller answers",
               r ? "once" : "never", WIFEXITED(st) ? WEXITSTATUS(st) : -1, ms, got);
        bad |= !ok; break;
    }
    return bad;
}
