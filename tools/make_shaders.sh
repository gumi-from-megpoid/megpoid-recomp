#!/bin/bash
# Compile src/host/shaders for Vulkan into src/host/shaders_spv.h, which is kept with the source. After a change
# only. Needs glslc: Android's NDK has one, and Ubuntu's package of that name.
set -eu
cd "$(dirname "$0")/../src/host/shaders"
GLSLC=$(command -v glslc || ls ../../../build/toolchains/android-sdk/ndk/*/shader-tools/*/glslc | head -1)
{
    echo "/* Made by tools/make_shaders.sh of src/host/shaders. */"
    one() { echo "static const uint32_t $1[] = {"; shift; "$GLSLC" --target-env=vulkan1.0 -O -mfmt=num -o - "$@"; echo "};"; }
    one GAME_VERT game.vert
    for l in 0 1 2 3; do one GAME_FRAG$l -DLOOK=$l game.frag; done
    one FLAT_VERT flat.vert
    for l in 0 1; do one FLAT_FRAG$l -DSOLID=$l flat.frag; done
    one FT_SURF_VERT ft_surface.vert
    for l in 0 1 2; do one FT_SURF_FRAG$l -DLOOK=$l ft_surface.frag; done
    one FT_FULL_VERT ft_full.vert
    one FT_BRIGHT_FRAG ft_bright.frag
    one FT_DOWN_FRAG -DUP=0 ft_blur.frag
    one FT_UP_FRAG -DUP=1 ft_blur.frag
    one FT_TONE_FRAG ft_tone.frag
} > ../shaders_spv.h
