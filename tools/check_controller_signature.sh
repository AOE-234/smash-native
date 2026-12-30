#!/bin/zsh
# App, mode (release, adhoc, inspect), expected bundle ID (only for packers).
unsetopt xtrace
set -eu
unset PAIR_SIGN_ID
app="$1"; mode="${2:-release}"; ident="${3:-local.player.smash}"
helper="$app/Contents/Helpers/Controller Helper.app"
bin="$helper/Contents/MacOS/Controller Helper"
[[ $mode == (release|adhoc|inspect) ]] || exit 2
[[ ! -L "$app/Contents/Helpers" && ! -L "$helper" ]]
[[ $(plutil -extract CFBundleIdentifier raw "$app/Contents/Info.plist") == "$ident" ]]
[[ -n $(plutil -extract NSBluetoothAlwaysUsageDescription raw "$app/Contents/Info.plist") ]]
[[ $(plutil -extract CFBundleIdentifier raw "$helper/Contents/Info.plist") == local.player.controller-helper ]]
[[ $(plutil -extract CFBundleExecutable raw "$helper/Contents/Info.plist") == 'Controller Helper' ]]
[[ $(plutil -extract LSUIElement raw "$helper/Contents/Info.plist") == true ]]
[[ $(ls -A "$helper/Contents/MacOS") == 'Controller Helper' && $(lipo -archs "$bin") == arm64 ]]
if LC_ALL=C grep -aqF CT_SILENT_QUERY_FIXTURE_ONLY "$bin"; then exit 1; fi
libs=$(otool -L "$bin")
if grep -Eq 'CoreBluetooth|IOBluetooth|^[[:space:]]+[^/]' <<< "$libs"; then exit 1; fi
if tail -n +2 <<< "$libs" | grep -Evq '^[[:space:]]+(/System/Library/Frameworks/|/usr/lib/)'; then exit 1; fi
for target in "$app" "$helper"; do
  sig=$(codesign -dvv "$target" 2>&1)
  grep -Eq 'flags=.*[(,]runtime[,)]' <<< "$sig"
  ent=$(codesign -d --entitlements - --xml "$target" 2>/dev/null)
  [[ -z "$ent" ]]
  if [[ "$sig" == *Signature=adhoc* ]]; then
    [[ $mode != release ]]; mode=adhoc
  else
    [[ $mode != adhoc ]]; mode=release
  fi
done
if [[ $mode == adhoc ]]; then
  codesign --verify --strict --deep "$app" >/dev/null 2>&1
  echo "Ad hoc, hardened, no entitlements. Hands-free disabled. NOT FOR RELEASE."
else
  d=$(mktemp -d "${TMPDIR:-/tmp}/controller-sign.XXXXXX")
  trap 'rm -f "$d/verify"; rmdir "$d"' EXIT
  clang -fobjc-arc -O1 -Wall -Werror -Wno-unused-function -framework Foundation -framework Security \
    "${0:A:h}/pair_helper/verify.m" -o "$d/verify"
  "$d/verify" "$app" "$helper" "$ident" >/dev/null 2>&1
  echo "Game and Controller Helper verified, matching certificates, stable requirements, hardened, no entitlements."
fi
