#!/bin/zsh
# tools/make_app.sh [folder] [name] [bundle id]: puts together the Mac app: Smash.app, the game by itself. Everything it needs is inside; it is signed with the hardened runtime and no exceptions.
# Large files are copy-on-write clones, so the app takes little new room on this disk. Default: build/app/Smash.app
# PROGRAM=<file> CODE=<folder>: another program and the tables of its code (tools/make_sweep.sh, the test app that plays a list of matches)
# FINAL=<folder>: another set of finished graphics than build/final (docs/verify.md, "A new big macOS")
# Never over the app in use: app/ and Desktop/Games are refused, also through a link and from a working copy. tools/install_app.sh puts a finished one there, after the player's yes
# Anything missing, uncopied or wrongly signed ends it with exit code 1 and "NOT FINISHED": then the app must not be used. tools/check_app.sh judges a finished one
P="${0:A:h:h}"; cd "$P" || exit 1
D="${1:-$P/build/app}"; N="${2:-Smash}"; ID="${3:-local.player.smash}"; A="$D/$N.app"; C="$A/Contents"; R="$C/Resources"; B="$P/build/step1"; LIB="$B/shader/cache/b-14a987267e99.img"; L="${${FINAL:-$P/build/final}:a}"; F="$L/pso-full"
export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
no() { echo "$A: NOT FINISHED: $1"; exit 1; }
put() { [ -e "$1" ] || no "missing: $1"; [ -f "$2" ] && cmp -s "$1" "$2" && return; cp -c "$1" "$2.new" && chmod u+rw "$2.new" && mv -f "$2.new" "$2" || no "could not copy $1"; }
# big files are taken as unchanged when size and time agree
putbig() { [ -f "$2" ] && [ "$(stat -f '%z %m' "$1")" = "$(stat -f '%z %m' "$2")" ] && return; cp -cp "$1" "$2.new" && chmod u+rw "$2.new" && mv -f "$2.new" "$2" || no "could not copy $1"; }
# a folder: whole or not at all, so that one cut short is not taken for done the next time
putdir() { [ -d "$2" ] && return; [ -d "$1" ] || no "missing: $1"; rm -rf "$2.new"; cp -Rc "$1" "$2.new" && mv "$2.new" "$2" || no "could not copy $1"; }
# what an earlier build left in one of the app's folders and this one does not have
only() { for f in "$2"/*(.N); do [ -e "$1/${f:t}" ] || { echo "left over from an earlier build, taken out: ${f:t}"; rm -f "$f" || no "could not take out $f"; }; done; }
source "$P/tools/run_guard.sh" || no "tools/run_guard.sh is missing"; main="$P"; [ "${P:h:t}" = build ] && main="${P:h:h}"
w="$(guard_overlap "$A" "$P/app" "$main/app" "$HOME/Desktop/Games" "${GUARD_PLAYER:h}")" && no "$w holds the app in use, and nothing was written. Pack into build/, then tools/install_app.sh"
guard_folder "$A" || exit 1
# Before the app is touched: the program, and the finished pipelines
X="${PROGRAM:-$P/engine/dm/host/gen/01006A800016E000/native}"; T="${CODE:-$P/build/native/code}"; [ -s "$X" ] || no "missing: $X"
if [ "$N" != Smash-Sweep ]; then words="$(strings -a "$X" | grep '^DM_\|DM_FIGHT\|DM_SWEEP')"; echo "$words" | grep -q '^DM_ROOT$' || no "its program could not be read"   # (a word every player has)
  h=$(echo "$words" | grep -cE 'DM_SWEEP_HOOK|DM_FIGHT_(LIST|ACTUAL|FIGHTERS)'); [ "$h" = 0 ] || no "its program holds the sweep's hook ($h places): that belongs in Smash-Sweep.app alone"; fi
arc=("$F"/*.mtl4a(.N)); keys=("$F"/*.keys(.N)); [ $#arc -gt 0 ] || no "there is no finished pipeline in $F (tools/finish_pipelines.py)"
[ $#arc = $#keys ] || no "$#arc archives of pipelines and $#keys lists of what is in them"; for f in $arc; do [ -s "$f" ] && [ -s "${f%.mtl4a}.keys" ] || no "${f:t} or its list is missing or empty"; done
asked=$(awk -F'\t' '$1 == "asked" {print $2}' "$F/finished.tsv"); made=$(awk -F'\t' '$1 == "finished" {print $2}' "$F/finished.tsv"); listed=$(( ($(cat $keys | wc -c) - 16 * $#keys) / 8 ))
[ "${asked:-0}" -gt 0 ] && [ "$asked" = "$made" ] && [ "$listed" = "$made" ] || no "pipelines asked for: ${asked:-?}, finished: ${made:-?}, in the archives' lists: $listed. These have to agree"
commit="$(git -C engine rev-parse --short=12 HEAD)" && [ -n "$commit" ] || no "the engine's commit cannot be read"; git -C engine diff --quiet HEAD -- || commit="$commit+"   # (+: made with changes that are not saved; tools/check_app.sh refuses it)
osmin=$(awk -F'\t' '$1 == "macos" {print $2}' "$F/finished.tsv"); osmin="${osmin:-27.0}"   # (the set of Dec 2026 does not say it: 27.0)
# the shader library without the text its shaders were made from and without the stand-ins (_bp) that nothing in Smash draws with, but for the one of the thick lines (docs/verify.md). Made once from the
# build's own, which stays, into a folder beside the set of finished graphics, which stays too. One that is there is never written over:
# it has to hold the same files as the build's own, by their contents (2 s). After an Xcode update a new library has the same name, and the finished pipelines belong to the one they were made from
S="$L-shaders/${LIB:t}"; [ -s "$LIB" ] || no "missing: $LIB"
lines="$(sed -nE "s/^LINES = '([0-9a-f]{16}_b)'.*/\1/p" "$P/tools/finish_pipelines.py")"; [ -n "$lines" ] || no "tools/finish_pipelines.py does not name the shader of the thick lines (LINES)"
if [ -s "$S" ]; then "$P/.venv/bin/python" "$P/tools/same_shaders.py" "$S" "$LIB" || no "the shader library in $L-shaders is not the one in build/step1. The finished pipelines belong to the one they were made from: nothing was written over (docs/verify.md, section 4)"
else mkdir -p "${S:h}" && "$P/.venv/bin/python" "$P/engine/dm/tools/shader_lib.py" subset "$LIB" "$S" --skip-suffix _bp.metallib --keep "${lines}p.metallib" || no "the small shader library could not be made"; fi
echo "$made pipelines in $#arc archives"
mkdir -p "$C/MacOS" "$R"/{code,game,addons,font,guide,shaders,graphics,Licences} || no "its folders could not be made"
put "$X" "$C/MacOS/$N"; chmod 755 "$C/MacOS/$N" || no "its program cannot be made to run"
for f in "$T"/*(.); do put "$f" "$R/code/${f:t}"; done; only "$T" "$R/code"
putbig "$B/extract/v2031616/RomFS.img" "$R/game/RomFS.img"
for f in RomFS.img.formats RomFS.img.sources; do [ -f "$B/extract/v2031616/$f" ] && put "$B/extract/v2031616/$f" "$R/game/$f"; done
putdir "$B/extract/v2031616/html" "$R/game/html"
for f in "$B"/font/*(.); do put "$f" "$R/font/${f:t}"; done
# the controller guide's pictures (engine/dm/host/ctrl_art_mac.h)
guide=("$P"/assets/guide/*.png(.N)); [ $#guide = 15 ] || no "$#guide of the 15 pictures of the controller guide are in assets/guide"
for f in $guide; do put "$f" "$R/guide/${f:t}"; done; only "$P/assets/guide" "$R/guide"
ditto "$B/aoc" "$R/addons" || no "the add-ons could not be copied"
for f in "$B"/profile/01006A800016E000/*.tsv(.); do put "$f" "$R/shaders/${f:t}"; done
putbig "$S" "$R/shaders/${LIB:t}"
for f in $arc $keys; do putbig "$f" "$R/graphics/${f:t}"; done
for f in "$R"/graphics/*.(mtl4a|keys)(.N); do [ -e "$F/${f:t}" ] || { echo "left over from an earlier build, taken out: ${f:t}"; rm -f "$f" || no "could not take out $f"; }; done
putbig "$F/baked.bin" "$R/graphics/baked.bin"; put "$L/skeletons.bin" "$R/graphics/skeletons.bin"; put "$L/copies.tsv" "$R/graphics/copies.tsv"; put "$L/list-1.tsv" "$R/graphics/pipelines.tsv"; put "$L/host/player.bin" "$R/graphics/player.bin"
putdir "$P/save/from-smash-couch" "$R/progress"
put "$P/app/Smash Step 1.app/Contents/Resources/AppIcon.icns" "$R/AppIcon.icns"
put "$P/engine/LICENSE" "$R/Licences/nxnative (MIT).txt"; put "$P/upstream/OpenSmash-Ultimate/LICENSE" "$R/Licences/OpenSmash-Ultimate (GPL-3.0).txt"; put "$P/upstream/MacNativeGames/LICENSE" "$R/Licences/MacNativeGames (MIT).txt"
cat > "$C/Info.plist" <<X
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
	<key>CFBundleDisplayName</key><string>$N</string>
	<key>CFBundleExecutable</key><string>$N</string>
	<key>CFBundleIconFile</key><string>AppIcon</string>
	<key>CFBundleIdentifier</key><string>$ID</string>
	<key>CFBundleInfoDictionaryVersion</key><string>6.0</string>
	<key>CFBundleName</key><string>$N</string>
	<key>CFBundlePackageType</key><string>APPL</string>
	<key>CFBundleShortVersionString</key><string>13.0.5</string>
	<key>CFBundleVersion</key><string>1</string>
	<key>DMCommit</key><string>$commit</string>
	<key>LSApplicationCategoryType</key><string>public.app-category.games</string>
	<key>LSArchitecturePriority</key><array><string>arm64</string></array>
	<key>LSMinimumSystemVersion</key><string>$osmin</string>
	<key>LSRequiresNativeExecution</key><true/>
	<key>LSSupportsGameMode</key><false/>
	<key>NSBluetoothAlwaysUsageDescription</key><string>Find and connect Xbox, PlayStation, Switch, Switch 2, Joy-Con, 8BitDo and other game controllers over Bluetooth.</string>
	<key>NSHighResolutionCapable</key><true/>
	<key>NSPrincipalClass</key><string>NSApplication</string>
	<key>NSSupportsAutomaticGraphicsSwitching</key><false/>
</dict></plist>
X
plutil -lint "$C/Info.plist" > /dev/null || no "its Info.plist is broken"
printf 'APPL????' > "$C/PkgInfo"
out="$(codesign -f -s - -o runtime --timestamp=none "$A" 2>&1)" || no "it could not be signed: $out"
codesign --verify --strict "$A" || no "its signature is not whole"
sig="$(codesign -dv "$A" 2>&1)" || no "its signature cannot be read"; flags="$(echo "$sig" | grep -oE 'flags=[^ ]+')"; echo "$flags" | grep -qE '[(,]runtime[,)]' || no "it is signed without the hardened runtime ($flags)"
ent="$(codesign -d --entitlements - --xml "$A" 2> /dev/null)" || no "its entitlements cannot be read"; [ -z "$ent" ] || no "it carries entitlements: $ent"
echo "$A: signed and whole, $flags, no entitlements, $(du -sh "$A" | cut -f1)"
