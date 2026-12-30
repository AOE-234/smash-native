#!/bin/zsh
# tools/test_guards.sh [tools folder]: do our scripts keep off the player's things? Everything happens in a made-up project with a made-up home folder; no game, no window, no build, no real key. Some 10 seconds.
# With another folder of scripts (an older version) the same questions are put to that one. Exit code: 0 all passed, 1 anything did not
T="${${1:-${0:A:h}}:A}"; Z="$(mktemp -d "${${TMPDIR:-/tmp}%/}/smash-guards-XXXXXX")" || exit 1; Z="${Z:A}"; trap 'rm -rf "$Z"' EXIT; trap 'exit 130' INT; trap 'exit 143' TERM HUP
bad=0; n=0; ok() { n=$((n + 1)); [ "$1" = 0 ] || { bad=$((bad + 1)); echo "FAILED: $2"; }; }
export HOME="$Z/home" TMPDIR="$Z"; unset PAIR_SIGN_ID GUARD_BUILD_RUNS OLD PACK KEYS FINAL PROGRAM CODE LOCK_HELD   # (zsh takes ~ from HOME)
M="$Z/Project"; P="$M/build/copy"; mkdir -p "$HOME/Library/Application Support/Smash/Progress" "$HOME/Library/Application Support/Smash Couch" "$HOME/Pictures/Smash" "$M"/{save,game} "$P"/{save/from-smash-couch,game,build/runs,app/Toy.app/Contents/MacOS}
cp -R "$T" "$P/tools" && rm -rf "$P/tools/target"; : > "$Z/opened"
# macOS's "open" and the sandbox are stand-ins that only write down that they were called; whether something else is open is asked elsewhere
print -r -- '#!/bin/zsh
echo "$@" >> "'"$Z"'/opened"; exit 1' > "$Z/open"; chmod 755 "$Z/open"; export STUB_OPEN="$Z/open"; sed -i '' -e 's#/usr/bin/open#"$STUB_OPEN"#g' "$P/tools/app_run.sh"; sed -i '' -e 's#nohup sandbox-exec#"$STUB_OPEN"#g' "$P/tools/run_dev.sh"

# "ps", "pmset" and "pgrep" too: they say what is open on this made-up Mac, so that nothing here depends on what the real one is doing
X="$Z/bin"; mkdir "$X"; print -r -- '#!/bin/zsh
for a in "$@"; do [ "$a" = lstart= ] && exec /bin/ps "$@"; done; echo "77 /usr/bin/other"; [[ "$*" == *pid=* ]] && cat "'"$Z"'/ps" || cut -d" " -f2- "'"$Z"'/ps"' > "$X/ps"; print -r -- '#!/bin/zsh
echo "   pid 9(Hotbar): [0x1] 00:09:47 PreventUserIdleDisplaySleep named: \"Stay awake\"  "; echo "   pid 8(caffeinate): [0x1] 00:09:47 PreventUserIdleDisplaySleep named: \"x\"  "; echo "   pid 7(Gemini): [0x1] 00:09:47 PreventUserIdleSystemSleep named: \"x\"  "; cat "'"$Z"'/film"' > "$X/pmset"; print -r -- '#!/bin/zsh
cat "'"$Z"'/wine"' > "$X/pgrep"; chmod 755 "$X"/*
quiet() { : > "$Z/ps"; : > "$Z/film"; : > "$Z/wine"; }; quiet; export PATH="$X:$PATH"

# beside the rest: the sweep stops when the player opens his game, and ends the game it had just asked for; the search for the console keys, with a key invented for it
py="${0:A:h:h}/.venv/bin/python"; "$py" "${0:A:h}/test_sweep.py" "$T" > "$Z/sweep" 2>&1 & sweep=$!; "$py" "${0:A:h}/test_no_keys.py" "$T" > "$Z/keysearch" 2>&1 & keys=$!

# ---- a test run never gets the player's folders
mine() { (cd "$Z" && find home Project/save Project/game Project/build/copy/save Project/build/copy/game | LC_ALL=C sort | shasum); }; before="$(mine)"
S="$HOME/Library/Application Support/Smash"; ln -s "$S" "$Z/link"; refused() { local w="$1"; shift; : > "$Z/opened"; "$@" > "$Z/out" 2>&1; [ $? = 2 ] && [ ! -s "$Z/opened" ] && [ "$(mine)" = "$before" ]; ok $? "$w"; }
app() { "$P/tools/app_run.sh" "$P/app/Toy.app" "$@"; }; dev() { OLD=1 "$P/tools/run_dev.sh" "$@"; }
for d in "$S" "$S/Progress" "$S/new" "${S:h}/SMASH" "$Z/link" "$HOME" "$HOME/Pictures/Smash" "$HOME/Library/Application Support/Smash Couch/x" "$M/save" "$M/game/x" "$P/save" "$M"; do refused "app_run.sh took ${d#$Z/}" app "$d"; done
refused "app_run.sh took the player's progress as a file to write" app "$Z/run" DM_FIGHT="$S/fight.tsv"
for d in "$S/Progress" "$Z/link/Progress" "../../../save/x" "$M/save"; do refused "run_dev.sh took DM_SAVE=${d#$Z/}" dev a DM_SAVE="$d"; done
refused "run_dev.sh took a name that leaves build/runs" dev ../../save; refused "run_dev.sh took an album in his pictures" dev a DM_ALBUM_DIR="$HOME/Pictures/Smash"
: > "$Z/opened"; app "$Z/run" DM_FIGHT="$Z/run/fight.tsv" > "$Z/out" 2>&1; [ -s "$Z/opened" ]; ok $? "app_run.sh refuses a folder of its own: $(tail -1 "$Z/out")"
: > "$Z/opened"; dev a DM_KEYS=@"$Z/a.keys" > "$Z/out" 2>&1; for i in {1..30}; do [ -s "$Z/opened" ] && break; sleep 0.1; done; [ -s "$Z/opened" ]; ok $? "run_dev.sh refuses a run of its own: $(tail -1 "$Z/out")"

# ---- install_app.sh puts back only what it was written for: toy apps of a few files, signed as ours are
toy() { local a="$1/Contents"; mkdir -p "$a/MacOS" "$a/Resources"/{shaders,guide} && cp /usr/bin/true "$a/MacOS/Smash" && printf '<?xml version="1.0"?><plist version="1.0"><dict><key>CFBundleExecutable</key><string>Smash</string><key>CFBundleIdentifier</key><string>toy</string><key>DMCommit</key><string>'"$2"'</string></dict></plist>' > "$a/Info.plist" && echo "$2" > "$a/Resources/shaders/b-14a987267e99.img" && echo "$3" > "$a/Resources/guide/one.png" && codesign -f -s - "$1" 2> /dev/null; }
sum() { shasum "$1/Contents/MacOS/Smash" | cut -c1-40; }; same() { diff -rq "$1" "$2" > /dev/null && codesign --verify --strict "$2" 2> /dev/null; }
TITLE="Super Smash Bros. Ultimate"; NAMED="$TITLE.app"
I="$M/tools/install_app.sh"; BACK="$M/build/app-backup-before-rename/Smash.app"; NEW="$M/build/app/$NAMED"; mkdir -p "$M/tools" "$M/app"; cp "$P/tools/run_guard.sh" "$M/tools/"; toy "$Z/known/Smash.app" old one; toy "$Z/older/Smash.app" older one; mkdir -p "${BACK:h}"; toy "$NEW" new one; toy "$Z/later/Smash.app" new two; toy "$Z/three/Smash.app" third one
H="Contents/Helpers/Controller Helper.app"
# A tiny nested app with exactly the helper's filenames, no Bluetooth or AX.
nest() {
  local a="$1/$H/Contents"
  mkdir -p "$a/MacOS" && cp /usr/bin/true "$a/MacOS/Controller Helper" &&
    cp "$P/tools/pair_helper/Info.plist" "$a/Info.plist" &&
    codesign -f -s - -o runtime --timestamp=none "$1/$H" 2>/dev/null &&
    codesign -f -s - -o runtime --timestamp=none "$1" 2>/dev/null
}
nest "$NEW" && nest "$Z/later/Smash.app"; ok $? "nested test app"
# Only the toy install uses a stand-in for the certificate check. Make its
# refusal observable too, independent of the candidate's known program sum.
printf '#!/bin/zsh\n[[ $2 = release && ! -f "$0.reject" ]] && codesign --verify --deep --strict "$1" 2>/dev/null\n' > "$M/tools/check_controller_signature.sh"
chmod 755 "$M/tools/check_controller_signature.sh"
prepare() { sed -e 's|; BACK=.*; apps=|; BACK="$P/build/app-backup-before-rename/Smash.app"; apps=|' -e "s/^NEWSUM=[0-9a-f]*; OLDSUMS=([0-9a-f ]*)/NEWSUM=$(sum "$1"); OLDSUMS=($(sum "$Z/known/Smash.app") $(sum "$Z/older/Smash.app"))/" -e "s|^files=(.*|files=(Contents/MacOS/Smash Contents/Info.plist Contents/Resources/shaders/b-14a987267e99.img \"\$helper\" Contents/_CodeSignature/CodeResources)|" "$P/tools/install_app.sh" > "$I"; chmod 755 "$I"; printf '#!/bin/zsh\nexit 0\n' > "$M/tools/check_app.sh"; chmod 755 "$M/tools/check_app.sh"; rm -rf "$Z/a" "$Z/b"; mkdir "$Z/a" "$Z/b"; }
install() { "$I" "$1" --try "$Z/a/Smash.app" "$Z/b/Smash.app" > "$Z/out" 2>&1; }; put() { local x; for x in a b; do rm -rf "$Z/$x/Smash.app" "$Z/$x/$NAMED"; cp -Rcp "$1" "$Z/$x/"; done; }
prepare "$NEW"; put "$Z/known/Smash.app"; install install; [ $? = 2 ] && same "$Z/known/Smash.app" "$Z/a/Smash.app"; ok $? "install_app.sh installs without a backup"
for v in known older; do w=$([ $v = known ] && echo older || echo known); rm -rf "$BACK"; cp -Rcp "$Z/$v/Smash.app" "$BACK"   # over either of the two versions before it, and back to exactly that one
  put "$BACK"; inode=$(stat -f %i "$Z/a/Smash.app"); install install
  [ $? = 0 ] && [ ! -e "$Z/a/Smash.app" ] && [ ! -e "$Z/b/Smash.app" ] && [ "$(stat -f %i "$Z/a/$NAMED")" = "$inode" ] && same "$NEW" "$Z/a/$NAMED" && same "$NEW" "$Z/b/$NAMED"; ok $? "install_app.sh does not install over $v: $(tail -1 "$Z/out")"
  install restore; [ $? = 0 ] && [ ! -e "$Z/a/$NAMED" ] && [ ! -e "$Z/b/$NAMED" ] && [ "$(stat -f %i "$Z/a/Smash.app")" = "$inode" ] && same "$Z/$v/Smash.app" "$Z/a/Smash.app" && same "$Z/$v/Smash.app" "$Z/b/Smash.app"; ok $? "install_app.sh does not go back to $v: $(tail -1 "$Z/out")"
  for x in install restore; do put "$Z/$w/Smash.app"; install $x; [ $? = 2 ] && same "$Z/$w/Smash.app" "$Z/a/Smash.app"; ok $? "$x went over the version $w with a backup of $v"; done
  put "$BACK"; rm -rf "$Z/b/Smash.app"; cp -Rcp "$Z/$w/Smash.app" "$Z/b/"; install install; [ $? = 2 ] && same "$BACK" "$Z/a/Smash.app"; ok $? "installed though the two apps are of two versions"
done
rm -rf "$BACK"; cp -Rcp "$Z/three/Smash.app" "$BACK"; put "$BACK"; install install; [ $? = 2 ] && same "$BACK" "$Z/a/Smash.app"; ok $? "a backup of an unknown version is taken"; rm -rf "$BACK"; cp -Rcp "$Z/known/Smash.app" "$BACK"
touch "$M/tools/check_controller_signature.sh.reject"; put "$BACK"; install install; [ $? = 2 ] && same "$BACK" "$Z/a/Smash.app"; ok $? "installed after certificate refusal"
rm "$M/tools/check_controller_signature.sh.reject"
# A signal between the two renames must restore the original pair.
put "$BACK"
sed -i '' '/^  swap "\$NEW" .*rename_app/a\
  kill -TERM $$
' "$I"
install install; [ $? = 1 ] && same "$BACK" "$Z/a/Smash.app" && same "$BACK" "$Z/b/Smash.app" && [ ! -e "$Z/a/$NAMED" ]; ok $? "signal during rename: $(tail -1 "$Z/out")"
prepare "$NEW"
# A hard stop can leave one directory renamed. Restore must find both.
put "$NEW"; mv "$Z/b/$NAMED" "$Z/b/Smash.app"; install restore
[ $? = 0 ] && same "$BACK" "$Z/a/Smash.app" && same "$BACK" "$Z/b/Smash.app"; ok $? "mixed-name recovery"
put "$BACK"; mkdir "$Z/b/$NAMED"; install install
[ $? = 2 ] && same "$BACK" "$Z/a/Smash.app" && same "$BACK" "$Z/b/Smash.app"; ok $? "accepted two names together"
for name in Smash.app "$NAMED"; do
  for dir in "$M/app" "$HOME/Desktop/Games"; do
    echo "4711 $dir/$name/Contents/MacOS/Smash" > "$Z/ps"
    put "$BACK"; install install; [ $? = 2 ] && grep -q 'a Smash is open' "$Z/out" && same "$BACK" "$Z/a/Smash.app"; ok $? "installed beside $name"
    put "$NEW"; install restore; [ $? = 2 ] && grep -q 'a Smash is open' "$Z/out" && same "$NEW" "$Z/b/$NAMED"; ok $? "restored beside $name"
  done
done
quiet
put "$NEW"; rm "$Z/a/$NAMED/$H/Contents/MacOS/Controller Helper"; install restore; [ $? = 0 ] && same "$BACK" "$Z/a/Smash.app"; ok $? "rollback of an incomplete helper"
put "$NEW"; cp "$BACK/Contents/MacOS/Smash" "$Z/a/$NAMED/Contents/MacOS/Smash"; install restore; [ $? = 0 ] && same "$BACK" "$Z/a/Smash.app"; ok $? "an app cut off half way is not put right: $(tail -1 "$Z/out")"
for x in later three; do put "$Z/$x/Smash.app"; install restore; [ $? = 2 ] && same "$Z/$x/Smash.app" "$Z/a/Smash.app"; ok $? "restore went over a later version ($x)"; done
rm -rf "$NEW"; cp -Rcp "$Z/later/Smash.app" "$NEW"; prepare "$NEW"; put "$BACK"; install install; [ $? = 2 ] && grep -q 'guide/one.png' "$Z/out" && same "$BACK" "$Z/a/Smash.app"; ok $? "a fourth file that differs is not named before the apps are touched"

# ---- the finished shader library is never written over. build_step1.sh with a stand-in for Python that only writes down its call; make_app.sh with a library of three files
N="$M/nxnative"; mkdir -p "$N" "$M/.venv/bin" "$M/build/step1/shader/cache"; echo a > "$N/a"; (cd "$N"; git init -q; git add a; git -c user.name=t -c user.email=t commit -qm a) ; v="$(git -C "$N" rev-parse --short=9 HEAD)"; : > "$Z/keys"
sed -e "s/= 4e4d06cd1 /= $v /" "$P/tools/build_step1.sh" > "$M/tools/build_step1.sh"; chmod 755 "$M/tools/build_step1.sh"; cp "$P/tools/run_guard.sh" "$M/tools/"
print -r -- '#!/bin/zsh
echo "$@" >> "'"$Z"'/opened"; w="${@[(i)--work-dir]}"; w="$@[w+1]"; mkdir -p "$w/aoc" && : > "$w/aoc/"{1..${AOC:-99}}.img' > "$M/.venv/bin/python"; chmod 755 "$M/.venv/bin/python"
step1() { PACK=1 KEYS="$Z/keys" "$M/tools/build_step1.sh" "$@"; }; mkdir "$Z/there.app"
for x in "" "$M/build/step1|$Z/n.app" "$M/build/STEP1/x|$Z/n.app" "$M/build|$Z/n.app" "$Z/w|$Z/there.app" "$Z/w|$M/app/Smash" "$Z/w"; do refused "build_step1.sh ran with (${x//$Z\//})" step1 ${(s:|:)x}; done
refused "build_step1.sh took a second work folder" step1 "$Z/w" "$Z/n.app" --work-dir="$M/build/step1"
: > "$Z/opened"; step1 "$Z/w" "$Z/n.app" > "$Z/out" 2>&1; [ $? = 0 ] && [ -s "$Z/opened" ]; ok $? "build_step1.sh refuses a right call: $(tail -1 "$Z/out")"
rm -rf "$Z/w"; AOC=98 step1 "$Z/w" "$Z/n.app" > "$Z/out" 2>&1; [ $? = 1 ]; ok $? "build_step1.sh ends well with 98 add-ons"
echo b > "$N/a"; refused "build_step1.sh ran with a changed nxnative" step1 "$Z/w" "$Z/m.app"

# its work folder is never the player's, nor one with finished work or with anything it did not make itself
echo a > "$N/a"; rm -rf "$Z/w"; for i in 1 2; do : > "$Z/opened"; step1 "$Z/w" "$Z/again.app" > "$Z/out" 2>&1; [ $? != 2 ] && [ -s "$Z/opened" ]; ok $? "build_step1.sh, time $i with one work folder: $(tail -1 "$Z/out")"; done
mkdir -p "$M/build"/{final,engine}; : > "$M/build/engine/a"; ln -s "$M/build/final" "$Z/final"
for x in "$S/Progress" "$Z/link/x" "/System/Volumes/Data$S/x" "$HOME/Pictures/Smash" "$M/save" "$M/game/x" "$M/build/final" "$Z/final/x" "$M/build/engine"; do refused "build_step1.sh took ${x//$Z\//} as its work folder" step1 "$x" "$Z/new.app"; done

B="$P/build/step1"; F="$P/build/final"; G=01006A800016E000; V=b-14a987267e99; ln -s "${T:h}/.venv" "$P/.venv"; [ -e "$P/.venv" ] || { rm "$P/.venv"; ln -s "${0:A:h:h}/.venv" "$P/.venv"; }; mkdir -p "$P/engine/dm"; ln -s "${0:A:h:h}/engine/dm/tools" "$P/engine/dm/tools"
mkdir -p "$B/extract/v2031616/html" "$B"/{font,aoc,profile/$G,shader/cache} "$F"/{pso-full,host} "$P/build/native/code" "$P/assets/guide"; for x in {1..15}; do echo $x > "$P/assets/guide/$x.png"; done; echo x | tee "$B/extract/v2031616/RomFS.img" "$B/font/a" "$B/profile/$G/a.tsv" "$P/build/native/code/a" "$F/pso-full/a.mtl4a" "$F/pso-full/baked.bin" > /dev/null
head -c 24 /dev/zero > "$F/pso-full/a.keys"; printf 'asked\t1\nfinished\t1\n' > "$F/pso-full/finished.tsv"; printf 'const char *root="DM_ROOT"; int main(void){return 0;}' | clang -x c - -o "$Z/program"; git init -q "$P/engine"; saved() { git -C "$P/engine" -c user.name=t -c user.email=t commit -qam "$1"; }; echo a > "$P/engine/a"; git -C "$P/engine" add a; saved a
mkdir -p "$P/app/Smash Step 1.app/Contents/Resources" "$P/upstream"/{OpenSmash-Ultimate,MacNativeGames}; echo x | tee "$F"/{skeletons.bin,copies.tsv,list-1.tsv,host/player.bin} "$P/app/Smash Step 1.app/Contents/Resources/AppIcon.icns" "$P"/{engine,upstream/OpenSmash-Ultimate,upstream/MacNativeGames}/LICENSE > /dev/null
lines="$(sed -nE "s/^LINES = '(.*_b)'.*/\1p.metallib/p" "$P/tools/finish_pipelines.py")"   # (the stand-in that stays)
library() { rm -rf "$B/shader/cache/$V"*(N); mkdir "$B/shader/cache/$V"; for x in inputs.tsv k_b.json k_b.metal k_bp.metallib $lines; do echo "$x" > "$B/shader/cache/$V/$x"; done; echo "$1" > "$B/shader/cache/$V/k_b.metallib"; "$P/.venv/bin/python" "$P/engine/dm/tools/shader_lib.py" pack "$B/shader/cache/$V" > /dev/null; }
make_() { PROGRAM="$Z/program" "$P/tools/make_app.sh" "$Z/made" > "$Z/out" 2>&1; }; library one; make_; [ $? = 0 ] && grep -q 'NOT FOR RELEASE' "$Z/out"; ok $? "ad hoc packing: $(tail -1 "$Z/out")"
judge="$P/tools/check_controller_signature.sh"; made="$Z/made/$NAMED"
(
  source "$P/tools/run_guard.sh"; N=Smash; A="$made"; release=1
  fail() { return 1; }; pass() { return 0; }
  eval "$(sed -n '/^c_name() {/,/^}/p' "$P/tools/check_app.sh")"
  c_name && [[ -x "$A/Contents/MacOS/Smash" && ! -e "$A/Contents/MacOS/$TITLE" ]] &&
    [[ "$(plutil -extract CFBundleIdentifier raw "$A/Contents/Info.plist")" == local.player.smash ]]
); ok $? "the Finder name, display name, game ID or program changed unexpectedly"
"$judge" "$made" release > "$Z/out" 2>&1; [ $? != 0 ]; ok $? "ad hoc accepted for release"
# A fresh-run package still gets the helper, but its unique test ID cannot
# authorize the helper. The copy's launcher is replaced before running it.
mkdir -p "$P/engine/dm/host/gen/$G"
cp "$Z/program" "$P/engine/dm/host/gen/$G/native"
mv "$P/tools/native_run.sh" "$Z/launcher"; printf '#!/bin/zsh\nexit 0\n' > "$P/tools/native_run.sh"; chmod 755 "$P/tools/native_run.sh"
OLD=1 "$P/tools/fresh_run.sh" signing > "$Z/out" 2>&1
[ $? = 0 ] && grep -q 'NOT FOR RELEASE' "$Z/out" && [ -f "$P/build/engine/fresh-signing.app/$H/Contents/MacOS/Controller Helper" ]
ok $? "fresh test package lacks its helper or ad hoc warning"
mv "$Z/launcher" "$P/tools/native_run.sh"
cp -Rcp "$made" "$Z/broken.app"; echo changed >> "$Z/broken.app/$H/Contents/Info.plist"
"$judge" "$Z/broken.app" inspect > "$Z/out" 2>&1; [ $? != 0 ]; ok $? "damaged helper accepted"
[ -s "$F-shaders/$V.img" ]; ok $? "make_app.sh does not make the library without its text: $(tail -1 "$Z/out")"
[ "$("$P/.venv/bin/python" -c 'import sys; sys.path.insert(0, sys.argv[1]); import romfs; print(*sorted(p.name for p in romfs.Path(sys.argv[2]).iterdir()))' "$P/engine/dm/tools" "$F-shaders/$V.img")" = "$lines inputs.tsv k_b.json k_b.metallib" ] && [ ! -e "$F/$V.img" ]; ok $? "the small library holds a stand-in nothing draws with, lacks the one of the thick lines, or lies in build/final"
s="$(shasum "$F-shaders/$V.img")"; touch "$B/shader/cache/$V.img"; rm -rf "$Z/made"; make_; [ "$(shasum "$F-shaders/$V.img")" = "$s" ] && [ -s "$Z/made/$NAMED/Contents/Resources/shaders/$V.img" ]; ok $? "make_app.sh refuses the same library with a newer date: $(tail -1 "$Z/out")"
# never over the app in use
mkdir -p "$HOME/Desktop/Games/Smash.app" "$M/app/Smash.app" "$P/app/Smash.app"; ln -s "$HOME/Desktop/Games" "$Z/games"; inuse() { find "$HOME/Desktop/Games" "$M/app" "$P/app" | LC_ALL=C sort | shasum; }; before="$(inuse)"
for x in "$HOME/Desktop/Games" "$M/app" "$P/app" "$P/../../app" "$Z/games" "/System/Volumes/Data$HOME/Desktop/Games"; do PROGRAM="$Z/program" "$P/tools/make_app.sh" "$x" > "$Z/out" 2>&1; [ $? != 0 ] && [ "$(inuse)" = "$before" ]; ok $? "make_app.sh packed over the app in ${x//$Z\//}"; before="$(inuse)"; done
says() { [ "$(plutil -extract DMCommit raw "$Z/made/$NAMED/Contents/Info.plist")" = "$(git -C "$P/engine" rev-parse --short=12 HEAD)$1" ]; }; says ""; c=$?; echo b > "$P/engine/a"; rm -rf "$Z/made"; make_; says "+" && [ $c = 0 ]; ok $? "the app does not say which saved state it was made from, or not that something was unsaved"; saved b
sleep 1; library two; rm -rf "$Z/made"; make_; [ "$(shasum "$F-shaders/$V.img")" = "$s" ] && [ ! -e "$Z/made" ] && grep -q 'nothing was written over' "$Z/out"; ok $? "make_app.sh wrote other shaders over the finished library"

# ---- the player's own game, a film, a Windows game: no test starts beside them
before="$(mine)"
quiet; : > "$Z/opened"; app "$Z/run" > "$Z/out" 2>&1; [ -s "$Z/opened" ]; ok $? "no test starts on a quiet Mac: $(tail -1 "$Z/out")"
for name in Smash.app "$NAMED"; do
  for dir in "$M/app" "$HOME/Desktop/Games"; do
    echo "4711 $dir/$name/Contents/MacOS/Smash" > "$Z/ps"
    refused "app_run.sh started beside $name" app "$Z/run"; refused "run_dev.sh started beside $name" dev a
  done
  quiet
  mkdir -p "$HOME/Desktop/Games/$name/Contents/MacOS"; before="$(mine)"
  refused "app_run.sh opened $name in Games" "$P/tools/app_run.sh" "$Z/games/$name" "$Z/run"
  (source "$P/tools/run_guard.sh"; guard_personal "$Z/games/$name"); ok $? "old or new game unprotected through a link"
done
echo "4711 $HOME/Desktop/Games/Cuphead.app/Contents/MacOS/Cuphead" > "$Z/ps"; refused "app_run.sh started beside another game of his" app "$Z/run"
quiet; echo '   pid 5(VLC): [0x1] 00:09:47 NoDisplaySleepAssertion named: "VLC media playback"  ' > "$Z/film"; refused "app_run.sh started over a film" app "$Z/run"
printf '   pid 6(caffeinate): [0x1] 00:09:47 PreventUserIdleSystemSleep named: "cut in a letter \xe2"  \n' | cat - "$Z/film" > "$Z/film2"; mv "$Z/film2" "$Z/film"; export LC_ALL=en_US.UTF-8; refused "app_run.sh started over a film, as another name in macOS's list was cut off" app "$Z/run"; unset LC_ALL
quiet; echo '55 C:\\Games\\Game.exe' > "$Z/wine"; refused "app_run.sh started over a Windows game" app "$Z/run"
quiet; sleep 600 & k=$!; for i in {1..300}; do [[ "$(/bin/ps -o comm= -p $k)" == *sleep ]] && break; sleep 0.1; done; mkdir -p "$P/build/runs/other"; echo $k > "$P/build/runs/other/pid"; echo "$k $P/build/engine/judge/dmhost" > "$Z/ps"   # (a test'"'"'s own game, side by side: only what no test wrote down counts)
sed -i '' -e 's/"$c" == \*dmhost ||/"$c" == *sleep || &/' "$P/tools/run_guard.sh"; : > "$Z/opened"; app "$Z/run" > "$Z/out" 2>&1; [ -s "$Z/opened" ]; ok $? "a game that a test wrote down stops the others: $(tail -1 "$Z/out")"; kill $k 2> /dev/null; quiet

# the live check opens its games itself: its own questions, taken out of it
part() { sed -n "/^$1() {/,/^}/p" "$P/tools/live_check.sh" | sed -e 's#/usr/bin/open#"$STUB_OPEN"#'; }; film() { echo '   pid 5(VLC): [0x1] 00:09:47 NoDisplaySleepAssertion named: "VLC media playback"  ' > "$Z/film"; }; film; : > "$Z/opened"; mkdir -p "$Z/live/undo"
(source "$P/tools/run_guard.sh"; helper() { echo 9999; }; W="$Z"; MAIN="$Z"; IDLE=600; eval "$(part may_start)"; may_start 2> /dev/null) | grep -q 'a film or a call'; ok $? "live_check.sh does not ask about a film before it starts"
(zmodload zsh/datetime; source "$P/tools/run_guard.sh"; mine() { :; }; note() { :; }; result() { :; }; rest() { sleep 0.2; }; left=(); E="$Z/live"; W="$Z"; mkdir -p "$Z/toy.app/Contents/Resources/progress"; eval "$(part start)"; start "$Z/toy.app" 0) > /dev/null 2>&1; [ ! -s "$Z/opened" ]; ok $? "live_check.sh opened a game over a film"; quiet

# beside a long live run: a controller's button, a film, his game end it; the run's own new game does not
beside() { local d="$Z/beside-$1"; mkdir -p "$d/game"; echo "$d/game" > "$d/left"; echo "[dm] controller 'Pad' connected: press a button to play" > "$d/game/last run.log"; sleep 600 & k=$!; run[$1]=$k; zsh -c 'source "$1/run_guard.sh"; guard_beside $2 "$3"' - "$P/tools" $k "$d" 2> /dev/null & }
ended() { local i; for i in {1..450}; do kill -0 $run[$1] 2> /dev/null || break; sleep 0.1; done; ! kill -0 $run[$1] 2> /dev/null && grep -q "$2" "$Z/beside-$1/input"; }; typeset -A run
for x in pad film opening; do beside $x; done; echo x > "$Z/beside-opening/opening"; echo "[dm] controller 'Pad': a button pressed: player 1 (npad 0)" >> "$Z/beside-pad/game/last run.log"
ended pad controller; ok $? "a button of a controller does not end a live run"; sleep 3; kill -0 $run[film] 2> /dev/null && [ ! -e "$Z/beside-film/input" ]; ok $? "a live run is ended on a quiet Mac"
film; ended film 'a film or a call'; ok $? "a film does not end a live run"; kill -0 $run[opening] 2> /dev/null; ok $? "a live run is ended while its own game is being opened"
quiet; echo "4711 $HOME/Desktop/Games/Smash.app/Contents/MacOS/Smash" > "$Z/ps"; : > "$Z/beside-opening/opening"; ended opening 'no test opened'; ok $? "his own game does not end a live run"; kill $run 2> /dev/null; quiet

# ---- a cleaned log holds no typed word, also when the text had more than one line; the gate takes a changed build switch for newer
log() { rm -f "$Z/log.new"; print -r -- "[dm] a
$1
[dm] oe focus" > "$Z/log"; "$P/tools/clean_log.sh" "$Z/log" "$Z/log.new" > "$Z/out" 2>&1; }; t="[dm] swkbd: title 'Name' initial 'TYPED' limit 10 min 1 →"; k="[dm] swkbd: inline keyboard 0x1 →"
for x in "$t OK 'TYPED'" "$t cancel" "$k OK 'TYPED'" "$k no enter callback, cancel" "[dm] swkbd: title 'Name' initial 5 bytes limit 10 min 1 → OK (5 bytes)" "[dm] swkbd: inline keyboard 0x1 Appear 0x2 (at most 10 characters)"; do log "$x"; [ $? = 0 ] && [ "$(wc -l < "$Z/log.new")" = "$(wc -l < "$Z/log")" ] && ! grep -q TYPED "$Z/log.new"; ok $? "clean_log.sh, one line: $x"; done
nl=$'\n'; for x in "$t OK 'a${nl}TYPED'" "$t OK 'a'${nl}TYPED'" "$k OK 'a${nl}${nl}TYPED'" "[dm] swkbd: title 'Name' initial 'a${nl}TYPED' limit 10 min 1 → cancel"; do log "$x"; [ $? = 1 ] && [ ! -e "$Z/log.new" ]; ok $? "clean_log.sh wrote a copy of a text of more than one line: ${x//$nl/ | }"; done
K="$Z/sources/dm"; mkdir -p "$K"/{host/gen/$G/obj,mac,games/$G}; touch "$K/host/"{1..200}.c "$K/host/Makefile" "$K/mac/min_os.mk" "$K/games/$G/"{patches.py,game.tsv}; mkdir -p "$Z/tools/pair_helper"; touch "$Z/tools/pair_helper/client.h"; echo "a.o: $(echo {1..200}.c) ../../../tools/pair_helper/client.h" > "$K/host/gen/$G/obj/a.d"; touch -t 203001010000 "$K/host/gen/$G/native"
newer() { "$P/.venv/bin/python" "$P/tools/check_sources.py" "$Z/sources" > "$Z/out"; }; newer; ok $? "check_sources.py refuses a program of now: $(tail -1 "$Z/out")"; for x in host/Makefile mac/min_os.mk ../../tools/pair_helper/client.h; do touch -t 203101010000 "$K/$x"; ! newer; ok $? "a changed ${x:t} is not newer than the program"; touch "$K/$x"; done

# ---- one game test at a time: the lock of the project, also from a working copy, and the caller's own
L="$M/build/GAME-LOCK"; locked() { env "$@" zsh -c 'source "$1/run_guard.sh"; trap guard_end EXIT; guard_lock > /dev/null || exit 1; [ -d "$2" ]' - "$P/tools" "$L"; }
locked && [ ! -d "$L" ]; ok $? "the lock is not taken, or not given back"; mkdir "$L"; ! locked LOCK_TRIES=1; ok $? "a second test took the game"; locked LOCK_HELD="$L" && [ -d "$L" ]; ok $? "a script waits for its caller's lock, or took it away"
mkdir -p "$P/build/judges"; echo a | tee "$P/build/judges/fight.keys" > "$Z/keys"; echo b > "$P/build/judges/fight-broken.keys"; : > "$Z/opened"; i=0
all=("tap_run.sh|a" "trace_match.sh|b" "fight_run.sh|c|$Z/keys|5" "fight_pictures.sh|d" "menu_pictures.sh|e" "heavy_stages.sh|f|b" "compare_eight.sh|$P/app/Toy.app|$P/app/Toy.app" "fight_judge.sh|h|5")
for x in $all; do i=$((i + 1)); OLD=1 BOOT=0 LOCK_TRIES=1 /usr/bin/perl -e 'alarm 10; exec @ARGV' "$P/tools/"${(s:|:)x} > "$Z/out$i" 2>&1 & done; wait   # (side by side; an older version that waits is cut off)
for i in {1..$#all}; do grep -q GAME-LOCK "$Z/out$i"; ok $? "${all[i]%%|*} does not ask for the lock"; done; [ ! -s "$Z/opened" ]; ok $? "a game was started without the lock"
[ -d "$L" ]; ok $? "somebody else's lock was taken away"; rmdir "$L"

# ---- the two that began at the top
wait $sweep; c=$?; cat "$Z/sweep"; ok $c "the sweep (above)"; wait $keys; c=$?; cat "$Z/keysearch"; ok $c "the search for keys (above)"

[ $bad = 0 ] && echo "PASS: $n questions" || { echo "FAIL: $bad of $n"; exit 1; }
