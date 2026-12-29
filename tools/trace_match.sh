#!/bin/zsh
# tools/trace_match.sh <run> [windows]: a whole two-player match under a name macOS has never seen, with Apple's recorder on for 11 s at a time (longer recordings fill the disk), and what its table of
# graphics compiling holds in each window. PASS: no entry over 1 ms in the windows.
# The gaps between them are NOT judged: the counts of the program's own watch (DM_COMPILE_SPY=1) and of macOS's own store of compiled code (tools/compiled.sh) are printed for a reader (no good run has given a limit for them yet).
# Exit code: 0 PASS; 1 FAIL, something was compiled; 2 a window was not recorded or says nothing, or the game or the match did not run: that proves nothing
P="${0:A:h:h}"; r="$1"; n="${2:-6}"; O="$P/build/traces"; export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer; R="$P/build/runs/$r"; L="$P/build/runs/$r-presents.tsv"
[ -n "$r" ] && [[ "$r" != */* && "$n" == <1-> ]] || { echo "tools/trace_match.sh <run> [windows]"; exit 2; }
mkdir -p "$O"; for i in {1..$n}; do rm -rf "$O/$r-$i.trace" "$O/$r-$i.xml"; done; rm -f "$L"   # nothing of an earlier run is judged again
source "$P/tools/run_guard.sh"; trap guard_end EXIT; trap 'exit 130' INT; trap 'exit 143' TERM HUP   # cut short: its own game ends too, and no other
guard_lock || exit 2; out="$("$P/tools/end_runs.sh")" || { echo "$out"; echo "NOT JUDGED: another game is running"; exit 2; }; guard_run "$R"; "$P/tools/fresh_run.sh" "$r" DM_COMPILE_SPY=1 DM_FULLSCREEN=1 DM_FULLSCREEN_ABOVE=1 DM_PRESENT_LOG="$L" || { echo "NOT JUDGED: the game did not start"; exit 2; }; guard_took || { echo "NOT JUDGED: the game did not start"; exit 2; }; guard_step sleep 32
pid=$(pgrep -f "fresh-$r.app/Contents/MacOS/dmhost" | head -1); [ -n "$pid" ] && [ -s "$L" ] || { echo "NOT JUDGED: the game is not running, or shows nothing"; exit 2; }
"$P/tools/quiet_match.sh" "$r" > "$R/match.out" 2>&1 & m=$!; GUARD_STEPS+=($m); went=0; void=0; long=0
at() { tail -2 "$L" | head -1 | cut -f1; }   # (the last line may be half written)
for i in {1..$n}; do
  a=$(at); "$P/tools/short_trace.sh" $pid 11 "$O/$r-$i.trace" | grep 'left alone\|stopped'; b=$(at); went=$i
  echo "window $i: recorded from picture $a on (saved at $b)"; [ "${b:-0}" -gt "${a:-0}" ] 2> /dev/null || { echo "window $i: no picture came while it was recorded"; void=1; }
  kill -0 $m 2> /dev/null || break
done
kill -0 $pid 2> /dev/null || { echo "the game ended by itself"; void=1; }
wait $m || { echo "the match was not played to its end"; void=1; }; GUARD_STEPS=(); cat "$R/match.out"; guard_games || void=1
for i in {1..$went}; do
  [ -d "$O/$r-$i.trace" ] || { echo "window $i: FAIL, there is no recording"; void=1; continue; }
  xcrun xctrace export --input "$O/$r-$i.trace" --xpath '/trace-toc/run/data/table[@schema="graphics-compiler-activity-intervals"]' --output "$O/$r-$i.xml" > /dev/null 2>&1 || { echo "window $i: FAIL, the recording cannot be read"; void=1; continue; }
  out="$("$P/.venv/bin/python" "$P/tools/trace_compiles.py" "$O/$r-$i.xml" 2>&1)"; c=$?; echo "window $i: $out"; [ $c = 1 ] && long=1; [ $c -gt 1 ] && void=1
done
"$P/tools/compiled.sh" "$r" || void=1; grep -ac "\[compiler\] request" "$R/host.log"; grep -a "held its caller\|a library was made" "$R/host.log" | head -5
[ $long = 1 ] && { echo FAIL; exit 1; }; [ $void = 1 ] && { echo "NOT JUDGED"; exit 2; }; echo "PASS: $went windows"
