#!/bin/zsh
# tools/end_runs.sh: ends every test run (the players started by run_dev.sh and the apps opened by app_run.sh, by the pid each run wrote down), so none works on in the background while another is timed.
# A Smash that no run wrote down may be the player playing: it is named, never ended; nor is the copy in Desktop/Games, even when a run's file holds its pid. A script that times anything has to stop unless this says 0.
# Exit code: 0 no game runs; 1 a test run is still there after 20 s and an end by force; 3 only a Smash that is not a test run
source "${0:A:h}/run_guard.sh"
end_games "$GUARD_BUILD_RUNS"/*/pid(N) "$GUARD_APPS"/*(N) || exit 1
rest="$(other_games)"; [ -z "$rest" ] && exit 0
echo "ANOTHER SMASH IS OPEN, not started by a test, left alone:"; echo "$rest" | cut -c1-150; exit 3
