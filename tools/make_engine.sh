#!/bin/zsh
# Compiles my changed player (engine/) for Smash; prints errors only.
P="${0:A:h:h}"; cd "$P/engine/dm/host" || exit 1
export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer PATH="$P/.venv/bin:$PATH"
make -s -k -j"${CARGO_BUILD_JOBS:-12}" GAME=01006A800016E000 gen/01006A800016E000/dmhost > "$P/work/logs/engine_host.log" 2>&1; r=$?
grep -E "error:|rror [0-9]" "$P/work/logs/engine_host.log" | cut -c1-260 | head -20; ls -la gen/01006A800016E000/dmhost | awk '{print $6,$7,$8,"player",$5}'; exit $r
