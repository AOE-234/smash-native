#!/bin/zsh
# tools/check_macos.sh [app]: before a game night, after macOS was updated: does it still take the app's finished graphics (default: the installed game in Desktop/Games)? Some seconds; no game, no window, nothing is changed.
# Exit code: 0 yes; 1 no: the game would end as it starts, so do not open it (docs/verify.md, "A new big macOS"); 2 it could not be looked at, which says nothing about the app
P="${0:A:h:h}"; source "$P/tools/run_guard.sh" || exit 2
A="${${1:-$(smash_bundle "$HOME/Desktop/Games")}:a}"; D="$A/Contents/Resources/graphics"; H="$P/engine/dm"; export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
[ -d "$D" ] || { echo "there is no app at $A"; exit 2; }; T="$(mktemp -d "${TMPDIR:-/tmp}/check_macos.XXXXXX")" || exit 2; trap 'rm -rf "$T"' EXIT
clang -O1 -w -fobjc-arc -DDM_EMBED=1 -I"$H/gfx/nvn" -I"$H/host/gen/msl-macosx" -o "$T/look" "$P/tools/check_macos.m" "$H/gfx/nvn/host_msl.m" -framework Foundation -framework Metal || { echo "the small program does not compile"; exit 2; }
echo "macOS $(sw_vers -productVersion) ($(sw_vers -buildVersion)), $A"; "$T/look" "$D"; c=$?
case $c in 0) echo "PASS: macOS takes the app's graphics, and keeps a thread's slots where the game's code looks for them"; exit 0;; 1) ;; 3) echo "FAIL: the game's code has to be made again for this macOS (docs/verify.md, section 3), not its graphics. Do not start this Smash"; exit 1;; *) echo "NOT LOOKED AT (see above): this says nothing about the app"; exit 2;; esac; echo "FAIL: macOS no longer takes them. Do not start this Smash; it has to be rebuilt for this macOS"; exit 1
