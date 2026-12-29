#!/bin/zsh
# tools/compiled.sh <run | bundle id>: how much macOS's graphics compiler has made for that program: entries and bytes in its cache, whole libraries apart from single functions. A finished app makes none.
# Exit code 2 when it is not clear which program is meant: that is not "nothing compiled"
P="${0:A:h:h}"; id="$1"; [ -n "$1" ] || { echo "tools/compiled.sh <run | bundle id>"; exit 2; }
if [ -s "$P/build/runs/$1/bundle-id" ]; then id="$(cat "$P/build/runs/$1/bundle-id")"; elif [ -d "$P/build/runs/$1" ] || [[ "$1" != *.* || "$1" == */* ]]; then echo "$1: no run with a bundle id of its own (tools/fresh_run.sh), and no bundle id"; exit 2; fi
B="$(getconf DARWIN_USER_CACHE_DIR)"; [ -d "$B" ] || { echo "macOS's folder of caches is not there"; exit 2; }; C="$B$id"
[ -d "$C" ] || { echo "$id: macOS keeps nothing for it"; exit 0; }
find "$C" -name '*.list' -print0 | while IFS= read -r -d '' f; do n=$(( $(stat -f %z "$f") / 52 )); d="${f%.list}.data"; echo "$id: ${f:h:t}/${f:t:r}: about $n entries, $(stat -f %z "$d" 2>/dev/null) bytes, last $(stat -f %Sm -t %H:%M:%S "$f")"; done
find "$C" -name '*.list' | grep -q . || echo "$id: no compiled function and no compiled library"
