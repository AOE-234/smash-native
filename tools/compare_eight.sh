#!/bin/zsh
# tools/compare_eight.sh <old app> <new app> [stage] [name]: the same eight-player fight at 4K on two builds, one after the other, and their timings side by side (yoshi_story; some 4 minutes, and one more for each start whose picks went wrong). For each: refreshes
# missed (tools/every_refresh.py), double steps and graphics time. Eight people with eight set fighters, no computer players (theirs are random), the same dice and presses, the screen kept awake, and no picture
# from GO to the end. tools/compare_eight.py proves all that from the two logs first: when anything differs it says NOT COMPARABLE and no timing is shown. Everything stays in build/runs/<name>-old and -new.
# Run it alone:   "<prev Pan Fix>/tools/build-lock.zsh" --exclusive --wait 3600 -- ./tools/compare_eight.sh app/Smash.app build/app-final/Smash.app
# Exit code: 0 comparable and both passed; 1 one missed a refresh or stepped twice, or a game ended by itself (then nothing is compared); 3 NOT COMPARABLE; 2 not run (a wrong call, another game, the lock, the app did not start), or its game could not be ended: then its folder is kept and named
P="${0:A:h:h}"; cd "$P" || exit 2; T="$P/tools"; PY="$P/.venv/bin/python"
[ $# -ge 2 ] && [ $# -le 4 ] || { echo "tools/compare_eight.sh <old app> <new app> [stage] [name]"; exit 2; }
typeset -A app; app=(old "${1:A}" new "${2:A}"); stage="${3:-yoshi_story}"; name="${4:-eight-$(date +%m%d-%H%M%S)}"
for w in old new; do [ -d "$app[$w]/Contents/MacOS" ] || { echo "there is no app at $app[$w]"; exit 2; }; [[ "$app[$w]" != */Desktop/Games/* ]] || { echo "not the copy the player plays: use the one in app/"; exit 2; }
  [ -e "build/runs/$name-$w" ] && { echo "build/runs/$name-$w is there already: another name"; exit 2; }; done
# The fighters of players 1 to 8, all different, so that the code the game loads proves each one: the first eight of the top row. From its top left corner a hand goes down to the middle of that row and right to
# the middle of its square. Every player's hand has a shift of its own, the same in all seven runs measured (player 3's and 4's end up the other way round), so each time is measured, not reckoned. 40 points of the
# 4K screen a step, squares of 288 x 162. The app counts a press by the Mac's clock, not in steps, so a press is a step longer or shorter now and then, and rarely two: these times aim at the middles, three steps
# from either side. (Until 26 Dec 2026 player 4 aimed 80 points right of Link's middle, and got Samus that day.) What still goes wrong is seen before the fight, and the game is started again
fighters=(mario donkey samus link samusd yoshi kirby fox); right=(0.115 0.205 0.31 0.345 0.50 0.59 0.69 0.81); down=0.08   # (the same order as tools/eight_picks.txt)
moves=("LRight~0.35" "LLeft~0.35" "X" "A" "B" "LUp+B" "LDown+A" "LRight+A" "LLeft+A" "R" "Y" "LUp+A")

source "$T/run_guard.sh"; keep=0; died=0; R=""
done_() {   # the folder goes only when its game is gone for certain
  local c=$?; guard_end || { echo "its game cannot be ended"; keep=1; [ $c = 0 ] && c=2; }
  [ -n "$R" ] && { if [ $keep = 1 ]; then echo "kept: $R"; else rm -rf "$R"; fi; }; exit $c
}
trap done_ EXIT; trap 'exit 130' INT; trap 'exit 143' TERM HUP   # cut short: its own game ends too, and no other
guard_lock || exit 2   # (tools/live_check.sh, which calls this, holds it already)
out="$("$T/end_runs.sh")" || { echo "$out"; echo "NOT TIMED: another game is running"; exit 2; }
caffeinate -u -t 2; caffeinate -d -i -w $$ & GUARD_STEPS+=($!)
press() { guard_step env QUIET=1 "$T/ctl.sh" "$R" "$@"; }   # (QUIET: "shot" lines take no picture)

for w in old new; do n="$name-$w"; L="$P/build/runs/$n"; mkdir -p "$L/shots" || exit 2; echo "== $w: $app[$w]"
  for try in 1 2 3; do R="$(mktemp -d "${TMPDIR:-/tmp}/smash-$n-XXXXXX")" || exit 2; guard_run "$R"
    "$T/app_run.sh" "$app[$w]" "$R" DM_FULLSCREEN=1 DM_FULLSCREEN_ABOVE=1 DM_VSYNC_FRAMES=1 DM_FIGHT_STAGE=$stage DM_FIGHT_SEED=7 DM_FIGHT="$R/fight.tsv" \
      DM_PRESENT_LOG="$L-presents.tsv" DM_PICTURE_LOG="$L-pictures.tsv" DM_NVN_TSV="$L-frames.tsv" && guard_took || { keep=1; exit 2; }   # (a second start writes these anew)
    guard_step sleep 12; press A "wait 2.5" A "wait 3.5" A "wait 1.8" A "wait 1.8" A "wait 2.8" "LRight~0.12" "wait 0.6" A "wait 5.5"   # to the fighters, as two_player_match.sh
    for p in {2..8}; do press "P$p A" "wait 0.6"; done
    for p in {1..8}; do q=""; [ $p = 1 ] || q="P$p "; press "${q}LUp~1.0" "${q}LLeft~1.2" "wait 0.15" "${q}LDown~$down" "${q}LRight~$right[$p]" "wait 0.15" "${q}A" "wait 0.25"; done
    guard_step "$T/ctl.sh" "$R" "wait 7" "shot eight-picked"   # the last picture: before the fight, once the presses above are through; it shows who was picked
    cp "$R/shots/eight-picked.png" "$L/shots/" && out="$("$PY" "$T/compare_eight.py" --picks "$n")" && { echo "$out"; break; }
    echo "$w, start $try: not the right fighters yet"; echo "$out"; mv "$L/shots/eight-picked.png" "$L/shots/wrong-$try.png"
    kill -0 "$(cat "$R/pid")" 2> /dev/null || { cp "$R/last run.log" "$L/host.log"; echo "FAIL: the $w game ended by itself before its fight (its log: build/runs/$n/host.log)"; exit 1; }
    guard_games > /dev/null || { echo "$w: its game cannot be ended"; keep=1; exit 2; }
    rm -rf "$R"; R=""; [ $try != 3 ] || { echo "NOT COMPARABLE"; echo "(three starts of the $w app, and never the right fighters: build/runs/$n/shots)"; exit 3; }
  done
  guard_free || { echo "NOT TIMED"; exit 2; }; press Plus "wait 12"
  RANDOM=7; for i in {1..60}; do for p in {1..8}; do q=""; [ $p = 1 ] || q="P$p "; echo "$q$moves[RANDOM % 12 + 1]" >> "$R/ctl"; done; guard_step sleep 0.45; (( i % 7 )) || [ "$(other_games | wc -l)" -le 1 ] || { guard_free || { echo "NOT TIMED"; exit 2; }; }; done   # (every three seconds: did the player open his?)
  kill -0 "$(cat "$R/pid")" 2> /dev/null || { echo "$w: the game ended by itself"; died=1; }
  guard_games > /dev/null || { echo "$w: its game cannot be ended"; keep=1; exit 2; }
  mkdir -p "$L" && cp "$R/last run.log" "$L/host.log" && cp "$R/fight.tsv" "$L/" && cp -R "$R/shots" "$L/" || { echo "$w: the run left no log or no fight ($R)"; R=""; exit 2; }
  rm -rf "$R"; R=""; [ $died = 0 ] || { echo "FAIL: the $w game did not live to the end of its fight (its log: build/runs/$n/host.log)"; exit 1; }
  # the first run by itself, before the time is spent on the second
  [ $w = new ] || out="$("$PY" "$T/compare_eight.py" "$n" "$n" "${(j:,:)fighters}")" || { echo "$out"; echo "(the first run alone is not fit for a comparison; the second was not started)"; exit 3; }
done
"$PY" "$T/compare_eight.py" "$name-old" "$name-new" "${(j:,:)fighters}" || exit 3
bad=0
for w in old new; do n="$name-$w"; echo "== $w"; out="$("$PY" "$T/every_refresh.py" "$n" fight 2>&1)" || bad=1; echo "$out" | awk '/^ .*missed/{if (++m > 6) next} {print}' | cut -c1-170
  out2="$("$PY" "$T/double_steps.py" "build/runs/$n/fight.tsv")"; echo "${out2##*/}" | cut -c1-170; [[ "$out2" == *": 0 double steps in "<1->": "* ]] || bad=1
  span=($(echo "$out" | sed -nE 's/^the fight, from GO.*: ([0-9.]+) to ([0-9.]+) s.*/\1 \2/p')); [ $#span = 2 ] && "$PY" "$T/gpu_time.py" "$n" $span || bad=1
done
[ $bad = 0 ] && echo "PASS: both, on the same fight" || echo "FAIL: see above"; exit $bad
