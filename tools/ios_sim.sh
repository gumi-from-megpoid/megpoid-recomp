#!/bin/bash
# Installs and starts the iOS version in Xcode's simulator, after tools/package.sh ios-sim-arm64.
#   tools/ios_sim.sh ["<device>" [seconds]]     such as "iPhone 17"; the first iPhone there is if none is given.
#                                               With seconds it ends by itself, and prints its report
# The MEGPOID_ variables of the README's "For testing" are passed on. HEADLESS=1 does not open the simulator's window.
# The player's folder in the simulator is printed at the start.
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
. "$ROOT/tools/xcode.sh"
ID=recomp.megpoid.themusicsharp
APP="$ROOT/dist/ios-sim-arm64/Megpoid the Music#.app"
[ -d "$APP" ] || { echo "first: tools/package.sh ios-sim-arm64"; exit 1; }
DEVICE=${1:-$(xcrun simctl list devices available | sed -n 's/^ *\(iPhone[^(]*[^( ]\) (.*/\1/p' | head -1)}
xcrun simctl boot "$DEVICE" 2>/dev/null || true
xcrun simctl bootstatus "$DEVICE" >/dev/null
[ -n "${HEADLESS:-}" ] || open -a "$(xcode-select -p 2>/dev/null | grep Xcode || echo "${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}")/Applications/Simulator.app"
xcrun simctl install "$DEVICE" "$APP"
DATA="$(xcrun simctl get_app_container "$DEVICE" $ID data)/Documents"
echo "$DEVICE: $DATA"
while IFS='=' read -r k v; do export "SIMCTL_CHILD_$k=$v"; done < <(env | grep '^MEGPOID_')
xcrun simctl launch --terminate-running-process "$DEVICE" $ID
[ -n "${2:-}" ] || exit 0
sleep "$2"
xcrun simctl terminate "$DEVICE" $ID 2>/dev/null || true
grep -v '^ ' "$DATA/log.txt"
