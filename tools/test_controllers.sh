#!/bin/zsh
# Fake controllers of every kind through the engine's real input code, without the game, a window or a controller.
#   tools/test_controllers.sh        builds in a temporary folder, runs, removes it; exit 0 when every check passes
# The pieces of front_mac.m that give controllers their players are copied out of the engine unchanged at each run (so the test always sees the engine as it is now), and joined to the
# engine's own readers of each controller (Bluetooth and USB packets go in as a controller sends them) and to its hle_hid.c, which is what the game reads.
# Only macOS itself is faked: the devices, GameController's list, Bluetooth, the clock. Two pieces are written again in test_controllers.m: the read loop of Xbox pads by USB (tests/t_pad_gip_mac.m runs the
# engine's own) and the list of what is plugged in (front_mac.m pad_devs asks macOS). Not covered: macOS's own drivers, a real radio, the feel of the rumble.
# Before them the screenshot the Capture or Share button takes, asked for just before quitting (test_screenshot.m)
set -e
T="${0:A:h}"; H="$T/../engine/dm/host"; G=01006A800016E000
B="$(mktemp -d "${TMPDIR:-/tmp}/test_controllers.XXXXXX")"; trap 'rm -rf "$B"' EXIT
python3 -I - "$H/front_mac.m" "$B/front_pads.inc" "$B/front_shot.inc" "$B/front_start.inc" <<'PY'
import re, sys
s = open(sys.argv[1], encoding='utf-8').read()
def cut(a, b):   # from the line starting with a to the line starting with b (not included)
    i = s.index('\n' + a) + 1; return s[i:s.index('\n' + b, i) + 1]
if re.search(r'\bhd_open\(', s): sys.exit('front_mac.m opens a box with hd_open itself: hd_open_error and hd_open_notice make it wait for a pause in the presses (host_dialog.h)')
parts = [
    cut('static CAMetalLayer *g_layer;', 'static int g_focus_keep;').split('\n', 1)[1],
    cut('static int g_merge, g_kbd_own', '// fn held with a letter'),
    cut('static ctrl_prompt g_cp;', 'static void on_key('),
    cut('static pad_slots g_slots;', '// Display sleep:'),
    cut('static int g_mouse_down;', 'static void (^g_sync_hold)'),
    cut('static int hidpad_first_press(', '// Quit with the Home button'),
    cut('static int g_hq_on;', '// The Home button setting for apps'),
    cut('static const char g_key_who;', 'static void hq_fade('),
    cut('static void hq_hide_hold(', '// The controller applet'),
    cut('static NSView *g_cp_view;', 'static void cp_show('),
    cut('static int cp_poll(void) {', 'int front_ctrl_support('),
    cut('int front_ctrl_support(', "// The host's own boxes over the game"),
    cut('enum { UI_NONE', '// ---- The boxes on the screen'),
    cut('// ---- The controller in hand', 'static NSArray *ui_symbols('),
    cut("// The game's thread: one box at a time", 'static unsigned key_mods('),
    cut('static _Atomic int g_quit_waiting;', 'typedef struct { void (*fn)(void); } guest_arg;'),
    cut('static int message_box(', '// GPU lost (front.h)'),
    cut('static int g_web_up;', 'static int app_may_be_game('),
    cut('@interface DmWinDelegate', '// Quitting (⌘Q'),
    cut('static int app_may_be_game(', 'static int game_in_front('),
    cut('static int kbd_slot_of(', 'static void kbd_slot_leave('),
    cut('static void pads_reassign(', 'static void pads_start('),
]
# Exercise the guide's real name keyboard routing, omitting only the AppKit view.
from pathlib import Path
front = s; s = Path(sys.argv[1]).with_name("ctrl_actions_mac.h").read_text()
parts.append(cut('static void guide_end(void) {', '    NSMutableArray *symbols=') + '}\n')
s = front
open(sys.argv[2], 'w', encoding='utf-8').write('\n'.join(parts))
open(sys.argv[3], 'w', encoding='utf-8').write(cut('@interface DmShotOverlay', '@interface DmShotTarget'))
open(sys.argv[4], 'w', encoding='utf-8').write(cut('            // A game opened from a fullscreen app starts', '        }'))
PY
I=(-I"$B" -I"$T" -I"$H" -I"$H/gen/$G" -I"$H/../games/$G"); S=(-fsanitize=address,undefined -fno-sanitize-recover=all); F=(-O1 -g -Wall -Wno-unused-function -Wno-unused-variable $S)   # anything the sanitizers find ends the run
(cd "$H" && clang $F $I -c -o "$B/hid.o" "$T/test_controllers_hid.c") & a=$!
clang $F -fobjc-arc $I -c -o "$B/front.o" "$T/test_controllers.m" & b=$!
clang $F $I -c -o "$B/hap.o" "$H/hle_haptics.c" & c=$!
clang $F $I -c -o "$B/big.o" "$H/hle_bigstack.c" & d=$!
clang $F -fobjc-arc $I -o "$B/shot" "$T/test_screenshot.m" -framework Cocoa -framework QuartzCore -framework ImageIO -framework UniformTypeIdentifiers & e=$!
wait $a; wait $b; wait $c; wait $d; wait $e
clang $S -o "$B/run" "$B"/*.o -framework Cocoa -framework GameController -framework IOKit -framework IOUSBHost -framework CoreBluetooth -framework IOBluetooth
# (a finding ends it with an exit code, not with a crash and its report)
quiet=(env -i PATH="$PATH" HOME="$B" TMPDIR="$B" ASAN_OPTIONS="${ASAN_OPTIONS:+${ASAN_OPTIONS}:}abort_on_error=0" UBSAN_OPTIONS="${UBSAN_OPTIONS:+${UBSAN_OPTIONS}:}abort_on_error=0")
$quiet "$B/shot"
$quiet "$B/run" "$@"
