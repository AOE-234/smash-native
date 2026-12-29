// Strong fullscreen and built-in display hooks for t_present_queue (override nvn_mtl.m's weak test defaults).
extern int g_test_fs;
extern int g_test_builtin;
extern _Atomic int g_test_covered;
int front_window_covered(void) { return g_test_covered; }
int front_fullscreen(void) { return g_test_fs; }
int front_screen_builtin(void) { return g_test_builtin; }
