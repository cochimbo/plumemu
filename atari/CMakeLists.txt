# The Atari core (namespace plumatari): plumatari_core, with no SDL or OS
# dependencies but plum_common, and its tests. Added by plumemu's root CMakeLists.txt, or built alone.
cmake_minimum_required(VERSION 3.16)
project(plumatari LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(PLUMATARI_BUILD_TESTS "Build the core's tests" ON)

# The code shared with the other cores (plumemu's common/, namespace plum): the frame.
set(PLUM_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(PLUM_COMMON_DIR ${PLUM_ROOT}/common)
if(NOT TARGET plum_common)
  add_subdirectory(${PLUM_COMMON_DIR} ${CMAKE_BINARY_DIR}/common)
endif()

add_library(plumatari_core STATIC
  src/core/m6502.cpp
  src/core/tia.cpp
  src/core/cartridge.cpp
  src/core/atari2600.cpp
  src/core/palette.cpp
  src/core/pokey.cpp
  src/core/cart7800.cpp
  src/core/atari7800.cpp
  src/core/c65sc02.cpp
  src/core/lynx.cpp
  src/core/lynx_vgm.cpp
  src/core/lynx_songs.cpp
  src/core/atari5200.cpp
  src/core/bios5200.cpp
  src/core/game_file.cpp)
target_include_directories(plumatari_core PUBLIC src/core)
target_link_libraries(plumatari_core PUBLIC plum_common)
if(MSVC)
  target_compile_options(plumatari_core PRIVATE /W4 /utf-8)
else()
  target_compile_options(plumatari_core PRIVATE -Wall -Wextra)
endif()

if(PLUMATARI_BUILD_TESTS)
  enable_testing()
  add_executable(plumatari_core_tests tests/core_tests.cpp)
  target_link_libraries(plumatari_core_tests PRIVATE plumatari_core)
  set_target_properties(plumatari_core_tests PROPERTIES OUTPUT_NAME core_tests)
  add_test(NAME atari_core_tests COMMAND plumatari_core_tests)

  # SingleStepTests' tests of the 6502, when their folder is given:
  # -DATARI_6502_TESTS=path/to/65x02/6502/v1 (https://github.com/SingleStepTests/65x02;
  # files cut short are fine).
  add_executable(atari-single-step tests/m6502_single_step.cpp)
  target_link_libraries(atari-single-step PRIVATE plumatari_core)
  set(ATARI_6502_TESTS "" CACHE PATH "Folder of SingleStepTests' 6502 JSON files")
  if(ATARI_6502_TESTS)
    add_test(NAME atari_6502_tests COMMAND atari-single-step ${ATARI_6502_TESTS})
  endif()
endif()
