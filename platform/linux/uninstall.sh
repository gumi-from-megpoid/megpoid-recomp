#!/bin/sh
# Takes Megpoid the Music# away again. Your saves and settings stay; --game removes the files made of your disc image, too.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
data=${XDG_DATA_HOME:-$HOME/.local/share}
[ -f "$here/add-to-menu.sh" ] || { echo "This is not the folder it was installed to."; exit 1; }
rm -f "$data/applications/megpoid-the-music-sharp.desktop"
if [ "${1:-}" = --game ]; then rm -rf "$data/Megpoid the Music#/game"; fi
rm -rf "$here/kit" "$here/fonts" "$here/licenses"
rm -f "$here/Megpoid the Music#" "$here/icon.png" "$here/add-to-menu.sh" "$here/uninstall.sh"
rmdir "$here" 2>/dev/null || true
echo "Megpoid the Music# is removed. Saves and settings are still in $data/Megpoid the Music#."
