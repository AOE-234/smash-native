#!/bin/zsh
# tools/final_run.sh <run> [SWITCH ...]: the game as the finished app plays it: 4K, 120, finished pipelines only (no Metal compiler), all of them in memory from the start. FINAL=<folder>: another set than build/final
P="${0:A:h:h}"; L="${${FINAL:-$P/build/final}:a}"; F="$L/pso-full"; r="$1"; shift
host=(DM_HOST_PSO="$L/host/player.bin"); for a in "$@"; do [[ "$a" == DM_HOST_PSO_OUT=* ]] && host=(); done
exec "$P/tools/run_dev.sh" "$r" engine CODE=patched4k DM_INBETWEEN=1 DM_PRESENT_LINK=2 DM_PSO_FINAL=1 DM_PSO_HOLD=1 DM_PSO_MANIFEST="$L/list-1.tsv" DM_BAKED="$F/baked.bin" DM_SKELETONS="$L/skeletons.bin" DM_COPIES="$L/copies.tsv" DM_PSO_BUNDLE="$F" $host "$@"
