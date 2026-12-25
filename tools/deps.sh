#!/bin/bash
# SDL3 and the parts of FFmpeg the game needs, as static libraries for one system: into build/deps/<system>.
#   tools/deps.sh mac-arm64|mac-x64|windows-x86|windows-x64|windows-arm64|linux-x86|linux-x64|linux-arm64|android-arm64|ios-arm64|ios-sim-arm64
# ONLY=ffmpeg leaves SDL3 as it is, and ONLY=sdl FFmpeg. Those for Linux are built on Linux. The sources are put in build/toolchains by tools/toolchains.sh.
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
SYSTEM=$1
T=$ROOT/build/toolchains
OUT=$ROOT/build/deps/$SYSTEM
WORK=${WORK:-$ROOT/build/deps/work}/$SYSTEM
JOBS=${JOBS:-4}
PATH=$PATH:$ROOT/build/venv/bin
[ -n "${ONLY:-}" ] || rm -rf "$OUT"
mkdir -p "$OUT" "$WORK/ffmpeg"

CMAKE=() FF=()
# kit/consoles.py makes the movie for the consoles anew, on a computer
MOVIE=(--enable-encoder=cinepak); case $SYSTEM in android-*|ios-*) MOVIE=(--disable-swscale) ;; esac
case $SYSTEM in
mac-*)
    A=${SYSTEM#mac-}; [ "$A" = x64 ] && A=x86_64
    CMAKE=(-DCMAKE_OSX_ARCHITECTURES=$A -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0)
    FF=(--cc=clang --arch=$A --target-os=darwin --enable-cross-compile --extra-cflags="-arch $A -mmacosx-version-min=14.0" --extra-ldflags="-arch $A -mmacosx-version-min=14.0") ;;
windows-*)
    case ${SYSTEM#windows-} in x86) A=i686 ;; x64) A=x86_64 ;; *) A=aarch64 ;; esac
    B=$T/llvm-mingw/bin
    CMAKE=(-DCMAKE_TOOLCHAIN_FILE="$ROOT/cmake/$SYSTEM.cmake")
    FF=(--cross-prefix="$B/$A-w64-mingw32-" --cc="$B/$A-w64-mingw32-clang" --arch=$A --target-os=mingw32 --enable-cross-compile) ;;
linux-*)
    case ${SYSTEM#linux-} in x86) A=i686 ;; x64) A=x86_64 ;; *) A=aarch64 ;; esac
    CMAKE=(-DCMAKE_TOOLCHAIN_FILE="$ROOT/cmake/$SYSTEM.cmake" -DSDL_UNIX_CONSOLE_BUILD=OFF)
    FF=(--cc="clang --target=$A-linux-gnu" --arch=$A --target-os=linux --enable-cross-compile --enable-pic --extra-ldflags=-fuse-ld=lld --ar=llvm-ar --nm=llvm-nm --ranlib=llvm-ranlib --strip=llvm-strip) ;;
android-arm64)
    NDK=$(echo "$T"/android-sdk/ndk/*)
    B=$(echo "$NDK"/toolchains/llvm/prebuilt/*/bin)
    CMAKE=(-DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 -DSDL_SHARED=ON -DSDL_STATIC=OFF)
    FF=(--cross-prefix="$B/llvm-" --cc="$B/aarch64-linux-android26-clang" --arch=aarch64 --target-os=android --enable-cross-compile --enable-pic) ;;
ios-*)
    . "$ROOT/tools/xcode.sh"
    SDK=iphoneos; FOR=arm64-apple-ios17.0
    [ "$SYSTEM" = ios-arm64 ] || { SDK=iphonesimulator; FOR=$FOR-simulator; }
    CMAKE=(-DCMAKE_TOOLCHAIN_FILE="$ROOT/cmake/$SYSTEM.cmake")
    FF=(--cc="xcrun -sdk $SDK clang -target $FOR" --arch=arm64 --target-os=darwin --enable-cross-compile --enable-pic) ;;
*) sed -n 2,5p "$0"; exit 2 ;;
esac

# SDL's Vulkan moves textures together in memory when it submits. One that another thread is just making has no owner yet, and that
# is a crash. Without it the gaps are used for new ones, as before.
VK=$T/sdl3-src/src/gpu/vulkan/SDL_gpu_vulkan.c
grep -q "NO_DEFRAG" "$VK" || perl -0pi -e 's/if \(\n(\s+)renderer->allocationsToDefragCount == 0 &&/if (\n$1false \/* NO_DEFRAG: tools\/deps.sh *\/ \&\&\n$1renderer->allocationsToDefragCount == 0 \&\&/' "$VK"
grep -q "NO_DEFRAG" "$VK" || { echo "deps.sh: SDL's Vulkan is another than expected: see VK"; exit 1; }

[ "${ONLY:-sdl}" != sdl ] || {
    cmake -S "$T/sdl3-src" -B "$WORK/sdl" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$OUT" -DSDL_SHARED=OFF -DSDL_STATIC=ON \
        -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF -DSDL_INSTALL_DOCS=OFF -DSDL_CAMERA=OFF "${CMAKE[@]}"
    cmake --build "$WORK/sdl" -j "$JOBS"
    cmake --install "$WORK/sdl"
} >"$WORK/sdl.log" 2>&1 || { echo "$SYSTEM: SDL failed, see $WORK/sdl.log"; tail -15 "$WORK/sdl.log"; exit 1; }
[ "${ONLY:-ffmpeg}" != ffmpeg ] || {
    cd "$WORK/ffmpeg"
    "$T/ffmpeg-src/configure" --prefix="$OUT" --enable-static --disable-shared --disable-programs --disable-doc --disable-everything --disable-autodetect \
        --disable-network --disable-avdevice --disable-avfilter --disable-x86asm --disable-debug --pkg-config=false \
        --enable-decoder=atrac3,atrac3p,h264,mp3float,mp3,aac,flac,vorbis,opus,alac,pcm_s16le,pcm_s24le,pcm_f32le,adpcm_ms \
        --enable-demuxer=mp3,flac,ogg,wav,aac,mov,oma,aiff --enable-parser=h264,mpegaudio,aac,flac,vorbis,opus --enable-protocol=file "${MOVIE[@]}" "${FF[@]}"
    make -j "$JOBS"
    make install
} >"$WORK/ffmpeg.log" 2>&1 || { echo "$SYSTEM: FFmpeg failed, see $WORK/ffmpeg.log"; tail -15 "$WORK/ffmpeg.log"; exit 1; }
echo "$SYSTEM: done"
