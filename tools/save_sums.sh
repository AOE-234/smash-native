#!/bin/zsh
# checksums of every Smash Couch save file (originals, read only). Exit code 1 and "NOT SUMMED" when a folder is missing or there is no file: nothing said must not look like nothing changed
setopt pipefail
cd "$HOME/Library/Application Support/Smash Couch" || exit 1
o="$(find "Lab/KeepProgress59/Profile/Data/bis/user/save" "Saved Games" -type f -print0 | sort -z | xargs -0 shasum -a 256)" && [ -n "$o" ] && echo "$o" || { echo "NOT SUMMED"; exit 1; }
