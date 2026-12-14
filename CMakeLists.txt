cmake_minimum_required(VERSION 3.16)
# plumemu: one emulator for Sega's consoles (the core in sega/), Nintendo's (nintendo/)
# NEC's PC Engine (pcengine/), Bandai's WonderSwan and WonderSwan Color (wonderswan/) and
# Atari's 2600, 7800 and Lynx (atari/), SNK's Neo Geo (neogeo/) and Neo Geo Pocket (ngpocket/),
# the ColecoVision (coleco/), the MSX and MSX2 (msx/), Nintendo's Virtual Boy (virtualboy/)
# and the Vectrex (vectrex/),
# with the code they share in common/ and the program itself in app/. One build folder:
#   build/app/plumemu, build/app/plumemu-headless
#   build/sega/core_tests, build/nintendo/core_tests, build/pcengine/core_tests,
#   build/wonderswan/core_tests, build/atari/core_tests, build/neogeo/core_tests,
#   build/ngpocket/core_tests, build/coleco/core_tests, build/msx/core_tests,
#   build/virtualboy/core_tests, build/vectrex/core_tests (each core's tests)
#   build/tests/common/common_tests (the shared code's)
# PLUM_BUILD_SEGA, PLUM_BUILD_NINTENDO, PLUM_BUILD_PCENGINE, PLUM_BUILD_WONDERSWAN, PLUM_BUILD_ATARI, PLUM_BUILD_NEOGEO, PLUM_BUILD_NGPOCKET, PLUM_BUILD_COLECO, PLUM_BUILD_MSX,
# PLUM_BUILD_VIRTUALBOY or PLUM_BUILD_VECTREX off builds the others with
# their tests (no plumemu).
project(plumemu LANGUAGES C CXX)

# For everything, app/ too (GCC and Clang default to C++17 already; MSVC does not, and
# reads the sources as UTF-8 only when told).
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
  add_compile_options(/utf-8)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
endif()

# Security: PLUM_SANITIZE builds everything with AddressSanitizer and UBSan (GCC or Clang);
# PLUM_BUILD_FUZZERS (Clang) also instruments for libFuzzer and builds app/tests/fuzz;
# PLUM_HARDEN (on) adds the compiler's and linker's protections to Release builds on Linux.
option(PLUM_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(PLUM_BUILD_FUZZERS "Build the libFuzzer targets (needs Clang)" OFF)
option(PLUM_HARDEN "Stack protector, FORTIFY_SOURCE, PIE and full RELRO in Release builds (GCC/Clang)" ON)
if(PLUM_SANITIZE OR PLUM_BUILD_FUZZERS)
  if(MSVC)
    message(FATAL_ERROR "PLUM_SANITIZE and PLUM_BUILD_FUZZERS need GCC or Clang")
  endif()
  set(_san -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
  if(PLUM_BUILD_FUZZERS)
    list(APPEND _san -fsanitize=fuzzer-no-link)
  endif()
  add_compile_options(${_san})
  add_link_options(-fsanitize=address,undefined)
elseif(PLUM_HARDEN AND NOT MSVC AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_compile_options($<$<CONFIG:Release>:-fstack-protector-strong> $<$<CONFIG:Release>:-D_FORTIFY_SOURCE=2> -fPIE)
  add_link_options(-pie -Wl,-z,relro,-z,now)
endif()

option(PLUM_BUILD_SEGA "Build the Sega core (Mega Drive, 32X, Mega CD, Master System, Game Gear)" ON)
option(PLUM_BUILD_NINTENDO "Build the Nintendo core (Game Boy, Game Boy Color, NES, Super Nintendo)" ON)
option(PLUM_BUILD_PCENGINE "Build the PC Engine / TurboGrafx-16 core" ON)
option(PLUM_BUILD_WONDERSWAN "Build the WonderSwan / WonderSwan Color core" ON)
option(PLUM_BUILD_ATARI "Build the Atari core (2600)" ON)
option(PLUM_BUILD_NEOGEO "Build the Neo Geo core (needs the Sega core's processors)" ON)
option(PLUM_BUILD_NGPOCKET "Build the Neo Geo Pocket / Color core (needs the Sega core's Z80)" ON)
option(PLUM_BUILD_COLECO "Build the ColecoVision core (needs the Sega core's Z80)" ON)
option(PLUM_BUILD_VIRTUALBOY "Build the Virtual Boy core" ON)
option(PLUM_BUILD_VECTREX "Build the Vectrex core (needs the MSX core's AY-3-8910)" ON)
option(PLUM_BUILD_MSX "Build the MSX / MSX2 core (needs the Sega core's Z80)" ON)
option(PLUM_FETCH_SDL2 "Download and build SDL2 if it is not installed" ON)
option(PLUM_BUILD_TESTS "Build the test programs" ON)
# Off builds only the cores, the headless runners and the tests: no SDL2, ImGui or OpenGL.
option(PLUM_BUILD_FRONTEND "Build plumemu with its window (needs SDL2 and OpenGL)" ON)

# The options above set each program's own (PLUMSG_*, PLUMNIN_*), unless those are given.
foreach(opt FETCH_SDL2 BUILD_TESTS BUILD_FRONTEND)
  foreach(app PLUMSG PLUMNIN PLUMPCE)
    if(NOT DEFINED ${app}_${opt})
      set(${app}_${opt} ${PLUM_${opt}} CACHE BOOL "Set from PLUM_${opt}")
    endif()
  endforeach()
endforeach()

if(PLUM_BUILD_TESTS)
  enable_testing()
endif()
# The code both share (namespace plum): plum_common, and the sources each program lists.
add_subdirectory(common)
if(PLUM_BUILD_SEGA)
  add_subdirectory(sega)
endif()
if(PLUM_BUILD_NINTENDO)
  add_subdirectory(nintendo)
endif()
if(PLUM_BUILD_PCENGINE)
  add_subdirectory(pcengine)
endif()
if(PLUM_BUILD_WONDERSWAN)
  add_subdirectory(wonderswan)
endif()
if(PLUM_BUILD_ATARI)
  add_subdirectory(atari)
endif()
if(PLUM_BUILD_NEOGEO)
  add_subdirectory(neogeo)
endif()
if(PLUM_BUILD_NGPOCKET)
  add_subdirectory(ngpocket)
endif()
if(PLUM_BUILD_COLECO)
  add_subdirectory(coleco)
endif()
if(PLUM_BUILD_MSX)
  add_subdirectory(msx)
endif()
if(PLUM_BUILD_VIRTUALBOY)
  add_subdirectory(virtualboy)
endif()
if(PLUM_BUILD_VECTREX AND PLUM_BUILD_MSX)
  add_subdirectory(vectrex)
endif()
# plumemu, the one program with every core (app/), when they are all built.
if(PLUM_BUILD_SEGA AND PLUM_BUILD_NINTENDO AND PLUM_BUILD_PCENGINE AND PLUM_BUILD_WONDERSWAN AND PLUM_BUILD_ATARI AND PLUM_BUILD_NEOGEO AND PLUM_BUILD_NGPOCKET AND
   PLUM_BUILD_COLECO AND PLUM_BUILD_MSX AND PLUM_BUILD_VIRTUALBOY AND PLUM_BUILD_VECTREX)
  set(PLUM_ROOT ${CMAKE_CURRENT_SOURCE_DIR})
  set(PLUM_COMMON_DIR ${CMAKE_CURRENT_SOURCE_DIR}/common)
  add_subdirectory(app)
endif()
# The tests of the shared code (each program's own are in sega/tests and nintendo/tests).
if(PLUM_BUILD_TESTS)
  set(PLUM_COMMON_DIR ${CMAKE_CURRENT_SOURCE_DIR}/common)
  add_subdirectory(tests/common)
endif()
