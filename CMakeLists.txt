cmake_minimum_required(VERSION 3.16)
project(MegpoidRecomp C)
# macOS and iOS (Metal), Windows (Direct3D 11), Linux and Android (Vulkan). To build for another system than this one, or for
# another processor, give a toolchain file of cmake/ and see tools/package.sh, which does all of it.
if(APPLE)
    enable_language(OBJC)
    set(CMAKE_OSX_DEPLOYMENT_TARGET 14.0 CACHE STRING "")   # CAMetalDisplayLink
endif()

# X.Y.Z, set with tools/version.sh; the release's git tag is vX.Y.Z.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/VERSION")
file(STRINGS "${CMAKE_SOURCE_DIR}/VERSION" MEGPOID_VERSION LIMIT_COUNT 1)
if(NOT MEGPOID_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
    message(FATAL_ERROR "VERSION has to be X.Y.Z")
endif()
string(REPLACE "." "," MEGPOID_VERSION_COMMAS "${MEGPOID_VERSION}")
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/tables/version.h" CONTENT "#define MEGPOID_VERSION \"${MEGPOID_VERSION}\"\n#define MEGPOID_VERSION_NUMBERS ${MEGPOID_VERSION_COMMAS},0\n" @ONLY)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# Generated code relies on MIPS arithmetic: wrapping integers, memory accessed as any type.
add_compile_options(-fwrapv -fno-strict-aliasing)

set(PSPRECOMP_REAL_THREADS ON CACHE BOOL "The game needs real guest threads" FORCE)

# FFmpeg decodes the songs (ATRAC3plus) and the opening movie. It and SDL3 come from tools/deps.sh, or from the system.
set(MEGPOID_DEPS "" CACHE PATH "Where tools/deps.sh put SDL3 and FFmpeg")
if(MEGPOID_DEPS)
    set(DEPS_ONLY PATHS "${MEGPOID_DEPS}" NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
endif()
find_path(FFMPEG_INCLUDE libavcodec/avcodec.h ${DEPS_ONLY} PATH_SUFFIXES include REQUIRED)
foreach(lib avformat avcodec swresample avutil)
    find_library(FF_${lib} ${lib} ${DEPS_ONLY} PATH_SUFFIXES lib REQUIRED)
    list(APPEND FFMPEG "${FF_${lib}}")
endforeach()
set(PSPRECOMP_FFMPEG_INCLUDE "${FFMPEG_INCLUDE}" CACHE PATH "" FORCE)

add_subdirectory(third_party/psprecomp)
# The renderer is psprecomp's with parts replaced: src/host/render_soft.c includes the original.
get_target_property(TOOLKIT_SOURCES psprecomp SOURCES)
# Its window and its renderer for OpenGL, both for Windows alone, are not used.
list(REMOVE_ITEM TOOLKIT_SOURCES src/render.c src/render_gl.c src/window.c src/hle/mpeg.c src/hle/ge.c src/hle/sascore.c)
set_property(TARGET psprecomp PROPERTY SOURCES ${TOOLKIT_SOURCES})
if(WIN32)
    get_target_property(TOOLKIT_LIBS psprecomp INTERFACE_LINK_LIBRARIES)
    list(REMOVE_ITEM TOOLKIT_LIBS xinput9_1_0 opengl32 gdi32)
    set_property(TARGET psprecomp PROPERTY INTERFACE_LINK_LIBRARIES ${TOOLKIT_LIBS})
endif()
target_sources(psprecomp PRIVATE "${CMAKE_SOURCE_DIR}/src/host/render_soft.c" "${CMAKE_SOURCE_DIR}/src/host/sas.c" "${CMAKE_SOURCE_DIR}/src/host/vtfm.c")
# One of its vector instructions is wrong: src/host/vtfm.c stands before it.
set_property(SOURCE "${CMAKE_SOURCE_DIR}/third_party/psprecomp/src/vfpu.c" TARGET_DIRECTORY psprecomp APPEND PROPERTY COMPILE_DEFINITIONS psp_vtfm=toolkit_vtfm)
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
# It loads FFmpeg the Windows way; src/compat stands in for that.
set_property(SOURCE "${CMAKE_BINARY_DIR}/mpeg.c" TARGET_DIRECTORY psprecomp APPEND PROPERTY COMPILE_OPTIONS "-I${CMAKE_SOURCE_DIR}/src/compat")

# Its GE leaves out the command that copies a part of a picture, by which the stage's screens show the stage.
set(TOOLKIT_GE "${CMAKE_SOURCE_DIR}/third_party/psprecomp/src/hle/ge.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${TOOLKIT_GE}")
file(READ "${TOOLKIT_GE}" GE_TEXT)
string(REPLACE "        default:\n            if (light_cmd(cmd, arg)) break;\n"
    "        case 0xEA: { void render_copy(const uint32_t *last, uint32_t arg); render_copy(g_ge.op_last, arg); break; }\n\n        default:\n            if (light_cmd(cmd, arg)) break;\n"
    GE_COPIES "${GE_TEXT}")
if(GE_COPIES STREQUAL GE_TEXT)
    message(FATAL_ERROR "psprecomp's ge.c no longer has the place where this build adds the copy")
endif()
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/ge.c" CONTENT "${GE_COPIES}" @ONLY)
target_sources(psprecomp PRIVATE "${CMAKE_BINARY_DIR}/ge.c")
set_property(SOURCE "${CMAKE_BINARY_DIR}/ge.c" TARGET_DIRECTORY psprecomp APPEND PROPERTY COMPILE_OPTIONS "-I${CMAKE_SOURCE_DIR}/third_party/psprecomp/src/hle")

if(ANDROID)
    target_compile_options(psprecomp PRIVATE -include "${CMAKE_SOURCE_DIR}/src/compat/android.h")
endif()
target_link_libraries(psprecomp PUBLIC ${FFMPEG})
if(UNIX AND NOT APPLE)
    target_link_libraries(psprecomp PUBLIC m)
elseif(WIN32)
    target_link_libraries(psprecomp PUBLIC bcrypt)
endif()

# Written by tools/build.sh. It is derived from the game, so it stays under build/. Until it
# exists only the recompiler is built, which is what generates it.
set(MEGPOID_GEN_DIR "${CMAKE_BINARY_DIR}/generated" CACHE PATH "Generated C")
file(GLOB MEGPOID_GEN CONFIGURE_DEPENDS "${MEGPOID_GEN_DIR}/*.c")

# For whoever builds this from their own copy the game's code is in the program. MEGPOID_PLAYER makes the other kind, which
# has nothing of the game in it and can be given to anyone: it makes what it needs of the player's disc (src/setup), and
# runs the game's code with src/host/code.c.
option(MEGPOID_PLAYER "A program without the game, for an installer" OFF)

if(MEGPOID_GEN OR MEGPOID_PLAYER)
    find_package(SDL3 REQUIRED CONFIG ${DEPS_ONLY})
    find_package(Threads REQUIRED)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(TABLES "${CMAKE_SOURCE_DIR}/src/text/english.tsv" "${CMAKE_SOURCE_DIR}/src/text/pictures.tsv" "${CMAKE_SOURCE_DIR}/src/art/art.tsv")
    set(MADE "${CMAKE_BINARY_DIR}/tables/english.h" "${CMAKE_BINARY_DIR}/tables/art_table.h")
    set(SJIS "${CMAKE_BINARY_DIR}/tables/sjis_table.h")
    add_custom_command(OUTPUT ${MADE}
        COMMAND Python3::Interpreter -I "${CMAKE_SOURCE_DIR}/tools/make_tables.py" ${MADE} ${TABLES}
        DEPENDS ${TABLES} tools/make_tables.py)
    add_custom_command(OUTPUT ${SJIS} COMMAND Python3::Interpreter -I "${CMAKE_SOURCE_DIR}/tools/make_sjis.py" ${SJIS} DEPENDS tools/make_sjis.py)
    # The game's code is a library of its own, so that changing the host never recompiles it.
    if(NOT MEGPOID_PLAYER)
        add_library(megpoid_game STATIC ${MEGPOID_GEN})
        target_include_directories(megpoid_game PRIVATE "${MEGPOID_GEN_DIR}" src/host)
        target_compile_definitions(megpoid_game PRIVATE PSPRECOMP_FAST_MEMORY)
        target_compile_options(megpoid_game PRIVATE -O2 -w)
        # A long list of calls, made once at the start: nothing to gain.
        set_source_files_properties("${MEGPOID_GEN_DIR}/megpoid_register.c" PROPERTIES COMPILE_OPTIONS -O0)
    else()
        set(TOOLKIT "${CMAKE_SOURCE_DIR}/third_party/psprecomp")
        # What the code asks for goes to the library or to the interpreter: interp.c stands before psprecomp's own way.
        set_property(SOURCE "${TOOLKIT}/src/dispatch.c" TARGET_DIRECTORY psprecomp APPEND PROPERTY COMPILE_DEFINITIONS
            psp_dispatch=recompiled_dispatch psp_call_from_host=recompiled_call psp_lookup=recompiled_lookup psp_dispatch_count=recompiled_count)
        # The headers a library is made with (kit/make.py) name the version it is for.
        file(STRINGS "${CMAKE_SOURCE_DIR}/kit/headers.txt" KIT_FILES)
        set(KIT "")
        foreach(f ${KIT_FILES})
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/${f}")
            file(SHA256 "${CMAKE_SOURCE_DIR}/${f}" h)
            string(APPEND KIT "${h}")
        endforeach()
        string(SHA256 KIT "${KIT}")
        file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/kit.txt" CONTENT "${KIT}")
        add_library(megpoid_game STATIC src/host/interp.c src/host/code.c)
        target_include_directories(megpoid_game PRIVATE src/host)
        target_compile_options(megpoid_game PRIVATE -O3 -Wall -Wextra -Wno-unused-parameter)
        target_compile_definitions(megpoid_game PUBLIC MEGPOID_PLAYER PRIVATE MEGPOID_KIT="${KIT}")
        target_link_libraries(megpoid_game PRIVATE SDL3::SDL3 allegrex_core)
    endif()
    target_link_libraries(megpoid_game PUBLIC psprecomp)

    set(HOST main.c list.c scroll.c window.c input.c touch.c settings.c menu.c panel.c look.c dialog.c save.c script.c screen.c render.c ftshader.c art.c
        enlarge.c text.c firmware.c link.c session.c room.c stage.c home.c bench.c bench_steps.c versus.c welcome.c match.c lobby.c scores.c scores_text.c ranks.c bars.c atrac.c audio.c preempt.c state.c unlock.c discord.c updater.c
        mods.c name.c notes.c pace.c song.c page.c page_load.c lyric.c caption.c osk.c osk_text.c bimv.c archive.c audio_file.c)
    if(APPLE)
        list(APPEND HOST gpu_metal.m lyric_mac.m)
        if(IOS)
            list(APPEND HOST osk_panel.c)
        else()
            list(APPEND HOST osk_mac.m)
        endif()
    elseif(WIN32)
        list(APPEND HOST gpu_d3d11.c lyric_kana.c osk_panel.c)
    else()
        list(APPEND HOST gpu_sdl.c lyric_kana.c osk_panel.c)
    endif()
    list(TRANSFORM HOST PREPEND src/host/)
    list(APPEND HOST src/port/port.c src/port/net.c src/port/crypt.c)
    if(APPLE)
        list(APPEND HOST src/port/cg_apple.c src/port/http_apple.m)
    else()
        list(APPEND HOST src/port/cg.c)
        if(WIN32)
            list(APPEND HOST src/port/http_win.c)
        elseif(ANDROID)
            list(APPEND HOST src/port/http_android.c)
        else()
            list(APPEND HOST src/port/http_curl.c)
        endif()
        file(GLOB PLUTOVG "${CMAKE_SOURCE_DIR}/third_party/plutovg/source/*.c")
        add_library(plutovg STATIC ${PLUTOVG})
        target_include_directories(plutovg PUBLIC third_party/plutovg/include third_party/plutovg/source)
        target_compile_definitions(plutovg PUBLIC PLUTOVG_BUILD_STATIC)
        target_compile_options(plutovg PRIVATE -w)
    endif()

    set(MEGPOID_NAME "Megpoid the Music#")
    set(MEGPOID_ICONS "${CMAKE_SOURCE_DIR}/build/icons" CACHE PATH "What tools/make_icons.py made of appicon.jpg")
    if(ANDROID)
        add_library(megpoid SHARED ${HOST} ${MADE} ${SJIS})
        set_target_properties(megpoid PROPERTIES OUTPUT_NAME main)      # what SDL's Java loads
        target_link_options(megpoid PRIVATE -Wl,-z,max-page-size=16384 -Wl,-Bsymbolic)
    else()
        add_executable(megpoid WIN32 MACOSX_BUNDLE ${HOST} ${MADE} ${SJIS})
        set_target_properties(megpoid PROPERTIES OUTPUT_NAME "${MEGPOID_NAME}")
    endif()
    target_include_directories(megpoid PRIVATE "${FFMPEG_INCLUDE}" "${CMAKE_BINARY_DIR}/tables")
    target_link_libraries(megpoid PRIVATE megpoid_game SDL3::SDL3 ${FFMPEG} Threads::Threads)
    if(APPLE)
        set(PLIST mac)
        if(IOS)
            set(PLIST ios)
        endif()
        set_target_properties(megpoid PROPERTIES OBJC_STANDARD 11 MACOSX_BUNDLE_SHORT_VERSION_STRING "${MEGPOID_VERSION}" MACOSX_BUNDLE_BUNDLE_VERSION "${MEGPOID_VERSION}"
            MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/platform/${PLIST}/Info.plist")
        target_compile_options(megpoid PRIVATE $<$<COMPILE_LANGUAGE:OBJC>:-fobjc-arc>)
        target_link_libraries(megpoid PRIVATE "-framework Foundation" "-framework Metal" "-framework QuartzCore"
            "-framework CoreGraphics" "-framework CoreText" "-framework ImageIO")
        if(IOS)         # all of it lies side by side there
            target_link_libraries(megpoid PRIVATE "-framework UIKit")
            set(RESOURCES "$<TARGET_BUNDLE_CONTENT_DIR:megpoid>")
            file(GLOB ICON "${MEGPOID_ICONS}/ios/*.png")
        else()
            target_link_libraries(megpoid PRIVATE "-framework AppKit")
            set(RESOURCES "$<TARGET_BUNDLE_CONTENT_DIR:megpoid>/Resources")
            set(ICON "${MEGPOID_ICONS}/megpoid.icns")
        endif()
    else()
        target_link_libraries(megpoid PRIVATE plutovg)
        set(RESOURCES "$<TARGET_FILE_DIR:megpoid>")
        set(ICON "${MEGPOID_ICONS}/icon.png")
    endif()
    if(WIN32)
        target_sources(megpoid PRIVATE platform/windows/megpoid.rc)
        set_source_files_properties(platform/windows/megpoid.rc PROPERTIES OBJECT_DEPENDS "${CMAKE_BINARY_DIR}/tables/version.h;${MEGPOID_ICONS}/megpoid.ico;${CMAKE_SOURCE_DIR}/platform/windows/megpoid.manifest")
        target_include_directories(megpoid PRIVATE "${MEGPOID_ICONS}")
        target_link_libraries(megpoid PRIVATE d3d11 dxgi dxguid ws2_32 iphlpapi bcrypt winhttp)
        target_link_options(megpoid PRIVATE -static)        # no DLLs but the system's
    endif()
    if(MEGPOID_PLAYER AND NOT IOS AND NOT ANDROID)
        set_target_properties(megpoid PROPERTIES ENABLE_EXPORTS ON)        # the library finds the host's functions in the program
        if(WIN32)
            file(READ "${CMAKE_SOURCE_DIR}/kit/exports.txt" EXPORTED)
            file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/exports.def" CONTENT "EXPORTS\n${EXPORTED}" @ONLY)
            target_link_options(megpoid PRIVATE "${CMAKE_BINARY_DIR}/exports.def")
        endif()
    endif()
    if(MEGPOID_PLAYER)
        target_sources(megpoid PRIVATE src/setup/iso.c src/setup/decrypt.c src/setup/prepare.c src/setup/job.c src/setup/page.c)
        target_link_libraries(megpoid PRIVATE allegrex_core)
        if(IOS)
            target_sources(megpoid PRIVATE src/setup/pick_ios.m)
            target_link_libraries(megpoid PRIVATE "-framework UniformTypeIdentifiers")
        endif()
    endif()
    # What makes the game's files ready for the consoles (kit/consoles.py, console/tools/disc.sh).
    if(NOT IOS AND NOT ANDROID)
        find_library(FF_swscale swscale ${DEPS_ONLY} PATH_SUFFIXES lib)
        # beside the buttons, at the screen's edge, there is less room than where letters are drawn finer
        set(NARROW "${CMAKE_BINARY_DIR}/tables/console")
        add_custom_command(OUTPUT "${NARROW}/english.h" "${NARROW}/art_table.h"
            COMMAND Python3::Interpreter -I "${CMAKE_SOURCE_DIR}/console/tools/narrow.py" src/text/english.tsv "${NARROW}/english.tsv"
            COMMAND Python3::Interpreter -I "${CMAKE_SOURCE_DIR}/tools/make_tables.py" "${NARROW}/english.h" "${NARROW}/art_table.h" "${NARROW}/english.tsv" src/text/pictures.tsv src/art/art.tsv
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" DEPENDS ${TABLES} tools/make_tables.py console/tools/narrow.py)
        add_executable(console_files EXCLUDE_FROM_ALL console/tools/files.c console/tools/convert.c console/tools/pictures.c src/host/archive.c src/host/bimv.c src/host/enlarge.c
            src/port/port.c "${NARROW}/english.h" "${NARROW}/art_table.h" ${SJIS})
        target_include_directories(console_files PRIVATE "${NARROW}" "${CMAKE_BINARY_DIR}/tables" "${FFMPEG_INCLUDE}" third_party/psprecomp/include)
        target_compile_options(console_files PRIVATE -Wall -Wno-unused-function)
        target_link_libraries(console_files PRIVATE SDL3::SDL3 ${FF_swscale} ${FFMPEG} Threads::Threads)
        if(APPLE)
            target_sources(console_files PRIVATE src/port/cg_apple.c)
            target_link_libraries(console_files PRIVATE "-framework CoreGraphics" "-framework CoreText" "-framework ImageIO")
        else()
            target_sources(console_files PRIVATE src/port/cg.c)
            target_link_libraries(console_files PRIVATE plutovg)
        endif()
        if(WIN32)
            target_sources(console_files PRIVATE platform/windows/tool.rc)
            target_link_libraries(console_files PRIVATE bcrypt)
            target_link_options(console_files PRIVATE -static)
        elseif(NOT APPLE)
            target_link_libraries(console_files PRIVATE m)
            target_link_options(console_files PRIVATE -static-libgcc)
        endif()
    endif()
    if(UNIX AND NOT APPLE AND NOT ANDROID)
        target_link_options(megpoid PRIVATE -static-libgcc)
    endif()
    if(NOT ANDROID)
        add_custom_command(TARGET megpoid POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${RESOURCES}"
            COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CMAKE_SOURCE_DIR}/assets/fonts" "${RESOURCES}/fonts"
            COMMAND "${CMAKE_COMMAND}" -E copy ${ICON} "${RESOURCES}/" VERBATIM)
    endif()
endif()

# tests/sas.sh
add_executable(sas_test EXCLUDE_FROM_ALL tests/sas_test.c)
target_link_libraries(sas_test PRIVATE psprecomp)

# It includes psprecomp's render.c, which leaves a field of its tables out.
set_source_files_properties(src/host/render_soft.c TARGET_DIRECTORY psprecomp PROPERTIES COMPILE_OPTIONS -Wno-missing-field-initializers)
