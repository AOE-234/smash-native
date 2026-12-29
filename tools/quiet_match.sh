#!/bin/zsh
# tools/quiet_match.sh <run>: the same two-player match as two_player_match.sh, but with no pictures taken (taking one holds the game up for a quarter of a second),
# so what reaches the screen can be timed. Prints when the fight starts and when it is over, in seconds after the first picture (needs DM_PRESENT_LOG=build/runs/<run>-presents.tsv).
[ -n "$1" ] || { echo "tools/quiet_match.sh <run>"; exit 2; }; P="${0:A:h:h}"; T="$P/tools/ctl.sh"; r="$1"; L="$P/build/runs/${r:t}-presents.tsv"   # an absolute folder (a packed app): the log still goes to build/runs
now() { awk -F'\t' 'NR==2{a=$7>0?$7:$4} END{printf "%.1f\n", $5-a}' "$L"; }
export QUIET=1
"$P/tools/two_player_match.sh" "$r" to-fight
sleep 4; echo "fight from $(now)"
for i in {1..12}; do "$T" "$r" "P2 LLeft~3.2" "A" "LRight~0.4" "B" "wait 2.6" "A" "LLeft~0.4" "wait 1.2"; done
echo "fight to $(now)"
for i in {1..10}; do "$T" "$r" A "P2 A" "wait 1.6"; done
sleep 2; echo "after to $(now)"; QUIET= "$T" "$r" "shot 09-after"
