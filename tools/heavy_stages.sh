#!/bin/zsh
# tools/heavy_stages.sh <name> <stage> [<stage> ...]: an eight-player fight of 40 s at 4K on each stage, one after the other; for each: refreshes missed (tools/every_refresh.py) and the graphics time a frame took.
# Exit code: 0 when every stage passed, 1 when one did not (a refresh missed, a picture lost or shown twice, no graphics time, a pipeline missing, the game did not run)
P="${0:A:h:h}"; cd "$P" || exit 1; [ $# -ge 2 ] || { echo "tools/heavy_stages.sh <name> <stage> [<stage> ...]"; exit 2; }; n="$1"; shift; bad=()
source "$P/tools/run_guard.sh"; trap guard_end EXIT; trap 'exit 130' INT; trap 'exit 143' TERM HUP   # cut short: its own game ends too, and no other
guard_lock || exit 1; for s in "$@"; do r="$n-$s"; out="$(./tools/end_runs.sh)" || { echo "$out"; echo "NOT TIMED: another game is running"; exit 1; }; guard_run "build/runs/$r"; L="build/runs/$r-presents.tsv"; for f in "$r"-{presents,frames,pictures}.tsv "$r/fight.tsv"; do [ -e "build/runs/$f" ] && : > "build/runs/$f"; done   # nothing of an earlier run is read again
  ./tools/native_run.sh "$r" DM_FULLSCREEN=1 DM_FULLSCREEN_ABOVE=1 DM_FIGHT_STAGE=$s DM_FIGHT="$P/build/runs/$r/fight.tsv" DM_NVN_TSV="$P/build/runs/$r-frames.tsv" DM_PRESENT_LOG="$P/$L" DM_PICTURE_LOG="$P/build/runs/$r-pictures.tsv" ${=MORE} > /dev/null || { echo "== $s: FAIL, the game did not start"; bad+=($s); continue; }
  guard_took || { echo "== $s: FAIL, the game did not start"; guard_games > /dev/null || exit 1; bad+=($s); continue; }
  guard_step sleep 13; guard_step ./tools/eight_match.sh "$r" to-fight > /dev/null
  guard_step sleep 12; guard_step env ALREADY=1 ./tools/busy_match.sh "$r" "${SECS:-40}"   # (no picture taken at the end, as eight_match.sh does by itself: it holds the game up, and all of the fight is judged)
  [ -s "$L" ] || { echo "== $s: FAIL, THE GAME DID NOT RUN"; bad+=($s); guard_games > /dev/null; continue; }
  ok=1; kill -0 "$(cat "build/runs/$r/pid")" 2> /dev/null || { echo "== $s: the game ended by itself"; ok=0; }
  guard_games > /dev/null || { echo "== $s: FAIL, its game cannot be ended"; exit 1; }; echo "== $s"
  out="$(.venv/bin/python tools/every_refresh.py "$r" fight 2>&1)" || ok=0
  echo "$out" | grep -v handing | awk '/^ .*missed/{if (++m > 6) next} {print} END{if (m > 6) printf "  ... and %d more\n", m - 6}' | cut -c1-170   # the misses may be cut short, never the verdict behind them
  span=($(echo "$out" | sed -nE 's/^the fight, from GO.*: ([0-9.]+) to ([0-9.]+) s.*/\1 \2/p')); [ $#span = 2 ] && .venv/bin/python tools/gpu_time.py "$r" $span || ok=0
  grep -a "is missing from\|DM_FIGHT_STAGE:" "build/runs/$r/host.log" | cut -c1-160 | tail -3; grep -qa "is missing from" "build/runs/$r/host.log" && ok=0
  grep -qaE "GO at frame .*, 8 fighters" "build/runs/$r/host.log" || { echo "== $s: FAIL, did not verify 8 fighters"; ok=0; }
  [ $ok = 1 ] && echo "== $s: PASS" || { echo "== $s: FAIL"; bad+=($s); }
done
[ $#bad = 0 ] && echo "PASS: $# stages" || { echo "FAIL: $#bad of $# stages: $bad"; exit 1; }
