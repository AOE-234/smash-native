#!/bin/zsh
# tools/copy_kinds.sh [file]: build/final/copies.tsv, the small texture copies of the game's own files for which macOS needs a program that the launch step does not ask for anyway (tools/gfxlist/textures.py lists them all;
# tools/copy_kinds.m does the launch step's copies, then the game's, and notes which of them macOS asks its compiler for). Checked at the end: with the list added nothing is left.
# The old list is replaced only by a whole one that passed; otherwise it stays as it is and the exit code is 1. [file]: written there instead
P="${0:A:h:h}"; cd "$P" || exit 1; export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer; setopt pipefail
to="${1:-build/final/copies.tsv}"; no() { echo "FAIL: $1; $to is as it was"; exit 1; }
T=$(mktemp -d) || exit 1; trap 'rm -rf "$T"' EXIT
.venv/bin/python tools/gfxlist/textures.py "$T/all.tsv" || no "the game's textures could not be listed"; [ -s "$T/all.tsv" ] || no "the list of the game's textures is empty"
clang -fobjc-arc -w -framework Foundation -framework Metal -o "$T/kinds$$" tools/copy_kinds.m || no "tools/copy_kinds.m does not compile"
"$T/kinds$$" "$T/all.tsv" "$T/copies.tsv" | tail -1 || no "the copies could not be tried"
[ -s "$T/copies.tsv" ] || no "no copy needs a program, which has never been so: the watch on the compiler saw nothing"
cat "$T/copies.tsv" "$T/all.tsv" > "$T/both.tsv"; cp "$T/kinds$$" "$T/again$$"   # under another name, so that macOS has kept nothing for it
"$T/again$$" "$T/both.tsv" "$T/left.tsv" | tail -1 || no "the second try did not run"
[ -s "$T/left.tsv" ] || no "the second try saw nothing at all, not even the list's own copies"
n=$(grep -vxFf "$T/copies.tsv" "$T/left.tsv" | wc -l | tr -d ' '); [ "$n" = 0 ] && [ $(wc -l < "$T/left.tsv") -le $(wc -l < "$T/copies.tsv") ] || no "SOMETHING IS LEFT ($n kinds that are not in the list)"
cp "$T/copies.tsv" "$to.new" && mv -f "$to.new" "$to" || no "it could not be written"
echo "nothing is left; $(wc -l < "$to" | tr -d ' ') copies in $to"
