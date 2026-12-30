#!/bin/zsh
# Sourced by the packers. No signer names, certificate files or diagnostics.
unsetopt xtrace
pair_identity="${PAIR_SIGN_ID:--}"
unset PAIR_SIGN_ID
pair_tools="${${(%):-%x}:A:h}"
pair_sign() {
  codesign -f -s "$pair_identity" -o runtime --timestamp=none "$1" >/dev/null 2>&1
}
pair_pack() {
  local app="$1" id="$2" helper="$1/Contents/Helpers/Controller Helper.app" mode=release
  local src="$pair_tools/pair_helper"
  [[ "$pair_identity" == - ]] && mode=adhoc
  mkdir -p "$helper/Contents/MacOS" &&
    cp "$src/Info.plist" "$helper/Contents/Info.plist" &&
    clang -arch arm64 -mmacosx-version-min=14.0 -fobjc-arc -O2 -Wall -Wextra -Werror \
      -DCT_PRODUCT_BUILD=1 -UCT_QUERY_FIXTURE -UCT_LIVE_CHECK "$src/main.m" \
      -framework Cocoa -framework Security -framework ApplicationServices -o "$helper/Contents/MacOS/Controller Helper" &&
    pair_sign "$helper" && pair_sign "$app" &&
    "$pair_tools/check_controller_signature.sh" "$app" "$mode" "$id"
}
