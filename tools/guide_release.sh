#!/bin/zsh
# Exercise the front end's own open, fade and close functions without launching the game.
set -eu -o pipefail
cd "${0:A:h:h}"
lock="$HOME/bin/build-lock.zsh"
d=build/guide-release
if [[ ${1:-} != --inside ]]; then
    (( $(df -k . | awk 'END {print $4}') >= 100000000 )) || exit 1
    mkdir -p "$d"
    awk '/^static (void (hq_fade|ui_hide|ui_put)|int guide_open)\(.*\) \{/ {body=1; n++}
         body || /^static NSRect ui_bounds\(void\) \{/ {print}
         /^}/ {body=0}
         END {if(n!=4)exit 1}' engine/dm/host/front_mac.m > "$d/guide_path.h"
    "$lock" --slot --wait 3600 -- clang -O2 -fobjc-arc -Wall -Werror -Wno-unused-function -Iengine/dm/host -I"$d" \
        -framework Cocoa -framework QuartzCore -framework ImageIO -framework IOSurface tools/guide_release.m -o "$d/probe"
    exec "$lock" --exclusive --wait 3600 -- "$0" --inside "${1:-10}"
fi
unsetopt nounset
source tools/run_guard.sh
trap guard_end EXIT
LOCK_TRIES=1 guard_lock || exit 1
"$d/probe" "$2" || exit $?
