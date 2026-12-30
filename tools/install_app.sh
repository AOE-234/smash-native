#!/bin/zsh
# tools/install_app.sh install | restore: update both copies in place, with an atomic Finder rename in each folder. ONLY AFTER THE REVIEWER'S YES (AGENTS.md). No game is started.
#   install   refuses unless no Smash runs and the candidate is the known one, the backup is the known version before it, and both apps are the same as the backup. Then the files of the list below are put in and both apps are checked; when anything fails, or it is
#             stopped, the backup's files are put back by themselves. Some 1 minute
#   restore   those files of the backup again, also into an app that is damaged or was cut off by a hard kill: its program is the backup's or the candidate's even then. Any other program is refused: a later
#             version would be broken by these files, or sent back by two versions. Some 20 seconds
# FOR THE NEXT RELEASE change these together: NEW, BACK, NEWSUM, OLDSUMS and files (every file that differs; install asks both seals, and Info.plist itself, which no seal lists, and names what is missing in the list). Then rehearse it with --try
# Only those files are replaced, each whole and with its own time, so that macOS need not check the 25 GB again at the next start. Nothing outside the two apps is changed; no progress, no settings.
# A program with the right SHA-1 and a whole signature proves every file of an app: the program's signature holds the sum of the seal, and the seal the sum of each file.
# --try <app> <app> at the end: with two copies instead (the rehearsal). Exit code: 0 done; 1 failed, and the shipped version is back; 2 refused, nothing changed; 3 NOT PUT RIGHT: run restore
# It works from tools/ of the project and of a working copy in its build/
W="${0:A:h:h}"; P="$W"; [ "${W:h:t}" = build ] && [ -d "${W:h:h}/app" ] && P="${W:h:h}"; source "$W/tools/run_guard.sh" || exit 2
NEW="$W/build/app/$SMASH_TITLE.app"; BACK="$P/build/app-backup-before-smooth/$SMASH_TITLE.app"; apps=("$P/app/Smash.app" "$HOME/Desktop/Games/Smash.app")
NEWSUM=3ab494f8fcf900097a2d28131fd6c3ddc6de28ac; OLDSUMS=(fe8131ed11f22b478eb5dd953b728886c9ecb14f); OLDSUM=""   # OLDSUM: the one the backup is
helper="Contents/Helpers/Controller Helper.app"
files=(Contents/MacOS/Smash Contents/Info.plist "$helper" Contents/_CodeSignature/CodeResources)
what="$1"; [ "$2" = --try ] && [ $# = 4 ] && apps=("${3:a}" "${4:a}") || [ $# = 1 ] || what=""; [[ "$what" == (install|restore) ]] || { echo "tools/install_app.sh install | restore"; exit 2; }
no() { echo "REFUSED, nothing changed: $1"; exit 2; }
# The lock is released even by a hard kill. A rehearsal cannot select a live location.
for a in "$apps[@]"; do
  [[ ${a:t} == Smash.app || ${a:t} == "$SMASH_TITLE.app" ]] || no "unexpected app name: $a"
  if [[ $2 == --try ]]; then
    guard_overlap "${a:h}" "$P/app" "$HOME/Desktop/Games" "${GUARD_PLAYER:h}" "$BACK" "$NEW" >/dev/null && no "not a rehearsal folder: ${a:h}"
  fi
done
dirs=("${apps[1]:h}" "${apps[2]:h}")
[[ -d "$dirs[1]" && -d "$dirs[2]" && ! "$dirs[1]" -ef "$dirs[2]" ]] || no "two different installation folders are required"
zmodload zsh/system && : >> "$P/build/install-app.lock" &&
  zsystem flock -t 0 -f installerFD "$P/build/install-app.lock" || no "another installation is in progress"
# Resolve again during recovery. A signal can arrive on either side of rename.
locate() {
  local a found=""
  for a in "$1/Smash.app" "$1/$SMASH_TITLE.app"; do
    [[ ! -L $a ]] || return 1
    [[ -e $a ]] || continue
    [[ -z $found && -d "$a/Contents/MacOS" ]] || return 1
    found="$a"
  done
  [[ -n $found ]] && print -r -- "$found"
}
rename_app() {
  [[ "$1" == "$2" ]] && return 0
  # RENAME_EXCL refuses even an empty directory appearing at the destination.
  python3 -I -c 'import ctypes, os, sys
rename = ctypes.CDLL(None, use_errno=True).renamex_np
if rename(os.fsencode(sys.argv[1]), os.fsencode(sys.argv[2]), 4):
    sys.exit(os.strerror(ctypes.get_errno()))' "$1" "$2"
}
child=""; step() { local c; "$@" & child=$!; wait $child; c=$?; child=""; return $c; }   # a long command: a signal is heard at once
whole() { [ "$(shasum "$1/Contents/MacOS/Smash" | cut -c1-40)" = "$2" ] && step codesign --verify --deep --strict "$1" >/dev/null 2>&1; }   # <app> <SHA-1>
runs() { local l; l="$(ps -Axww -o comm=)"; [ -n "$l" ] || { echo "nobody can say"; return; }; echo "$l" | grep -E '/(Smash[^/]*|Super Smash Bros\. Ultimate)\.app/Contents/MacOS/|/dmhost$'; }
known() { local s; s="$(shasum "$1/Contents/MacOS/Smash" | cut -c1-40)"; [ "$s" = $OLDSUM ] || [ "$s" = $NEWSUM ]; }   # <app>: a version this script was written for? The program holds the seal's sum, so any changed file changes it
differ() { python3 -c 'import plistlib, sys
a, b = (plistlib.load(open(x + "/Contents/_CodeSignature/CodeResources", "rb"))["files2"] for x in sys.argv[1:])
info = [open(x + "/Contents/Info.plist", "rb").read() for x in sys.argv[1:]]
print("Contents/MacOS/Smash", *["Contents/Info.plist"] * (info[0] != info[1]), *("Contents/" + k for k in sorted(a.keys() | b.keys()) if a.get(k) != b.get(k)), "Contents/_CodeSignature/CodeResources", sep="\n")' "$1" "$2"; }   # <app> <app>: the files that differ, by their seals
# The nested bundle is one entry in the seal. On rollback to the
# ad-hoc backup remove only its three known files, including partial copies.
swap() {
  local src="$1" dst="$2" f d
  local -a work copies nested
  nested=(Contents/Info.plist "Contents/MacOS/Controller Helper" Contents/_CodeSignature/CodeResources)
  for d in Contents Contents/Helpers "$helper" "$helper/Contents" "$helper/Contents/MacOS" "$helper/Contents/_CodeSignature"; do
    [[ ! -L "$dst/$d" ]] || return 1
  done
  for f in "$files[@]"; do
    if [[ $f != "$helper" ]]; then work+=("$f"); continue; fi
    if [[ -d "$src/$helper" ]]; then
      mkdir -p "$dst/$helper/Contents"/{MacOS,_CodeSignature} || return 1
      for d in "$nested[@]"; do work+=("$helper/$d"); done
    elif [[ -d "$dst/Contents/Helpers" ]]; then
      for d in "$nested[@]"; do rm -f "$dst/$helper/$d" "$dst/$helper/$d.new" || return 1; done
      for d in "$helper/Contents/MacOS" "$helper/Contents/_CodeSignature" "$helper/Contents" "$helper" Contents/Helpers; do
        if [[ -d "$dst/$d" ]]; then rmdir "$dst/$d" || return 1; fi
      done
    fi
  done
  for f in "$work[@]"; do
    rm -f "$dst/$f.new" || return 1
    cmp -s "$src/$f" "$dst/$f" || copies+=("$f")
  done
  for f in "$copies[@]"; do cp -cp "$src/$f" "$dst/$f.new" || return 1; done
  for f in "$copies[@]"; do mv -f "$dst/$f.new" "$dst/$f" || return 1; done
}
back() {
  local dir a old bad=0
  for dir in "$@"; do
    old="$dir/${BACK:t}"   # the name the app had in that version
    if a="$(locate "$dir")" && known "$a" && swap "$BACK" "$a" && rename_app "$a" "$old" && whole "$old" "$OLDSUM"; then
      echo "shipped version is back, whole: $old"
    else echo "NOT PUT RIGHT: $dir"; bad=1; fi
  done
  return $bad
}
touched=()
finish() { local c=$?; trap '' INT TERM HUP; [ -n "$child" ] && { kill $child; wait $child; } 2> /dev/null
  [ $#touched = 0 ] && exit $c; echo "NOT INSTALLED: the shipped version is put back"; back "$touched[@]" && exit 1; echo "RUN: $W/tools/install_app.sh restore"; exit 3; }
trap finish EXIT; trap 'exit 130' INT; trap 'exit 143' TERM HUP

r="$(runs)"; [ -z "$r" ] || no "a Smash is open: $r"; [ ! -e "$P/build/GAME-LOCK" ] || no "a test holds build/GAME-LOCK"
apps=()
for dir in "$dirs[@]"; do
  a="$(locate "$dir")" || no "expected exactly one app in $dir"
  [[ $what == restore || ${a:t} == ${BACK:t} ]] || no "not under the name of the version before: $a"
  apps+=("$a")
done
OLDSUM="$(shasum "$BACK/Contents/MacOS/Smash" 2> /dev/null | cut -c1-40)"; [ -n "$OLDSUM" ] && (( ${OLDSUMS[(Ie)$OLDSUM]} )) || no "there is no backup of a version this script knows: $BACK (${OLDSUM:-nothing there})"; whole "$BACK" $OLDSUM || no "the backup is not whole: $BACK"
if [ $what = restore ]; then for a in "$apps[@]"; do known "$a" || no "the program of $a is neither the backup's nor the candidate's: another version, which has its own way back, or damaged itself (then the whole backup has to be copied)"; done; r="$(runs)"; [ -z "$r" ] || no "a Smash was opened meanwhile: $r"
  trap '' INT TERM HUP; back "$dirs[@]" && exit 0; exit 3; fi

[ "$(shasum "$NEW/Contents/MacOS/Smash" | cut -c1-40)" = "$NEWSUM" ] &&
  step "$W/tools/check_controller_signature.sh" "$NEW" release || no "this is not the candidate, whole: $NEW"
d="$(differ "$BACK" "$NEW")" && d=(${(f)d}) && d=(${d:|files}) && [ $#d = 0 ] || no "files that differ between the two versions are not in this script's list: ${(j:, :)d}"
for a in "$apps[@]"; do whole "$a" $OLDSUM || no "this is not the version of the backup, whole: $a"; done
r="$(runs)"; [ -z "$r" ] || no "a Smash was opened meanwhile: $r"
for a in "$apps[@]"; do
  touched+=("${a:h}")
  swap "$NEW" "$a" && rename_app "$a" "${a:h}/$SMASH_TITLE.app" || { echo "FAILED: could not update $a"; exit 1; }
done
for dir in "$dirs[@]"; do a="$dir/$SMASH_TITLE.app"; whole "$a" $NEWSUM || { echo "FAILED: not whole: $a"; exit 1; }; step "$W/tools/check_app.sh" --bundle-only "$a" || { echo "FAILED: check_app.sh: $a"; exit 1; }; done
touched=(); echo "INSTALLED in both, checked: $NEWSUM"
