#!/bin/zsh
# The Mac app's program: my player with the game's code inside (build/native, tools/embed_code.py), signed with the hardened runtime and put in build/engine/native for test runs. Prints errors only.
P="${0:A:h:h}"; cd "$P/engine/dm/host" || exit 1
export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer PATH="$P/.venv/bin:$PATH"
make -s -k -j"${CARGO_BUILD_JOBS:-12}" GAME=01006A800016E000 EMBED=../../../build/native native > "$P/work/logs/native.log" 2>&1; r=$?
grep -E "error:|rror [0-9]|ld: |warning: .*seg" "$P/work/logs/native.log" | cut -c1-300 | head -20; [ $r = 0 ] || exit $r
N="$P/build/engine/native"; mkdir -p "$N"
cp -c gen/01006A800016E000/native "$N/dmhost.new" && codesign -f -s - -o runtime "$N/dmhost.new" 2> /dev/null && mv "$N/dmhost.new" "$N/dmhost" && ls -la "$N/dmhost" | awk '{print $6,$7,$8,"native, signed",$5}'
