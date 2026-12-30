#!/bin/zsh
# tools/fresh_run.sh <run> [SWITCH ...]: the native program under a name macOS has never seen (a small app around it, a new bundle id every time), so that nothing macOS kept from an earlier run can hide a
# compile. What macOS's graphics compiler makes for a program it keeps in that program's cache: tools/compiled.sh <run> counts it.
P="${0:A:h:h}"; N="$P/engine/dm/host/gen/01006A800016E000/native"; r="$1"; shift; id="local.player.smash.test.$r.$(date +%H%M%S)"; A="$P/build/engine/fresh-$r.app/Contents"
source "$P/tools/controller_sign.sh" || exit 1
source "$P/tools/run_guard.sh"; guard_program "$N" || exit 1   # (its copy is signed again below, and so looks new)
mkdir -p "$A/MacOS" "$P/build/runs/$r"; cp -c "$N" "$A/MacOS/dmhost.new" && mv -f "$A/MacOS/dmhost.new" "$A/MacOS/dmhost" || { echo "the program could not be copied"; exit 1; }
printf '<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><dict><key>CFBundleExecutable</key><string>dmhost</string><key>CFBundleIdentifier</key><string>%s</string><key>CFBundleName</key><string>Smash test</string><key>CFBundlePackageType</key><string>APPL</string><key>LSSupportsGameMode</key><false/><key>NSBluetoothAlwaysUsageDescription</key><string>Find and connect game controllers over Bluetooth.</string><key>NSHighResolutionCapable</key><true/></dict></plist>' "$id" > "$A/Info.plist"
pair_pack "${A:h}" "$id" || { echo "its copy could not be signed"; exit 1; }; echo "$id" > "$P/build/runs/$r/bundle-id"
exec "$P/tools/native_run.sh" "$r" HOST="fresh-$r.app/Contents/MacOS" "$@"
