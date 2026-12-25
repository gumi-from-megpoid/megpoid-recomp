#!/bin/bash
# The assembler, the linker and the C compiler of ps2dev for each kind of computer, with the libraries they need beside
# them: build/kits/ps2dev/{mac-arm64,mac-x64,linux-arm64,linux-x64,windows}. For tools/kit.sh; run on a Mac.
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
DL=$ROOT/build/toolchains/dl K=$ROOT/build/kits/ps2dev
mkdir -p "$DL" "$K"
sum() { grep " $1\$" "$ROOT/kit/downloads.txt" | cut -d' ' -f1 | grep . || { echo "kit/downloads.txt has no $1" >&2; exit 1; }; }
get() {
    [ -s "$DL/$2" ] || { echo "getting $2"; curl -fL --no-progress-meter --retry 3 -o "$DL/$2.part" "$1" && mv "$DL/$2.part" "$DL/$2"; }
    echo "$(sum "$2")  $DL/$2" | shasum -a 256 -c - >/dev/null || { echo "$2 is not what it should be"; exit 1; }
}
W=$(mktemp -d "$K/work.XXXXXX"); trap 'rm -rf "${W:?}"' EXIT
one() {     # <system> <ps2dev's name for it> [.exe]
    local A=ps2dev-$2.tar.gz D=$W/$1 E=${3:-}
    mkdir -p "$D/x" "$D/out"
    get "https://github.com/ps2dev/ps2dev/releases/download/v2.0.0/$A" "$A"
    if [ -n "$E" ]; then set -- "$1" ps2dev/ee/bin/mips64r5900el-ps2-elf-{as,ld.bfd}.exe; else set -- "$1" ps2dev/ee/mips64r5900el-ps2-elf/bin/{as,ld,ld.bfd}; fi
    tar -xf "$DL/$A" -C "$D/x" "${@:2}" "ps2dev/ee/libexec/gcc/mips64r5900el-ps2-elf/15.2.0/cc1$E"
    find "$D/x" \( -name "*as$E" -o -name '*as' \) -type f -exec cp {} "$D/out/as$E" \;
    find "$D/x" -name "*ld.bfd$E" -type f -exec cp {} "$D/out/ld$E" \;
    find "$D/x" -name "cc1$E" -type f -exec cp {} "$D/out/cc1$E" \;
}
mac() {     # <system> <conda-forge's name for it> <packages>...: those of Homebrew are for the newest macOS alone
    local D=$W/$1 p f l
    for p in "${@:3}"; do
        get "https://conda.anaconda.org/conda-forge/$2/$p.conda" "$2-$p.conda"
        mkdir "$D/conda"; (cd "$D/conda" && tar -xf "$DL/$2-$p.conda" && tar -xf pkg-*.tar.zst); cp -R "$D/conda/lib" "$D/x/"; rm -rf "$D/conda"
    done
    for f in gmp.10 mpfr.6 mpc.3 isl.23 zstd.1; do cp -L "$(find "$D/x" -name "lib$f.dylib" | head -1)" "$D/out/"; done
    chmod u+w "$D/out/"*
    for f in "$D/out/"*; do
        otool -L "$f" | awk 'NR>1{print $1}' | grep -E '^(@@|/opt|/usr/local|@rpath|@loader)' | while read -r l; do
            case $l in */libc++.1.dylib|*/libz.1.dylib) install_name_tool -change "$l" "/usr/lib/${l##*/}" "$f" 2>/dev/null; continue ;; esac
            [ -f "$D/out/${l##*/}" ] || { echo "$1: ${f##*/} needs $l"; exit 1; }
            install_name_tool -change "$l" "@loader_path/${l##*/}" "$f" 2>/dev/null
        done
        case $f in *.dylib) install_name_tool -id "@loader_path/${f##*/}" "$f" 2>/dev/null ;; esac
        codesign --force --sign - "$f" 2>/dev/null
    done
}
linux() {   # <system> <address> <Debian's name for the processor>
    local D=$W/$1 p n
    for p in m/mpclib3/libmpc3_1.2.1-2build1 m/mpfr4/libmpfr6_4.1.0-3build3 g/gmp/libgmp10_6.2.1+dfsg-3ubuntu1; do
        n=${p##*/}_$3.deb
        get "$2/pool/main/${p%/*}/$n" "$n"
        mkdir "$D/deb"; (cd "$D/deb" && tar -xf "$DL/$n" && tar -xf data.tar.*); cp -R "$D/deb/usr" "$D/x/"; rm -rf "$D/deb"
    done
    for n in libmpc.so.3 libmpfr.so.6 libgmp.so.10; do cp -L "$(find "$D/x" -name $n | head -1)" "$D/out/"; done
}
windows() {
    local D=$W/windows p
    for p in gmp-6.3.0-3 mpfr-4.2.2-5 mpc-1.4.1-1 isl-0.28-1 zstd-1.6.0-1 libiconv-1.19.1-1 libwinpthread-git-12.0.0.r747.g1a99f8514-1 libgcc-16.2.0-8; do
        p=mingw-w64-i686-$p-any.pkg.tar.zst
        get "https://mirror.msys2.org/mingw/mingw32/$p" "$p"
        tar -xf "$DL/$p" -C "$D/x"
    done
    for p in gmp-10 iconv-2 isl-23 mpc-3 mpfr-6 winpthread-1 gcc_s_dw2-1 zstd; do cp "$(find "$D/x" -name "lib$p.dll" | head -1)" "$D/out/"; done
}
one mac-arm64 macos-latest; mac mac-arm64 osx-arm64 gmp-6.3.0-hf5e55b1_3 mpfr-4.2.2-h72846b0_1 mpc-1.4.1-h071a35a_0 isl-0.27-gmp_h83dfb8b_2 zstd-1.6.0-hc9dc16f_0
one mac-x64 macos-15-intel; mac mac-x64 osx-64 gmp-6.3.0-h65442b7_3 mpfr-4.2.2-ha50206a_1 mpc-1.4.1-ha50206a_0 isl-0.27-gmp_hdaaeb15_2 zstd-1.6.0-h7710f1d_0
one linux-arm64 ubuntu-24.04-arm; linux linux-arm64 http://ports.ubuntu.com/ubuntu-ports arm64
one linux-x64 ubuntu-latest; linux linux-x64 http://archive.ubuntu.com/ubuntu amd64
one windows windows-latest .exe; windows
for s in mac-arm64 mac-x64 linux-arm64 linux-x64 windows; do rm -rf "${K:?}/$s"; mv "$W/$s/out" "$K/$s"; ls "$K/$s" | tr '\n' ' '; du -sh "$K/$s"; done
