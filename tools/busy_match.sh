#!/bin/zsh
# tools/busy_match.sh <run> [seconds] [seed]: from the title into a two-player fight, then both players run, jump and hit at random for a while (180 s), no pictures taken. The run must be going already.
[ -n "$1" ] || { echo "tools/busy_match.sh <run> [seconds] [seed]"; exit 2; }; P="${0:A:h:h}"; C="$P/build/runs/$1/ctl"; [[ "$1" == /* ]] && C="$1/ctl"; n="${2:-180}"; RANDOM="${3:-7}"
[ -n "$ALREADY" ] || QUIET=1 "$P/tools/two_player_match.sh" "$1" to-fight
moves=("LRight~0.35" "LLeft~0.35" "X" "A" "B" "LRight~0.15" "LLeft~0.15" "LUp+B" "LDown+A" "LRight+A" "LLeft+A" "X" "R" "LUp+A" "LDown~0.1" "Y")
end=$((SECONDS + n))
while ((SECONDS < end)); do echo "${moves[RANDOM % 16 + 1]}" >> "$C"; echo "P2 ${moves[RANDOM % 16 + 1]}" >> "$C"; sleep 0.45; done
