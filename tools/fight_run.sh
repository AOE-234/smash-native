#!/bin/zsh
# tools/fight_run.sh <run> <keys file> <steps> [SWITCH=value ...]: to a two-controller match, then the presses of the keys file, timed in the game's own steps from GO, until <steps> have been
# played. The fight as the game has it goes to fight.tsv (DM_FIGHT), once a step. Exit code: 0 when all the steps were played, 1 when the game did not start, ended by itself or did not get that far, 2 for a wrong call;
# 1 as well when its game could not be ended, however far it came.
P="${0:A:h:h}"; r="$1"; k="$2"; n="$3"
[ $# -ge 3 ] && [ -n "$r" ] && [ -s "$k" ] && [[ "$n" == <1-> ]] || { echo "tools/fight_run.sh <run> <keys file> <steps> [SWITCH=value ...]"; exit 2; }
shift 3; f="$P/build/runs/$r"
[ -e "$f/pid" ] && kill -0 "$(cat "$f/pid")" 2>/dev/null && { echo "run $r is still going"; exit 1; }
source "$P/tools/run_guard.sh"; trap guard_end EXIT; trap 'exit 130' INT; trap 'exit 143' TERM HUP; guard_lock || exit 1; guard_run "$f"   # cut short: its own game ends too, and no other
rm -f "$f/fight.tsv"   # a run that does not start must not be judged by the last one's fight
[ -e "$f/save" ] && /bin/mv "$f/save" "$f/save-used-$(date +%s)"   # every run starts from the same progress
if [ -n "$NATIVE" ]; then go=("$P/tools/native_run.sh" "$r"); else go=("$P/tools/run_dev.sh" "$r" engine); fi   # NATIVE=1: the finished program
$go DM_FIGHT=fight.tsv DM_KEYS=@"$k" DM_KEYS_EPOCH=1 "$@" || { echo "$r did not start"; exit 1; }
guard_took || { echo "$r did not start"; exit 1; }
guard_step sleep ${BOOT:-20}; guard_step "$P/tools/two_player_match.sh" "$r" to-fight > /dev/null
far=0; why="too slow"
for i in {1..200}; do
  at=$(tail -2 "$f/fight.tsv" 2>/dev/null | head -1 | cut -f1); [ "${at:-0}" -gt "$n" ] 2>/dev/null && { far=1; break; }
  kill -0 "$(cat "$f/pid")" 2>/dev/null || { why="the game ended by itself"; break; }; sleep 0.5
done
[ $far = 1 ] && "$P/tools/ctl.sh" "$r" "shot 09-end" "wait 0.5" > /dev/null
guard_games > /dev/null || { echo "$r: NOT DONE, its game cannot be ended (step ${at:-none})"; exit 1; }
[ $far = 1 ] && { echo "$r done at step $at"; exit 0; }
echo "$r did NOT come to step $n (last: ${at:-none}): $why"; exit 1
