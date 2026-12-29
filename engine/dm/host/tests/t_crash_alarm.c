// The time limit on a crash report (crash.c crash_gate): when the thread that writes it hangs, the alarm ends the run, though macOS hands the alarm to the main thread and not to the one that hangs.
// Nothing here crashes: a thread takes the report's place as a crashing one does and then stands still. Each case is a process of its own, ended by its exit code or, at the latest, by this one
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
static unsigned test_alarm(unsigned s);
#define alarm test_alarm
#include "../crash.c"
#undef alarm
static unsigned test_alarm(unsigned s) { if (s != 15) _exit(8); return alarm(1); }   // the 15 s, shortened
extern char **environ;
static void *report_hangs(void *sig) { crash_gate((int)(intptr_t)sig); for (;;) pause(); }
static int one(const char *what) {
    crash_install(); pthread_t t;
    if (!strcmp(what, "main")) report_hangs((void *)(intptr_t)SIGSEGV);
    if (pthread_create(&t, NULL, report_hangs, (void *)(intptr_t)SIGSEGV)) return 9;
    if (!strcmp(what, "second")) { usleep(300000); if (pthread_create(&t, NULL, report_hangs, (void *)(intptr_t)SIGBUS)) return 9; }   // another thread crashes as well: it waits and ends nothing
    for (int i = 0; i < 40; i++) usleep(100000);
    return 7;   // the alarm never came
}
int main(int argc, char **argv) {
    if (argc == 2) return one(argv[1]);
    static const char *const cases[] = {"other", "main", "second"}; int bad = 0;
    for (int i = 0; i < 3; i++) {
        char *av[] = {argv[0], (char *)cases[i], NULL}; pid_t p; int st = 0, over = 0; if (posix_spawn(&p, argv[0], NULL, NULL, av, environ)) return 2;
        for (int k = 0; k < 60 && !(over = waitpid(p, &st, WNOHANG) == p); k++) usleep(100000);
        if (!over) { kill(p, SIGKILL); waitpid(p, &st, 0); }
        const int ok = over && WIFEXITED(st) && WEXITSTATUS(st) == 128 + SIGALRM; bad += !ok;
        printf("%s: the report hangs on %s: %s\n", ok ? "ok" : "FAIL", i == 1 ? "the main thread" : i ? "a thread, and a second one crashes too" : "another thread", ok ? "ended by the alarm" : over ? "ended otherwise" : "the run never ends");
    }
    printf("t_crash_alarm: %d failed\n", bad); return bad != 0;
}
