#!/bin/sh
# Build and run the sound mixer's test. Needs no game files.
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
PATH=$PATH:$ROOT/build/venv/bin   # where tools/build.sh puts CMake if there is none
mkdir -p "$ROOT/build/sas"
cmake -S "$ROOT" -B "$ROOT/build/sas" -G Ninja >/dev/null
cmake --build "$ROOT/build/sas" --target sas_test >"$ROOT/build/sas/sas.log" 2>&1 || { tail -30 "$ROOT/build/sas/sas.log"; exit 1; }
"$ROOT/build/sas/sas_test"
