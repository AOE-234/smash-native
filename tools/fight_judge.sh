#!/bin/zsh
# tools/fight_judge.sh <name> <steps> [SWITCH ...]: is the fight at 120 the fight at 60? Two runs at 60, two at 120, and one at 60 with a single press moved by one step, all from the same dice and with
# one refresh a frame, at once. Passes when the 60s match each other, the 120s match them, at every step, and the moved press is caught.
# Exit code: 0 PASS; 1 FAIL, the fights differ or the moved press was missed; 2 NOT JUDGED, a run crashed or did not get to the last step
P="${0:A:h:h}"; n="$1"; steps="$2"
[ $# -ge 2 ] && [ -n "$n" ] && [[ "$steps" == <1-> ]] || { echo "tools/fight_judge.sh <name> <steps> [SWITCH ...]"; exit 2; }
shift 2; cd "$P" || exit 2
# The one exception to "one game at a time": its runs go side by side, under the one lock it takes (a fight is judged by its steps here, not by the clock)
source tools/run_guard.sh; trap 'guard_end' EXIT; guard_lock || exit 2
# NATIVE=1: the finished program (4K, finished pipelines only) instead of the development one, three runs (one at 60, one at 120, the moved press), as each holds all its pipelines in memory
K="$P/build/judges/fight.keys"; KB="$P/build/judges/fight-broken.keys"; H=${HOSTCOPY:-judge}
[ -s "$K" ] && [ -s "$KB" ] && ! cmp -s "$K" "$KB" || { echo "NOT JUDGED: the two lists of presses in build/judges are missing or the same"; exit 2; }
i=0; runs=(60a 60b 120a 120b bad); pairs=("60a 60b" "60a 120a" "60a 120b"); [ -n "$NATIVE" ] && { runs=(60a 120a bad); pairs=("60a 120a"); }
typeset -A job; invalid=0; bad=0
stop() { trap '' INT TERM HUP; kill $job 2> /dev/null; wait; }; trap 'stop; exit 130' INT; trap 'stop; exit 143' TERM HUP   # each fight_run.sh ends its own game
for r in $runs; do rm -f "build/runs/$n-$r/fight.tsv"; done   # nothing of an earlier judgement is read again
for r in $runs; do m=(); [ -n "$NATIVE" ] && m=(DM_INBETWEEN=0); k="$K"; [[ $r == 120* ]] && m=(DM_INBETWEEN=1); [ $r = bad ] && k="$KB"
  (sleep $((i*2)); exec tools/fight_run.sh "$n-$r" "$k" $steps ${${NATIVE:+HOST=native}:-HOST=$H} DM_VSYNC_FRAMES=1 DM_FIGHT_SEED=7 DM_FIGHT_STAGE=battle_field $m "$@" > "build/judges/$n-$r.out" 2>&1) & pid=$!; job[$r]=$pid; i=$((i+1)); done
for r in $runs; do wait $job[$r] || { echo "$r: $(tail -1 "build/judges/$n-$r.out")"; invalid=1; }; done
look() { python3 tools/same_fight.py "build/runs/$n-$1/fight.tsv" "build/runs/$n-$2/fight.tsv" $steps; }
for p in "${pairs[@]}"; do w=(${=p}); echo "$w[1] against $w[2]:"; look $w; c=$?; [ $c = 1 ] && bad=1; [ $c -gt 1 ] && invalid=1; done
echo "60a against the moved press (must differ):"; look 60a bad; c=$?; [ $c = 0 ] && { echo "the judge missed the moved press"; bad=1; }; [ $c -gt 1 ] && invalid=1   # a run that crashed has not been caught, it has not been played
[ $invalid = 1 ] && { echo "NOT JUDGED"; exit 2; }
[ $bad = 0 ] && echo "PASS" || echo "FAIL"; exit $bad
