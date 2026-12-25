#!/bin/sh
# Installs Megpoid the Music# for you alone, without root:  sh <this file> [--to <folder>] [--no-start]
# The game itself is not in here. The program asks for your own disc image of it (.iso) when it first starts.
set -eu
arch=@ARCH@ sum=@SUM@ size=@SIZE@
to=${XDG_DATA_HOME:-$HOME/.local/share}/megpoid-the-music start=1
while [ $# -gt 0 ]; do
    case $1 in
    --to) to=${2:?a folder}; shift 2 ;;
    --no-start) start=; shift ;;
    *) sed -n 2,3p "$0"; exit 2 ;;
    esac
done
say() { echo "$1"; [ -t 1 ] || [ -z "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ] || { command -v notify-send >/dev/null && notify-send "Megpoid the Music#" "$1"; } || true; }
fail() { say "$1"; exit 1; }
case $(uname -m) in x86_64|amd64) here="x64 x86" ;; aarch64|arm64) here=arm64 ;; i?86) here=x86 ;; *) here= ;; esac
case " $here " in *" $arch "*) ;; *) fail "This installer is for another processor ($arch). This computer's is $(uname -m)." ;; esac
command -v xz >/dev/null || fail "This needs the program xz (package xz or xz-utils)."
case $to in /*) ;; *) to=$PWD/$to ;; esac
if [ -e "$to" ] && [ ! -f "$to/uninstall.sh" ] && [ -n "$(ls -A "$to")" ]; then fail "There is something else in $to."; fi
mkdir -p "$to"
free=$(df -Pm "$to" | awk 'NR == 2 { print $4 }')
[ "$free" -gt $((size * 2)) ] || fail "There is not enough free space in $to."
say "Installing Megpoid the Music# @VERSION@ ..."
new=$(mktemp -d "$to.XXXXXX")
trap 'rm -rf "${new:?}"' EXIT
tail -n +@LINES@ "$0" > "$new/files.tar.xz"
[ "$(sha256sum < "$new/files.tar.xz" | cut -d' ' -f1)" = "$sum" ] || fail "This file is damaged. Please download it again."
mkdir "$new/files"
xz -dc "$new/files.tar.xz" | tar -xf - -C "$new/files" --no-same-owner
rm -rf "${to:?}"
mv "$new/files" "$to"
chmod 755 "$to"
"$to/add-to-menu.sh" >/dev/null
say "Megpoid the Music# is in your menu now, and in $to. To remove it: $to/uninstall.sh"
[ -z "$start" ] || [ -z "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ] || { trap - EXIT; rm -rf "${new:?}"; exec "$to/Megpoid the Music#"; }
exit 0
