#!/bin/bash
# Puts together what a player starts, with the game's files in it: dist/<system>/.
#   tools/package.sh <system>...      of what tools/cross.sh built; systems: see tools/deps.sh, and 3ds, ps2
# The game's files are yours alone, and so is all of dist/: give none of it to others.
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
NAME="Megpoid the Music#"
for SYSTEM; do
    FROM=$ROOT/build/out/$SYSTEM
    TO=$ROOT/dist/$SYSTEM
    mkdir -p "$TO"
    case $SYSTEM in
    android-*) "$ROOT/tools/apk.sh"; continue ;;
    3ds)    # the folder 3ds/ is what goes on the console's card
        "$ROOT/tools/3ds.sh"
        CARD="$TO/3ds/$NAME"
        mkdir -p "$CARD/data"
        cp "$ROOT/build/console/3ds/megpoid.3dsx" "$CARD/$NAME.3dsx"
        "$ROOT/console/tools/disc.sh" "$CARD/disc"
        cp "$ROOT/platform/3ds/README.txt" "$TO/README.txt" ;;
    ps2)    # a disc image, and the same as a folder for a USB drive
        "$ROOT/console/ps2/build.sh"
        USB="$TO/usb/$NAME"
        mkdir -p "$USB"
        cp "$ROOT/build/console/ps2/megpoid.elf" "$USB/$NAME.elf"
        "$ROOT/console/tools/disc.sh" "$USB/disc"
        "$ROOT/console/ps2/iso.sh" "$USB/$NAME.elf" "$USB/disc" "$TO/$NAME.iso"
        cp "$ROOT/platform/ps2/README.txt" "$TO/README.txt" ;;
    ps3)    # homebrew game folder structure for /dev_hdd0/game/MEGP06226
        "$ROOT/console/ps3/build.sh"
        GAME="$TO/MEGP06226/USRDIR"
        mkdir -p "$GAME/ms"
        cp "$ROOT/build/console/ps3/EBOOT.BIN" "$GAME/EBOOT.BIN"
        "$ROOT/console/tools/disc.sh" "$GAME/disc"
        cp "$ROOT/platform/ps3/README.txt" "$TO/README.txt" ;;
    mac-*)
        rsync -a --delete --exclude Contents/Resources/game "$FROM/$NAME.app" "$TO/"
        "$ROOT/tools/game_files.sh" "$TO/$NAME.app/Contents/Resources"
        codesign --force --sign - "$TO/$NAME.app" ;;
    ios-sim-*)      # tools/ios_sim.sh starts it
        rsync -a --delete --exclude /game "$FROM/$NAME.app/" "$TO/$NAME.app/"
        "$ROOT/tools/game_files.sh" "$TO/$NAME.app"
        codesign --force --sign - "$TO/$NAME.app" ;;
    ios-*)          # an .ipa. IDENTITY and PROFILE sign it; else what installs it has to
        W=$(mktemp -d "$ROOT/build/ipa.XXXXXX")
        trap 'rm -rf "${W:?}"' EXIT
        mkdir "$W/Payload"
        APP="$W/Payload/$NAME.app"
        cp -Rc "$FROM/$NAME.app" "$APP"
        "$ROOT/tools/game_files.sh" "$APP"
        if [ -n "${IDENTITY:-}" ]; then
            cp "${PROFILE:?the .mobileprovision that goes with IDENTITY}" "$APP/embedded.mobileprovision"
            security cms -D -i "$PROFILE" >"$W/profile.plist"
            plutil -extract Entitlements xml1 -o "$W/rights.plist" "$W/profile.plist"
            # The app takes the name the profile is for; one for every app (ending in *) leaves it as it is.
            ID=$(plutil -extract application-identifier raw "$W/rights.plist"); ID=${ID#*.}
            case $ID in *'*'*) ;; *) plutil -replace CFBundleIdentifier -string "$ID" "$APP/Info.plist" ;; esac
            codesign --force --sign "$IDENTITY" --entitlements "$W/rights.plist" "$APP"
        fi
        rm -f "$TO/$NAME.ipa"
        (cd "$W" && zip -q -1 -r "$TO/$NAME.ipa" Payload) ;;
    windows-*)
        cp "$FROM/$NAME.exe" "$TO/"
        "$ROOT/tools/game_files.sh" "$TO" ;;
    linux-*)
        cp "$FROM/$NAME" "$FROM/icon.png" "$ROOT/platform/linux/add-to-menu.sh" "$TO/"
        "$ROOT/tools/game_files.sh" "$TO" ;;
    esac
    echo "$SYSTEM: $TO"
done
