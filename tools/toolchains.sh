#!/bin/bash
# What building and testing for the other systems takes, on a Mac: into build/toolchains. What is there is left alone.
#   tools/toolchains.sh <part>...
#     libraries   the sources of SDL3 and FFmpeg, for tools/deps.sh; every system but the consoles needs them
#     windows     the compiler llvm-mingw
#     linux       the virtual machine "megpoid" (Lima), with what tools/linux_setup.sh puts in it
#     android     the SDK, the NDK and an emulator; asks you to accept Google's licences. Needs brew install openjdk@25
#     3ds         the machine as well, and in it devkitPro's container; the emulator Azahar
#     ps2         ps2dev; the emulator Play!, which needs no BIOS
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
T=$ROOT/build/toolchains
[ $# -gt 0 ] || { sed -n 2,10p "$0"; exit 2; }
ARM=0; [ "$(uname -m)" = arm64 ] && ARM=1
mkdir -p "$T/dl"

get() { [ -s "$T/dl/$2" ] || { echo "getting $2"; curl -fL --no-progress-meter --retry 3 -o "$T/dl/$2.part" "$1" && mv "$T/dl/$2.part" "$T/dl/$2"; }; }
# unpack <archive> <folder> [levels of folders to leave out]: whole or not at all
unpack() {
    [ ! -e "$T/$2" ] || return 0
    mkdir -p "$T/$2.new"
    case $1 in *.zip) unzip -q -o "$T/dl/$1" -d "$T/$2.new" ;; *) tar -xf "$T/dl/$1" -C "$T/$2.new" --strip-components="${3:-0}" ;; esac
    mv "$T/$2.new" "$T/$2"
}
brewed() { for p; do brew list "$p" >/dev/null 2>&1 || brew install "$p"; done; }
machine() {
    brewed lima
    limactl list -q | grep -qx megpoid || limactl create --name=megpoid --tty=false --vm-type=vz --rosetta --cpus=8 --memory=6 --disk=60 --mount "$ROOT:w" --mount-type=virtiofs template:ubuntu-24.04
    [ "$(limactl list -f '{{.Status}}' megpoid)" = Running ] || limactl start --tty=false megpoid
}

for PART; do
    case $PART in
    libraries)
        brewed cmake ninja
        get https://github.com/libsdl-org/SDL/releases/download/release-3.4.22/SDL3-3.4.22.tar.gz sdl3.tar.gz
        get https://ffmpeg.org/releases/ffmpeg-9.1.tar.xz ffmpeg.tar.xz
        unpack sdl3.tar.gz sdl3-src 1
        unpack ffmpeg.tar.xz ffmpeg-src 1 ;;
    windows)
        get https://github.com/mstorsjo/llvm-mingw/releases/download/20261215/llvm-mingw-20261215-ucrt-macos-universal.tar.xz llvm-mingw.tar.xz
        unpack llvm-mingw.tar.xz llvm-mingw 1 ;;
    linux)
        machine
        limactl shell --workdir / megpoid -- sudo bash "$ROOT/tools/linux_setup.sh" ;;
    android)
        [ -n "${JAVA_HOME:-}" ] || export JAVA_HOME=$(brew --prefix openjdk@25)/libexec/openjdk.jdk/Contents/Home
        get https://dl.google.com/android/repository/commandlinetools-mac-15641748_latest.zip cmdline.zip
        unpack cmdline.zip android-cmdline
        "$T/android-cmdline/cmdline-tools/bin/sdkmanager" --sdk_root="$T/android-sdk" platform-tools "platforms;android-36" "build-tools;36.0.0" \
            "ndk;28.2.13676358" emulator "system-images;android-36;google_apis;$([ $ARM = 1 ] && echo arm64-v8a || echo x86_64)" ;;
    3ds)
        machine
        limactl shell --workdir / megpoid -- nerdctl pull -q devkitpro/devkitarm
        A=$([ $ARM = 1 ] && echo arm64 || echo x86_64)
        get "https://github.com/azahar-emu/azahar/releases/download/2127.1.1/azahar-macos-$A-2127.1.1.zip" azahar.zip
        unpack azahar.zip azahar ;;
    ps2)
        brewed libmpc isl mpfr gmp
        get "https://github.com/ps2dev/ps2dev/releases/download/v2.0.0/ps2dev-macos-$([ $ARM = 1 ] && echo latest || echo 15-intel).tar.gz" ps2dev.tar.gz
        unpack ps2dev.tar.gz ps2dev
        get https://purei.org/downloads/play/stable/0.72/Play.dmg Play.dmg
        [ -d "$T/play/Play.app" ] || {
            mkdir -p "$T/play"; M=$(mktemp -d)
            hdiutil attach -quiet -nobrowse -readonly -mountpoint "$M" "$T/dl/Play.dmg"
            cp -R "$M/Play.app" "$T/play/"; hdiutil detach -quiet "$M"
        } ;;
    ps3)
        machine
        limactl shell --workdir / megpoid -- nerdctl pull -q ps3dev/psl1ght ;;
    *) echo "toolchains.sh: no part \"$PART\""; exit 2 ;;
    esac
    echo "$PART: there"
done
