#!/bin/zsh
# tools/live_check.sh [--dry] [--only <letters>]: the live check of build/app-small with nobody at the Mac, some 20 minutes. It has the screen for itself, so it only starts when no key, mouse or trackpad was
# touched for 10 minutes, no game is open and nobody holds build/GAME-LOCK; the exclusive build lock it takes itself. The first real input ends it: its own games, the sound output and the locks are put right.
#   e  the first start of a changed app: the shipped one as it is, once more, and with the new program and shader library put in (copies in build/scan-test)
#   a  a fight: out of full screen and back, minimized 20 times and back through the Dock, Command-Q
#   b  the sound output switched and back while the menu's music plays: the only part that is heard, for 5 minutes at the very most. Only when the other output stands at half its volume or less
#   c  eight players, the shipped app against this one (tools/compare_eight.sh). By itself, with every guard: --only c, some 6 minutes
#      ONLY WHEN THE PLAYER IS AWAY, also from the TV: during c a controller's button or a film ends nothing (key, mouse and trackpad do). In e, a and b they end it within seconds (guard_beside)
# Not in here, as it cannot be shown to be safe: the message of a macOS that refuses the graphics (leaving the app from it never ran with a window: a crash cannot be ruled out); Control with an arrow (it goes to
# the whole Mac, and another app may come to the front in the moment between the look and the key); a sample of the pause at the start (macOS may ask for a password before it lets one into a hardened program)
# --dry: nothing on the screen, no sound, no game: every question and every judge is tried. --dry --try input | signal | kill: how it puts things right, with a stand-in for the game
# It needs a program around it that may use Accessibility (T3 Code may): it asks for nothing and does not start when that is missing. To stop it by hand: kill -TERM <the pid it names>.
# Everything it saw: build/runs/live-26dec/<time>/, first RESULTS.txt. It deletes nothing: the folders of its games and build/scan-test are named at the end.
# Exit code: 0 all passed; 1 something failed; 2 not started; 3 nothing failed, but something was not checked; 4 ended by real input, a button of a controller, a film, a call or a game of his; 130, 143 ended by a signal
SELF="${0:A}"; W="${0:A:h:h}"; cd "$W" || exit 2; T="$W/tools"; MAIN="$W"; [ "${W:h:t}" = build ] && [ -d "${W:h:h}/app" ] && MAIN="${W:h:h}"; PY="$W/.venv/bin/python"; zmodload zsh/datetime
BUILDLOCK="${MAIN:h}/prev Pan Fix/tools/build-lock.zsh"; SHIPPED=81436e6de855560b00a06eaa66fcd37e42247749
# LIVE_ROOT: only a Smash in there is ever opened, pressed or ended. In a working copy (build/<name>) all of it, with its clone of the app of 24 Dec; in the project itself only build/, never app/Smash.app, and
# the app of 24 Dec is a clone of the backup
NEW="$W/build/app-small/Smash.app"; if [ "$MAIN" = "$W" ]; then export LIVE_ROOT="$W/build"; OLD="$W/build/live-old/Smash.app"; else export LIVE_ROOT="$W"; OLD="$W/app/Smash.app"; fi
IDLE=600; TOP="$W/build/runs/live-26dec"; H="$TOP/live_helper"
source "$T/run_guard.sh"; setopt no_monitor

# ---- putting right. What has to be undone stands in a file of <run>/undo, so that another process can do it when this one was cut off. An empty file: done
helper() { "$H" "$@"; }
note() { printf '%s  %s\n' "$(date +%T)" "$*" | tee -a "$E/log.txt"; }
warn() { note "$*"; echo "$*" >> "$E/RESULTS.txt"; }
ident() { local l; l="$(LC_ALL=C ps -o stat=,lstart= -p "$1" 2> /dev/null)"; [ -n "$l" ] && [[ "$l" != Z* ]] && printf '%s\t%s\n' "$1" "${(j: :)${=l}[2,-1]}"; }   # <pid>: the number and when it started, which no other process shares
same() { [ -n "$1" ] && [ "$(ident "${1%%$'\t'*}")" = "$1" ]; }   # <what ident said>: does that very process still run?
mine() {   # [app]: every Smash of this copy, or of that app. Only tests open those, and none was open when this began. When nobody can say: 0, which is no game but keeps the locks
  local all p c; all="$(ps -Axww -o pid=,comm=)"; [ -n "$all" ] || { echo 0; return; }; echo "$all" | while read -r p c; do [[ "$c" == "${1:-$LIVE_ROOT/}"*.app/Contents/MacOS/Smash || ( -n "$1" && "$c" == "$1/Contents/MacOS/Smash" ) ]] && echo $p; done
}
end_game() {   # <who>: 5 s to end by itself, then by force (the build lock leaves 10 s in all)
  local i; guard_is "$1" || return 0; guard_signal "$1" TERM; for i in {1..50}; do guard_is "$1" || return 0; sleep 0.1; done
  guard_signal "$1" KILL; for i in {1..20}; do guard_is "$1" || { note "ended by force: ${1%%$'\t'*}"; return 0; }; sleep 0.1; done; note "STILL RUNNING: pid ${1%%$'\t'*}"; return 1
}
sweep() { local p w bad=0; for p in $(mine); do w="$(guard_id $p)"; [ -z "$w" ] || end_game "$w" || bad=1; done; return $bad; }
release() {   # the locks go only when no game of this copy runs
  local f d n; n="$(mine)"; [ -z "$n" ] || { warn "LOCKS KEPT: a game of this check still runs (pid ${n//$'\n'/, }). End it, then: rmdir $(cat "$E/undo/lock" "$E/undo/lock2" 2> /dev/null | sed 's/.*/"&"/' | tr '\n' ' ')"; return 1; }
  for f in lock lock2; do [ -s "$E/undo/$f" ] || continue; d="$(< "$E/undo/$f")"; [ ! -d "$d" ] || rmdir "$d" || { warn "LOCK KEPT: $d"; return 1; }; : > "$E/undo/$f"; done
}
put_right() {
  trap '' INT TERM HUP; local u="$E/undo" w p i bad=0 late=0
  if [ -s "$u/sound" ]; then helper sound set "$(cut -f1 "$u/sound")" && { note "sound output back: $(cut -f2 "$u/sound")"; : > "$u/sound"; } || { warn "THE SOUND OUTPUT COULD NOT BE PUT BACK: $(cut -f2 "$u/sound")"; bad=1; }; fi
  if [ -s "$u/compare" ]; then w="$(< "$u/compare")"; p="${w%%$'\t'*}"   # it ends its own game, which takes it up to 35 s
    if same "$w"; then kill -TERM "$p"; for i in {1..450}; do same "$w" || break; sleep 0.1; done; same "$w" && { guard_tree "$p"; sleep 1; same "$w" && kill -KILL "$p"; late=30; }
    else late=30; fi; : > "$u/compare"; fi   # (cut off: a game it had just asked for may still come)
  if [ -s "$u/standin" ]; then end_game "$(< "$u/standin")" && : > "$u/standin" || bad=1; fi
  sweep || late=60; [ -n "$(mine)" ] || : > "$u/loud"
  [ -s "$u/opening" ] && { late=300; : > "$u/opening"; }   # asked for, and not there yet: macOS may still be checking the app
  # somebody has to end what still comes: another process waits for it, and keeps the locks until then
  if [ $late != 0 ]; then /usr/bin/perl -MPOSIX -e 'fork && exit; POSIX::setsid(); exec @ARGV' "$SELF" --late "$E" $late > /dev/null 2>&1 < /dev/null; note "a game may still come or be there: it is waited for and ended, for up to $late s, and the locks are kept until then"; else release || bad=1; fi
  return $bad
}
if [ "$1" = --clean ] || [ "$1" = --late ]; then E="$2"; [ -d "$E/undo" ] || exit 2
  if [ "$1" = --clean ]; then warn "it was cut off: its clean-up is made from outside"; put_right; exit; fi
  came=0; for i in {1..$((${3:-300} * 2))}; do if [ -n "$(mine)" ]; then came=1; sweep; elif [ $came = 1 ]; then note "it came, and was ended"; break; fi; sleep 0.5; done
  [ -n "$(mine)" ] || : > "$E/undo/loud"; release; exit
fi

# ---- the call
DRY=0; TRY=""; ONLY=eabc; INSIDE=0; args=("$@")
while [ $# -gt 0 ]; do case "$1" in --dry) DRY=1;; --try) TRY="$2"; shift;; --only) ONLY="$2"; shift;; --inside) INSIDE=1; E="$2"; shift;; *) sed -n 2,15p "$SELF"; exit 2;; esac; shift; done
[[ "$ONLY" =~ '^[eabc]+$' ]] && { [ -z "$TRY" ] || [ $DRY = 1 ]; } || { echo "--only takes letters of e a b c; --try goes with --dry"; exit 2; }
may_start() {   # says why not. Asked before the wait for the build lock, and again after it
  local n g; local -a no locks; n="$(helper ready 2>&1)" || no+=("$n"); n="$(helper idle)"; [ "${n:-0}" -ge $IDLE ] || no+=("the Mac was used ${n:-?} s ago (it takes $IDLE s of quiet)")
  g="$(helper games)"; [ -z "$g" ] || no+=("a game is open: ${g//$'\n'/, }"); g="$(guard_free 2>&1)" || no+=("$g")   # (his Smash, a Windows game, a film or a call)
  locks=("$MAIN/build/GAME-LOCK" "$W/build/GAME-LOCK"); for g in "${(@u)locks}"; do [ -e "$g" ] && no+=("$g is taken"); done
  n=$(df -g "$W" | awk 'END {print $4}'); [ "$n" -ge 100 ] || no+=("only $n GB free"); [ -x "$NEW/Contents/MacOS/Smash" ] || no+=("there is no build/app-small")
  [ "$(shasum "$OLD/Contents/MacOS/Smash" | cut -c1-40)" = $SHIPPED ] || no+=("${OLD#$W/} is not the app of 24 Dec")
  [ $#no = 0 ] && return 0; echo "${(F)no}"; return 1
}
if [ $INSIDE = 0 ]; then
  mkdir -p "$TOP" || exit 2; [ "$H" -nt "$T/live_helper.swift" ] || DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer xcrun swiftc -O -o "$H" "$T/live_helper.swift" || { echo "NOT STARTED: the helper does not build"; exit 2; }
  [ -d "$OLD" ] || [ "$MAIN" != "$W" ] || { mkdir -p "${OLD:h}" && cp -Rcp "$MAIN/build/app-backup-2026-12-26/Smash.app" "${OLD:h}/"; } || { echo "NOT STARTED: no clone of the app of 24 Dec"; exit 2; }
  if [ $DRY = 0 ]; then no="$(may_start)" || { echo "NOT STARTED:"; echo "$no"; exit 2; }; fi
  E="$TOP/$(date +%m%d-%H%M%S)$([ $DRY = 1 ] && echo "-dry${TRY:+-$TRY}")"; mkdir -p "$E/undo" || exit 2
  [ $DRY = 1 ] && exec "$SELF" --inside "$E" "$args[@]"
  exec "$BUILDLOCK" --exclusive --wait 3600 -- "$SELF" --inside "$E" "$args[@]"
fi

# ---- the run
why=""; typeset -A said; order=(); left=(); began=$EPOCHSECONDS
result() { said[$1]="$2"; order+=("$1"); note "$2  $1: $3"; printf '%-12s %s: %s\n' "$2" "$1" "$3" >> "$E/RESULTS.txt"; }
crashes() { ls "$HOME/Library/Logs/DiagnosticReports" 2> /dev/null | grep -iE '^Smash' | sort; }
children() {   # what this script still has running, by zsh's own list of its jobs: one that has ended is not on it, so no number can mean another process
  local s x; for s in $jobstates; do for x in ${(s.:.)s}; do [[ "$x" == <->=running* ]] && [ "${x%%=*}" != "$WATCH" ] && [ "${x%%=*}" != "$COMPARE" ] && echo "${x%%=*}"; done; done
}
finish() {
  local c=$? k n; trap '' INT TERM HUP; children > "$E/undo/children"; for k in $(< "$E/undo/children"); do guard_tree $k; done
  put_right || { c=1; result "clean-up" FAIL "see above and log.txt"; }
  if [ $c != 2 ]; then n="$(comm -13 "$E/crashes-before" <(crashes) | tr '\n' ' ')"; [ -z "$n" ] && result "crash reports" PASS "none from Smash" || result "crash reports" FAIL "$n"; fi
  [ -z "$why" ] || echo "ENDED EARLY: $why. What is not named above was not checked." >> "$E/RESULTS.txt"
  if [ $c = 0 ]; then (( ${${(v)said}[(Ie)NOT CHECKED]} )) && c=3; (( ${${(v)said}[(Ie)FAIL]} )) && c=1; fi
  note "end, exit code $c, $((EPOCHSECONDS - began)) s"; echo done > "$E/undo/done"; echo; cat "$E/RESULTS.txt"; [ $#left = 0 ] || { echo "Left behind, for whoever ran this to look at and delete:"; print -l "  "$^left; } | tee -a "$E/RESULTS.txt"; echo "All of it: $E"; exit $c
}
WATCH=""; COMPARE=""
crashes > "$E/crashes-before"
trap finish EXIT; trap 'why="a signal"; exit 130' INT; trap '[ -s "$E/input" ] && { why="$(< "$E/input")"; exit 4; }; why="a signal"; exit 143' TERM HUP   # (the watcher writes what it saw, then sends TERM: zsh does not hear USR1 before a wait is over)
note "pid $$ (kill -TERM $$ ends it and puts everything right)"
if [ $DRY = 1 ]; then LOCK="$E/GAME-LOCK"; no="$(helper ready 2>&1)" || { why="$no"; exit 2; }; else LOCK="$MAIN/build/GAME-LOCK"; no="$(may_start)" || { why="not started after all: ${no//$'\n'/; }"; exit 2; }; fi
LIVE_CLEAN="$SELF" "$H" watch $$ "$E" > "$E/watch.log" 2>&1 & WATCH=$!   # (only now: "ready" has shown that watching raises no question)
for i in {1..30}; do grep -q watching "$E/watch.log" && break; sleep 0.1; done; grep -q watching "$E/watch.log" || { why="input cannot be watched"; exit 2; }
[ $DRY = 1 ] || [ "$(helper idle)" -ge $IDLE ] || { why="somebody came back just now"; exit 2; }
mkdir "$LOCK" || { why="$LOCK is taken"; exit 2; }; echo "$LOCK" > "$E/undo/lock"; [ $DRY = 1 ] || { caffeinate -d -i -w $$ & guard_beside $$ "$E" & }

slow() { "$@" & wait $!; }   # a long command or a sleep: a signal is heard at once
rest() { slow sleep "$1"; }
within() { local e=$((EPOCHREALTIME + $1)); shift; while ! "$@"; do (( EPOCHREALTIME > e )) && return 1; rest 0.15; done; }   # <seconds> <question>
is() { [[ " $(helper state $pid 2>> "$E/log.txt") " == *" $1 "* ]]; }
back() { local s; s=" $(helper state $pid 2>> "$E/log.txt") "; [[ "$s" == *" front=1 min=0 "*" shown=1 "* ]]; }
gone() { ! guard_is "$who"; }
question() { local o; o="$(helper state $pid 2> /dev/null)"; o="${o##*over=}"; [ -z "$o" ] || echo " (a question of macOS was on the screen: $o)"; }
judge() { "$PY" "$T/live_judge.py" "$@"; }

start() {   # <app> <seconds it may take> [SWITCH=value ...]: opens it, muted, with a folder of its own ($R, @ in a value). $who and $pid: the game; $took: the seconds to its first line
  local A="$1" max=$2 t0 s; local -A v; local -a e; shift 2; [ -z "$(mine)" ] || { why="a Smash of this copy runs already"; exit 1; }; s="$(guard_free 2>&1)" || { why="$s"; exit 4; }   # (a film sent to the Mac touches no key)
  R="$(mktemp -d "${${TMPDIR:-/tmp}%/}/smash-live-XXXXXX")" && mkdir "$R/shots" "$R/album" && : > "$R/ctl" && cp -R "$A/Contents/Resources/progress" "$R/Progress" || { why="no folder for the game"; exit 1; }; echo "$R" >> "$E/left"; left+=("$R"); who=""; pid=""   # (told where its progress is, the app does not copy the one inside it: native_app.m)
  v=(DM_PAD_PRESS_TO_JOIN 1 DM_AUDIO_MUTE 1 DM_SW2 0 DM_NO_GUIDE 1); for s in "$@"; do v[${s%%=*}]="${${s#*=}//@/$R}"; done; v+=(DM_ROOT "$R" DM_SAVE "$R/Progress" DM_CTL "$R/ctl" DM_ALBUM_DIR "$R/album"); for s in ${(k)v}; do e+=(--env "$s=$v[$s]"); done
  echo "$A" | tee "$E/opening" > "$E/undo/opening"; t0=$EPOCHREALTIME; /usr/bin/open -n "$e[@]" "$A" &
  while [ ! -s "$R/last run.log" ]; do rest 0.1; (( EPOCHREALTIME - t0 > max )) || continue
    # one that is there is ended. One that is not may still come, and must not be taken for the game of the next step: then nothing more is started
    note "no first line after $max s"; [ -n "$(mine "$A")" ] && sweep && { : > "$E/undo/opening"; return 1; }; result "a start" FAIL "${A#$W/} did not come within $max s"; why="a game that was asked for may still come, so no other is started"; exit 1; done
  took=$(printf %.1f $((EPOCHREALTIME - t0))); pid=($(mine "$A")); : > "$E/undo/opening"
  [ $#pid = 1 ] && who="$(guard_id "$pid[1]")" && [ -n "$who" ] && guard_owns "$pid[1]" "$R" || { note "it is gone already, or cannot be shown to be the one that was opened (${pid:-none})"; sweep; return 1; }
  pid=$pid[1]; echo $pid > "$R/pid"; mkdir -p "$GUARD_APPS"; printf '%s\t%s\n' "$who" "$R" > "$GUARD_APPS/$pid"; : > "$E/opening"; note "${A#$W/} runs, pid $pid, first line after $took s"
}
over() {   # <name>: the game ends now, if it has not; its log, fight, recordings and pictures are kept
  local c=0 f; end_game "$who" || c=1; mkdir -p "$E/$1"; for f in "$R/last run.log" "$R"/*.tsv(N) "$R/shots"; do cp -R "$f" "$E/$1/"; done; return $c
}
key() {   # <key>: only when the game is in front, by itself or after a press on its icon in the Dock
  within 3 is front=1 || { helper dock $pid 2>> "$E/log.txt"; within 3 is front=1; } || { note "not in front, $1 not sent$(question)"; return 3; }
  helper key $pid "$1" 2>> "$E/log.txt"
}
quit() { key cmd-q && within 12 gone; }

# ---- e
step_e() {
  local n d S="$W/build/scan-test/${E:t}"; local -A t; mkdir -p "$S" && slow cp -Rc "$OLD" "$S/" || { result "e first start" "NOT CHECKED" "the copy could not be made"; return; }; left+=("$S")
  for n in first again swapped; do
    if [ $n = swapped ]; then
      PROGRAM="$NEW/Contents/MacOS/Smash" slow "$T/make_app.sh" "$S" > "$E/e-swap.log" 2>&1 || { result "e first start" FAIL "the new files could not be put in: $(tail -1 "$E/e-swap.log")"; return; }
      n="$(slow diff -rq "$OLD" "$S/Smash.app" -x game -x graphics | sed -E 's/^Files .*Contents\/(.*) and .*/\1/' | tr '\n' ' ')"; note "put in: $n"; echo "$n" > "$E/e-put-in.txt"; n=swapped   # (to be: _CodeSignature/CodeResources, MacOS/Smash, the shader library)
    fi
    start "$S/Smash.app" 240 || { result "e first start" FAIL "$n: it did not start within 240 s"; return; }; t[$n]=$took; rest 8; over "e-$n" || return
  done
  d="the shipped app fresh $t[first] s, again $t[again] s, with the new program and shader library put in $t[swapped] s"
  if (( t[first] < 15 )); then result "e first start" "NOT CHECKED" "macOS made no long check of the fresh copy either, so this says nothing: $d"
  elif (( t[swapped] < 15 )); then result "e first start" PASS "putting in only the changed files saves the wait: $d"
  else result "e first start" FAIL "the wait stays, so the app has to be opened once before the player is told: $d"; fi
}

# ---- a
alive() {   # <what came before>: the fight goes on, there is sound, and a press moves player 1. If not: the words in $dead
  local a b y s0 s1 l; dead=""; printf '%s\t%s\n' "$(helper now)" "$1" >> "$R/times.tsv"
  a=($(judge step "$R/fight.tsv")); s0=$(stat -f %z "$R/sound" 2> /dev/null || echo 0); rest 1.3; b=($(judge step "$R/fight.tsv")); s1=$(stat -f %z "$R/sound" 2> /dev/null || echo 0); l=$(judge loud "$R/sound")
  (( b[1] - a[1] >= 30 )) || dead+="the fight stood still ($a[1] to $b[1]), "; (( s1 - s0 > 120000 )) || dead+="no sound was handed over ($((s1 - s0)) bytes), "; (( l > 20 )) || dead+="silence ($l), "
  side=$([ "$side" = LRight ] && echo LLeft || echo LRight); echo "$side~0.35" >> "$R/ctl"; rest 1.2; y=($(judge step "$R/fight.tsv")); (( ${$((y[2] - b[2]))#-} > 0.5 )) || dead+="a press did not move player 1 ($b[2] to $y[2]), "
  dead="${dead%, }"; [ -z "$dead" ] && return 0; note "after $1: $dead"; return 1
}
picture() { slow "$T/ctl.sh" "$R" "shot $1" >> "$E/log.txt" 2>&1; }
round() {   # <what> <the way out> <what is true then> <the way back>: a good one counts in n; the others stand in bad and unsure. Exit code 1: nothing happened
  ${=2} || { unsure+=("$1: key not sent"); return 0; }; within 4 is $3 || { unsure+=("$1: nothing happened$(question)"); return 1; }
  rest $(( 1 + RANDOM % 20 / 10.0 )); local way=1; ${=4} || way=0
  alive "$1" && { [ $way = 1 ] && n=$((n + 1)) || bad+=("$1: not back by itself"); } || bad+=("$1: $dead"); return 0
}
from_dock() { helper dock $pid 2>> "$E/log.txt" && within 5 back && return 0; note "the Dock did not bring it back$(question): its window is asked directly"; helper unminimize $pid; within 5 back; return 1; }
to_full() { key ctrl-cmd-f && within 6 is full=1 && within 4 back; }
tally() { local s=PASS; (( n < $2 )) && s="NOT CHECKED"; [ $#bad = 0 ] || s=FAIL; result "$1" "$s" "$n of $2 $3${bad:+; wrong: ${(j:; :)bad[1,4]}}${unsure:+; not tried: ${(j:; :)unsure[1,4]}}"; }
step_a() {
  local n i o l till s; local -a bad unsure
  start "$NEW" 240 DM_FIGHT=@/fight.tsv DM_FIGHT_STAGE=yoshi_story DM_FIGHT_SEED=7 DM_AUDIO_DUMP=@/sound DM_PRESENT_LOG=@/presents.tsv || { result "a fight" FAIL "it did not start within 240 s"; return; }; echo "             (first start of build/app-small: $took s)" >> "$E/RESULTS.txt"
  rest 14; QUIET=1 slow "$T/two_player_match.sh" "$R" to-fight > /dev/null; till=$((EPOCHSECONDS + 380)); s=($(judge step "$R/fight.tsv"))
  if (( s[1] < 60 )); then rest 6; s=($(judge step "$R/fight.tsv")); fi
  (( s[1] >= 60 )) || { picture no-fight; over a; result "a fight" "NOT CHECKED" "the presses did not lead to a fight (picture: a/shots)"; return; }
  picture 1-fight; alive "the start of the fight" && result "a fight" PASS "two players at step $s[1], with sound, and presses arrive" || result "a fight" FAIL "$dead"

  n=0; bad=(); unsure=(); within 5 is full=1 || unsure+=("it did not start in full screen")
  for i in {1..5}; do gone && break; (( EPOCHSECONDS < till )) || break; round "Esc $i" "key esc" full=0 to_full; done; tally "a Esc, Control-Command-F" 5 "times out of full screen and back"; picture 2-full-screen
  # macOS minimizes no window in full screen, so out of it first
  n=0; bad=(); unsure=(); is full=0 || { key esc && within 6 is full=0; } || unsure+=("it did not leave full screen")
  for i in {1..20}; do gone && break; (( EPOCHSECONDS < till )) || break; round "Command-M $i" "key cmd-m" min=1 from_dock; done; tally "a Command-M, back through the Dock" 20 "times minimized and back"
  gone || picture 3-minimized; if gone; then result "a Command-Q" FAIL "it ended by itself before"; elif quit; then result "a Command-Q" PASS "it ended"; else result "a Command-Q" FAIL "it did not end within 12 s$(question)"; fi; over a
  l="$E/a/last run.log"; i=$(grep -cE 'did not drain|FATAL' "$l"); [ "$i" = 0 ] && result "a log" PASS "no 'did not drain', no FATAL" || result "a log" FAIL "$i lines with 'did not drain' or FATAL"
  o="$(grep 'taken from the archives' "$l" | tail -1)"   # (the game writes it each time it is minimized, so the last one is of the end of the fight)
  o="${o#*finished pipelines }"; [[ "$o" =~ "[1-9][0-9]* taken from the archives, 0 not there; missing at a draw: 0 .*; 0 compiles refused; the player's own: [0-9]+ taken, 0 not there" ]] && result "a pipelines" PASS "$o" || result "a pipelines" $([ -n "$o" ] && echo FAIL || echo "NOT CHECKED") "${o:-the log has no such line}"
  o="$(judge pictures "$E/a/presents.tsv" "$E/a/times.tsv")" && result "a pictures" PASS "$o" || result "a pictures" FAIL "${o//$'\n'/; }"
}

# ---- b
plays_on() { [[ "$(helper sound where $pid)" == *"$1"* ]]; }
window() {   # <device>: a minute on it, and the recording of that minute
  local from o; within 6 plays_on "${1%%$'\t'*}" || { bad+=("it did not follow to ${1#*$'\t'}"); return; }; from=$(stat -f %z "$R/sound" 2> /dev/null || echo 0); rest 60
  plays_on "${1%%$'\t'*}" || bad+=("after a minute it did not play on ${1#*$'\t'} any more"); o="$(judge played "$R/sound" "$from" 60)" || bad+=("on ${1#*$'\t'}: $o"); note "on ${1#*$'\t'}: $o"
}
quiet_enough() { vol="$(helper sound volume "${other%%$'\t'*}" 2>&1)"; [[ "$vol" == [01].[0-9][0-9] ]] && (( vol <= 0.5 )); }
step_b() {
  local was other o i vol; local -a bad; was="$(helper sound get)"
  other="$(helper sound other)" && quiet_enough || { o="${other:+${other#*$'\t'}: volume $vol, and it takes one of 0.50 at most}"; result "b sound output" "NOT CHECKED" "not opened: ${o:-there is no second plain sound output}"; return; }
  echo $EPOCHSECONDS > "$E/undo/loud"   # (from here the watcher counts: after 4 minutes it ends this, however it hangs)
  start "$NEW" 40 DM_AUDIO_MUTE=0 DM_AUDIO_DUMP=@/sound || { : > "$E/undo/loud"; result "b sound output" "NOT CHECKED" "it did not start within 40 s"; return; }
  rest 13; QUIET=1 slow "$T/ctl.sh" "$R" A "wait 3" A "wait 4"   # to the main menu, whose music goes on
  plays_on "${was%%$'\t'*}" || bad+=("before the switch it did not play on ${was#*$'\t'}")
  if quiet_enough; then echo "$was" > "$E/undo/sound"
    if helper sound set "${other%%$'\t'*}" 2>> "$E/log.txt"; then note "sound output: ${other#*$'\t'}, volume $vol"; window "$other"; else bad+=("macOS did not switch"); fi
    helper sound set "${was%%$'\t'*}" 2>> "$E/log.txt" && { : > "$E/undo/sound"; window "$was"; } || bad+=("NOT SWITCHED BACK YET")
  else bad+=("the volume of the other output was turned up meanwhile"); fi
  quit || note "Command-Q did not end it"; over b && : > "$E/undo/loud"
  [ $#bad = 0 ] && result "b sound output" PASS "the music followed to ${other#*$'\t'} (volume $vol) and back to ${was#*$'\t'}: by macOS's own list of who plays where, and recorded all along; nobody listened" || result "b sound output" FAIL "${(j:; :)bad}"
  o="$(judge busy "$E/b/last run.log")"; i=$?; case $i in 0) result "b sound watcher sleeps" PASS "$o";; 1) result "b sound watcher sleeps" FAIL "$o";; *) result "b sound watcher sleeps" "NOT CHECKED" "$o";; esac
}

# ---- c
step_c() {
  local n="live-${E:t}" w c till A o; local -a f
  for A in "$OLD" "$NEW"; do start "$A" 240 || { result "c eight players" "NOT CHECKED" "${A#$W/} did not start"; return; }; rest 6; over "c-first-${${A:h}:t}" || return; done   # (macOS checks an app once, longer than compare_eight waits)
  [ "$MAIN" = "$W" ] || echo "$W/build/GAME-LOCK" > "$E/undo/lock2"; till=$((EPOCHSECONDS + 900)); echo c > "$E/opening"; LOCK_HELD="$LOCK" "$T/compare_eight.sh" "$OLD" "$NEW" yoshi_story "$n" > "$E/c.txt" 2>&1 & COMPARE=$!; ident $COMPARE > "$E/undo/compare"; w="$(< "$E/undo/compare")"
  while same "$w"; do (( EPOCHSECONDS < till )) || { why="the eight players took longer than 15 minutes"; exit 1; }; rest 1; done
  wait $COMPARE; c=$?; COMPARE=""; : > "$E/opening"; : > "$E/undo/compare"; [ -d "$W/build/GAME-LOCK" ] || : > "$E/undo/lock2"; f=("$W/build/runs/$n"-*(N)); mkdir -p "$E/c"; [ $#f = 0 ] || mv "$f[@]" "$E/c/"
  o="$(awk '/^== (old|new)$/ {w = $2; next} w && /^refreshes without/ {sub(/^[^:]*: /, ""); printf "%s%s: refreshes missed %s", s, (w == "old" ? "SHIPPED" : "THIS ONE"), $0; s = " | "} w && /double steps in/ {match($0, /[0-9]+ double steps/); printf ", %s", substr($0, RSTART, RLENGTH)} w && /^graphics time/ {sub(/^[^:]*: /, ""); printf ", graphics %s", $0}' "$E/c.txt")"; [ -z "$o" ] || result "c in figures" MEASURED "$o"
  case $c in 0) result "c eight players" PASS "$(tail -1 "$E/c.txt")";; 1) result "c eight players" FAIL "$(tail -1 "$E/c.txt") (either app; which one: the figures, and c.txt)";; *) result "c eight players" "NOT CHECKED" "exit code $c: $(grep -E 'NOT|stopped|kept' "$E/c.txt" | tail -1) (c.txt)";; esac
}

# ---- the dry run: what can be tried without the screen, the sound or a game
dry() {
  local no o i Q="$MAIN/build/runs/eight-cand-1224v2-new"; no="$(may_start)" && result "a real run now" PASS "it would start" || result "a real run now" "NOT CHECKED" "it would not start: ${no//$'\n'/; }"
  o="$(helper selftest)" && result "real and own input" PASS "told apart, 6 cases" || result "real and own input" FAIL "$o"
  o="$(helper key $PPID esc 2>&1)"; [[ "$o" == *REFUSED* || "$o" == *"no such app"* ]] && result "keys for another app" PASS "refused" || result "keys for another app" FAIL "$o"
  o="$(helper icons 2>&1)" && result "the Dock can be read" PASS "$o" || result "the Dock can be read" FAIL "$o"
  o="$(helper sound get)"; i="$(helper sound other)" && result "sound outputs" PASS "${o#*$'\t'}, and ${i#*$'\t'} for (b)" || result "sound outputs" "NOT CHECKED" "no second plain one"
  o="$(judge step "$Q/fight.tsv")"; [[ "$o" == <60->\ * ]] && result "judge of the fight" PASS "$o" || result "judge of the fight" FAIL "$o"
  head -c 1920000 /dev/zero | tr '\0' '\7' > "$E/loud.raw"; { cat "$E/loud.raw"; head -c 1920000 /dev/zero; } > "$E/silent-end.raw"; if judge played "$E/loud.raw" 0 10 > /dev/null && ! judge played "$E/loud.raw" 1920000 10 > /dev/null && ! judge played "$E/loud.raw" 960000 10 > /dev/null && ! judge played "$E/silent-end.raw" 1920000 10 > /dev/null; then result "judge of the recording" PASS "takes 10 s of sound, refuses one that stood still, one half as long and a silent one"; else result "judge of the recording" FAIL "it does not tell them apart"; fi
  other="$(helper sound other)"; vol="$(helper sound volume "${other%%$'\t'*}" 2>&1)"; note "volume of ${other#*$'\t'}: $vol"
  printf '137170\tgood\n137300\tafter the end\n' > "$E/times.tsv"; o="$(judge pictures "$Q-presents.tsv" "$E/times.tsv")"; [ $? = 1 ] && [[ "$o" == *"1 of 2 times"* ]] && result "judge of the pictures" PASS "finds the one that did not come back" || result "judge of the pictures" FAIL "$o"
  o="$(judge busy "$MAIN/work/logs/player-session-2026-12-25/last run.log")"; [ $? = 1 ] && result "judge of the sound watcher" PASS "finds the fault of the shipped app in a log of 25 Dec" || result "judge of the sound watcher" FAIL "$o"
  note "a real run would do: ${(j:, :)${(s::)ONLY}}"
}
if [ -n "$TRY" ]; then   # a stand-in for the game, the sound output set to what it is already, the lock: all of it has to be put right
  sleep 300 & sleep 0.3; guard_id $! > "$E/undo/standin"; helper sound get > "$E/undo/sound"; case "$TRY" in input) { sleep 1; echo "real input: tried" > "$E/input"; kill -TERM $$; } &;; signal) { sleep 1; kill -TERM $$; } &;; kill) { sleep 1; kill -KILL $$; } &;; esac; rest 20; why="nothing stopped it"; exit 1
fi
[ $DRY = 1 ] && { dry; exit 0; }
for l in ${(s::)ONLY}; do step_$l; [ -z "$(mine)" ] || sweep || { why="a game could not be ended"; exit 1; }; done
[ "$ONLY" = eabc ] || exit 0   # (what is left out belongs to the whole check)
result "Control-arrow" "NOT CHECKED" "left out: the key goes to the whole Mac, not to the game alone"
result "18 pause at the start" "NOT CHECKED" "left out: nothing shows that macOS lets a sample into a hardened program without asking for a password"
result "d message of a new macOS" "NOT CHECKED" "left out: leaving the app from that message was never run with a window, so a crash cannot be ruled out"
result "H3-3 TV off and on" "NOT CHECKED" "somebody has to be at the TV"
exit 0
