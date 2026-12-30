# tools/run_guard.sh: loaded by the run scripts and tools/end_runs.sh (source it; it does nothing by itself). Ends test games, and only those that are proved to be one. Who a game is (its pid, the second it
# started, its program) is read once, right after it was started, and kept in this script's own memory; just before every signal the process must still be exactly that one, so a reused pid or a pid file that was
# changed since never leads to another program. The copy the player plays (Desktop/Games, under either name) is refused in any case, whatever a file says.
#   guard_run <folder>      before a game is started: the pid that comes to stand in <folder>/pid is this script's own
#   guard_took              right after the start: reads and keeps who that game is; exit code 1 when there is none, or it cannot be shown to be the one that was started
#   guard_step <command>    a long command or sleep that may be cut short: a signal ends it at once instead of after it
#   guard_games             ends this script's own games; exit code 1 when one is still there, or cannot be shown to be gone. Nothing may be called a success, and no folder deleted, after a 1
#   guard_folder <folder> ... exit code 1, with words, when one of them is, holds or lies in the player's progress, his pictures, Smash Couch's folder, save/ or game/. Asked before the first write into it
#   guard_overlap <path> <other> ...   exit code 0, and the other's name, when the path is, holds or lies in one of them: by the real paths, so links, .. and capitals hide nothing
#   guard_values <folder> <SWITCH=value> ... the same for every path in the switches of a run; <folder>: where a path without a / in front begins
#   guard_free              exit code 1, with words, when the player is at something: a Smash that no test wrote down, another game, a film or a call (any app but the ones below that keeps the screen awake). Asked by
#                           app_run.sh and run_dev.sh before every start, so every test asks it; a long one asks again in between
#   guard_beside <pid> <folder>   runs beside a long live run (with & behind it): sends <pid> TERM, with the reason in <folder>/input, as soon as guard_free refuses or a game says in its log that a button of a
#                           controller was pressed. <folder>/left: the games' folders, one a line; while <folder>/opening is filled only the logs are read, as the new game is not written down yet.
#                           The games have to run with DM_PAD_PRESS_TO_JOIN=1: without it most controllers are players from their connection, and no press is in the log
#   guard_lock              takes build/GAME-LOCK, one game test at a time in the whole project (waits up to 10 minutes; exit code 1 then), or goes on under the lock its caller holds. guard_end gives it back
#   guard_program <program> exit code 1, with words, when the engine's sources are newer than it: an old program says nothing about the engine of now. OLD=1 plays it all the same
# and, in the script itself (an EXIT trap set in a function would belong to the function):   trap guard_end EXIT; trap 'exit 130' INT; trap 'exit 143' TERM HUP
GUARD_P="${${(%):-%x}:A:h:h}"; GUARD_BUILD_RUNS="${GUARD_BUILD_RUNS:-$GUARD_P/build/runs}"; GUARD_APPS="$GUARD_BUILD_RUNS/.app-runs"   # .app-runs/<pid>: written by tools/app_run.sh
SMASH_TITLE="Super Smash Bros. Ultimate"
GUARD_PLAYER="$HOME/Desktop/Games/$SMASH_TITLE.app"
# Read-only and test tools can be pointed at a pre-rename installation too.
smash_bundle() {
  if [[ -e "$1/$SMASH_TITLE.app" || ! -e "$1/Smash.app" ]]; then print -r -- "$1/$SMASH_TITLE.app"
  else print -r -- "$1/Smash.app"; fi
}
guard_personal() {
  local dir a
  for dir in "${GUARD_PLAYER:h}" "$HOME/Desktop/Games"; do
    for a in "$dir/Smash.app" "$dir/$SMASH_TITLE.app"; do
      [[ "${1:l}" == "${a:l}" || "$1" -ef "$a" ]] && return 0
    done
  done
  return 1
}
typeset -ga GUARD_NEW GUARD_OWN GUARD_STEPS   # GUARD_NEW: "<time>:<state of the pid file>:<folder>" of a start whose game is not known yet; GUARD_OWN: the games, as guard_id prints them
guard_id() {   # <pid>: who that is, "pid, start, program" with tabs between; nothing when no such process runs
  local l; [[ "$1" == <2-> ]] || return 1; l="$(LC_ALL=C ps -ww -o lstart= -o comm= -p "$1" 2> /dev/null)"
  [[ "$l" =~ '^ *([A-Z][a-z]+ +[A-Z][a-z]+ +[0-9]+ [0-9:]+ [0-9]+) +(.*[^ ]) *$' ]] || return 1; printf '%s\t%s\t%s\n' "$1" "$match[1]" "$match[2]"
}
guard_is() { [ -n "$1" ] && [ "$(guard_id "${1%%$'\t'*}")" = "$1" ]; }   # <who>: does exactly that one still run?
guard_start() { LC_ALL=C date -j -f '%a %b %d %T %Y' "${${(ps:\t:)1}[2]}" +%s 2> /dev/null; }   # <who>: when it started, in seconds
guard_player() {   # <who>: is it the copy the player plays? By the name it runs under, and by the files of the program itself (a link or a changed name hides nothing)
  local x b; for x in "${1##*$'\t'}" ${(f)"$(lsof -a -p "${1%%$'\t'*}" -d txt -Fn 2> /dev/null)"}; do x="${x/#n\///}"
    b="${x%%/Contents/*}"; [[ "$b" != "$x" ]] && guard_personal "$b" && return 0; done; return 1
}
guard_owns() {   # <pid> <folder>: was it started for that folder? Its environment says so (DM_CTL, DM_ROOT: app_run.sh and run_dev.sh give both), or it works or has a file open in there
  local e f r; e=" $(ps eww -o command= -p "$1" 2> /dev/null) "; f="$(lsof -a -p "$1" -Fn 2> /dev/null)"$'\n'
  for r in "${2:a}" "${2:A}"; do [[ "$e" == *" DM_CTL=$r/ctl "* || "$e" == *" DM_ROOT=$r "* || "$f" == *$'\n'"n$r/"* || "$f" == *$'\n'"n$r"$'\n'* ]] && return 0; done; return 1
}
guard_signal() {   # <who> <signal>: to that game and what it started; refused when it is the player's or no longer the same process
  local c p="${1%%$'\t'*}"; guard_player "$1" && { echo "REFUSED: pid $p is the copy the player plays"; return 1; }
  guard_is "$1" && for c in $(pgrep -P "$p"); do [ "$(ps -o ppid= -p "$c" 2> /dev/null | tr -d ' ')" = "$p" ] && guard_is "$1" && kill "-$2" "$c" 2> /dev/null; done   # (each by its number, looked at once more)
  guard_is "$1" && kill "-$2" "$p" 2> /dev/null
}
guard_state() {   # <who>: 0 = exact process still running, 1 = confirmed gone (or pid reused by another process), 2 = alive but identity lookup failed (fail closed!)
  local p="${1%%$'\t'*}" cur
  [ -n "$1" ] && [[ "$p" == <2-> ]] || return 1
  cur="$(guard_id "$p")"
  if [ -n "$cur" ]; then [ "$cur" = "$1" ] && return 0 || return 1; fi
  kill -0 "$p" 2> /dev/null && return 2
  return 1
}
guard_stop() {   # <who> ...: asks those games to end, waits for up to 20 s (a game writes its progress as it goes), then ends them by force. Exit code 1 when one is still there or cannot be verified gone
  local w i st bad=0; local -a up still
  for w in "$@"; do
    guard_state "$w"; st=$?
    if [ $st = 0 ]; then up+=("$w"); guard_signal "$w" TERM
    elif [ $st = 2 ]; then echo "CANNOT VERIFY GONE: pid ${w%%$'\t'*} (identity lookup failed)"; bad=1; fi
  done
  for i in {1..200} force {1..30}; do
    still=()
    for w in "$up[@]"; do
      guard_state "$w"; st=$?
      if [ $st = 0 ]; then still+=("$w"); [ $i = force ] && guard_signal "$w" KILL && echo "ended by force: pid ${w%%$'\t'*}"
      elif [ $st = 2 ]; then still+=("$w"); fi
    done
    [ $#still = 0 ] && break; sleep 0.1
  done
  for w in "$up[@]"; do
    guard_state "$w"; st=$?
    if [ $st = 0 ]; then echo "STILL RUNNING: pid ${w//$'\t'/, }"; bad=1
    elif [ $st = 2 ]; then echo "CANNOT VERIFY GONE: pid ${w%%$'\t'*} (identity lookup failed)"; bad=1
    else echo "ended pid ${w%%$'\t'*}"; fi
  done
  return $bad
}
game_of() {   # <pid file>: who the game is that it names, while it still runs (for tools/end_runs.sh, which did not start it). In the file: the pid, and for an app also its start, its program and its folder, with tabs between
  local p s c r w m; [ -s "$1" ] || return 1; IFS=$'\t' read -r p s c r < "$1"; w="$(guard_id "$p")"; [ -n "$w" ] || return 1
  if [ -n "$s" ]; then [ "$w" = "$p"$'\t'"$s"$'\t'"$c" ] || return 1
  else
    c="${w##*$'\t'}"; [[ "$c" == *dmhost || "$c" == *sandbox-exec || "$c" == */Smash*.app/Contents/MacOS/* || "$c" == *"/$SMASH_TITLE.app/Contents/MacOS/"* ]] || return 1
    s="$(guard_start "$w")"; m="$(/usr/bin/stat -f %m "$1")"; [ -n "$s" ] && [ -n "$m" ] && (( s <= m + 2 && m - s < 60 )) || return 1
    [[ "$c" != *.app/Contents/MacOS/* ]] || guard_owns "$p" "${1:h}" || return 1; fi
  guard_player "$w" && { echo "REFUSED: $1 names pid $p, the copy the player plays" >&2; return 1; }; echo "$w"
}
end_games() {   # <pid file> ...: ends the games they name. Exit code 1 when one is still there
  local f w bad; local -a all; for f in "$@"; do w="$(game_of "$f")"; [ -n "$w" ] && all+=("$w"); done
  guard_stop "${(u)all[@]}"; bad=$?; for f in "$@"; do [[ "$f" == "$GUARD_APPS"/* ]] && [ -z "$(game_of "$f" 2> /dev/null)" ] && rm -f "$f"; done; return $bad
}
other_games() { ps -Axww -o pid=,comm= | while read -r p c; do case "$c" in *"/$SMASH_TITLE.app/Contents/MacOS/"*|*/Smash.app/Contents/MacOS/*|*/Smash-Sweep.app/Contents/MacOS/*|*"/Smash Step 1.app/Contents/MacOS/"*|*/dmhost) echo "$p $c";; esac; done; }
GUARD_AWAKE='caffeinate|Hotbar|powerd|WindowServer|dmhost|Smash|Super Smash Bros\. Ultimate|Smash-Sweep'   # what keeps the screen awake all day, or is a game and asked about by itself
guard_free() {
  local a p c f x mine project="$GUARD_P"; local -a no
  [[ ${project:h:t} == build && -d "${project:h:h}/app" ]] && project="${project:h:h}"
  if [[ -e "$project/build/install-app.lock" ]]; then
    (zmodload zsh/system && zsystem flock -t 0 "$project/build/install-app.lock") 2>/dev/null || no+=("Smash is being installed")
  fi
  other_games | while read -r p c; do mine=0
    for f in "$GUARD_APPS/$p"(N) "$GUARD_BUILD_RUNS"/*/pid(N); do read -r x < "$f" 2> /dev/null; [ "${x%%[^0-9]*}" = "$p" ] && [ -n "$(game_of "$f" 2> /dev/null)" ] && { mine=1; break; }; done
    [ $mine = 1 ] || no+=("a Smash that no test opened (pid $p, ${c%%/Contents/*})"); done
  a="$(ps -Axww -o comm=)"; [ -n "$a" ] || no+=("nobody can say what is open"); a="$(echo "$a" | grep -F "$HOME/Desktop/Games/" | grep -Fv -e '/Smash.app/' -e "/$SMASH_TITLE.app/" | head -1)"; [ -z "$a" ] || no+=("a game of the player's (${a##*/})")
  a="$(pgrep -fl 'wine(64)?-preloader|\.exe( |$)' | head -1 | LC_ALL=C cut -c1-80)"; [ -z "$a" ] || no+=("a Windows game ($a)")
  a="$(pmset -g assertions 2> /dev/null)"; [ -n "$a" ] || no+=("nobody can say what keeps the screen awake")
  a="$(echo "$a" | LC_ALL=C sed -nE 's/^ *pid [0-9]+\((.*)\): .* (PreventUserIdleDisplaySleep|NoDisplaySleepAssertion) named: "(.*)".*/\1: \3/p' | LC_ALL=C grep -avE "^($GUARD_AWAKE): " | head -1)"; [ -z "$a" ] || no+=("a film or a call (${a:0:80})")   # (C: macOS cuts long names in the middle of a letter, and sed then says nothing at all)
  [ $#no = 0 ] && return 0; echo "NOT NOW, the player's come first: ${(j:; :)no}"; return 1
}
guard_beside() {
  local d w i=0; while kill -0 "$1" 2> /dev/null; do w=""
    for d in ${(f)"$(cat "$2/left" 2> /dev/null)"}; do grep -aqs "^\[dm\] controller '.*': a button pressed" "$d/last run.log" && w="a button of a controller was pressed"; done
    # (asked twice: a game of the run that ends in this very moment is written down no more)
    [ -n "$w" ] || (( i++ % 3 )) || [ -s "$2/opening" ] || guard_free > /dev/null || { sleep 1; [ -s "$2/opening" ] || w="$(guard_free)" && w=""; }
    [ -z "$w" ] || { [ -s "$2/input" ] || echo "$w" > "$2/input"; kill -TERM "$1"; return 0; }
    sleep 1; done
}
guard_lock() {   # (of a working copy in the project's build/: the project's own lock)
  local i l="$GUARD_P/build/GAME-LOCK"; [ "${GUARD_P:h:t}" = build ] && [ -d "${GUARD_P:h:h}/app" ] && l="${GUARD_P:h}/GAME-LOCK"
  [ -n "$LOCK_HELD" ] && [ "$LOCK_HELD" -ef "$l" ] && return 0
  for i in {1..${LOCK_TRIES:=200}}; do mkdir "$l" 2> /dev/null && { GUARD_LOCK="$l"; export LOCK_HELD="$l"; return 0; }; [ $i = $LOCK_TRIES ] || sleep 3; done; echo "$l was there for 10 minutes: another test has the game, or left it behind"; return 1
}
guard_overlap() {
  local f="${1:A}" o r u w; shift
  for o in "$@"; do r="${o:A}"; [[ "${${f:l}%/}/" == "${r:l}"/* || "${r:l}/" == "${${f:l}%/}"/* ]] && { echo "$o"; return 0; }
    for u in "$f" "$r"; do [ "$u" = "$f" ] && w="$r" || w="$f"; while [[ "$u" == /?* ]]; do [[ "$u" -ef "$w" ]] && { echo "$o"; return 0; }; u="${u:h}"; done; done; done; return 1   # (/System/Volumes/Data/Users is /Users)
}
guard_folder() {
  local p="$GUARD_P" d f; local -a no; no=("$HOME/Library/Application Support/Smash" "$HOME/Library/Application Support/Smash Couch" "$HOME/Pictures/Smash" "$p/save" "$p/game")
  [ "${p:h:t}" = build ] && no+=("${p:h:h}/save" "${p:h:h}/game")   # a working copy in the project's build/
  for f in "$@"; do d="$(guard_overlap "$f" $no)" && { echo "REFUSED, nothing was written: $f is, holds or lies in $d"; return 1; }; done; return 0
}
guard_values() { local r="$1" s v; shift; for s in "$@"; do v="${${s#*=}#@}"; [[ "$s" == *=* && "$v" == */* ]] || continue; [[ "$v" == /* ]] || v="$r/$v"; guard_folder "$v" || return 1; done; return 0; }
guard_program() {
  local e="${GUARD_ENGINE:-${${(%):-%x}:A:h:h}/engine/dm}"; local -a n; [ -n "$OLD" ] && return 0; [ -s "$1" ] || { echo "there is no program at $1"; return 1; }
  n=(${(f)"$(find "$e/host" "$e/gfx" \( -name tests -o -name gen -o -name tools \) -prune -o -type f \( -name '*.[chmS]' -o -name '*.cpp' -o -name '*.hpp' -o -name '*.inc' -o -name '*.metal' \) -newer "$1" -print)"}); [ $#n = 0 ] && return 0
  echo "OLD PROGRAM, not started: $#n of the engine's source files are newer than $1 (${(j:, :)${n[1,4]:t}}). Build it again (tools/make_engine.sh or make_native.sh; HOST=<name> is a copy you keep in build/engine/<name>, make_sweep.sh the sweep's), or OLD=1 to play it as it is"; return 1
}
guard_file() { /usr/bin/stat -f '%i %Fm' "$1" 2> /dev/null || echo none; }
guard_unborn() { local d="${1#*:*:}"; [ ! -s "$d/pid" ] || [ "$(guard_file "$d/pid")" = "${${1#*:}%%:*}" ]; }   # <one of GUARD_NEW>: no pid was written since, so nothing was started
guard_run() { local n; for n in "$GUARD_NEW[@]"; do guard_unborn "$n" && GUARD_NEW=("${(@)GUARD_NEW:#$n}"); done; GUARD_NEW+=("$(date +%s):$(guard_file "$1/pid"):${1:a}"); }
guard_took() {
  local n t d p w c s i bad=0; local -a new; new=("$GUARD_NEW[@]")
  for n in "$new[@]"; do t="${n%%:*}"; d="${n#*:*:}"; guard_unborn "$n" && { bad=1; continue; }
    p="$(< "$d/pid")"; w=""; [[ "$p" == <2-> ]] || { echo "$d/pid holds no pid"; bad=1; continue; }
    for i in {1..50}; do w="$(guard_id "$p")"; c="${w##*$'\t'}"; [[ -z "$w" || "$c" == *dmhost || "$c" == */Smash*.app/Contents/MacOS/* || "$c" == *"/$SMASH_TITLE.app/Contents/MacOS/"* ]] && break; sleep 0.1; done   # (a run of run_dev.sh is env, nohup and sandbox-exec first, under the same pid)
    [ -n "$w" ] || { GUARD_NEW=("${(@)GUARD_NEW:#$n}"); echo "the game of $d is gone already"; bad=1; continue; }
    s="$(guard_start "$w")"
    if ! guard_player "$w" && [ -n "$s" ] && (( s >= t - 1 )) && [[ "$c" == *dmhost || "$c" == */Smash*.app/Contents/MacOS/* || "$c" == *"/$SMASH_TITLE.app/Contents/MacOS/"* ]] && guard_owns "$p" "$d"; then GUARD_OWN+=("$w"); GUARD_NEW=("${(@)GUARD_NEW:#$n}")
    else echo "NOT THIS SCRIPT'S GAME, left alone: pid ${w//$'\t'/, } ($d/pid)"; bad=1; fi
  done; return $bad
}
guard_tree() { local c; for c in $(pgrep -P "$1"); do guard_tree "$c"; done; kill "$1" 2> /dev/null; }
guard_step() { local c; "$@" & GUARD_STEPS+=($!); wait $!; c=$?; GUARD_STEPS[-1]=(); return $c; }
guard_games() {   # (a start that was cut short before guard_took is looked up now)
  local n bad=0; guard_took; for n in "$GUARD_NEW[@]"; do guard_unborn "$n" || bad=1; done
  guard_stop "$GUARD_OWN[@]" || bad=1; [ $bad = 0 ] && { GUARD_NEW=(); GUARD_OWN=(); }; return $bad
}
guard_end() { trap '' INT TERM HUP; local p; for p in $GUARD_STEPS; do guard_tree "$p"; done; GUARD_STEPS=(); guard_games >&2; p=$?; [ -n "$GUARD_LOCK" ] && rmdir "$GUARD_LOCK" 2> /dev/null; GUARD_LOCK=""; return $p; }
