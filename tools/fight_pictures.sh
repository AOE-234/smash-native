#!/bin/zsh
# tools/fight_pictures.sh <run> [SWITCH ...]: pictures of a fight in a row at four places (the same presses in every run), for tools/ghosts.py. Without the display link (DM_PRESENT_LINK=0): with it, repeats use up the pictures asked for. Says nothing about timing. FIGHT_STAGE picks the stage.
P="${0:A:h:h}"; r="$1"; shift; T="$P/tools/ctl.sh"; f="$P/build/runs/$r"
source "$P/tools/run_guard.sh"; trap guard_end EXIT; trap 'exit 130' INT; trap 'exit 143' TERM HUP; guard_lock || exit 1; guard_run "$f"   # cut short: its own game ends too, and no other
[ -e "$f/save" ] && /bin/mv "$f/save" "$f/save-used-$(date +%s)"; rm -f "$f"/shots/*.png(N)
"$P/tools/run_dev.sh" "$r" engine DM_INBETWEEN=1 DM_PRESENT_LINK=0 DM_FIGHT=fight.tsv DM_KEYS=@"$P/build/judges/fight.keys" DM_KEYS_EPOCH=1 DM_VSYNC_FRAMES=1 DM_FIGHT_SEED=7 DM_FIGHT_STAGE=${FIGHT_STAGE:-battle_field} "$@" > /dev/null || exit 1; guard_took || exit 1
guard_step sleep ${BOOT:-20}; guard_step "$P/tools/two_player_match.sh" "$r" to-fight > /dev/null
for n in one two three four; do guard_step "$T" "$r" "shots 40 $n" "wait 4" > /dev/null; done
guard_games > /dev/null || exit 1
bad=0; for n in one two three four; do echo "$r $n:"; "$P/.venv/bin/python" "$P/tools/ghosts.py" "$f/shots" $n || bad=1; done; exit $bad
