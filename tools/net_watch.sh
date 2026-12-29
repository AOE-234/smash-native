#!/bin/zsh
# tools/net_watch.sh <pid> <file>: every internet connection the process or its children have, sampled about 4 times a second until it ends. An empty file means none was seen, but only with exit code 0:
# 2 means that nothing was watched (no such process).
[ $# = 2 ] && [[ "$1" == <2-> ]] && [ -n "$2" ] || { echo "tools/net_watch.sh <pid> <file>"; exit 2; }
ps -p "$1" > /dev/null || { echo "NOTHING WATCHED: there is no process $1"; exit 2; }
: > "$2" || exit 2; n=0
while kill -0 "$1" 2>/dev/null; do
  pids=$1; k=$1; for i in 1 2 3 4 5; do k=$(pgrep -P "${k// /,}" 2>/dev/null | tr '\n' ','); k=${k%,}; [ -z "$k" ] && break; pids="$pids,$k"; done
  lsof -nP -a -i -p "$pids" 2>/dev/null | tail -n +2 >> "$2"; n=$((n + 1))
  sleep 0.2
done
[ $n -gt 0 ] || { echo "NOTHING WATCHED: process $1 ended at once"; exit 2; }
echo "looked $n times: $(wc -l < "$2" | tr -d ' ') lines of connections"
