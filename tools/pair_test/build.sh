#!/bin/bash
# Build both siblings. Only --live-check launches helpers, with silent Q only.
# PAIR_SIGN_ID may be supplied
# by the owner at signing time. Never echo signer details or save diagnostics.
set +x
set -euo pipefail
cd "$(dirname "$0")/../.."
out=build/pair-test
flags=(-arch arm64 -mmacosx-version-min=14.0 -fobjc-arc -Wall -Wextra -Werror
       -Iengine/dm/host -framework Cocoa -framework Security)
test_flags=(-framework GameController -framework CoreBluetooth -framework IOKit)
if [[ ${1:-} == --offline ]]; then
    out=${PAIR_OFFLINE_OUT:-$out}
    mkdir -p "$out"
    clang "${flags[@]}" "${test_flags[@]}" -framework IOBluetooth -framework QuartzCore tools/pair_test/classic.m engine/dm/host/save_sync.c -o "$out/classic"
    timeout -k 2 15 "$out/classic"
    clang "${flags[@]}" "${test_flags[@]}" tools/pair_test/offline.m -o "$out/offline"
    "$out/offline"
    clang "${flags[@]}" tools/pair_helper/offline.m -o "$out/helper-offline"
    "$out/helper-offline"
    exit
fi
mkdir -p "$out"
signer=${PAIR_SIGN_ID:--}
unset PAIR_SIGN_ID
case ${1:-} in
    --live-check)
        if [[ "$signer" == "-" ]]; then
            echo "The live check requires PAIR_SIGN_ID." >&2
            exit 2
        fi ;;
    '') ;;
    *) echo "Use --offline, --live-check or no argument" >&2; exit 2 ;;
esac
fixture_marker=CT_SILENT_QUERY_FIXTURE_ONLY
sign_controller_code() {
    local target=$1
    shift
    if ! codesign -f -s "$signer" -o runtime --timestamp=none "$@" "$target" >/dev/null 2>&1; then
        echo "Signing failed for ${target##*/}" >&2; exit 1
    fi
    codesign --verify --deep --strict "$target"
}
build_controller_bundle() {
    local name=$1 src=$2 ident=$3
    shift 3
    local app="$out/$name.app" info="$out/$name.app/Contents/Info.plist"
    mkdir -p "$app/Contents/MacOS"
    clang "${flags[@]}" "$@" -DCT_PRODUCT_BUILD=1 -UCT_QUERY_FIXTURE -UCT_LIVE_CHECK -O2 "$src/main.m" -o "$app/Contents/MacOS/$name"
    if LC_ALL=C grep -aqF "$fixture_marker" "$app/Contents/MacOS/$name"; then
        echo "Test-only code found in product" >&2; exit 1
    fi
    cp "$src/Info.plist" "$info"
    plutil -lint "$info"
    [[ $(plutil -extract CFBundleIdentifier raw "$info") == "$ident" ]]
    [[ $(plutil -extract CFBundleExecutable raw "$info") == "$name" ]]
    if [[ "$name" == "Controller Test" ]]; then
        [[ -n $(plutil -extract NSBluetoothAlwaysUsageDescription raw "$info") ]]
    else
        [[ $(plutil -extract LSUIElement raw "$info") == true ]]
        ! grep -q 'Bluetooth' "$info" || exit 1
        if otool -L "$app/Contents/MacOS/$name" | grep -E 'CoreBluetooth|IOBluetooth'; then exit 1; fi
    fi
    sign_controller_code "$app"
    local sig ent dr
    sig=$(codesign -dvv "$app" 2>&1)
    grep -Eq 'flags=.*[(,]runtime[,)]' <<< "$sig"
    ent=$(codesign -d --entitlements - --xml "$app" 2>/dev/null)
    [[ -z "$ent" ]]
    dr=$(codesign -d -r- "$app" 2>&1)
    if [[ "$signer" == "-" ]]; then
        grep -q 'Signature=adhoc' <<< "$sig"
        echo "Verified $name (ad hoc, hardened, no entitlements; hands-free disabled)"
    else
        [[ "$dr" != *cdhash* && "$dr" == *"identifier \"$ident\""* && "$dr" == *certificate* ]] ||
            { echo "Unstable signing requirement for $name" >&2; exit 1; }
        codesign --verify --strict -R="anchor apple generic and identifier \"$ident\"" "$app" 2>/dev/null
        echo "Verified $name (certificate and identifier, hardened, no entitlements)"
    fi
}
build_controller_bundle 'Controller Helper' tools/pair_helper local.player.controller-helper -framework ApplicationServices
build_controller_bundle 'Controller Test' tools/pair_test local.player.controller-test "${test_flags[@]}"
if [[ ${1:-} == --live-check ]]; then
    scratch=$(mktemp -d "$PWD/$out/live-check.XXXXXX")
    fixture="$scratch/Query Fixture.app"
    bin="$fixture/Contents/MacOS/Query Fixture"
    cleanup_query_fixture() {
        rm -f -- "$scratch/caller" "$bin" "$fixture/Contents/Info.plist" "$fixture/Contents/_CodeSignature/CodeResources"
        rmdir "$fixture/Contents/MacOS" "$fixture/Contents/_CodeSignature" "$fixture/Contents" "$fixture" "$scratch" 2>/dev/null || true
    }
    trap cleanup_query_fixture EXIT
    mkdir -p "$fixture/Contents/MacOS"
    cp tools/pair_helper/Info.plist "$fixture/Contents/Info.plist"
    plutil -replace CFBundleName -string 'Query Fixture' "$fixture/Contents/Info.plist"
    plutil -replace CFBundleExecutable -string 'Query Fixture' "$fixture/Contents/Info.plist"
    plutil -replace CFBundleIdentifier -string local.player.controller-query-fixture "$fixture/Contents/Info.plist"
    clang "${flags[@]}" -framework ApplicationServices -DCT_QUERY_FIXTURE=1 -O2 tools/pair_helper/main.m -o "$bin"
    LC_ALL=C grep -aqF "$fixture_marker" "$bin"
    if nm -u "$bin" | grep -E 'AXIsProcessTrustedWithOptions|AXUIElementPerformAction'; then exit 1; fi
    sign_controller_code "$fixture"
    clang "${flags[@]}" -DCT_LIVE_CHECK=1 -O2 tools/pair_helper/live_check.m -o "$scratch/caller"
    sign_controller_code "$scratch/caller" -i local.player.controller-test
    "$scratch/caller" "$PWD/$out/Controller Helper.app" "$fixture"
fi
