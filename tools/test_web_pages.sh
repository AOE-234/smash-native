#!/bin/zsh
# Smash's own help and notice pages, without the game, a window or a sound: test_web_pages.sh [<the game's html folder> [<page or page>button> ...]] (default: the installed app's, all). About a minute.
# Every page of the English Mode Guide, how-to-play pages and notices is opened by the engine's own page viewer (hle_web.c, web_apple.m, as they are now) and worked with a controller
# alone: words, pictures and button signs are there, it can be left, and "Details" opens and leads back. A name a page listens for (NX...) that the viewer never says fails too.
T="${0:A:h}"; H="$T/../engine/dm/host"; G=01006A800016E000; source "$T/run_guard.sh" || exit 2
HTML="${1:-$(smash_bundle "$T/../app")/Contents/Resources/game/html}"; HTML="${HTML:A}"; FONT="${DM_FONT_DIR:-${HTML:h:h}/font}"
DOC=($HTML/html*/html-document/contents.htdocs(N)); [ -d "$DOC[1]/help/html/USen" ] || { echo "no help pages in $HTML"; exit 1; }
B="$(mktemp -d "${TMPDIR:-/tmp}/test_web_pages.XXXXXX")"; trap 'rm -rf "$B"' EXIT; bad=0
for n in $(grep -rhoE "'NX[A-Za-z]+'" --include='*.js' --include='*.html' "$DOC[1]" | tr -d "'" | sort -u); do grep -q "'$n'" "$H/web_apple.m" || { echo "FAIL the pages wait for $n, which the viewer never sends"; bad=1; }; done
clang -fobjc-arc -O1 -g -Wall -Wno-unused-function -fsanitize=address,undefined -fno-sanitize-recover=all -I"$H" -I"$H/gen/$G" -I"$H/../games/$G" -o "$B/run" "$T/test_web_pages.m" -framework Cocoa -framework WebKit || exit 1
help=contents.htdocs/help/html/USen; work=("$help/keyword.html>A" "odd:$help/keyword.html" "contents.htdocs/howto/html/us_en/index.html>A")
for f in "$DOC[1]"/help/html/USen/*.html; do for b in $(grep -oE '<a [^>]*onkeydown=[^>]*>' "$f" | sed -E 's/.* id="([^"]*)".*/\1/'); do work+=("$help/${f:t}>$b"); done; done
for f in "$DOC[1]"/howto/html/us_en/*.html; do grep -q 'detail_[a-z_]*\.html' "$f" && work+=("contents.htdocs/howto/html/us_en/${f:t}>Details"); done
for f in "$DOC[1]"/{help/html/USen,howto/html/us_en}/*.html; do work+=("contents.htdocs/${f#$DOC[1]/}"); done
(( $# > 1 )) && work=("${@[2,-1]}")
# in eight parts, four at a time; each has a home of its own, so nothing of WebKit's gets into the real one
part() { local w=(); (( $1 > $#work )) && return; for ((i = $1; i <= $#work; i += 8)); do w+=("$work[i]"); done; mkdir -p "$B/$1"
  perl -e 'alarm 240; exec { $ARGV[0] } @ARGV' env -i PATH="$PATH" HOME="$B/$1" TMPDIR="$B/$1" CFFIXED_USER_HOME="$B/$1" DM_HTML="$HTML" DM_FONT_DIR="$FONT" ${TEST_WEB_SHOTS:+TEST_WEB_SHOTS=$TEST_WEB_SHOTS} ASAN_OPTIONS=abort_on_error=0 UBSAN_OPTIONS=abort_on_error=0 "$B/run" $w > "$B/$1.txt" 2> "$B/$1.err"; echo $? > "$B/$1.exit"; }
for p in {1..8}; do part $p & (( p % 4 )) || wait; done; wait
for p in {1..8}; do [ -e "$B/$p.exit" ] || continue; cat "$B/$p.txt"; [ "$(cat "$B/$p.exit")" = 0 ] || { bad=1; echo "FAIL part $p: exit code $(cat "$B/$p.exit")"; }; grep -E '\[RED\]|ERROR: |runtime error' "$B/$p.err" | grep -vF 'dmweb://doc/%ff,' | sort | uniq -c | head -8 | grep . && bad=1; done
awk '/^web pages:/ {c += $3; f += $5} END {print "web pages, all parts: " c " checks, " f " failed"}' "$B"/*.txt; [ $bad = 0 ] && ls "$B"/*.exit > /dev/null; exit $((bad || $?))
