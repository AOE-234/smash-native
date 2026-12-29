// Which key presses are macOS's and which are the game's (front_mac.m's monitor sees every key first). Pure, so tests/t_ctrl_guide.c checks it without a window.
//   with Command                        macOS's: the menus, Hide, Minimize, full screen (Control-Command-F), Command-Tab
//   Control and an arrow or a number    macOS's: another Space, Mission Control, App Exposé
//   Escape                              leaves full screen, unless a box, a prompt or a page is over the game (then it closes that)
#pragma once
typedef enum { MK_GAME, MK_SYSTEM, MK_LEAVE_FULL } mk_route;
enum { MK_SHIFT = 1, MK_CONTROL = 2, MK_OPTION = 4, MK_COMMAND = 8 };
enum { MK_ESCAPE = 53 };
static inline int mk_arrow(unsigned code) { return code >= 123 && code <= 126; }
static inline int mk_digit(unsigned code) { return code >= 18 && code <= 29 && code != 24 && code != 27; }   // 24 and 27 are = and -
// A key going down. repeat: macOS repeats a held key, so the Escape that closed a box does not leave full screen as well while it stays down
static inline mk_route mk_key_down(unsigned code, unsigned mods, int repeat, int fullscreen, int overlay) {
    if (mods & MK_COMMAND) return MK_SYSTEM;
    if ((mods & MK_CONTROL) && (mk_arrow(code) || mk_digit(code))) return MK_SYSTEM;
    return code == MK_ESCAPE && !mods && !repeat && fullscreen && !overlay ? MK_LEAVE_FULL : MK_GAME;
}
// DM_FULLSCREEN_ABOVE keeps the full-screen window above other apps' overlays. While Control is down, and MK_SPACES_S after, it stands at its ordinary level, so that Mission Control and a change of Space
// have nothing in their way. last: when Control was last seen down (0: never)
#define MK_SPACES_S 3.0
static inline int mk_spaces(double *last, double now, int control) { if (control) *last = now; return *last > 0 && now - *last < MK_SPACES_S; }
