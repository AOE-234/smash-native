#!/bin/zsh
# tools/clean_log.sh <log> <new file>: a copy of a game's log that can be handed on: without typed names, the home folder (it holds the account name) and the name of the sound output (headphones often carry
# their owner's). The names of screens and controllers stay, as they are makers' names and needed. The log itself is not changed.
# Typed text of more than one line cannot be told from the log around it: then nothing is written, and the line is named. Exit code: 0 done; 1 not written; 2 a wrong call, or the new file is there already
[ $# = 2 ] && [ -f "$1" ] && [ ! -e "$2" ] || { echo "tools/clean_log.sh <log> <new file>"; exit 2; }
n="$(LC_ALL=C awk '
  open && !/^(\[|haptics: |AGX: )/ {print NR - 1; exit}
  {open = 0}
  /swkbd: title / || /swkbd: inline keyboard [^ ]+ → / {
    if ($0 ~ / → OK \047.*\047$/) open = 1
    else if ($0 !~ / → (cancel|no window, treated as cancel|no enter callback, cancel|OK)( \([0-9]+ bytes\))?$/) {print NR; exit}
    if ($0 ~ /swkbd: title / && $0 !~ /\047 initial .* limit [0-9-]+ min [0-9-]+ → /) {print NR; exit}}' "$1")" || { echo "the log could not be read"; exit 1; }
[ -z "$n" ] || { echo "NOT WRITTEN: from line $n on the log holds typed text of more than one line, or a line about it that this script does not know. Take that part out by hand"; exit 1; }
LC_ALL=C sed -E -e "s#$HOME#~#g" \
  -e "s/(swkbd: title '.*' initial ').*( limit [0-9-]+ min [0-9-]+ → )(OK|cancel|no window, treated as cancel)?.*/\1(left out)'\2\3/" \
  -e "s/(swkbd: inline keyboard [^ ]+ → OK ).*/\1(left out)/" \
  -e 's/(audio output route: ").*(" has )/\1(left out)\2/' "$1" > "$2" || { echo "the copy could not be written"; exit 1; }
[ "$(wc -l < "$1")" = "$(wc -l < "$2")" ] || { echo "the copy is not whole"; exit 1; }
