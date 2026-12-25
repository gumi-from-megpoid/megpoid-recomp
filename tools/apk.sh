#!/bin/bash
# The Android app, of what tools/cross.sh android-arm64 built: dist/android-arm64/Megpoid the Music#.apk.
# It is signed with a key made here once, build/android.keystore. Keep that: an app is replaced only by one of the same key.
#   PLAYER=1: the one for others, of build/player, without the game (tools/installer.sh); TO: the file, KEEP: a folder for what is in it.
#   GAME=0 leaves the game's files out, for a quick try on a device that has them; DEBUG=1 lets adb look inside.
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
SDK=$ROOT/build/toolchains/android-sdk
T=$(ls -d "$SDK"/build-tools/* | tail -1)
JAR=$(ls "$SDK"/platforms/*/android.jar | tail -1)
P=$ROOT/platform/android
OUT=$ROOT/dist/android-arm64 FROM=$ROOT/build/out/android-arm64
[ -z "${PLAYER:-}" ] || FROM=$ROOT/build/player/android-arm64
TO=${TO:-$OUT/Megpoid the Music#.apk}
[ -n "${JAVA_HOME:-}" ] || export JAVA_HOME=$(brew --prefix openjdk@25)/libexec/openjdk.jdk/Contents/Home
export PATH=$JAVA_HOME/bin:$PATH
mkdir -p "$ROOT/build/apk" "$OUT"
W=$(mktemp -d "$ROOT/build/apk/work.XXXXXX")
trap 'rm -rf "${W:?}"' EXIT
mkdir -p "$W/res" "$W/gen" "$W/classes" "$W/root/lib/arm64-v8a" "$W/root/assets"
cp -R "$P/res/." "$W/res/"
cp -R "$ROOT/build/icons/android/." "$W/res/"
"$T/aapt2" compile --dir "$W/res" -o "$W/res.zip"
V=$(cat "$ROOT/VERSION")
IFS=. read -r MAJOR MINOR PATCH <<<"$V"
DBG=
[ "${DEBUG:-0}" = 0 ] || DBG=--debug-mode
"$T/aapt2" link $DBG -o "$W/base.apk" -I "$JAR" --manifest "$P/AndroidManifest.xml" --java "$W/gen" --version-name "$V" --version-code $((MAJOR * 10000 + MINOR * 100 + PATCH)) --min-sdk-version 26 --target-sdk-version 36 "$W/res.zip"
find "$ROOT/build/toolchains/sdl3-src/android-project/app/src/main/java" "$P/java" "$W/gen" -name '*.java' > "$W/sources"
javac -nowarn -source 11 -target 11 -classpath "$JAR" -d "$W/classes" @"$W/sources" 2>"$W/javac.log" || { cat "$W/javac.log"; exit 1; }
find "$W/classes" -name '*.class' > "$W/list"
"$T/d8" --release --min-api 26 --lib "$JAR" --output "$W/root" @"$W/list" 2>"$W/d8.log" || { cat "$W/d8.log"; exit 1; }
STRIP=$(ls "$SDK"/ndk/*/toolchains/llvm/prebuilt/*/bin/llvm-strip | tail -1)
"$STRIP" --strip-unneeded -o "$W/root/lib/arm64-v8a/libmain.so" "$FROM/libmain.so"
"$STRIP" --strip-unneeded -o "$W/root/lib/arm64-v8a/libSDL3.so" "$ROOT/build/deps/android-arm64/lib/libSDL3.so"
if [ -n "${PLAYER:-}" ] || [ "${GAME:-1}" = 1 ]; then
    if [ -n "${PLAYER:-}" ]; then
        cp -R "$ROOT/assets/fonts" "$W/root/assets/fonts"
        "$ROOT/tools/licenses.sh" "$W/root/assets/licenses"
    else
        "$ROOT/tools/game_files.sh" "$W/root/assets"
    fi
    (cd "$W/root/assets" && find . -type f | sed 's|^\./||' | sort | while IFS= read -r f; do printf '%s\t%s\n' "$(stat -f %z "$f")" "$f"; done) > "$W/files"
    { if [ -n "${PLAYER:-}" ]; then echo player; else shasum "$ROOT/build/game/prepared.elf" | cut -c1-12; fi; cat "$W/files"; } > "$W/root/assets/files.txt"
fi
# Nothing is packed: libraries are run from where they lie, and most of the rest is packed already.
cp "$W/base.apk" "$W/whole.apk"
(cd "$W/root" && zip -q -0 -r "$W/whole.apk" .)
"$T/zipalign" -f -P 16 4 "$W/whole.apk" "$W/aligned.apk"
KEYS=$ROOT/build/android.keystore
[ -f "$KEYS" ] || keytool -genkeypair -keystore "$KEYS" -storepass megpoid -keypass megpoid -alias megpoid -keyalg RSA -keysize 3072 -validity 20000 -dname "CN=Megpoid the Music" 2>/dev/null
"$T/apksigner" sign --ks "$KEYS" --ks-pass pass:megpoid --min-sdk-version 26 --v4-signing-enabled false --out "$TO" "$W/aligned.apk"
[ -z "${KEEP:-}" ] || cp -R "$W/root" "$KEEP"
ls -lh "$TO"
