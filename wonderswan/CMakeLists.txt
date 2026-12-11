# The WonderSwan and WonderSwan Color core (namespace plumws): plumws_core, with no SDL or OS
# dependencies but plum_common, and its tests. Added by plumemu's root CMakeLists.txt, or built alone.
cmake_minimum_required(VERSION 3.16)
project(plumws LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(PLUMWS_BUILD_TESTS "Build the core's tests" ON)

# The code shared with the other cores (plumemu's common/, namespace plum): the frame.
set(PLUM_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(PLUM_COMMON_DIR ${PLUM_ROOT}/common)
if(NOT TARGET plum_common)
  add_subdirectory(${PLUM_COMMON_DIR} ${CMAKE_BINARY_DIR}/common)
endif()

add_library(plumws_core STATIC
  src/core/v30mz.cpp
  src/core/display.cpp
  src/core/sound.cpp
  src/core/songs.cpp
  src/core/vgm.cpp
  src/core/eeprom.cpp
  src/core/wonderswan.cpp
  src/core/game_file.cpp
  src/core/level_reader.cpp)
target_include_directories(plumws_core PUBLIC src/core)
target_link_libraries(plumws_core PUBLIC plum_common)
if(MSVC)
  target_compile_options(plumws_core PRIVATE /W4 /utf-8)
else()
  target_compile_options(plumws_core PRIVATE -Wall -Wextra)
endif()

if(PLUMWS_BUILD_TESTS)
  enable_testing()
  add_executable(plumws_core_tests tests/core_tests.cpp)
  target_link_libraries(plumws_core_tests PRIVATE plumws_core)
  set_target_properties(plumws_core_tests PROPERTIES OUTPUT_NAME core_tests)
  add_test(NAME wonderswan_core_tests COMMAND plumws_core_tests)
endif()
