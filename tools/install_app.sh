#!/bin/zsh
# tools/install_app.sh install | restore: puts build/app-final (the update of the couch version, 28 Dec 2026) into the two installed apps, or the version that was there back into them: the couch version of that morning (1b62b64a). ONLY AFTER THE REVIEWER'S YES (AGENTS.md). No game is started.
#   install   refuses unless no Smash runs and the candidate is the known one, the backup is the known version before it, and both apps are the same as the backup. Then the files of the list below are put in and both apps are checked; when anything fails, or it is
#             stopped, the backup's files are put back by themselves. Some 1 minute
#   restore   those files of the backup again, also into an app that is damaged or was cut off by a hard kill: its program is the backup's or the candidate's even then. Any other program is refused: a later
#             version would be broken by these files, or sent back by two versions. Some 20 seconds
# FOR THE NEXT RELEASE change these together: NEW, BACK, NEWSUM, OLDSUMS and files (every file that differs; install asks both seals, and Info.plist itself, which no seal lists, and names what is missing in the list). Then rehearse it with --try
# Only those files are replaced, each whole and with its own time, so that macOS need not check the 25 GB again at the next start. Nothing outside the two apps is changed; no progress, no settings.
# A program with the right SHA-1 and a whole signature proves every file of an app: the program's signature holds the sum of the seal, and the seal the sum of each file.
# --try <app> <app> at the end: with two copies instead (the rehearsal). Exit code: 0 done; 1 failed, and the shipped version is back; 2 refused, nothing changed; 3 NOT PUT RIGHT: run restore
# It works from tools/ of the project and of a working copy in its build/
W="${0:A:h:h}"; P="$W"; [ "${W:h:t}" = build ] && [ -d "${W:h:h}/app" ] && P="${W:h:h}"; NEW="$W/build/app-final/Smash.app"; BACK="$P/build/app-backup-2026-12-28-couch/Smash.app"; apps=("$P/app/Smash.app" "$HOME/Desktop/Games/Smash.app")
NEWSUM=791e95060005d2e22fdffa9880c74684df40c16a; OLDSUMS=(1b62b64a9d6026cab46e5a03e43920ac0d7b133e); OLDSUM=""   # OLDSUM: the one the backup is
files=(Contents/MacOS/Smash Contents/Info.plist Contents/_CodeSignature/CodeResources)
what="$1"; [ "$2" = --try ] && [ $# = 4 ] && apps=("${3:A}" "${4:A}") || [ $# = 1 ] || what=""; [[ "$what" == (install|restore) ]] || { echo "tools/install_app.sh install | restore"; exit 2; }
no() { echo "REFUSED, nothing changed: $1"; exit 2; }
child=""; step() { local c; "$@" & child=$!; wait $child; c=$?; child=""; return $c; }   # a long command: a signal is heard at once
whole() { [ "$(shasum "$1/Contents/MacOS/Smash" | cut -c1-40)" = "$2" ] && step codesign --verify --strict "$1"; }   # <app> <SHA-1>
runs() { local l; l="$(ps -Axww -o comm=)"; [ -n "$l" ] || { echo "nobody can say"; return; }; echo "$l" | grep -E '/Smash[^/]*\.app/Contents/MacOS/|/dmhost$'; }
known() { local s; s="$(shasum "$1/Contents/MacOS/Smash" | cut -c1-40)"; [ "$s" = $OLDSUM ] || [ "$s" = $NEWSUM ]; }   # <app>: a version this script was written for? The program holds the seal's sum, so any changed file changes it
differ() { python3 -c 'import plistlib, sys
a, b = (plistlib.load(open(x + "/Contents/_CodeSignature/CodeResources", "rb"))["files2"] for x in sys.argv[1:])
info = [open(x + "/Contents/Info.plist", "rb").read() for x in sys.argv[1:]]
print("Contents/MacOS/Smash", *["Contents/Info.plist"] * (info[0] != info[1]), *("Contents/" + k for k in sorted(a.keys() | b.keys()) if a.get(k) != b.get(k)), "Contents/_CodeSignature/CodeResources", sep="\n")' "$1" "$2"; }   # <app> <app>: the files that differ, by their seals
swap() {   # <from> <to>: first all copies beside their places, then all names at once. A file that has its size and time already stays
  local f; local -a do; for f in $files; do rm -f "$2/$f.new"; [ "$(stat -f '%z %Fm' "$1/$f")" = "$(stat -f '%z %Fm' "$2/$f" 2> /dev/null)" ] || do+=($f); done
  for f in $do; do cp -cp "$1/$f" "$2/$f.new" || return 1; done; for f in $do; do mv -f "$2/$f.new" "$2/$f" || return 1; done
}
back() { local a bad=0; for a in "$@"; do swap "$BACK" "$a" || bad=1; done; for a in "$@"; do whole "$a" $OLDSUM && echo "shipped version is back, whole: $a" || { echo "NOT PUT RIGHT: $a"; bad=1; }; done; return $bad; }
touched=()
finish() { local c=$?; trap '' INT TERM HUP; [ -n "$child" ] && { kill $child; wait $child; } 2> /dev/null
  [ $#touched = 0 ] && exit $c; echo "NOT INSTALLED: the shipped version is put back"; back $touched && exit 1; echo "RUN: $W/tools/install_app.sh restore"; exit 3; }
trap finish EXIT; trap 'exit 130' INT; trap 'exit 143' TERM HUP

r="$(runs)"; [ -z "$r" ] || no "a Smash is open: $r"; [ ! -e "$P/build/GAME-LOCK" ] || no "a test holds build/GAME-LOCK"
for a in $apps; do [ -d "$a/Contents/MacOS" ] && [ ! -L "$a" ] || no "there is no app at $a"; done
OLDSUM="$(shasum "$BACK/Contents/MacOS/Smash" 2> /dev/null | cut -c1-40)"; [ -n "$OLDSUM" ] && (( ${OLDSUMS[(Ie)$OLDSUM]} )) || no "there is no backup of a version this script knows: $BACK (${OLDSUM:-nothing there})"; whole "$BACK" $OLDSUM || no "the backup is not whole: $BACK"
if [ $what = restore ]; then for a in $apps; do known "$a" || no "the program of $a is neither the backup's nor the candidate's: another version, which has its own way back, or damaged itself (then the whole backup has to be copied)"; done; trap '' INT TERM HUP; back $apps && exit 0; exit 3; fi

whole "$NEW" $NEWSUM || no "this is not the candidate, whole: $NEW"
d="$(differ "$BACK" "$NEW")" && d=(${(f)d}) && d=(${d:|files}) && [ $#d = 0 ] || no "files that differ between the two versions are not in this script's list: ${(j:, :)d}"
for a in $apps; do whole "$a" $OLDSUM || no "this is not the version of the backup, whole: $a"; done
r="$(runs)"; [ -z "$r" ] || no "a Smash was opened meanwhile: $r"
for a in $apps; do touched+=("$a"); swap "$NEW" "$a" || { echo "FAILED: the files could not be put into $a"; exit 1; }; done
for a in $apps; do whole "$a" $NEWSUM || { echo "FAILED: not whole: $a"; exit 1; }; step "$W/tools/check_app.sh" --bundle-only "$a" || { echo "FAILED: check_app.sh: $a"; exit 1; }; done
touched=(); echo "INSTALLED in both, checked: $NEWSUM"
