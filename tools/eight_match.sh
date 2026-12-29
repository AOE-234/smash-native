#!/bin/zsh
# tools/eight_match.sh <run> [seconds]: from the title into an eight-player fight (player 1 and seven computer players, picked at random), then player 1 moves about for a while (90 s). No pictures but the last.
# The run must be going already. "to-fight" instead of the seconds: only as far as the fight. DM_FIGHT_STAGE=<name> picks the stage.
P="${0:A:h:h}"; T="$P/tools/ctl.sh"; r="$1"; export QUIET=1
"$T" "$r" A "wait 2.5" A "wait 3.5" A "wait 1.8" A "wait 1.8" A "wait 2.8" "LRight~0.12" "wait 0.6" A "wait 5.5"
"$T" "$r" "LRight~0.9" "wait 0.3" "LDown~0.4" "wait 0.4" "LRight~0.3" "wait 0.3" "LUp~0.17" "wait 0.4" "LRight~0.14" "wait 0.3" "LUp~0.12" "wait 0.4" "LUp~0.12" "wait 0.3" "LRight~0.05" "wait 0.4" "LUp~0.16" "wait 0.3" "LRight~0.08" "wait 0.4" "LRight~0.13" "wait 0.4"
for i in 1 2 3 4 5 6; do "$T" "$r" A "wait 0.6"; done
"$T" "$r" "LDown~0.33" "wait 0.3" "LLeft~0.2" "wait 0.4" A "wait 0.8" "LLeft~0.32" "wait 0.5" A "wait 0.6" "LLeft~0.35" "wait 0.4" A "wait 0.6" "LLeft~0.36" "wait 0.4" A "wait 0.6" "LLeft~0.36" "wait 0.4" A "wait 0.6" "LLeft~0.36" "wait 0.4" A "wait 0.6" "LUp~0.6" "wait 0.5" A "wait 0.8"
QUIET= "$T" "$r" "shot eight-picked"; "$T" "$r" Plus; [ "$2" = to-fight ] && exit; "$T" "$r" "wait 12"
ALREADY=1 "$P/tools/busy_match.sh" "$r" "${2:-90}"; QUIET= "$T" "$r" "shot eight-end"
