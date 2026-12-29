#!/bin/zsh
# A silent test run of the game from the build folder: offline, on a throwaway copy of the progress, no launcher.
#   tools/run_dev.sh <name> [engine|stock] [SWITCH=value ...]      a program older than the engine's sources is refused (OLD=1 in front plays it)
# Everything the run writes is in build/runs/<name>/ (host.log, save/, shots/); write button presses to build/runs/<name>/ctl (tools/ctl.sh).
P="${0:A:h:h}"
name="$1"; shift; case "$1" in engine|stock) which="$1"; shift;; ""|*=*) which=engine;; *) echo "engine or stock, not $1"; exit 2;; esac
B="$P/build/step1"; R="$P/build/runs/$name"
[ -n "$name" ] && [[ "$name" != (*/*|.|..) ]] || { echo "name a run (no folder: it goes to build/runs/<name>)"; exit 2; }
source "$P/tools/run_guard.sh"; guard_folder "$R" && guard_values "$R" "$@" && guard_free || exit 2
if [ -e "$R/pid" ] && kill -0 "$(cat "$R/pid")" 2>/dev/null; then echo "run $name is still going"; exit 1; fi
mkdir -p "$R/temp" "$R/shots" "$R/album"; : > "$R/ctl"
[ -e "$R/save" ] || cp -Rc "$P/save/from-smash-couch" "$R/save"
host="$P/engine/dm/host/gen/01006A800016E000/dmhost"
[ "$which" = stock ] && host="$B/tools/dmhost"
code="$B/patched_v2031616"; for a in "$@"; do [[ "$a" == CODE=* ]] && code="$P/build/engine/${a#CODE=}"; done   # CODE=patched4k: the game code rewritten for 4K
for a in "$@"; do [[ "$a" == HOST=* ]] && host="$P/build/engine/${a#HOST=}/dmhost"; done   # HOST=judge: a kept copy of the player, so a rebuild does not touch the run
[ "$which" = stock ] || guard_program "$host" || exit 1   # (stock: not built from engine/)
fence=offline; for a in "$@"; do [[ "$a" == FENCE=* ]] && fence="${a#FENCE=}"; done   # FENCE=no_compiler: macOS's graphics compiler out of reach as well
aoc=(); [ -d "$B/aoc" ] && aoc=(DM_AOC_DIR="$B/aoc")
cd "$R" || exit 1
env DM_ROOT="$R" DM_ROMFS="$B/extract/v2031616/RomFS.img" DM_SAVE="$R/save" DM_TEMP="$R/temp" DM_MSL_DIR="$B/shader/cache" DM_FONT_DIR="$B/font" \
  DM_PSO_BUNDLE="$B/pso/mac" DM_NVN_SHMAP="$B/profile/01006A800016E000/shader_map.tsv" DM_LANG=en-US DM_WINDOW=1 DM_AUDIO=1 DM_AUDIO_MUTE=1 DM_LAUNCHER=0 \
  DM_CTL="$R/ctl" DM_ALBUM_DIR="$R/album" "${aoc[@]}" "$@" nohup sandbox-exec -f "$P/tools/$fence.sb" "$host" "$code" > "$R/host.log" 2>&1 &
echo $! > "$R/pid"; echo "started $name ($which), pid $(cat "$R/pid")"
