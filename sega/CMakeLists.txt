cmake_minimum_required(VERSION 3.16)
project(plumsg LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(PLUMSG_FETCH_SDL2 "Download and build SDL2 if it is not installed" ON)
option(PLUMSG_BUILD_TESTS "Build the test programs" ON)
# What plumemu's window needs from here (SDL2, ImGui) and the frontend's tests. Off: only the
# core and its tests, with no SDL2, ImGui or OpenGL.
option(PLUMSG_BUILD_FRONTEND "Build what the window needs (SDL2 and OpenGL)" ON)

if(MSVC)
  add_compile_options(/W4 /utf-8)
  # The CRT's "use the _s variant" deprecation notices (sscanf, fopen, localtime); the calls are bounded
  # and single-threaded, and the _s variants do not exist outside MSVC.
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
  add_compile_options(-Wall -Wextra)
endif()

include(FetchContent)

# The code shared with plumnin (plumemu's common/, namespace plum) and the vendored
# libraries both use (plumemu's third_party/).
set(PLUM_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(PLUM_COMMON_DIR ${PLUM_ROOT}/common)
if(NOT TARGET plum_common)
  add_subdirectory(${PLUM_COMMON_DIR} ${CMAKE_BINARY_DIR}/common)
endif()

# miniz (vendored, MIT, in ../third_party/miniz): plum_miniz, from common/.

# minimp3 (CC0) and stb_vorbis (public domain / MIT), vendored: Paprium's music, read
# from .mp3 and .ogg files.
add_library(plumsg_decoders STATIC third_party/minimp3/minimp3.c third_party/stb/stb_vorbis_build.c)
set_target_properties(plumsg_decoders PROPERTIES LINKER_LANGUAGE C)
target_include_directories(plumsg_decoders PUBLIC third_party)
if(MSVC)
  target_compile_options(plumsg_decoders PRIVATE /W0)
else()
  target_compile_options(plumsg_decoders PRIVATE -w)
endif()

# ymfm (BSD-3-Clause, Aaron Giles) emulates the YM2612. Pinned to a known commit.
FetchContent_Declare(ymfm
  GIT_REPOSITORY https://github.com/aaronsgiles/ymfm.git
  GIT_TAG 81aec25ccbb98f4873a255f7551ac4dadac59b4a)
FetchContent_GetProperties(ymfm)
if(NOT ymfm_POPULATED)
  FetchContent_Populate(ymfm)
endif()
add_library(plumsg_ymfm STATIC
  src/core/ymfm_opn_all.cpp
  ${ymfm_SOURCE_DIR}/src/ymfm_adpcm.cpp
  ${ymfm_SOURCE_DIR}/src/ymfm_ssg.cpp
  ${ymfm_SOURCE_DIR}/src/ymfm_misc.cpp
  src/core/ymfm_opl_all.cpp
  ${ymfm_SOURCE_DIR}/src/ymfm_pcm.cpp
)
target_include_directories(plumsg_ymfm SYSTEM PUBLIC ${ymfm_SOURCE_DIR}/src)
if(MSVC)
  target_compile_options(plumsg_ymfm PRIVATE /W0)
else()
  target_compile_options(plumsg_ymfm PRIVATE -w)
endif()

# libchdr (BSD-3-Clause) reads Mega CD discs compressed as .chd. Pinned to a known commit.
# It brings its own copy of miniz for decompressing; its symbols are renamed so they
# do not clash with plum_miniz.
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(CHDR_WANT_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(libchdr
  GIT_REPOSITORY https://github.com/rtissera/libchdr.git
  GIT_TAG 47d794151b2b64f6aba60304e6480f4f5a2bc24b)
FetchContent_GetProperties(libchdr)
if(NOT libchdr_POPULATED)
  FetchContent_Populate(libchdr)
  add_subdirectory(${libchdr_SOURCE_DIR} ${libchdr_BINARY_DIR} EXCLUDE_FROM_ALL)
endif()
foreach(sym miniz_def_alloc_func miniz_def_free_func miniz_def_realloc_func mz_adler32 mz_crc32 mz_error mz_free
    mz_inflate mz_inflateEnd mz_inflateInit mz_inflateInit2 mz_inflateReset mz_uncompress mz_uncompress2 mz_version
    tinfl_decompress tinfl_decompress_mem_to_callback tinfl_decompress_mem_to_heap tinfl_decompress_mem_to_mem
    tinfl_decompressor_alloc tinfl_decompressor_free)
  target_compile_definitions(miniz PRIVATE ${sym}=chdr_${sym})
  target_compile_definitions(chdr-static PRIVATE ${sym}=chdr_${sym})
endforeach()
foreach(t chdr-static miniz chdr-lzma zstd)
  if(MSVC)
    target_compile_options(${t} PRIVATE /W0)
  else()
    target_compile_options(${t} PRIVATE -w)
  endif()
endforeach()

# rcheevos (MIT, RetroAchievements) for the achievements: its client, runtime and web
# API, without its own hashing (plumsg hashes the games itself). Pinned to v12.5.0.
FetchContent_Declare(rcheevos
  GIT_REPOSITORY https://github.com/RetroAchievements/rcheevos.git
  GIT_TAG 1433173220a7eaede6a9ed7a18e94117be1821e0)
FetchContent_GetProperties(rcheevos)
if(NOT rcheevos_POPULATED)
  FetchContent_Populate(rcheevos)
endif()
file(GLOB PLUMSG_RCHEEVOS_SOURCES ${rcheevos_SOURCE_DIR}/src/rapi/*.c ${rcheevos_SOURCE_DIR}/src/rcheevos/*.c)
add_library(plumsg_rcheevos STATIC ${PLUMSG_RCHEEVOS_SOURCES}
  ${rcheevos_SOURCE_DIR}/src/rc_client.c
  ${rcheevos_SOURCE_DIR}/src/rc_compat.c
  ${rcheevos_SOURCE_DIR}/src/rc_util.c
  ${rcheevos_SOURCE_DIR}/src/rc_version.c
  ${rcheevos_SOURCE_DIR}/src/rhash/md5.c)
target_include_directories(plumsg_rcheevos SYSTEM PUBLIC ${rcheevos_SOURCE_DIR}/include)
find_package(Threads REQUIRED)
target_link_libraries(plumsg_rcheevos PUBLIC Threads::Threads)
if(MSVC)
  target_compile_options(plumsg_rcheevos PRIVATE /W0)
else()
  target_compile_options(plumsg_rcheevos PRIVATE -w)
endif()

# The version About and the crash reports show: -DPLUMSG_VERSION=... (the release workflow
# passes the release's), else the tag and commit it was built from.
set(PLUMSG_VERSION "" CACHE STRING "Version shown in About and in crash reports (empty: git describe)")
set(plumsg_version "${PLUMSG_VERSION}")
find_package(Git QUIET)
if(NOT plumsg_version AND GIT_FOUND)
  # Only this program's tags (plumsg-v1.2.0), as plumemu holds plumsg and plumnin.
  execute_process(COMMAND ${GIT_EXECUTABLE} describe --tags --match "plumsg-v*" --always --dirty
                  WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
                  OUTPUT_VARIABLE plumsg_version OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  string(REGEX REPLACE "^plumsg-v" "" plumsg_version "${plumsg_version}")
endif()
if(NOT plumsg_version)
  set(plumsg_version "dev")
endif()
set_source_files_properties(src/app_info.cpp PROPERTIES COMPILE_DEFINITIONS "PLUM_VERSION=\"${plumsg_version}\"")

# Emulator core: no SDL, no OS dependencies.
add_library(plumsg_core STATIC
  src/core/m68k.cpp
  src/core/z80.cpp
  src/core/vdp_md.cpp
  src/core/cartridge.cpp
  src/core/io.cpp
  src/core/psg.cpp
  src/core/ym2612.cpp
  src/core/ym2413.cpp
  src/core/audio_mixer.cpp
  src/core/notation.cpp
  src/core/roland.cpp
  src/core/timbre.cpp
  src/core/vgm.cpp
  src/core/song_extract.cpp
  src/core/song_export.cpp
  src/core/megadrive.cpp
  src/core/cheats.cpp
  src/core/sms.cpp
  src/core/vdp_sms.cpp
  src/core/system.cpp
  src/core/sh2.cpp
  src/core/mars.cpp
  src/core/paprium.cpp
  src/core/svp.cpp
  src/core/music_track.cpp
  src/core/cd_image.cpp
  src/core/megacd.cpp
)
# stb_image_write (public domain / MIT, vendored) encodes the JPEG frames of the AVI recordings.
target_include_directories(plumsg_core PUBLIC src src/core PRIVATE ${PLUM_ROOT}/third_party/tsf ${PLUM_ROOT}/third_party/stb)
target_link_libraries(plumsg_core PUBLIC plum_common plum_miniz Threads::Threads PRIVATE plumsg_ymfm chdr-static plumsg_decoders)

# What plumsg tells the common code about itself (its name, its consoles, its pad's buttons:
# src/app_info.cpp), built into each of plumsg's programs and tests rather than into the core,
# so that plumemu can build both cores into one program with its own. And while plumsg's
# frontend is in namespace plumsg, it sees the common code's names (common/src/plum.h).
add_library(plumsg_app INTERFACE)
target_sources(plumsg_app INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/src/app_info.cpp)
target_link_libraries(plumsg_app INTERFACE plumsg_core)
target_compile_definitions(plumsg_app INTERFACE PLUM_APP_NAMESPACE=plumsg)

# RetroAchievements: the game's hash, its memory as the achievements see it, and the
# rcheevos client with its requests made on worker threads.
add_library(plumsg_achievements STATIC ${PLUM_COMMON_DIR}/src/frontend/achievements.cpp)
target_link_libraries(plumsg_achievements PUBLIC plumsg_core plumsg_rcheevos)
target_include_directories(plumsg_achievements PRIVATE ${rcheevos_SOURCE_DIR}/src/rhash)

# Everything below up to endif() is for plumemu's window (app/) and sega's frontend tests.
if(PLUMSG_BUILD_FRONTEND)
# SDL2: use an installed copy (vcpkg, system package, SDL2_DIR) or fetch it.
find_package(SDL2 CONFIG QUIET)
if(NOT SDL2_FOUND AND PLUMSG_FETCH_SDL2)
  include(FetchContent)
  message(STATUS "SDL2 not found, fetching it")
  set(SDL_TEST OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(SDL2
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    GIT_TAG release-2.30.9
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(SDL2)
endif()

if(TARGET SDL2::SDL2)
  set(PLUMSG_SDL2_TARGET SDL2::SDL2)
else()
  set(PLUMSG_SDL2_TARGET SDL2::SDL2-static)
endif()

# Dear ImGui for the menus and option windows, drawn with OpenGL 3.
FetchContent_Declare(imgui
  GIT_REPOSITORY https://github.com/ocornut/imgui.git
  GIT_TAG v1.91.9b
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(imgui)
add_library(plumsg_imgui STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl2.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
)
target_include_directories(plumsg_imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(plumsg_imgui PUBLIC ${PLUMSG_SDL2_TARGET})

endif()  # PLUMSG_BUILD_FRONTEND

if(PLUMSG_BUILD_TESTS)
  enable_testing()
  add_executable(plumsg_core_tests tests/core_tests.cpp ${PLUM_COMMON_DIR}/src/frontend/screenscraper_data.cpp
                 ${PLUM_COMMON_DIR}/src/frontend/library_names.cpp ${PLUM_COMMON_DIR}/src/frontend/game_info_data.cpp
                 ${PLUM_COMMON_DIR}/src/frontend/texture_cache.cpp)
  target_include_directories(plumsg_core_tests PRIVATE tests)
  target_compile_definitions(plumsg_core_tests PRIVATE PLUMSG_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests")
  # The 32X C program's checks are worked out here too and must round as the SH-2's
  # libgcc does, one operation at a time: a compiler that targets a CPU with FMA (GCC on
  # Ubuntu 26.04 does) would otherwise fuse a multiply and an add and round once.
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(plumsg_core_tests PRIVATE -ffp-contract=off)
  endif()
  set_target_properties(plumsg_core_tests PROPERTIES OUTPUT_NAME core_tests)
  target_link_libraries(plumsg_core_tests PRIVATE plumsg_app plumsg_achievements)
  add_test(NAME sega_core_tests COMMAND plumsg_core_tests)

  # Every text in tr() has its translation in every .po, the common ones and this program's
  # (plumemu's tools/i18n.py --update adds the new ones).
  find_package(Python3 COMPONENTS Interpreter QUIET)
  if(Python3_Interpreter_FOUND)
    add_test(NAME sega_i18n COMMAND Python3::Interpreter ${PLUM_ROOT}/tools/i18n.py --check common sega)
  endif()

  # Runs a ROM (or the built-in test ROM) without a window and writes a PNG.
  add_executable(rom_runner tests/rom_runner.cpp)
  target_include_directories(rom_runner PRIVATE tests)
  target_link_libraries(rom_runner PRIVATE plumsg_app)
  add_test(NAME sega_rom_runner_test_rom COMMAND rom_runner --test-rom --frames 60)



  # Tom Harte's 68000 single-step tests: m68k_json_runner path/to/v1/*.json.gz
  add_executable(m68k_json_runner tests/m68k_json_runner.cpp)
  target_link_libraries(m68k_json_runner PRIVATE plumsg_app)

  # Runs the ZEXDOC/ZEXALL Z80 exercisers: zex_runner path/to/zexdoc.com
  add_executable(zex_runner tests/zex_runner.cpp)
  target_link_libraries(zex_runner PRIVATE plumsg_app)

  # The frontend's files (a game's own options and controls); needs SDL2 for the key names.
  if(PLUMSG_BUILD_FRONTEND)
    add_executable(plumsg_frontend_tests tests/frontend_tests.cpp ${PLUM_COMMON_DIR}/src/frontend/game_options.cpp ${PLUM_COMMON_DIR}/src/frontend/input.cpp src/frontend/buttons.cpp
                   src/frontend/settings.cpp ${PLUM_COMMON_DIR}/src/frontend/settings_ini.cpp ${PLUM_COMMON_DIR}/src/frontend/crash.cpp ${PLUM_COMMON_DIR}/src/frontend/handheld.cpp
                   src/frontend/music_batch.cpp)
    set_target_properties(plumsg_frontend_tests PROPERTIES OUTPUT_NAME frontend_tests)
    target_link_libraries(plumsg_frontend_tests PRIVATE plumsg_app ${PLUMSG_SDL2_TARGET})
    add_test(NAME sega_frontend_tests COMMAND plumsg_frontend_tests)
  endif()
endif()
