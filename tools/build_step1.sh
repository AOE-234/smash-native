#!/bin/zsh
# tools/build_step1.sh <new work folder> <new app> [more switches]: Step 1, nxnative's Mac app from the player's files, unchanged, with its automatic sharing off and no internet access while it builds.
# IT NEVER WORKS IN build/step1: the borrowed script deletes the finished shader library before it makes a new one, and after an Xcode update it does make a new one, under the same name. To take a finished
# new folder into use: rename build/step1, put the new one in its place, and make new pipelines from it (docs/verify.md, section 4). The old pipelines belong to the old library.
# IT RUNS FROM nxnative/, THE VERSION OF 21 DEC, NOT FROM engine/: a repair of a script in engine/ (shaders, the game's code) does not reach what this makes.
# game/build-input holds instant clones of game/source with the 99 add-ons beside the base game: the script reads one folder, not subfolders.
# The work folder has to be new, empty or one this script made (it leaves a mark in it): the borrowed script clears folders by name.
# Safe to run again with the same work folder: every stage is reused when its inputs are unchanged. Only the app has to be a new one each time. KEYS=<file> in front: other console keys.
P="${0:A:h:h}"; no() { echo "$1"; exit 2; }
[ $# -ge 2 ] && [ -n "$1" ] && [ -n "$2" ] || no "tools/build_step1.sh <new work folder> <new app> [more switches]"
W="${1:A}"; O="${2:A}"; shift 2
source "$P/tools/run_guard.sh" || no "tools/run_guard.sh is missing"; guard_folder "$W" "$O" || exit 2; main="$P"; [ "${P:h:t}" = build ] && main="${P:h:h}"
for a in "$W" "$O"; do S="$(guard_overlap "$a" {"$P","$main"}/build/{step1,final,final-shaders})" && no "$a: $S holds finished work, which would be deleted or mixed. Name a new folder"; done
mark="$W/.made by build_step1.sh"; [ ! -e "$W" ] || { [ -d "$W" ] && { [ -e "$mark" ] || [ -z "$(ls -A "$W")" ]; }; } || no "$W: there is something in it that this script did not make. Name a new folder"
[[ "$O" == *.app && ! -e "$O" ]] || no "$O: name a new app that is not there yet"
for a in "$@"; do case "$a" in -o*|--o*|--w*) no "the work folder and the app are the first two words";; esac; done
KEYS="${KEYS:-$HOME/.switch/prod.keys}"
[ -f "$KEYS" ] || no "the console keys are not where they were: put KEYS=<file> in front"
[ "$(git -C "$P/nxnative" rev-parse --short=9 HEAD 2> /dev/null)" = 4e4d06cd1 ] && git -C "$P/nxnative" diff --quiet HEAD -- || no "nxnative/ is not there, or not the version build/step1 was made with"
cd "$P" || exit 1; mkdir -p "$W" && : > "$mark" || no "$W cannot be written"
export PATH="$P/.venv/bin:/opt/homebrew/bin:/usr/bin:/bin:/usr/sbin:/sbin"
export DM_PREWARM_UPLOAD_URL=
# The last stage compiles the launcher with swiftc, whose macro plugins start in a sandbox of their own and cannot inside another one: PACK=1 runs EVERY stage without the offline sandbox (the script has no
# network code; tools/net_watch.sh lists any connection its processes make while it runs). So run it once without PACK first, in the same folder: then the earlier stages are only looked at again.
[ "$PACK" = 1 ] && wrap=() || wrap=(sandbox-exec -f "$P/tools/offline.sb")
caffeinate -dims "${wrap[@]}" "$P/.venv/bin/python" "$P/nxnative/scripts/build_ipa_from_nsp.py" \
  "$P/game/build-input" -k "$KEYS" --platform mac-app --work-dir "$W" -o "$O" \
  --app-name "Smash Step 1" --progress lines "$@"; r=$?
n=$(ls "$W/aoc" 2> /dev/null | grep -c '\.img$'); [ "$n" = 99 ] || { echo "FAIL: $n of the 99 add-ons are in $W/aoc"; exit 1; }
exit $r
