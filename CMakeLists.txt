cmake_minimum_required(VERSION 3.16)
project(MegpoidRecomp C)
if(NOT APPLE)
    message(FATAL_ERROR "The renderer, the redrawn text and the settings menu are written for macOS (Metal, Core Text)")
endif()
enable_language(OBJC)
set(CMAKE_OSX_DEPLOYMENT_TARGET 14.0 CACHE STRING "")   # CAMetalDisplayLink

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# Generated code relies on MIPS arithmetic: wrapping integers, memory accessed as any type.
add_compile_options(-fwrapv -fno-strict-aliasing)

set(PSPRECOMP_REAL_THREADS ON CACHE BOOL "The game needs real guest threads" FORCE)

# FFmpeg decodes the songs (ATRAC3plus) and the opening movie.
find_path(FFMPEG_INCLUDE libavcodec/avcodec.h REQUIRED)
find_library(AVCODEC avcodec REQUIRED)
find_library(AVUTIL avutil REQUIRED)
find_library(AVFORMAT avformat REQUIRED)
find_library(SWRESAMPLE swresample REQUIRED)
set(PSPRECOMP_FFMPEG_INCLUDE "${FFMPEG_INCLUDE}" CACHE PATH "" FORCE)

add_subdirectory(third_party/psprecomp)
# The renderer is psprecomp's with parts replaced: src/host/render_soft.c includes the original.
get_target_property(TOOLKIT_SOURCES psprecomp SOURCES)
list(REMOVE_ITEM TOOLKIT_SOURCES src/render.c src/hle/mpeg.c src/hle/sascore.c)
set_property(TARGET psprecomp PROPERTY SOURCES ${TOOLKIT_SOURCES})
target_sources(psprecomp PRIVATE "${CMAKE_SOURCE_DIR}/src/host/render_soft.c" "${CMAKE_SOURCE_DIR}/src/host/sas.c")
# Its sound mixer has no noise, reverb or true envelopes; src/host/sas.c does all of it.
# The movie player keeps at most 256 pictures waiting and drops the oldest. The opening movie starts
# with pictures so small that more fit in the game's buffer, and the first ones, which the decoder
# needs, were lost. Same source, longer queue.
set(TOOLKIT_MPEG "${CMAKE_SOURCE_DIR}/third_party/psprecomp/src/hle/mpeg.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${TOOLKIT_MPEG}")
file(READ "${TOOLKIT_MPEG}" MPEG_TEXT)
string(REGEX REPLACE "(#define QUEUE +)256\n" "\\12048\n" MPEG_LONGER "${MPEG_TEXT}")
if(MPEG_LONGER STREQUAL MPEG_TEXT)
    message(FATAL_ERROR "psprecomp's mpeg.c no longer has the queue of 256 this build lengthens")
endif()
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/mpeg.c" CONTENT "${MPEG_LONGER}" @ONLY)
target_sources(psprecomp PRIVATE "${CMAKE_BINARY_DIR}/mpeg.c")
if(NOT WIN32)
    # psprecomp's movie player loads FFmpeg the Windows way; src/compat stands in for that.
    get_filename_component(FFMPEG_LIB_DIR "${AVCODEC}" DIRECTORY)
    set_property(SOURCE "${CMAKE_BINARY_DIR}/mpeg.c" TARGET_DIRECTORY psprecomp APPEND PROPERTY
        COMPILE_OPTIONS "-I${CMAKE_SOURCE_DIR}/src/compat;-DMEGPOID_FFMPEG_LIB_DIR=\"${FFMPEG_LIB_DIR}\"")
endif()

# Written by tools/build.sh. It is derived from the game, so it stays under build/. Until it
# exists only the recompiler is built, which is what generates it.
set(MEGPOID_GEN_DIR "${CMAKE_BINARY_DIR}/generated" CACHE PATH "Generated C")
file(GLOB MEGPOID_GEN CONFIGURE_DEPENDS "${MEGPOID_GEN_DIR}/*.c")

if(MEGPOID_GEN)
    find_package(SDL3 REQUIRED CONFIG)
    find_package(Threads REQUIRED)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(TABLES "${CMAKE_SOURCE_DIR}/src/text/english.tsv" "${CMAKE_SOURCE_DIR}/src/text/pictures.tsv" "${CMAKE_SOURCE_DIR}/src/art/art.tsv")
    set(MADE "${CMAKE_BINARY_DIR}/tables/english.h" "${CMAKE_BINARY_DIR}/tables/art_table.h")
    add_custom_command(OUTPUT ${MADE}
        COMMAND Python3::Interpreter -I "${CMAKE_SOURCE_DIR}/tools/make_tables.py" ${MADE} ${TABLES}
        DEPENDS ${TABLES} tools/make_tables.py)
    # The game's code is a library of its own, so that changing the host never recompiles it.
    add_library(megpoid_game STATIC ${MEGPOID_GEN})
    target_include_directories(megpoid_game PRIVATE "${MEGPOID_GEN_DIR}" src/host)
    target_link_libraries(megpoid_game PUBLIC psprecomp)
    target_compile_definitions(megpoid_game PRIVATE PSPRECOMP_FAST_MEMORY)
    target_compile_options(megpoid_game PRIVATE -O2 -w)

    set(HOST main.c window.c input.c settings.c menu.m script.c screen.c render_metal.m art.m
        enlarge.c text.c firmware.c atrac.c audio.c preempt.c state.c discord.c
        mods.c song.m bimv.c archive.c audio_file.c)
    list(TRANSFORM HOST PREPEND src/host/)
    add_executable(megpoid ${HOST} ${MADE})
    set_target_properties(megpoid PROPERTIES OBJC_STANDARD 11)
    target_compile_options(megpoid PRIVATE $<$<COMPILE_LANGUAGE:OBJC>:-fobjc-arc>)
    target_compile_definitions(megpoid PRIVATE MEGPOID_FONTS="${CMAKE_SOURCE_DIR}/assets/fonts")
    target_include_directories(megpoid PRIVATE "${FFMPEG_INCLUDE}" "${CMAKE_BINARY_DIR}/tables")
    target_link_libraries(megpoid PRIVATE megpoid_game SDL3::SDL3 ${AVFORMAT} ${AVCODEC} ${SWRESAMPLE} ${AVUTIL} Threads::Threads
        "-framework Foundation" "-framework Metal" "-framework QuartzCore" "-framework CoreGraphics" "-framework CoreText" "-framework ImageIO")
endif()

# tests/sas.sh
add_executable(sas_test EXCLUDE_FROM_ALL tests/sas_test.c)
target_link_libraries(sas_test PRIVATE psprecomp)

# It includes psprecomp's render.c, which leaves a field of its tables out.
set_source_files_properties(src/host/render_soft.c TARGET_DIRECTORY psprecomp PROPERTIES COMPILE_OPTIONS -Wno-missing-field-initializers)
