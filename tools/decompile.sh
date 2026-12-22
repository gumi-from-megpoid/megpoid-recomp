#!/bin/sh
# Decompile parts of the game with Ghidra (brew install ghidra).
#   tools/decompile.sh <out file> <address | callers:address>...
# The first run analyses the whole executable, which takes several minutes.
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
[ -n "${JAVA_HOME:-}" ] || export JAVA_HOME="$(brew --prefix openjdk@25)/libexec/openjdk.jdk/Contents/Home"
H=$(find -L "$(brew --prefix ghidra)" -name analyzeHeadless | head -1)
P=$ROOT/build/ghidra
mkdir -p "$P"
[ -d "$P/megpoid.rep" ] || "$H" "$P" megpoid -import "$ROOT/build/game/prepared.elf" -processor MIPS:LE:32:default >"$P/import.log" 2>&1
"$H" "$P" megpoid -process prepared.elf -noanalysis -readOnly -scriptPath "$ROOT/tools/ghidra" -postScript Decompile.java "$@" >"$P/decompile.log" 2>&1 || { tail -20 "$P/decompile.log"; exit 1; }
