cmake_minimum_required(VERSION 3.16)
project(plumnin LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(PLUMNIN_FETCH_SDL2 "Download and build SDL2 if it is not installed" ON)
option(PLUMNIN_BUILD_TESTS "Build the test programs" ON)
# What plumemu's window needs from here (SDL2) and the frontend's tests. Off: only the
# core and its tests, with no SDL2, ImGui or OpenGL.
option(PLUMNIN_BUILD_FRONTEND "Build what the window needs (SDL2 and OpenGL)" ON)

if(MSVC)
  add_compile_options(/W4 /utf-8)
  # The CRT's "use the _s variant" deprecation notices (sscanf, fopen, localtime); the calls are bounded
  # and single-threaded, and the _s variants do not exist outside MSVC.
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
  add_compile_options(-Wall -Wextra)
endif()

include(FetchContent)

# The code shared with plumsg (plumemu's common/, namespace plum) and the vendored
# libraries both use (plumemu's third_party/).
set(PLUM_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(PLUM_COMMON_DIR ${PLUM_ROOT}/common)
if(NOT TARGET plum_common)
  add_subdirectory(${PLUM_COMMON_DIR} ${CMAKE_BINARY_DIR}/common)
endif()

# miniz (vendored, MIT, in ../third_party/miniz): plum_miniz, from common/.

# rcheevos (MIT, RetroAchievements) for the achievements: its client, runtime and web
# API, without its own hashing (plumnin hashes the games itself). Pinned to v12.5.0.
FetchContent_Declare(rcheevos
  GIT_REPOSITORY https://github.com/RetroAchievements/rcheevos.git
  GIT_TAG 1433173220a7eaede6a9ed7a18e94117be1821e0)
FetchContent_GetProperties(rcheevos)
if(NOT rcheevos_POPULATED)
  FetchContent_Populate(rcheevos)
endif()
file(GLOB PLUMNIN_RCHEEVOS_SOURCES ${rcheevos_SOURCE_DIR}/src/rapi/*.c ${rcheevos_SOURCE_DIR}/src/rcheevos/*.c)
add_library(plumnin_rcheevos STATIC ${PLUMNIN_RCHEEVOS_SOURCES}
  ${rcheevos_SOURCE_DIR}/src/rc_client.c
  ${rcheevos_SOURCE_DIR}/src/rc_compat.c
  ${rcheevos_SOURCE_DIR}/src/rc_util.c
  ${rcheevos_SOURCE_DIR}/src/rc_version.c
  ${rcheevos_SOURCE_DIR}/src/rhash/md5.c)
target_include_directories(plumnin_rcheevos SYSTEM PUBLIC ${rcheevos_SOURCE_DIR}/include)
find_package(Threads REQUIRED)
target_link_libraries(plumnin_rcheevos PUBLIC Threads::Threads)
if(MSVC)
  target_compile_options(plumnin_rcheevos PRIVATE /W0)
else()
  target_compile_options(plumnin_rcheevos PRIVATE -w)
endif()

# The version About and the crash reports show: -DPLUMNIN_VERSION=... (the release workflow
# passes the release's), else the tag and commit it was built from.
set(PLUMNIN_VERSION "" CACHE STRING "Version shown in About and in crash reports (empty: git describe)")
set(plumnin_version "${PLUMNIN_VERSION}")
find_package(Git QUIET)
if(NOT plumnin_version AND GIT_FOUND)
  # Only this program's tags (plumnin-v1.2.0), as plumemu holds plumsg and plumnin.
  execute_process(COMMAND ${GIT_EXECUTABLE} describe --tags --match "plumnin-v*" --always --dirty
                  WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
                  OUTPUT_VARIABLE plumnin_version OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  string(REGEX REPLACE "^plumnin-v" "" plumnin_version "${plumnin_version}")
endif()
if(NOT plumnin_version)
  set(plumnin_version "dev")
endif()
set_source_files_properties(src/app_info.cpp PROPERTIES COMPILE_DEFINITIONS "PLUM_VERSION=\"${plumnin_version}\"")

# Emulator core: no SDL, no OS dependencies.
add_library(plumnin_core STATIC
  src/core/console.cpp
  src/core/consoles.cpp
  src/core/test_console.cpp
  src/core/gb/gb.cpp
  src/core/gb/gb_cpu.cpp
  src/core/gb/gb_ppu.cpp
  src/core/gb/gb_apu.cpp
  src/core/gb/gb_cart.cpp
  src/core/gb/gb_look.cpp
  src/core/gb/gb_sgb.cpp
  src/core/nes/nes.cpp
  src/core/nes/nes_cpu.cpp
  src/core/nes/nes_ppu.cpp
  src/core/nes/nes_apu.cpp
  src/core/nes/nes_cart.cpp
  src/core/nes/nes_mmc5.cpp
  src/core/nes/nes_vrc.cpp
  src/core/gba/gba.cpp
  src/core/gba/gba_bios.cpp
  src/core/gba/gba_cart.cpp
  src/core/gba/gba_cpu.cpp
  src/core/gba/gba_multiply_carry.cpp
  src/core/gba/gba_ppu.cpp
  src/core/gba/m4a.cpp
  src/core/snes/snes.cpp
  src/core/snes/snes_apu.cpp
  src/core/snes/snes_cart.cpp
  src/core/snes/snes_cx4.cpp
  src/core/snes/snes_necdsp.cpp
  src/core/snes/snes_obc1.cpp
  src/core/snes/snes_sa1.cpp
  src/core/snes/snes_sdd1.cpp
  src/core/snes/snes_spc7110.cpp
  src/core/snes/snes_superfx.cpp
  src/core/snes/snes_cpu.cpp
  src/core/snes/snes_ppu.cpp
  src/core/snes/snes_smp.cpp
  src/core/system.cpp
  src/core/synth_music.cpp
  src/core/vgm.cpp
  src/core/songs.cpp
  src/core/level_reader.cpp
  src/core/level_reader_nes.cpp
  src/core/level_reader_megaman.cpp
  src/core/level_reader_castlevania.cpp
  src/core/level_reader_gba.cpp
  src/core/level_reader_pokemon.cpp
  src/core/level_reader_pokemon2.cpp
  src/core/level_reader_pokemon_gba.cpp
  src/core/level_reader_metroid_gba.cpp
  src/core/level_reader_castlevania_gba.cpp
  src/core/level_reader_cotm.cpp
  src/core/level_reader_gaia.cpp
  src/core/level_reader_wario_land4.cpp
  src/core/level_reader_snes.cpp
  src/core/level_reader_gb.cpp
  src/core/songs_snes.cpp
  src/core/song_export.cpp
)
# stb_image_write (public domain / MIT, vendored) encodes the JPEG frames of the AVI recordings.
target_include_directories(plumnin_core PUBLIC src src/core PRIVATE ${PLUM_ROOT}/third_party/stb ${PLUM_ROOT}/third_party/tsf)
target_link_libraries(plumnin_core PUBLIC plum_common plum_miniz Threads::Threads)
# The VRC7's FM sound is ymfm's DS1001 (BSD-3-Clause, Aaron Giles): the Sega core's copy
# when it is built, otherwise the same commit fetched here.
if(TARGET plumsg_ymfm)
  target_link_libraries(plumnin_core PRIVATE plumsg_ymfm)
else()
  include(FetchContent)
  FetchContent_Declare(ymfm
    GIT_REPOSITORY https://github.com/aaronsgiles/ymfm.git
    GIT_TAG 81aec25ccbb98f4873a255f7551ac4dadac59b4a)
  FetchContent_GetProperties(ymfm)
  if(NOT ymfm_POPULATED)
    FetchContent_Populate(ymfm)
  endif()
  add_library(plumnin_ymfm STATIC
    ${ymfm_SOURCE_DIR}/src/ymfm_opl.cpp
    ${ymfm_SOURCE_DIR}/src/ymfm_adpcm.cpp
    ${ymfm_SOURCE_DIR}/src/ymfm_pcm.cpp
    ${ymfm_SOURCE_DIR}/src/ymfm_misc.cpp)
  target_include_directories(plumnin_ymfm SYSTEM PUBLIC ${ymfm_SOURCE_DIR}/src)
  if(MSVC)
    target_compile_options(plumnin_ymfm PRIVATE /W0)
  else()
    target_compile_options(plumnin_ymfm PRIVATE -w)
  endif()
  target_link_libraries(plumnin_core PRIVATE plumnin_ymfm)
endif()

# What plumnin tells the common code about itself (its name, its consoles, its pad's buttons:
# src/app_info.cpp), built into each of plumnin's programs and tests rather than into the core,
# so that plumemu can build both cores into one program with its own. And while plumnin's
# frontend is in namespace plumnin, it sees the common code's names (common/src/plum.h).
add_library(plumnin_app INTERFACE)
target_sources(plumnin_app INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/src/app_info.cpp)
target_link_libraries(plumnin_app INTERFACE plumnin_core)
target_compile_definitions(plumnin_app INTERFACE PLUM_APP_NAMESPACE=plumnin)

# RetroAchievements: the game's hash, its memory as the achievements see it, and the
# rcheevos client with its requests made on worker threads.
add_library(plumnin_achievements STATIC ${PLUM_COMMON_DIR}/src/frontend/achievements.cpp)
target_link_libraries(plumnin_achievements PUBLIC plumnin_core plumnin_rcheevos)
target_include_directories(plumnin_achievements PRIVATE ${rcheevos_SOURCE_DIR}/src/rhash)

# Everything below up to endif() is for plumemu's window (app/) and nintendo's frontend tests.
if(PLUMNIN_BUILD_FRONTEND)
# SDL2: use an installed copy (vcpkg, system package, SDL2_DIR) or fetch it.
find_package(SDL2 CONFIG QUIET)
if(NOT SDL2_FOUND AND PLUMNIN_FETCH_SDL2)
  include(FetchContent)
  message(STATUS "SDL2 not found, fetching it")
  set(SDL_TEST OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(SDL2
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    GIT_TAG release-2.30.9
    GIT_SHALLOW TRUE)
  # SDL2 is built with its own warning settings, not this folder's /W4 or -Wall -Wextra:
  # those are for our code, and on SDL2's they only bury ours under hundreds of its own.
  get_directory_property(_plum_compile_options COMPILE_OPTIONS)
  set_directory_properties(PROPERTIES COMPILE_OPTIONS "")
  FetchContent_MakeAvailable(SDL2)
  set_directory_properties(PROPERTIES COMPILE_OPTIONS "${_plum_compile_options}")
endif()

if(TARGET SDL2::SDL2)
  set(PLUMNIN_SDL2_TARGET SDL2::SDL2)
else()
  set(PLUMNIN_SDL2_TARGET SDL2::SDL2-static)
endif()
endif()  # PLUMNIN_BUILD_FRONTEND

if(PLUMNIN_BUILD_TESTS)
  enable_testing()
  add_executable(plumnin_core_tests tests/core_tests.cpp ${PLUM_COMMON_DIR}/src/frontend/screenscraper_data.cpp
                 ${PLUM_COMMON_DIR}/src/frontend/library_names.cpp ${PLUM_COMMON_DIR}/src/frontend/game_info_data.cpp
                 ${PLUM_COMMON_DIR}/src/frontend/texture_cache.cpp)
  target_include_directories(plumnin_core_tests PRIVATE tests)
  target_compile_definitions(plumnin_core_tests PRIVATE PLUMNIN_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests")
  set_target_properties(plumnin_core_tests PROPERTIES OUTPUT_NAME core_tests)
  target_link_libraries(plumnin_core_tests PRIVATE plumnin_app plumnin_achievements)
  add_test(NAME nintendo_core_tests COMMAND plumnin_core_tests)

  # The Game Boy's test ROMs, when their folder is given: -DGB_TEST_ROMS=path/to/game-boy-test-roms
  # (a release of https://github.com/c-sp/game-boy-test-roms, unpacked).
  add_executable(gb-test-roms tests/gb_test_roms.cpp)
  target_compile_definitions(gb-test-roms PRIVATE GB_GAMBATTE_KNOWN_FAILURES="${CMAKE_CURRENT_SOURCE_DIR}/tests/gb_gambatte_known_failures.txt")
  target_include_directories(gb-test-roms PRIVATE ${PLUM_ROOT}/third_party/stb)
  target_link_libraries(gb-test-roms PRIVATE plumnin_app)
  set(GB_TEST_ROMS "" CACHE PATH "Folder of the game-boy-test-roms release, for the gb_test_roms test")
  if(GB_TEST_ROMS)
    add_test(NAME nintendo_gb_test_roms COMMAND gb-test-roms ${GB_TEST_ROMS})
  endif()

  # The NES's test ROMs, when their folder is given: -DNES_TEST_ROMS=path/to/nes-test-roms
  # (a clone of https://github.com/christopherpow/nes-test-roms).
  add_executable(nes-test-roms tests/nes_test_roms.cpp)
  target_include_directories(nes-test-roms PRIVATE ${PLUM_ROOT}/third_party/stb)
  target_link_libraries(nes-test-roms PRIVATE plumnin_app)
  set(NES_TEST_ROMS "" CACHE PATH "Folder of the nes-test-roms repository, for the nes_test_roms test")
  if(NES_TEST_ROMS)
    add_test(NAME nintendo_nes_test_roms COMMAND nes-test-roms ${NES_TEST_ROMS})
  endif()
  # AccuracyCoin, when its ROM is given: -DNES_ACCURACYCOIN=path/to/AccuracyCoin.nes
  set(NES_ACCURACYCOIN "" CACHE FILEPATH "AccuracyCoin.nes, for the nes_accuracycoin test")
  if(NES_ACCURACYCOIN)
    add_test(NAME nintendo_nes_accuracycoin COMMAND nes-test-roms --accuracycoin ${NES_ACCURACYCOIN})
  endif()
  # Holy Mapperel, when its built ROMs are given: -DNES_HOLY_MAPPEREL=path/to/testroms
  set(NES_HOLY_MAPPEREL "" CACHE PATH "Holy Mapperel's testroms folder, for the nes_holy_mapperel test")
  if(NES_HOLY_MAPPEREL)
    add_test(NAME nintendo_nes_holy_mapperel COMMAND nes-test-roms --holy-mapperel ${NES_HOLY_MAPPEREL})
  endif()

  # The SNES's test ROMs, when their folder is given: -DSNES_TEST_ROMS=path/to/SNES
  # (a clone of https://github.com/PeterLemon/SNES).
  add_executable(snes-test-roms tests/snes_test_roms.cpp)
  target_include_directories(snes-test-roms PRIVATE ${PLUM_ROOT}/third_party/stb)
  target_link_libraries(snes-test-roms PRIVATE plumnin_app)
  set(SNES_TEST_ROMS "" CACHE PATH "Folder of PeterLemon's SNES repository, for the snes_test_roms test")
  if(SNES_TEST_ROMS)
    add_test(NAME nintendo_snes_test_roms COMMAND snes-test-roms ${SNES_TEST_ROMS})
  endif()
  # SingleStepTests' ARM7TDMI tests, when their folder is given: -DGBA_CPU_TESTS=path/to/ARM7TDMI/v1
  add_executable(gba-single-step tests/gba_single_step.cpp)
  target_link_libraries(gba-single-step PRIVATE plumnin_app)
  set(GBA_CPU_TESTS "" CACHE PATH "Folder of SingleStepTests' ARM7TDMI .json.bin files")
  if(GBA_CPU_TESTS)
    add_test(NAME nintendo_gba_cpu_tests COMMAND gba-single-step ${GBA_CPU_TESTS})
  endif()

  # jsmolka's Game Boy Advance tests, when their folder is given: -DGBA_TEST_ROMS=path/to/gba-tests
  add_executable(gba-test-roms tests/gba_test_roms.cpp)
  target_link_libraries(gba-test-roms PRIVATE plumnin_app)
  set(GBA_TEST_ROMS "" CACHE PATH "Folder of jsmolka's gba-tests repository")
  if(GBA_TEST_ROMS)
    add_test(NAME nintendo_gba_test_roms COMMAND gba-test-roms ${GBA_TEST_ROMS})
  endif()

  # gilyon's 65816 test, when the ROM is given: -DSNES_GILYON_CPUTEST=path/to/cputest-full.sfc
  # (built from https://github.com/gilyon/snes-tests with cc65).
  set(SNES_GILYON_CPUTEST "" CACHE FILEPATH "gilyon's cputest-full.sfc")
  if(SNES_GILYON_CPUTEST)
    add_test(NAME nintendo_snes_gilyon_cputest COMMAND snes-test-roms --gilyon ${SNES_GILYON_CPUTEST})
  endif()
  # blargg's SPC tests, when their folder is given: -DSNES_BLARGG_SPC=path/to/blargg-spc-6
  set(SNES_BLARGG_SPC "" CACHE PATH "blargg's SPC tests (blargg-spc-6 in higan's snes-test-roms)")
  if(SNES_BLARGG_SPC)
    add_test(NAME nintendo_snes_blargg_spc COMMAND snes-test-roms --blargg-spc ${SNES_BLARGG_SPC})
  endif()

  # SingleStepTests' processor tests, when their folders are given:
  # -DSNES_CPU_TESTS=path/to/65816/v1 and -DSNES_SPC_TESTS=path/to/spc700/v1
  # (https://github.com/SingleStepTests/65816 and .../spc700; files cut short are fine).
  add_executable(snes-single-step tests/snes_single_step.cpp)
  target_link_libraries(snes-single-step PRIVATE plumnin_app)
  set(SNES_CPU_TESTS "" CACHE PATH "Folder of SingleStepTests' 65816 JSON files")
  set(SNES_SPC_TESTS "" CACHE PATH "Folder of SingleStepTests' SPC700 JSON files")
  if(SNES_CPU_TESTS)
    add_test(NAME nintendo_snes_cpu_tests COMMAND snes-single-step 65816 ${SNES_CPU_TESTS})
  endif()
  if(SNES_SPC_TESTS)
    add_test(NAME nintendo_snes_spc_tests COMMAND snes-single-step spc700 ${SNES_SPC_TESTS})
  endif()

  # The Game Boy processor's, when their folder is given: -DGB_CPU_TESTS=path/to/sm83/v1
  add_executable(gb-single-step tests/gb_single_step.cpp)
  target_link_libraries(gb-single-step PRIVATE plumnin_app)
  target_include_directories(gb-single-step PRIVATE ${CMAKE_SOURCE_DIR}/tests/common)
  set(GB_CPU_TESTS "" CACHE PATH "Folder of SingleStepTests' sm83 JSON files")
  if(GB_CPU_TESTS)
    add_test(NAME nintendo_gb_cpu_tests COMMAND gb-single-step ${GB_CPU_TESTS})
  endif()

  # The NES processor's, when their folder is given: -DNES_CPU_TESTS=path/to/65x02/nes6502/v1
  add_executable(nes-single-step tests/nes_single_step.cpp)
  target_link_libraries(nes-single-step PRIVATE plumnin_app)
  target_include_directories(nes-single-step PRIVATE ${CMAKE_SOURCE_DIR}/tests/common)
  set(NES_CPU_TESTS "" CACHE PATH "Folder of SingleStepTests' nes6502 JSON files")
  if(NES_CPU_TESTS)
    add_test(NAME nintendo_nes_cpu_tests COMMAND nes-single-step ${NES_CPU_TESTS})
  endif()

  # Every text in tr() has its translation in every .po, the common ones and this program's
  # (plumemu's tools/i18n.py --update adds the new ones).
  find_package(Python3 COMPONENTS Interpreter QUIET)
  if(Python3_Interpreter_FOUND)
    add_test(NAME nintendo_i18n COMMAND Python3::Interpreter ${PLUM_ROOT}/tools/i18n.py --check common nintendo)
  endif()


  # The frontend's files (a game's own options and controls); needs SDL2 for the key names.
  if(PLUMNIN_BUILD_FRONTEND)
    add_executable(plumnin_frontend_tests tests/frontend_tests.cpp ${PLUM_COMMON_DIR}/src/frontend/game_options.cpp ${PLUM_COMMON_DIR}/src/frontend/input.cpp src/frontend/buttons.cpp
                   src/frontend/settings.cpp ${PLUM_COMMON_DIR}/src/frontend/settings_ini.cpp ${PLUM_COMMON_DIR}/src/frontend/genre_data.cpp ${PLUM_COMMON_DIR}/src/frontend/crash.cpp ${PLUM_COMMON_DIR}/src/frontend/handheld.cpp)
    set_target_properties(plumnin_frontend_tests PROPERTIES OUTPUT_NAME frontend_tests)
    target_link_libraries(plumnin_frontend_tests PRIVATE plumnin_app ${PLUMNIN_SDL2_TARGET})
    add_test(NAME nintendo_frontend_tests COMMAND plumnin_frontend_tests)
  endif()
endif()
