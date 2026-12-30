#!/bin/zsh
# tools/check_app.sh [--bundle-only | --with-tests | --release | --again=<times>] [app]: whether the finished app may be used (default: the installed bundle in app/, with the tests; only --release ends with "PASS: every check"). Every check has to pass; one that cannot be made has failed.
#   the bundle (some 15 s, nothing is started or changed): its signature with the hardened runtime and no entitlements, none of the sweep's hook, Apple's libraries only, the engine's program of now with the game's
#   code of now (tools/check_code.py; made with the patches of now, all 101 modules of it: tools/check_made.py), the shader library (against the build's own one too, tools/same_shaders.py) and the game's files byte for byte, all 99 add-ons, 6 fonts and the starting progress, the controller guide's 15 pictures, all 83 archives with 81,790 finished pipelines, and every pipeline ever recorded in play is in the app's list (tools/gfxlist/check_list.py, no exceptions)
#   the tests (a minute or so more, side by side, built in a temporary folder with the address and undefined-behaviour checks on, the first finding ends a test): controllers, on-screen keyboard, dialogs, album, errors, the copies of the saves and their locks, movies, key order, the pace on other screens, thirteen of the graphics chip's (without a window), seven more built and switched as the app is, halfway pictures (also built plainly, as their timing means nothing with the checks on), the display link's latch and drain; the judge of pictures on made-up runs; and the app's own program is asked for the numbers of its pipelines, which have to be the finished ones (tools/check_numbers.py, some 10 s, 2.4 GB)
#   --release, once per release: the tests, and the two long ones that draw every page: the keyboard and the guide (t_osk_view_mac, 10 parts, three at a time, all of which have to pass) and, after the others, Smash's
#   own help pages out of this app (tools/test_web_pages.sh, about a minute). Without it they are left out, the last line says so, and it is not a release
#   --again=10: built once, then every test of --release ten times in a row, side by side, without the checks of the bundle: it finds a test that fails by chance. Never a release
# FINAL=<folder>: judged against that set of finished graphics instead of build/final. LIMIT=<seconds>: how long one test may take (600); one that hangs is ended then and has failed
# Exit code: 0 all passed, 1 anything did not, 2 a wrong call. It does not look at the game itself: that it starts, plays and looks right has to be seen
P="${0:A:h:h}"; G=01006A800016E000; ARCHIVES=83; PIPELINES=81790; RECORDED=40188; ADDONS=99; FONTS=6; PROGRESS=5; MODULES=7a10f11fdc0e520b; SIX=b77926758e9cb630
tests=1; release=0; A=""; RUNS=1
for a in "$@"; do case "$a" in
  --bundle-only) tests=0;; --with-tests) tests=1;; --release) tests=1; release=1;; --again=<2-99>) tests=2; release=1; RUNS="${a#*=}";; -*) echo "tools/check_app.sh [--bundle-only | --with-tests | --release | --again=<times>] [app]"; exit 2;;
  *) [ -z "$A" ] || { echo "one app at a time"; exit 2; }; A="${a:a}";; esac; done
FINAL="${${FINAL:-$P/build/final}:a}"; cd "$P" || exit 2; source "$P/tools/run_guard.sh" || exit 2
A="${A:-$(smash_bundle "$P/app")}"; N=Smash; X="$A/Contents/MacOS/$N"; E="$P/engine/dm"
[ -f "$X" ] || { echo "FAIL: there is no app at $A"; exit 1; }
export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer PYTHONDONTWRITEBYTECODE=1; setopt pipefail
T="$(mktemp -d "${TMPDIR:-/tmp}/check_app.XXXXXX")" || exit 2; trap 'rm -rf "$T"' EXIT; trap 'exit 1' INT TERM HUP; mkdir -p "$T/out" "$T/home" "$T/host"
zmodload zsh/datetime; began=$EPOCHREALTIME
took() { local n="$1" a=$EPOCHREALTIME c; shift; "$@"; c=$?; printf '%.1f\t%s\n' $((EPOCHREALTIME - a)) "$n" >> "$T/took"; return $c; }   # <name> <command ...>: how long it took, for the lines at the end
JOBS="${CARGO_BUILD_JOBS:-8}"; [[ "$JOBS" == <1-> ]] || JOBS=8; few() { echo $(( JOBS / $1 > 0 ? JOBS / $1 : 1 )); }   # the cores build-lock.zsh gives this run: 12, or 6 beside another
each() {   # <lanes> <function> <item> ...: the function for every item, so many at a time, the next free lane takes the next one; told in the order of the list. One that does not come to an end has failed
  local n=$1 f=$2 l i k=0 bad=0 d; shift 2; local -a all=("$@") lanes; d="$(mktemp -d "$T/each.XXXXXX")" || return 1
  for l in {1..$n}; do (for i in {1..$#all}; do mkdir "$d/$i" 2> /dev/null || continue; $f "$all[i]" > "$d/$i/said" 2>&1; echo $? > "$d/$i/code"; done) & lanes+=($!); done; wait $lanes
  for i in {1..$#all}; do [ -f "$d/$i/said" ] && cat "$d/$i/said"; [ "$(cat "$d/$i/code" 2> /dev/null)" = 0 ] && grep -q '^PASS' "$d/$i/said" && { k=$((k + 1)); continue; }; bad=1; [ -s "$d/$i/said" ] || fail "test $all[i]: it did not come to an end"; done
  [ $k = $# ] && [ $bad = 0 ]
}
again() { local i c; for i in {1..$RUNS}; do "$@"; c=$?; [ $c = 0 ] || { [ $RUNS = 1 ] || echo "FAILED in run $i of $RUNS"; return $c; }; done; }   # (--again: so many times in a row, up to the first that fails)
pass() { echo "PASS $1"; }; fail() { echo "FAIL $1"; return 1; }

# ---- the bundle
c_signature() {
  local mode=inspect
  [ "$release" = 0 ] || mode=release
  "$P/tools/check_controller_signature.sh" "$A" "$mode" || { fail "signature: app or helper failed verification"; return 1; }
  pass "signature: game and controller helper"
}
c_hook() {
  local w h; w="$(strings -a "$X" | grep '^DM_\|DM_FIGHT\|DM_SWEEP')"; echo "$w" | grep -q '^DM_ROOT$' || { fail "sweep's hook: the program's words cannot be read"; return 1; }   # (a word every player has)
  h=$(echo "$w" | grep -cE 'DM_SWEEP_HOOK|DM_FIGHT_(LIST|ACTUAL|FIGHTERS)'); [ "$h" = 0 ] || { fail "sweep's hook: $h places in the program"; return 1; }
  pass "sweep's hook: none in the program"
}
c_libraries() {
  local l o x; l="$(otool -L "$X" | tail -n +2 | sed -E 's/^[[:space:]]+//; s/ \(compatibility.*//')" && [ -n "$l" ] || { fail "libraries: cannot be read"; return 1; }
  o="$(echo "$l" | grep -vE '^(/System/Library/Frameworks/|/usr/lib/)')"; [ -z "$o" ] || { fail "libraries: not Apple's own: ${o//$'\n'/, }"; return 1; }
  o="$(echo "$l" | grep -iE 'vulkan|moltenvk|opengl|/libgl|angle|rosetta|translat|hypervisor|dxmt|d3d')"; [ -z "$o" ] || { fail "libraries: ${o//$'\n'/, }"; return 1; }
  [ "$(lipo -archs "$X")" = arm64 ] || { fail "libraries: the program is not for arm64 alone"; return 1; }
  x="$(find "$A/Contents" \( -name '*.dylib' -o -name '*.framework' -o -name '*.bundle' -o -name '*.xpc' -o -name '*.appex' -o -name '*.so' -o -name '*.app' \) -print)" || { fail "libraries: the app cannot be looked through"; return 1; }
  [ "$x" = "$A/Contents/Helpers/Controller Helper.app" ] && [ "$(ls -A "$A/Contents/Helpers")" = "Controller Helper.app" ] && [ "$(ls -A "$A/Contents/MacOS")" = "$N" ] || { fail "libraries: more programs in the app than its own: ${x:-$(ls -A "$A/Contents/MacOS")}"; return 1; }
  pass "libraries: $(echo "$l" | wc -l | tr -d ' '), all Apple's; no Vulkan, MoltenVK, OpenGL or translator; arm64 only, game and Controller Helper"
}
c_built() { python3 tools/check_code.py "$A" "$E/host/gen/$G/native" build/native/embed "$FINAL/pso-full" $ARCHIVES $PIPELINES; }
c_patches() {   # the game's code in build/native was rewritten by the rewriter and the game's patches as they are now (the rewriter leaves their sums, tools/embed_code.py hands them on)
  local l="$P/build/native/build_src.sha256" w=FAIL o c n; [ $tests = 1 ] || w=NOTE   # (an app already in use is not worse for a newer patch)
  [ -s "$l" ] && grep -q " ../games/$G/patches.py\$" "$l" || { echo "$w game's patches: build/native does not say which it was made with (tools/embed_code.py)"; [ $tests = 0 ] && pass "game's patches: not judged"; return $tests; }
  n=$(grep -c . "$l"); o="$(cd "$E/tools" && shasum -a 256 -c "$l" 2>&1)"; c=$?   # (every line has to be judged, and be well)
  # the list is of the last run of the rewriter, whatever it rewrote. tools/rewrite_code.sh makes all modules in one run and names the six files that the rewriter loads and does not list; without them it was
  # another run, and then only the modules of 21 and 22 Dec will do, looked at one by one on 27 Dec, with the six as they were (remove these lines once rewrite_code.sh has made the code)
  if [ $c = 0 ] && ! { grep -q ' nso_match.py$' "$l" && grep -q ' jump_solver.py$' "$l"; }; then
    [ "$(cat build/native/embed/*.patched.bin | shasum -a 256 | cut -c1-16)" = $MODULES ] && [ "$(cd "$E/tools" && cat decomp.py jump_solver.py monolith_region.py native_c.py nso_match.py re_engine_region.py | shasum -a 256 | cut -c1-16)" = $SIX ] || { c=1; o="not all modules were rewritten in one run, or a file the rewriter loads has changed"; }; fi
  [ $c = 0 ] && [ "$(echo "$o" | grep -c ': OK$')" = $n ] && { pass "game's patches: the $n files that made its code are as they were"; return; }
  echo "$w game's patches: changed since the game's code was rewritten, or not to be judged: ${$(echo "$o" | grep -v ': OK$' | head -4)//$'\n'/, }: tools/rewrite_code.sh (docs/verify.md)"; [ $tests = 0 ] && pass "game's patches: the change is not in this app"; return $tests
}
c_shaders() {   # the packed files are the ones tools/make_app.sh packs, and the packed library is the build's own one, every file of it but the text and the stand-ins, and holds all that the archives were made from
  local i=b-14a987267e99.img r=0; python3 tools/same_files.py shaders "$A/Contents/Resources/shaders" "$FINAL-shaders/$i" build/step1/profile/$G/*.tsv || r=1
  python3 tools/same_shaders.py "$A/Contents/Resources/shaders/$i" build/step1/shader/cache/$i "$A/Contents/Resources/graphics" || r=1; return $r
}
c_game() { local e=build/step1/extract/v2031616; python3 tools/same_files.py "game's files" "$A/Contents/Resources/game" $e/RomFS.img $e/RomFS.img.formats $e/RomFS.img.sources $e/html; }
c_guide() {   # the pictures the guide's own code names, each the same as in assets/guide, and no others
  local w f n=0; w=($(grep -oE '\{"[a-z0-9_]+\.png"' "$E/host/ctrl_art_mac.h" | tr -d '{"')); [ $#w = 15 ] || { fail "controller guide: its code names $#w pictures, not 15"; return 1; }
  for f in $w; do [ -s "$A/Contents/Resources/guide/$f" ] || { fail "controller guide: $f is not in the app"; return 1; }; cmp -s "$P/assets/guide/$f" "$A/Contents/Resources/guide/$f" || { fail "controller guide: $f is not the one in assets/guide"; return 1; }; n=$((n + 1)); done
  f=("$A/Contents/Resources/guide"/*(DN)); [ $#f = 15 ] || { fail "controller guide: $#f files in its folder, not 15"; return 1; }; pass "controller guide: all $n pictures, as in assets/guide"
}
c_list() {
  local o; o="$(.venv/bin/python tools/gfxlist/check_list.py --list "$A/Contents/Resources/graphics/pipelines.tsv" 2>&1)" || { fail "recorded pipelines: $(echo "$o" | tail -1)"; return 1; }
  echo "$o" | tail -1 | grep -qE "covered $RECORDED of $RECORDED, missing 0, accepted 0\$" || { fail "recorded pipelines: $(echo "$o" | tail -1) (all $RECORDED have to be there)"; return 1; }; pass "recorded pipelines: $(echo "$o" | tail -1)"
}

c_made() {   # the parts made once, by their contents: the game's code, each archive's own count of its pipelines, each shader's description
  local r="$A/Contents/Resources" x=0; .venv/bin/python tools/check_made.py code build/engine/patched4k build/native/embed "$r/game/RomFS.img" || x=1
  .venv/bin/python tools/check_made.py pipelines "$r/graphics" || x=1; .venv/bin/python tools/check_made.py every-shader "$r/shaders/b-14a987267e99.img" "$r/shaders/shader_map.tsv" || x=1; return $x
}
c_folders() {   # as in the build, and as many as there have to be: a build that left some out (it did, on the first evening) is as thin as the app made from it
  local r="$A/Contents/Resources" w x=0 n; local -a s; for w in "addons $ADDONS" "font $FONTS" "progress $PROGRESS"; do n=${w#* }; w=${w% *}
    case $w in addons) s=(build/step1/aoc/*(N));; font) s=(build/step1/font/*(N));; progress) s=(save/from-smash-couch/*(N));; esac
    python3 tools/same_files.py $w "$r/$w" $s || { x=1; continue; }; s=("$r/$w"/**/*(DN.)); [ $#s = $n ] || { fail "$w: $#s files, not $n"; x=1; }; done; return $x
}
c_name() {
  local k v expected="$SMASH_TITLE"
  [[ $release == 0 && ${A:t} == Smash.app ]] && expected=Smash
  [[ ${A:t} == "$expected.app" ]] || { fail "name: expected $expected.app"; return 1; }
  for k in CFBundleName CFBundleDisplayName CFBundleExecutable; do
    [[ $k == CFBundleExecutable ]] && expected=$N
    v="$(plutil -extract "$k" raw "$A/Contents/Info.plist" 2>&1)"
    [[ $v == "$expected" ]] || { fail "name: $k is '$v', expected '$expected'"; return 1; }
  done
  pass "name: ${A:t}, program $N"
}
c_modules() { .venv/bin/python tools/check_modules.py "$X"; }   # every word of the game's rewritten code in the program itself
c_rules() { local x=0; python3 tools/check_rules.py || x=1; python3 tools/check_calls.py || x=1; python3 tools/check_tests.py || x=1; .venv/bin/python tools/check_judges.py || x=1; return $x; }   # the project's own rules, by its sources: with the tests only, an app already in use is not worse for them
c_commit() {   # the app says which saved state of the engine it was made from (tools/make_app.sh); a + means changes that were not saved
  local c; c="$(plutil -extract DMCommit raw "$A/Contents/Info.plist" 2> /dev/null)" && [[ "$c" =~ '^[0-9a-f]{12}$' ]] && { pass "commit: $c"; return; }
  [ $tests = 1 ] || { pass "commit: not judged (${c:-the app does not say it})"; return; }; fail "commit: the app does not say which saved state of the engine it was made from (${c:-nothing})"
}
c_sources() {   # a release needs the program of the sources as they are now; an app already in use is not worse for a newer source
  local o; o="$(python3 tools/check_sources.py "$P/engine")" && { echo "$o"; return; }; [ $tests = 1 ] && { echo "$o"; return 1; }; echo "NOTE${o#FAIL}"; pass "sources: not judged"
}

c_numbers() {   # the program asks for the pipelines that are finished, under the same numbers: with the tests only, an app built before 27 Dec cannot be asked
  local o; o="$(.venv/bin/python tools/check_numbers.py "$A" 2>&1)" && pass "${o#PASS }" || fail "${o#FAIL }"
}

# ---- the tests. Nothing is written into the engine's folder
# a finding still ends its test at once and fails it, but with an exit code instead of a crash (macOS would write a crash report)
export ASAN_OPTIONS="${ASAN_OPTIONS:+${ASAN_OPTIONS}:}abort_on_error=0" UBSAN_OPTIONS="${UBSAN_OPTIONS:+${UBSAN_OPTIONS}:}print_stacktrace=1:abort_on_error=0"
SAN=(-fsanitize=address,undefined -fno-sanitize-recover=all); HOST=(t_swkbd_osk t_host_dialog t_osk_view_mac t_ctrl_guide t_ctrl_pair t_home_quit t_home_quit_mac t_album t_err t_latency t_hid t_jc1 t_pad_hid_mac t_pad_gip_mac t_pad_switch2_apple t_pad_pro t_pad_gip t_pad_xusb t_pad_ds3 t_pad_steam t_motion_pro_mac t_switch2 t_switch2_usb t_switch2_usb_mac t_haptics_apple t_pad_hid t_stick_deadzone t_pad_apple t_pad_gc_mac t_pad_press_mac t_front_input t_oe t_fs t_fs_orders t_save_sync t_save_sync_metadata t_fs_commit_list t_account_save t_movie_avc t_front_present t_ctrl_prompt t_kbd_hid_mac t_system_event t_audren_work t_lifecycle t_audio_device t_native_app t_crash_alarm t_audio t_audio_spsc t_movie_vpx t_pctl t_time t_codec_opus t_vorbis t_vorbis_divides t_sync_wait t_nro t_objmap t_stall_log t_swkbd); PARTS=10
[ $release = 1 ] || HOST=(${HOST:#t_osk_view_mac})   # (once per release)
GFX=(t_present_alloc t_sparse_tiles t_img_pool t_shmap_warm t_final_refused t_fn_bake "t_present_snap suspend_full" "t_present_snap ticket" "t_present_queue repeat" "t_perf_order --cpu" t_vbuf t_cmd_memory t_border)   # on the graphics chip, with Metal's own checks on instead of the sanitizers
# the command in a process group of its own; after LIMIT seconds, or when this script is cut short, all of it is ended (exit code 124)
limit=(perl -e 'my $s = shift; my $p = fork // exit 125; if (!$p) { setpgrp(0, 0); exec { $ARGV[0] } @ARGV; exit 127 } setpgrp($p, $p); my $end = sub { kill "TERM", -$p; select(undef, undef, undef, 0.5); kill "KILL", -$p; exit 124 }; $SIG{$_} = $end for qw(ALRM INT TERM HUP); alarm $s; waitpid $p, 0; exit(($? & 127) ? 128 + ($? & 127) : $? >> 8)' "${LIMIT:-600}")
quiet=($limit env -i PATH="$PATH" HOME="$T/home" TMPDIR="$T/home" ASAN_OPTIONS="$ASAN_OPTIONS" UBSAN_OPTIONS="$UBSAN_OPTIONS" DM_GUIDE_ASSETS="$P/assets/guide")
verdict() {   # <name> <exit code> <file>: a test that says nothing about its checks has not shown any
  if [ "$2" != 0 ]; then [ "$2" = 124 ] && fail "test $1: not finished after ${LIMIT:-600} s, ended" || fail "test $1: exit code $2"; grep -iE 'fail|error' "$3" | head -8 | cut -c1-240 | sed 's/^/       /'; return 1; fi
  [ -s "$3" ] || { fail "test $1: it said nothing"; return 1; }; pass "test $1: $(tail -1 "$3" | cut -c1-150)"
}
c_t_pair() { PAIR_OFFLINE_OUT="$T/pair" TMPDIR="$T/home" again $limit tools/pair_test/build.sh --offline > "$T/pair.log" 2>&1; verdict "offline pairing and helper" $? "$T/pair.log"; }
c_t_controllers() { TMPDIR="$T/home" again $limit tools/test_controllers.sh > "$T/ctl.log" 2>&1; verdict "fake controllers" $? "$T/ctl.log"; }
in_parts() {   # <name>: every part has to end well and to say that it was that part, with checks, none of them failed
  local t=$1 i c n sum=0 bad=0 k=0
  for i in {0..$((PARTS - 1))}; do c="$(cat "$T/$t.$i/code" 2> /dev/null)"; n="$(sed -nE "s/^$t \(part $((i + 1)) of $PARTS\): ([1-9][0-9]*) checks, 0 failed\$/\1/p" "$T/$t.$i.log" 2> /dev/null | sort -u)"
    if [ "$c" = 0 ] && [[ "$n" == <1-> ]]; then sum=$((sum + n)); k=$((k + 1)); elif [ "$c" != 0 ]; then bad=1; verdict "$t, part $((i + 1)) of $PARTS" "${c:-1}" "$T/$t.$i.log"; else bad=1; fail "test $t, part $((i + 1)) of $PARTS: it did not say that its checks passed"; fi; done
  [ $bad = 0 ] && [ $k = $PARTS ] && pass "test $t: all $PARTS parts, $sum checks, 0 failed"
}
own() { mkdir -p "$T/home/$1"; print -r -- "$T/home/$1"; }   # <name>: a home for that test alone, as others run beside it
host_one() {   # <test> [<switch of its surroundings>]
  local t=$1 h c; [ -x "$T/host/$t" ] || { fail "test $t: it does not build"; grep -E 'rror' "$T/make.log" | head -4 | cut -c1-240 | sed 's/^/       /'; return 1; }
  h="$(own $t)"; (cd "$h" && took $t again $quiet HOME="$h" TMPDIR="$h" TSAN_OPTIONS=abort_on_error=0 "$T/host/$t" > "$T/$t.log" 2>&1); c=$?; verdict $t $c "$T/$t.log"
}
osk_lane() {   # the next part that nobody has taken, until there is none
  local t=t_osk_view_mac c h; for c in {0..$((PARTS - 1))}; do mkdir "$T/$t.$c" 2> /dev/null || continue; h="$(own $t.$c)"
    (cd "$h" && took "$t part $((c + 1))" again $quiet HOME="$h" TMPDIR="$h" "$T/host/$t" $c $PARTS) > "$T/$t.$c.log" 2>&1; echo $? > "$T/$t.$c/code"; done
}
c_t_host() {   # (-o: the game's profile header stays as the app's build left it)
  took "building the player's tests" make -s -k -j$(few 2) -C "$E/host/tests" GAME=$G B="$T/host" SAN="$SAN" -o "../gen/$G/game_profile.h" "$T/host/"${^HOST:#t_fs_orders} > "$T/make.log" 2>&1; local t bad=0 c h; local -a parts
  t=t_osk_view_mac; if [ -x "$T/host/$t" ]; then for c in {1..$(( JOBS < 12 ? 3 : 4 ))}; do osk_lane & parts+=($!); done; fi   # beside the others, three or four at a time (one takes up to 1.9 GB), and looked at after them
  each $(few 3) host_one ${HOST:#(t_osk_view_mac|t_fs_orders)} || bad=1
  [ $release = 0 ] || if [ -x "$T/host/$t" ]; then wait $parts; in_parts $t || bad=1; else host_one $t; bad=1; fi
  return $bad
}
alone() {   # <test> <switches for clang>: built by itself, into a folder of its own
  local t=$1 d="$T/alone-$1"; mkdir -p "$d"; make -s -C "$E/host/tests" GAME=$G B="$d" SAN="$2" -o "../gen/$G/game_profile.h" "$d/$t" > "$d.log" 2>&1 && ln "$d/$t" "$T/host/$t" || { fail "test $t: it does not build"; grep rror "$d.log" | head -4 | cut -c1-240; return 1; }; host_one $t
}
c_t_orders() { alone t_fs_orders "$SAN"; }   # (the longest: it starts before the others are built)
c_t_tsan() { alone t_fs_commit_list_tsan ""; }   # the check for threads that get in each other's way; it cannot stand beside the other two, so it is built without them
gfx_test() {   # <name> <words for it> <clang's switches ...>
  local t=$1 w=$2 o="$T/$1${2:+-plain}" c; shift 2
  (cd "$E/gfx/tests" && took "building $t$w" clang -O1 -g -Wall -Wno-unused-function -I../nvn/include -I"../../host/gen/$G" -I../../host/gen/msl-macosx "$@" -o "$o" $t.c) > "$o.log" 2>&1 || { fail "test $t$w: it does not build"; grep rror "$o.log" | head -4 | cut -c1-240; return 1; }
  local h="$(own "${o:t}")"; (cd "$h" && took "$t$w" again $quiet HOME="$h" TMPDIR="$h" "$o" > "$o.log" 2>&1); c=$?; verdict "$t$w" $c "$o.log"
}
gfx_clone() { local d; mkdir -p "$1"; for d in gfx host mac games tools; do cp -Rcp "$E/$d" "$1/" || { fail "graphics tests: $d could not be cloned"; return 1; }; done; rm -rf "$1/gfx/tests/build" "$1/gfx/tests/"${^${@:2}}; }   # (their Makefile builds beside its sources)
gfx_one() {   # <test, or test and case>
  local e="$T/engine/dm" w="$1" t=${1%% *} h c l; [ -x "$e/gfx/tests/$t" ] || { fail "test $t: it does not build"; grep rror "$T/gfx.log" | head -4 | cut -c1-240; return 1; }; h="$(own "gfx-${w// /-}")"; l="$T/gfx-${w// /-}.log"
  if [ "$w" = $t ]; then took $t again $quiet HOME="$h" TMPDIR="$h" MTL_DEBUG_LAYER=1 DEVELOPER_DIR="$DEVELOPER_DIR" make -s -C "$e/gfx/tests" GAME=$G DEBUG= check_$t > "$l" 2>&1
  else (cd "$e/gfx/tests" && took "$w" again $quiet HOME="$h" TMPDIR="$h" MTL_DEBUG_LAYER=1 DM_NVN_ENC_THREAD=1 DM_PRESENT_QUEUE=0 ./${=w}) > "$l" 2>&1; fi; c=$?; verdict "$w" $c "$l"   # (only that case of it)
}
c_t_gfx() {   # in a clone of the parts of the engine they are made of
  local e="$T/engine/dm"; gfx_clone "$e" ${GFX%% *} || return 1; took "building the graphics tests" make -s -k -j$(few 3) -C "$e/gfx/tests" GAME=$G DEBUG= ${GFX%% *} > "$T/gfx.log" 2>&1; each $(few 4) gfx_one $GFX
}
SHIP=(t_link_latch_cb "t_present_rescue --smash" t_hmap t_pso_skey t_draw_cache t_bind_stages t_present_rescue "t_link_latch_cb --smash" t_ubp_running t_stand_ins)   # built as the app is (-O2, no shaders from source) and run with its switches and its own player.bin. t_link_latch_cb: 60 Hz and AirPlay, --smash: the external screen
ship_one() {
  local e="$T/ship/dm" w="$1" t=${1%% *} h l c; local -a run=(DM_PSO_FINAL=1 DM_PSO_HOLD=1 DM_PSO_CACHE_CAP=0 DM_INBETWEEN=1 DM_PRESENT_LINK=2 DM_SW2=1); [ -x "$e/gfx/tests/$t" ] || { fail "test $w, as the app: it does not build"; grep rror "$T/ship.log" | head -4 | cut -c1-240; return 1; }
  [ "$w" = $t ] && [[ $t == (t_present_rescue|t_link_latch_cb) ]] && run=()   # (these set their switches themselves, for the other screens)
  h="$(own "ship-${w// /-}")"; l="$T/ship-${w// /-}.log"; (cd "$e/gfx/tests" && took "$w, as the app" again $quiet HOME="$h" TMPDIR="$h" DM_AUDIO=0 DM_WINDOW=0 DM_GPU_KEEP=0 DM_HOST_PSO="$T/player.bin" T_APP="$A/Contents/Resources" $run ./${=w}) > "$l" 2>&1; c=$?; verdict "$w, as the app" $c "$l"
}
c_t_ship() {
  local e="$T/ship/dm"; local -a b=(${(u)SHIP%% *}); gfx_clone "$e" $b || return 1
  cp -c "$A/Contents/Resources/graphics/player.bin" "$T/player.bin" || { fail "tests as the app is built: it has no player.bin"; return 1; }
  took "building the tests as the app is" make -s -k -j$(few 3) -C "$e/gfx/tests" GAME=$G OBJ_DIR=build/$G/ship CFLAGS="-O2 -mmacosx-version-min=26.6 -DDM_EMBED=1 -Wall -Wno-unused-function -I../nvn/include -I../../host/gen/$G -I../../host/gen/msl-macosx" $b > "$T/ship.log" 2>&1; each $(few 3) ship_one $SHIP
}
c_t_inbetween() { gfx_test t_inbetween "" $SAN; }
c_t_inbetween_plain() { gfx_test t_inbetween " (plain build, with its timing)"; }
c_t_latch() { gfx_test t_link_latch "" $SAN; }
c_t_guards() { again $limit tools/test_guards.sh > "$T/guards.log" 2>&1; verdict "our scripts keep off the player's things" $? "$T/guards.log"; }
c_t_web() { again $limit tools/test_web_pages.sh "$A/Contents/Resources/game/html" > "$T/web.log" 2>&1; local c=$?; [ $c != 0 ] || grep -qE '^web pages, all parts: [1-9][0-9]* checks, 0 failed$' "$T/web.log" || c=1; verdict "Smash's help pages" $c "$T/web.log"; }
c_t_ghosts() { again $limit .venv/bin/python tools/test_ghosts.py > "$T/ghosts.log" 2>&1; verdict "the judge of pictures" $? "$T/ghosts.log"; }
c_t_drain() { gfx_test t_link_drain "" $SAN; }

# ---- side by side, told in order
run() { typeset -A pids; local c p; for c in "$@"; do took "step $c" $c > "$T/out/$c" 2>&1 & p=$!; pids[$c]=$p; done
  for c in "$@"; do wait $pids[$c]; p=$?; cat "$T/out/$c"; [ $p = 0 ] && ! grep -q '^FAIL' "$T/out/$c" && grep -q '^PASS' "$T/out/$c" || { bad=1; grep -q '^FAIL' "$T/out/$c" || echo "FAIL $c: it did not come to an end ($p)"; }; done; }
bad=0; echo "$A"
the_bundle() {   # and, once it is known to be whole, what is opened out of it: a damaged app would put a box on the screen and wait there
  run c_signature c_name c_hook c_libraries c_built c_modules c_patches c_shaders c_game c_guide c_list c_made c_folders c_commit c_sources; [ $tests = 1 ] || return $bad
  if [ $bad = 0 ]; then run c_numbers; else echo "FAIL numbers: not asked, the bundle failed"; fi; [ $release = 1 ] && run c_t_web; return $bad
}
the_tests() { run c_rules c_t_controllers c_t_pair c_t_guards c_t_ghosts c_t_orders c_t_host c_t_tsan c_t_gfx c_t_ship c_t_inbetween c_t_latch c_t_drain; return $bad; }
[ $tests = 2 ] && the_bundle() { run c_t_web; return $bad; }
if [ $tests != 0 ]; then the_bundle > "$T/bundle" 2>&1 & one=$!; the_tests > "$T/tests" 2>&1 & two=$!   # the tests need nothing of the bundle's checks
  wait $one || bad=1; cat "$T/bundle"; wait $two || bad=1; cat "$T/tests"; run c_t_inbetween_plain   # (the timed one alone)
else the_bundle || bad=1; fi
echo "SECONDS: $(printf %.0f $((EPOCHREALTIME - began))) in all; the steps, side by side: $(grep "$(printf '\tstep ')" "$T/took" | sort -rn | awk -F'\t' '{sub(/^step c_/, "", $2); printf "%s%s %s", (NR > 1 ? ", " : ""), $2, $1}')"
[ $tests = 0 ] || echo "SECONDS, the longest single ones: $(grep -v "$(printf '\tstep ')" "$T/took" | sort -rn | head -25 | awk -F'\t' '{printf "%s%s %s", (NR > 1 ? ", " : ""), $2, $1}')"
[ $tests != 0 ] || echo "(the tests were not run: --bundle-only)"
[ $bad = 0 ] && [ $tests$release = 10 ] && { echo "PASS, BUT NOT A RELEASE: left out were the drawings of the on-screen keyboard and the guide (10 parts) and Smash's help pages: --release"; exit 0; }
[ $bad = 0 ] && [ $tests = 0 ] && { echo "PASS: the bundle"; exit 0; }
[ $bad = 0 ] && [ $tests = 2 ] && { echo "PASS, BUT NOT A RELEASE: every test $RUNS times in a row, without the bundle"; exit 0; }
[ $bad = 0 ] && { echo "PASS: every check"; exit 0; }; echo "FAIL: the app must not be used"; exit 1
