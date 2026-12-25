#!/bin/bash
# What a player's computer needs to make the game of their disc, for one system: build/kits/<system>. A compiler (Zig),
# Python, psprecomp's recompiler, the headers, and for the consoles what tools/kit_consoles.sh made. There is nothing of the game in it.
#   tools/kit.sh mac-arm64|mac-x64|windows-x64|windows-x86|windows-arm64|linux-x64|linux-arm64|linux-x86
# tools/cross.sh with PLAYER=1 comes first: it builds the recompiler too.
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
SYSTEM=$1
T=$ROOT/build/toolchains
FROM=$ROOT/build/player/$SYSTEM
K=$ROOT/build/kits/$SYSTEM
ZIG=0.17.1 PY=3.13.18 PYDAY=20261215
[ -f "$FROM/kit.txt" ] || { echo "first: PLAYER=1 tools/cross.sh $SYSTEM"; exit 1; }
E=
case $SYSTEM in
mac-arm64) Z=aarch64-macos P=aarch64-apple-darwin ;;
mac-x64) Z=x86_64-macos P=x86_64-apple-darwin ;;
windows-x64) Z=x86_64-windows P=x86_64-pc-windows-msvc E=.exe ;;
windows-x86) Z=x86-windows P=i686-pc-windows-msvc E=.exe ;;
windows-arm64) Z=aarch64-windows P=aarch64-pc-windows-msvc E=.exe ;;
linux-x64) Z=x86_64-linux P=x86_64-unknown-linux-gnu ;;
linux-arm64) Z=aarch64-linux P=aarch64-unknown-linux-gnu ;;
linux-x86) Z=x86-linux P= ;;              # Python is not made for it: the system's own, if there is one
*) sed -n 2,6p "$0"; exit 2 ;;
esac
mkdir -p "$T/dl" "$K"
# get <address> <name> <sha256, or none>
get() {
    [ -s "$T/dl/$2" ] || { echo "getting $2"; curl -fL --no-progress-meter --retry 3 -o "$T/dl/$2.part" "$1" && mv "$T/dl/$2.part" "$T/dl/$2"; }
    [ -z "$3" ] || echo "$3  $T/dl/$2" | shasum -a 256 -c - >/dev/null || { echo "$2 is not what it should be"; rm -f "$T/dl/$2"; exit 1; }
}
sum() { grep " $1\$" "$ROOT/kit/downloads.txt" | cut -d' ' -f1 | grep . || { echo "kit/downloads.txt has no $1" >&2; exit 1; }; }

if [ ! -x "$K/zig/zig$E" ] || [ "$(cat "$K/zig/version" 2>/dev/null)" != $ZIG ]; then
    A=zig-$Z-$ZIG.tar.xz; [ -z "$E" ] || A=zig-$Z-$ZIG.zip
    get "https://ziglang.org/download/$ZIG/$A" "$A" "$(sum "$A")"
    rm -rf "$K/zig" "$K/zig.new"; mkdir "$K/zig.new"
    tar -xf "$T/dl/$A" -C "$K/zig.new" --strip-components=1
    # Only C is compiled, and only a library linked: most of its own library stays out.
    (cd "$K/zig.new" && rm -rf doc lib/docs lib/libcxx lib/libcxxabi lib/libtsan lib/libunwind lib/init lib/compiler && cd lib/libc && find . -mindepth 1 -maxdepth 1 ! -name darwin -exec rm -rf {} +)
    [ "${SYSTEM%%-*}" = mac ] || rm -rf "$K/zig.new/lib/libc" "$K/zig.new/lib/std/crypto/testdata"
    echo $ZIG > "$K/zig.new/version"
    mv "$K/zig.new" "$K/zig"
fi
if [ -n "$P" ] && [ ! -d "$K/python" ]; then
    A=cpython-$PY+$PYDAY-$P-install_only_stripped.tar.gz
    get "https://github.com/astral-sh/python-build-standalone/releases/download/$PYDAY/$A" "$A" "$(sum "$A")"
    rm -rf "$K/python.new"; mkdir "$K/python.new"
    tar -xf "$T/dl/$A" -C "$K/python.new" --strip-components=1
    (cd "$K/python.new"
     rm -rf include share tcl libs/*.a Scripts DLLs/tcl* DLLs/tk* DLLs/_tkinter* DLLs/sqlite3* DLLs/_sqlite3* DLLs/libcrypto* DLLs/libssl* DLLs/_ssl*
     # On a Mac's disk lib is Lib, too, where thread* would be Python's own threading.
     [ ! -d lib/python3.13 ] || rm -rf lib/tcl* lib/tk* lib/itcl* lib/thread* lib/pkgconfig
     for l in lib/python3.13 Lib; do [ ! -d $l ] || (cd $l && rm -rf test idlelib tkinter turtledemo ensurepip site-packages/* lib2to3 pydoc_data config-* lib-dynload/_tkinter* lib-dynload/_test*); done
     find . -name __pycache__ -type d -prune -exec rm -rf {} +
     for m in threading tempfile subprocess ctypes/__init__ concurrent/futures/thread; do ls lib/python3.13/$m.py Lib/$m.py 2>/dev/null | grep -q . || { echo "kit.sh: $m.py is missing"; exit 1; }; done)
    mv "$K/python.new" "$K/python"
fi
rm -rf "$K/c" "$K/host" "$K/psprecomp" "$K/tools"
mkdir -p "$K/psprecomp/psprecomp" "$K/host" "$K/tools"
cp -R "$ROOT/kit/c" "$K/c"
while read -r f; do case $f in
    third_party/psprecomp/include/*) cp "$ROOT/$f" "$K/psprecomp/psprecomp/" ;;
    src/host/*) cp "$ROOT/$f" "$K/host/" ;;
esac; done < "$ROOT/kit/headers.txt"
cp "$ROOT/kit/make.py" "$ROOT/kit/consoles.py" "$K/"
rm -rf "$K/3ds" "$K/ps2" "$K/include"
C=$ROOT/build/kits/consoles
if [ -f "$C/3ds/megpoid.smdh" ]; then
    cp -R "$C/3ds" "$C/include" "$K/"
    cp "$C/tools/"* "$K/tools/"
    cp "$FROM/console_files$E" "$K/tools/files$E"
    case $SYSTEM in windows-*) B=windows ;; *) B=$SYSTEM ;; esac
    # there is none of ps2dev for a Linux of 32 bits
    [ ! -d "$ROOT/build/kits/ps2dev/$B" ] || { cp -R "$C/ps2" "$K/"; cp -R "$ROOT/build/kits/ps2dev/$B" "$K/ps2/bin"; }
else
    echo "kit.sh: without the consoles: tools/kit_consoles.sh and tools/kit_ps2dev.sh make what is needed for them"
fi
cp "$ROOT/tools/fix_generated.py" "$K/tools/"
cp "$FROM/kit.txt" "$K/"
echo "${SYSTEM#*-}" > "$K/system.txt"
cp "$FROM/third_party/psprecomp/tools/allegrexrecomp/allegrexrecomp$E" "$K/tools/recompile$E"
if [ -n "$E" ]; then
    { echo 'LIBRARY "Megpoid the Music#.exe"'; echo EXPORTS; cat "$ROOT/kit/exports.txt"; } > "$K/exports.def"
    # Data of another program is reached another way there, and has to be marked.
    sed -i '' -E 's/^extern (.*(psp_cpu|psp_mem|preempt_due|preempt_calls);)/__declspec(dllimport) extern \1/' "$K/psprecomp/psprecomp/"*.h "$K/host/"*.h
    [ "$(cat "$K/psprecomp/psprecomp/"*.h "$K/host/"*.h | grep -c '^__declspec(dllimport)')" = 4 ] || { echo "kit.sh: not all data is marked for Windows"; grep -n dllimport -r "$K/psprecomp" "$K/host"; exit 1; }
fi
echo "$SYSTEM: $(du -sh "$K" | cut -f1) in $K"
