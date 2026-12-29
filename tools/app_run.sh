#!/bin/zsh
# tools/app_run.sh <app> <folder> [SWITCH=value ...]: opens the finished app the way the Finder does, silently and with its own folder for progress and pictures, so the player's are not touched. The folder must
# not be on the Desktop (macOS asks before an app may read there). Presses: tools/ctl.sh <folder> ... The controller guide stays closed, as nobody is there to close it (DM_NO_GUIDE=0 opens it). Exit code 0 only when the app runs; its pid is in <folder>/pid,
# and in build/runs/.app-runs, where tools/end_runs.sh finds it. Only the copy that this call opened is taken for it: its environment names <folder>, or it has a file open in there. Another copy that comes up
# meanwhile is named and left alone, and the copy the player plays (Desktop/Games) is not opened at all: nothing here could end it again.
[ $# -ge 2 ] && [ -d "$1/Contents/MacOS" ] && [ -n "$2" ] || { echo "tools/app_run.sh <app> <folder> [SWITCH=value ...]"; exit 2; }
source "${0:A:h}/run_guard.sh"
A="${1:A}"; R="${2:a}"; shift 2; [[ "$A" -ef "$GUARD_PLAYER" || "${A:l}" == "${GUARD_PLAYER:l}" ]] && { echo "not the copy the player plays: use the one in app/"; exit 2; }
for s in "$@"; do
  case "$s" in
    DM_ALBUM_DIR=*|DM_ROOT=*|DM_SAVE=*)
      v="${${s#*=}:a}"
      [[ "$v" == "$R" || "$v"/ == "$R"/* ]] || { echo "${s%%=*} of a test run must stay in its own folder ($R), not in $v"; exit 2; } ;;
  esac
done
guard_folder "$R" && guard_values "$R" "$@" && guard_free || exit 2; mkdir -p "$R/shots" "$R/album" || exit 2; : > "$R/ctl"; rm -f "$R/pid"
e=(--env DM_AUDIO_MUTE=1 --env DM_SW2=0 --env DM_ROOT="$R" --env DM_CTL="$R/ctl" --env DM_ALBUM_DIR="$R/album" --env DM_NO_GUIDE=1); for s in "$@"; do e+=(--env "$s"); done
running() { ps -Axo pid=,comm= | while read -r p c; do [[ "$c" == "$A/Contents/MacOS/"* ]] && echo $p; done; }   # by the program itself: a command line may only name it
was=($(running))
new() { for p in $(running); do (( ${was[(Ie)$p]} )) || echo $p; done; }
fresh() { local p w; for p in $(new); do w="$(guard_id $p)"; [ -n "$w" ] && ! guard_player "$w" && guard_owns $p "$R" && { echo "$w"; return 0; }; done; return 1; }   # who the game of this call is, as guard_id prints it
keep() { printf '%s\t%s\n' "$w" "$R" > "$GUARD_APPS/$pid"; echo $pid > "$R/pid"; }
mkdir -p "$GUARD_APPS" || exit 2
late() {   # no copy of ours may run on unseen; one that cannot be ended stays written down
  local others; for i in {1..40}; do w="$(fresh)"; [ -n "$w" ] && { pid="${w%%$'\t'*}"; keep; echo "it came after all, too late (pid $pid)"; guard_stop "$w" && rm -f "$GUARD_APPS/$pid" "$R/pid"; return; }; sleep 0.25; done
  others=($(new)); [ $#others = 0 ] || echo "opened meanwhile, not shown to be this call's, left alone: pid $others"
}
trap 'trap "" INT TERM HUP; late; exit 130' INT TERM HUP
/usr/bin/open -n "$e[@]" "$A" || { echo "macOS did not open it"; exit 1; }
for i in {1..80}; do w="$(fresh)"; [ -n "$w" ] && break; sleep 0.25; done
if [ -n "$w" ]; then
  pid="${w%%$'\t'*}"; sleep 1; guard_is "$w" || { echo "it ended within a second (pid $pid)"; exit 1; }
  keep; echo "opened, pid $pid"; exit 0
fi
echo "it did not start within 20 s"
late
exit 1
