#!/bin/zsh
# tools/short_start.sh <app>: one short start of a finished app, some 2 minutes, silent, in a folder of its own: does it come up whole and reach the title screen? ONLY WHEN THE PLAYER IS AWAY; the game is seen on the screen.
#   <app>: one packed under build/, or the copy in app/ (also from a working copy). His own copy in Desktop/Games is refused: the copy in app/ holds the same bytes
# It starts only after 30 minutes without a key, the mouse or the trackpad, with no controller connected (nobody can ask macOS when one was last touched; most turn themselves off sooner), no film or call, no game open, the
# screen not locked, on the charger, and both locks free. It ends at the first key, pointer move, controller (one that connects, or a button) or film: exit code 4, and that says nothing about the app.
# PASS needs all of it: 300 pictures, the title screen by its picture, "83 of 83 files", "0 not there" with nothing missing at a draw, no red line, an end by itself when asked, no crash report. Exit code 0 PASS, 1 FAIL, 2 not started
# --try <app>: with a stand-in instead of the game (its bundle has to be called "toy"): no waiting for quiet, no build lock, a game lock of its own
SELF="${0:A}"; T="${0:A:h}"; W="${T:h}"; P="$W"; [ "${W:h:t}" = build ] && [ -d "${W:h:h}/app" ] && P="${W:h:h}"; zmodload zsh/datetime
source "$T/run_guard.sh" || exit 2; TOP="$W/build/runs/short-start"; H="$TOP/live_helper"; PY="$W/.venv/bin/python"; TITLE="$P/work/evidence-local/step1/02-title.png"; QUIET_FOR=1800
TRY=0; INSIDE=0; [ "$1" = --try ] && { TRY=1; shift; }; [ "$1" = --inside ] && { INSIDE=1; E="$2"; shift 2; }
if [ "$1" = --clean ]; then E="$2"; source "$E/state" && [ -n "$who" ] && guard_stop "$who"; [ -n "$(other_games)" ] || rmdir "$LOCK" 2> /dev/null; echo done > "$E/undo/done"; exit; fi   # (the watcher calls it when this script was cut off without a word)
[ $# = 1 ] && [ -x "$1/Contents/MacOS/Smash" ] || { sed -n 2,8p "$SELF"; exit 2; }; A="${1:A}"
if [ $TRY = 1 ]; then [ "$(plutil -extract CFBundleIdentifier raw "$A/Contents/Info.plist" 2> /dev/null)" = toy ] || { echo "--try takes only a stand-in"; exit 2; }
else [[ "$A" == "$P/build/"* || "$A" == "$P/app/Smash.app" || "$A" == "$P/app/$SMASH_TITLE.app" ]] || { echo "NOT STARTED: only an app under build/, or the copy in app/"; exit 2; }; fi
pads() { hidutil list 2> /dev/null | awk '($4 == 1 && ($5 == 4 || $5 == 5 || $5 == 8)) {print $1, $2}' | sort -u; }
crashes() { ls "$HOME/Library/Logs/DiagnosticReports" | grep -E '^(Smash|Super Smash Bros\. Ultimate).*\.(ips|crash)$' | sort; }
may_start() {
  local n g; local -a no; g="$(guard_free 2>&1)" || no+=("$g"); g="$(other_games)"; [ -z "$g" ] || no+=("a Smash is open: ${g//$'\n'/, }")
  if [ $TRY = 0 ]; then
    n="$("$H" ready 2>&1)" || no+=("$n"); n="$("$H" idle)"; [ "${n:-0}" -ge $QUIET_FOR ] || no+=("the Mac was used ${n:-?} s ago (it takes $QUIET_FOR)")
    g="$("$H" games)"; [ -z "$g" ] || no+=("a game is open: ${g//$'\n'/, }"); g="$(pads)"; [ -z "$g" ] || no+=("a controller is connected (${g//$'\n'/, })"); hidutil list > /dev/null 2>&1 || no+=("nobody can say which controllers are connected")
    pmset -g batt | grep -q "AC Power" || no+=("not on the charger"); [ $INSIDE = 1 ] || [ ! -e "$P/build/GAME-LOCK" ] || no+=("a test holds build/GAME-LOCK"); [ -s "$TITLE" ] || no+=("the picture of the title screen is missing: $TITLE")
  fi
  [ $#no = 0 ] && return 0; echo "${(F)no}"; return 1
}
if [ $INSIDE = 0 ]; then
  mkdir -p "$TOP" || exit 2; [ $TRY = 1 ] || [ "$H" -nt "$T/live_helper.swift" ] || DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer xcrun swiftc -O -o "$H" "$T/live_helper.swift" || exit 2
  no="$(may_start)" || { echo "NOT STARTED:"; echo "$no"; exit 2; }; E="$TOP/$(date +%m%d-%H%M%S)-$$"; mkdir -p "$E/undo" || exit 2
  [ $TRY = 1 ] && exec "$SELF" --try --inside "$E" "$A"
  exec "$HOME/bin/build-lock.zsh" --exclusive --wait 900 -- "$SELF" --inside "$E" "$A"
fi

typeset -a bad; slow=1; [ $TRY = 1 ] && slow=0.1   # (a stand-in needs no time)
 who=""; R=""; began=$EPOCHREALTIME; stage="before the start"; LOCK="$P/build/GAME-LOCK"; [ $TRY = 1 ] && LOCK="$E/GAME-LOCK"; have=0
note() { printf '%s  %s\n' "$(date +%T)" "$*" | tee -a "$E/result.txt"; }
state() { typeset -p who LOCK > "$E/state"; }
finish() {
  local c=$? n; trap '' INT TERM HUP; for n in $GUARD_STEPS; do guard_tree $n; done; GUARD_STEPS=()
  guard_games > "$E/end.txt" 2>&1 || { bad+=("the game could not be ended: $(tail -1 "$E/end.txt")"); }
  grep -q 'ended by force' "$E/end.txt" && bad+=("it did not end by itself within 20 s"); [ -n "$R" ] && cp "$R/last run.log" "$E/game.log" 2> /dev/null
  if [ $have = 1 ] && [ -z "$(other_games)" ]; then rmdir "$LOCK"; elif [ $have = 1 ]; then bad+=("LOCK KEPT ($LOCK), a Smash is still open: $(other_games)"); fi
  if [ $TRY = 0 ] && [ -n "$who" ]; then "$T/end_runs.sh" >> "$E/end.txt" 2>&1 || bad+=("end_runs.sh: $(tail -1 "$E/end.txt")"); fi
  [ -z "$R" ] || sleep $((5 * slow)); n="$(comm -13 "$E/crashes-before" <(crashes) | tr '\n' ' ')"; [ -z "$n" ] || bad+=("a crash report: $n")
  if [ -s "$E/input" ] && [ $#bad = 0 ]; then note "ENDED EARLY ($stage): $(< "$E/input"). Nothing is said about the app"; c=4
  elif [ $c = 2 ] && [ $#bad = 0 ]; then :; elif [ $c != 0 ] && [ $#bad = 0 ]; then note "ENDED EARLY ($stage), exit code $c. Nothing is said about the app"; [ $c = 1 ] && c=5
  else [ -n "$R" ] && [ $c = 0 ] && judge_log; if [ $#bad = 0 ]; then note "PASS: ${A#$P/}, title screen, clean end, $(( ${$(( EPOCHREALTIME - began ))%.*} )) s"; else c=1; for n in $bad; do note "FAIL: $n"; done; fi; fi
  echo done > "$E/undo/done"; [ -z "$R" ] || { if [ $c = 0 ] && [[ "$R" == */smash-short-* ]]; then rm -rf "$R"; else echo "its folder is kept: $R"; fi; }; echo "All of it: $E"; exit $c
}
judge_log() {   # the game's own log, after its end
  local l="$E/game.log" x; [ -s "$l" ] || { bad+=("no log"); return; }
  grep -aq 'prewarm archive bundled with the app: 83 of 83 files' "$l" || bad+=("its log does not say 83 of 83 files")
  x="$(grep -a 'finished pipelines so far' "$l")"; [ -n "$x" ] || bad+=("its log does not count its pipelines"); x="$(echo "$x" | grep -avE 'archives, 0 not there; missing at a draw: 0 .* 0 left out\); 0 compiles refused; .* 0 not there *$')"; [ -z "$x" ] || bad+=("pipelines missing: $(echo "$x" | tail -1 | cut -c1-200)")
  x="$(grep -a '\[RED\]' "$l")"; [ -z "$x" ] || bad+=("$(echo "$x" | wc -l | tr -d ' ') red lines, the first: $(echo "$x" | head -1 | cut -c1-200)"); grep -aq 'graceful exit done' "$l" || bad+=("its log does not end with a clean exit")
}
trap finish EXIT; trap 'exit 130' INT; trap 'exit 143' TERM HUP; crashes > "$E/crashes-before"; state
no="$(may_start)" || { note "NOT STARTED after all: ${no//$'\n'/; }"; exit 2; }
if [ $TRY = 0 ]; then
  LIVE_CLEAN="$SELF" "$H" watch $$ "$E" > "$E/watch.log" 2>&1 &
  for i in {1..30}; do grep -q watching "$E/watch.log" && break; sleep 0.1; done; grep -q watching "$E/watch.log" || { note "NOT STARTED: input cannot be watched"; exit 2; }
fi
mkdir "$LOCK" 2> /dev/null || { note "NOT STARTED: $LOCK is taken"; exit 2; }; have=1; [ $TRY = 1 ] || caffeinate -d -i -u -w $$ &
R="$(mktemp -d "${${TMPDIR:-/tmp}%/}/smash-short-XXXXXX")" || exit 2; echo "$R" > "$E/left"; echo "$R" > "$E/opening"; guard_beside $$ "$E" & beside=$!; [ $TRY = 1 ] && [ -n "$TRY_END" ] && { sleep "$TRY_END"; echo "real input: tried" > "$E/input"; kill -TERM $$; } &

rest() { guard_step sleep "$1"; }
alive() { guard_is "$who" || { bad+=("it ended by itself ($stage)"); exit 1; }; [ $TRY = 1 ] || [ -z "$(pads)" ] || { echo "a controller was connected" > "$E/input"; exit 4; }; }
until_log() { local e=$((EPOCHREALTIME + $2)); until grep -aqE "$1" "$R/last run.log" 2> /dev/null; do alive; (( EPOCHREALTIME < e )) || { bad+=("$3 within $2 s"); exit 1; }; rest 0.5; done; }   # <words> <seconds> <what is missing>
is_title() { "$PY" - "$1" "$TITLE" <<'X'
# the lettering of the title (its middle, which does not move) as in the picture of 21 Dec, and the red band under it
import sys
from PIL import Image
a, b = (Image.open(p).convert("RGB").resize((480, 270), Image.Resampling.BOX) for p in sys.argv[1:])
x, y = ([v for v in i.convert("L").crop((80, 42, 405, 172)).tobytes()] for i in (a, b))
mx, my = sum(x) / len(x), sum(y) / len(y)
top = sum((p - mx) * (q - my) for p, q in zip(x, y)); low = (sum((p - mx) ** 2 for p in x) * sum((q - my) ** 2 for q in y)) ** 0.5
r, g, _ = a.resize((480, 270)).getpixel((100, 214))
print(f"like the title: {top / low if low else 0:.3f}, red band {r}/{g}"); sys.exit(not (low and top / low > 0.9 and r > 180 and g < 70))
X
}
guard_run "$R"; stage="opening it"; "$T/app_run.sh" "$A" "$R" DM_PAD_PRESS_TO_JOIN=1 >> "$E/open.txt" 2>&1; c=$?; guard_took >> "$E/open.txt" 2>&1; g=$?; who="$GUARD_OWN[1]"; state; : > "$E/opening"
[ $c = 0 ] && [ $g = 0 ] || { [ $c = 2 ] && { note "NOT STARTED: $(tail -1 "$E/open.txt")"; exit 2; }; bad+=("it did not open: $(tail -1 "$E/open.txt")"); exit 1; }
stage="its first line"; until_log . 240 "no first line in its log"; note "first line after $(printf %.1f $((EPOCHREALTIME - began))) s (a new copy: macOS checks it first)"
stage="its first pictures"; until_log 'on-screen up to frame 300' 60 "no 300 pictures"
stage="the title screen"; ok=0; for i in 1 2 3 4 5; do alive; echo A >> "$R/ctl"; rest $((3 * slow)); guard_step env -u LOCK_HELD "$T/ctl.sh" "$R" "shot title-$i" >> "$E/open.txt"; [ -s "$R/shots/title-$i.png" ] && cp "$R/shots/title-$i.png" "$E/" && is_title "$E/title-$i.png" >> "$E/open.txt" 2>&1 && { ok=1; break; }; done   # (a press ends the opening movie)
[ $ok = 1 ] || { bad+=("no picture of the title screen in $i tries ($(tail -1 "$E/open.txt"))"); exit 1; }; note "title screen after $(printf %.1f $((EPOCHREALTIME - began))) s: $E/title-$i.png"
stage="standing at the title"; for i in {1..10}; do rest $((2 * slow)); alive; done; exit 0
