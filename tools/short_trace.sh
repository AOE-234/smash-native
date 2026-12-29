#!/bin/zsh
# tools/short_trace.sh <pid> <seconds> <out.trace> [instrument]: a short Apple trace of a running program, with a watch on the disk (this kind of trace once wrote 130 GB in 200 s), and its leftovers in the
# temporary folder cleared up. Never longer than 12 s. It ends only its own recorder. macOS does not say whose a leftover is, so they go only when they came during this recording, nothing has them open and no
# other recorder (xctrace, Instruments, Xcode) was seen the whole time; otherwise they stay and are named.
export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer; T="$(getconf DARWIN_USER_TEMP_DIR)"; n=$2; (( n > 12 )) && n=12
mine() { local c; for c in $(pgrep -P "$1"); do mine "$c"; done; echo "$1"; }   # a process and what it started, the youngest first
others() { local p m; m=($([ -n "$t" ] && mine $t)); for p in $(pgrep -x 'xctrace|Instruments|Xcode'); do (( ${m[(Ie)$p]} )) || return 0; done; return 1; }
t=""; other=0; others && other=1; mark="$(mktemp "$T/short_trace.XXXXXX")" || exit 2; trap 'rm -f "$mark"' EXIT
was=("${(@f)$(ls "$T" | grep -E '^(instruments.*ktrace|xrgpu_aps_)')}")
xcrun xctrace record --instrument "${4:-Metal Application}" --attach "$1" --time-limit ${n}s --output "$3" > "$3.out" 2>&1 & t=$!
while kill -0 $t 2>/dev/null; do others && other=1; (( $(df -g /System/Volumes/Data | tail -1 | awk '{print $4}') < 65 )) && { kill -9 $(mine $t) 2>/dev/null; echo "stopped: the disk"; }; sleep 0.5; done
for f in "${(@f)$(ls "$T" | grep -E '^(instruments.*ktrace|xrgpu_aps_)')}"; do [[ -n "$f" && ${was[(Ie)$f]} = 0 && "$T/$f" -nt "$mark" ]] || continue
  others && other=1; [ $other = 0 ] && ! lsof -- "$T/$f" > /dev/null 2>&1 && rm -f "$T/$f" || echo "left alone, perhaps another recording's: $T/$f"; done
tail -1 "$3.out"
