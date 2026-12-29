#!/bin/zsh
# tools/two_player_match.sh <run or absolute folder> [to-fight]: from the opening movie into a two-controller 3-stock match, with numbered pictures all along. It ends as the fight begins
T="${0:A:h}/ctl.sh"; r="$1"
"$T" "$r" A "wait 2.5" "shot 02-title" A "wait 3.5" A "wait 1.8" A "wait 1.8" A "wait 2.8" "LRight~0.12" "wait 0.6" A "wait 5.5" "shot 03-select" \
  "P2 A" "wait 2.5" "shot 04-p2-joins" "LUp~0.85" "wait 0.9" "LLeft~0.85" "wait 0.9" "LDown~0.3" "wait 0.5" "LRight~0.4" "wait 0.7" A "wait 0.5" \
  "P2 LUp~0.85" "wait 0.9" "P2 LLeft~0.5" "wait 0.7" "P2 LDown~0.3" "wait 0.5" "P2 A" "wait 1" "shot 05-picked" Plus "wait 9" "shot 06-fight"
