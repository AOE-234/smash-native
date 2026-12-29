#!/bin/zsh -f
# tools/build-lock.zsh [--slot | --exclusive] [--max N] [--jobs N] [--wait SECONDS] -- COMMAND ...
#
# A stand-in for the helper that makes heavy jobs take turns on the Mac this project was made on. The scripts look for
# it at ~/bin/build-lock.zsh. This one makes nothing wait: it reads the options, leaves them out and runs the command,
# so start one heavy job at a time yourself. Its exit code is the command's own; 2 when it was called wrongly.
while (( $# )); do
  case $1 in
    --slot|--exclusive) shift ;;
    --max|--jobs|--wait) (( $# > 1 )) || { print -u2 "build-lock: $1 needs a number"; exit 2 }; shift 2 ;;
    --) shift; break ;;
    *) print -u2 "build-lock: unknown option $1 (the command comes after --)"; exit 2 ;;
  esac
done
(( $# )) || { print -u2 "build-lock: no command after --"; exit 2 }
exec "$@"
