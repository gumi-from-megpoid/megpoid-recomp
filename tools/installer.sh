#!/bin/bash
# What can be given to others: an installer for each system, into dist/installers. There is nothing of the game in them. The program
# asks for the player's own disc image and makes the game of that (src/setup, kit/make.py).
#   tools/installer.sh <system>...|all     systems: see tools/deps.sh
# First: PLAYER=1 tools/cross.sh <system>, and for computers tools/kit_consoles.sh, tools/kit_ps2dev.sh and tools/kit.sh <system>.
# Those for Windows are put together in the Lima machine "megpoid" with NSIS (apt-get install nsis).
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
"$ROOT/build/venv/bin/python3" -c "import numpy" 2>/dev/null || "$ROOT/build/venv/bin/python3" -m pip install -q numpy
NAME="Megpoid the Music#" FILE=Megpoid-the-Music
OUT=$ROOT/dist/installers
mkdir -p "$OUT" "$ROOT/build/installers"
VERSION=$(cat "$ROOT/VERSION")
"$ROOT/tools/version.sh" check
[ "${1:-}" != all ] || set -- mac-arm64 mac-x64 windows-x64 windows-x86 windows-arm64 linux-x64 linux-arm64 linux-x86 android-arm64 ios-arm64
[ $# -gt 0 ] || { sed -n 2,7p "$0"; exit 2; }
# What Python leaves behind when a kit is tried out holds the paths of this computer.
tidy() { find "$1" -name __pycache__ -type d -prune -exec rm -rf {} +; }
clone() { cp -Rc "$1" "$2" 2>/dev/null || cp -R "$1" "$2"; }
for SYSTEM; do
    FROM=$ROOT/build/player/$SYSTEM KIT=$ROOT/build/kits/$SYSTEM W=$ROOT/build/installers/$SYSTEM
    [ -f "$FROM/kit.txt" ] || { echo "first: PLAYER=1 tools/cross.sh $SYSTEM"; exit 1; }
    case $SYSTEM in android-*|ios-*) ;; *)
        # the code made on the player's computer has to fit the program it comes with
        cmp -s "$FROM/kit.txt" "$KIT/kit.txt" || { echo "the kit is not of this build: tools/kit.sh $SYSTEM"; exit 1; } ;;
    esac
    grep -q "\"$VERSION\"" "$FROM/tables/version.h" || { echo "$SYSTEM was built as another version: PLAYER=1 tools/cross.sh $SYSTEM"; exit 1; }
    rm -rf "${W:?}"; mkdir -p "$W"
    case $SYSTEM in
    mac-*)
        TO=$OUT/$FILE-$SYSTEM.dmg APP="$W/disk/$NAME.app"
        mkdir "$W/disk"
        clone "$FROM/$NAME.app" "$APP"
        rm -rf "$APP/Contents/Resources/game" "$APP/Contents/Resources/kit"
        clone "$KIT" "$APP/Contents/Resources/kit"; tidy "$APP/Contents/Resources/kit"
        "$ROOT/tools/licenses.sh" "$APP/Contents/Resources/licenses" kit
        find "$APP" -name .DS_Store -delete
        codesign --force --sign "${IDENTITY:--}" "$APP"
        codesign --verify --strict "$APP"
        cp "$ROOT/platform/mac/README.txt" "$W/disk/"
        ln -s /Applications "$W/disk/Applications"
        rm -f "$TO"
        hdiutil create -quiet -fs HFS+ -format ULMO -volname "$NAME" -srcfolder "$W/disk" "$TO"
        CHECK=$W/disk ;;
    windows-*)
        TO=$OUT/$FILE-$SYSTEM-setup.exe
        mkdir "$W/files"
        cp "$FROM/$NAME.exe" "$W/files/"
        clone "$FROM/fonts" "$W/files/fonts"
        clone "$KIT" "$W/files/kit"; tidy "$W/files/kit"
        "$ROOT/tools/licenses.sh" "$W/files/licenses" kit
        find "$W/files" -name .DS_Store -delete
        cp "$ROOT/platform/windows/installer.nsi" "$ROOT/build/icons/megpoid.ico" "$W/"
        limactl shell --workdir "$W" megpoid -- makensis -V2 -DARCH="${SYSTEM#windows-}" -DVERSION="$VERSION" -DOUT="$W/setup.exe" installer.nsi
        mv "$W/setup.exe" "$TO"
        CHECK=$W/files ;;
    linux-*)
        TO=$OUT/$FILE-$SYSTEM.run
        mkdir "$W/files"
        cp "$FROM/$NAME" "$FROM/icon.png" "$ROOT/platform/linux/add-to-menu.sh" "$ROOT/platform/linux/uninstall.sh" "$W/files/"
        clone "$FROM/fonts" "$W/files/fonts"
        clone "$KIT" "$W/files/kit"; tidy "$W/files/kit"
        "$ROOT/tools/licenses.sh" "$W/files/licenses" kit
        find "$W/files" -name .DS_Store -delete
        COPYFILE_DISABLE=1 tar --no-xattrs --uid 0 --gid 0 --numeric-owner -cf - -C "$W/files" . | xz -T0 -6 > "$W/files.tar.xz"
        SUM=$(shasum -a 256 "$W/files.tar.xz" | cut -d' ' -f1)
        SIZE=$(du -sm "$W/files" | cut -f1)
        sed -e "s/@SUM@/$SUM/; s/@SIZE@/$SIZE/; s/@VERSION@/$VERSION/; s/@ARCH@/${SYSTEM#linux-}/" "$ROOT/platform/linux/installer.sh" > "$W/head"
        sed -i '' "s/@LINES@/$(($(wc -l < "$W/head") + 1))/" "$W/head"
        cat "$W/head" "$W/files.tar.xz" > "$TO"
        chmod +x "$TO"
        CHECK=$W/files ;;
    android-*)
        TO=$OUT/$FILE-$SYSTEM.apk
        PLAYER=1 TO=$TO KEEP=$W/files "$ROOT/tools/apk.sh"
        CHECK=$W/files ;;
    ios-*)
        TO=$OUT/$FILE-$SYSTEM.ipa APP="$W/Payload/$NAME.app"
        mkdir "$W/Payload"
        clone "$FROM/$NAME.app" "$APP"
        rm -rf "$APP/game"
        "$ROOT/tools/licenses.sh" "$APP/licenses"
        find "$APP" -name .DS_Store -delete
        rm -f "$TO"
        (cd "$W" && zip -q -9 -r "$TO" Payload)
        CHECK=$W/Payload ;;
    esac
    [ -z "$(find "$CHECK" -name __pycache__ | head -1)" ] || { echo "leftovers of Python in $CHECK"; exit 1; }
    "$ROOT/build/venv/bin/python3" -I "$ROOT/tools/nothing_of_the_game.py" "$CHECK" || { rm -f "$TO"; exit 1; }
    "$ROOT/build/venv/bin/python3" -I "$ROOT/tools/no_traces.py" "$CHECK" "$TO" || { rm -f "$TO"; exit 1; }
    rm -rf "${W:?}"
    echo "$SYSTEM: $(du -h "$TO" | cut -f1) $TO"
done
