#!/bin/zsh
# tools/menu_pictures.sh <run> [SWITCH ...]: every picture shown while menus slide: the way in, player 2 joining, hands moving over the fighters. 60 each in a row, for tools/ghosts.py. Without the display link (DM_PRESENT_LINK=0): with it, repeats use up the pictures asked for. Says nothing about timing.
P="${0:A:h:h}"; r="$1"; shift; T="$P/tools/ctl.sh"; f="$P/build/runs/$r"
source "$P/tools/run_guard.sh"; trap guard_end EXIT; trap 'exit 130' INT; trap 'exit 143' TERM HUP; guard_lock || exit 1; guard_run "$f"   # cut short: its own game ends too, and no other
[ -e "$f/save" ] && /bin/mv "$f/save" "$f/save-used-$(date +%s)"; rm -f "$f"/shots/*.png(N)
"$P/tools/run_dev.sh" "$r" engine DM_INBETWEEN=1 DM_PRESENT_LINK=0 "$@" > /dev/null || exit 1; guard_took || exit 1; guard_step sleep ${BOOT:-20}
guard_step "$T" "$r" A "wait 2.5" A "wait 3.5" A "wait 0.1" "shots 40 smash" "wait 1" A "wait 1.8" A "wait 2.8" "LRight~0.12" "wait 0.6" A "wait 5.5" > /dev/null
(sleep 0.05; "$T" "$r" "P2 A") & guard_step "$T" "$r" "shots 70 join" > /dev/null; "$T" "$r" "wait 1" > /dev/null
(sleep 0.05; "$T" "$r" "LUp~0.85" "wait 0.1" "LLeft~0.6") & guard_step "$T" "$r" "shots 60 hand" > /dev/null; "$T" "$r" "wait 1" > /dev/null
guard_games > /dev/null || exit 1
bad=0; for n in smash join hand; do echo "$r $n:"; "$P/.venv/bin/python" "$P/tools/ghosts.py" "$f/shots" $n || bad=1; done; exit $bad
