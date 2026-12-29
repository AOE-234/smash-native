#!/bin/zsh
# tools/ctl.sh <run> <line> [<line> ...]: send presses to a running test ("A", "LDown~0.2", "P2 A", "wait 1.5"), or "shot name" for a picture in its shots/ folder (waits until it is written; exit code 1 when one did not come).
case "$1" in /*) R="$1";; *) R="${0:A:h:h}/build/runs/$1";; esac; shift   # an absolute folder: a packed app, which may not read the Desktop
bad=0; for l in "$@"; do
  [[ -n "$QUIET" && "$l" == shot\ * ]] && l="wait 0.3"   # QUIET=1: no pictures; taking one holds the game up for a quarter of a second
  case "$l" in
    wait\ *) sleep "${l#wait }";;
    shots\ *) n=${${l#shots }%% *}; nm=${l##* }; echo "shots $n $R/shots/$nm-%03d.png" >> "$R/ctl"; f="$R/shots/$nm-$(printf %03d $n).png"; rm -f "$f"; for i in {1..300}; do [ -s "$f" ] && break; sleep 0.1; done; sleep 0.4; ls "$R/shots/" | grep -c "^$nm-";;
    shot\ *) f="$R/shots/${l#shot }.png"; rm -f "$f"; echo "shot $f" >> "$R/ctl"; for i in {1..60}; do [ -s "$f" ] && break; sleep 0.1; done; sleep 0.15; [ -s "$f" ] && echo "$f" || { echo "no picture: $f"; bad=1; };;
    *) echo "$l" >> "$R/ctl"; sleep 0.35;;
  esac
done; exit $bad
