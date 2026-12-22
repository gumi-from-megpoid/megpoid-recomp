#!/bin/sh
# Run the game after tools/build.sh.
#   tools/run.sh [seconds]      0 or nothing runs until the window is closed
# HIDDEN=1 runs with no window or sound, for tests. MEGPOID_RENDERER=software draws without the GPU.
ROOT=$(cd "$(dirname "$0")/.." && pwd)
[ -z "${HIDDEN:-}" ] || export MEGPOID_HIDDEN=1 SDL_AUDIO_DRIVER=dummy
exec "$ROOT/build/game/megpoid" "$ROOT/build/game/prepared.elf" "${MEGPOID_DISC:-$ROOT/build/disc}" "${MEGPOID_DATA:-$ROOT/data}" "${1:-0}"
