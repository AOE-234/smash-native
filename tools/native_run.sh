#!/bin/zsh
# tools/native_run.sh <run> [SWITCH ...]: the native program (game code inside, hardened runtime) from the build folder, played as the app plays: 4K, 120, finished pipelines only.
P="${0:A:h:h}"; r="$1"; shift
exec "$P/tools/final_run.sh" "$r" HOST=native CODE=native4k "$@"
