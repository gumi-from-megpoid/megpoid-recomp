#!/bin/sh
# Puts the game in the menu of your desktop, with its icon. Run it again if you move the folder.
here=$(cd "$(dirname "$0")" && pwd)
to=${XDG_DATA_HOME:-$HOME/.local/share}/applications
mkdir -p "$to"
cat > "$to/megpoid-the-music-sharp.desktop" <<END
[Desktop Entry]
Type=Application
Name=Megpoid the Music#
Exec="$here/Megpoid the Music#"
Path=$here
Icon=$here/icon.png
Categories=Game;
StartupWMClass=Megpoid the Music#
END
echo "Megpoid the Music# is in the menu now."
