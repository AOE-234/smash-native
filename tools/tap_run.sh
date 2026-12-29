#!/bin/zsh
# tools/tap_run.sh <run> [SWITCH ...]: into the fight, both players standing, then 60 jumps at odd moments (for tools/press_delay.py)
P="${0:A:h:h}"; cd "$P"; R="$P/build/runs"; r=$1; shift
source "$P/tools/run_guard.sh"; trap guard_end EXIT; trap 'exit 130' INT; trap 'exit 143' TERM HUP; guard_lock || exit 1; guard_run "$R/$r"   # cut short: its own game ends too, and no other
rm -f "$R/$r/taps.tsv" "$R/$r/fight.tsv" "$R/$r-presents.tsv"
./tools/native_run.sh $r DM_PRESENT_LOG="$R/$r-presents.tsv" DM_FULLSCREEN=1 DM_FULLSCREEN_ABOVE=1 DM_FIGHT="$R/$r/fight.tsv" "$@" > /dev/null || exit 1; guard_took || exit 1; guard_step sleep 12
guard_step env QUIET=1 ./tools/two_player_match.sh $r to-fight; guard_step sleep 6; ./tools/ctl.sh $r "taps 60 X $R/$r/taps.tsv"; guard_step sleep 78; guard_games
