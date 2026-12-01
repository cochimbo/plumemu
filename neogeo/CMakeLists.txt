# The Neo Geo core (namespace plumneo): plumneo_core, with no SDL or OS dependencies but
# plum_common, the 68000 and Z80 of the Sega core (plumsg_cpus) and ymfm's YM2610
# (plumsg_ymfm), and its tests. Added by plumemu's root CMakeLists.txt, or built alone.
cmake_minimum_required(VERSION 3.16)
project(plumneo LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(PLUMNEO_BUILD_TESTS "Build the core's tests" ON)

set(PLUM_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(PLUM_COMMON_DIR ${PLUM_ROOT}/common)
if(NOT TARGET plum_common)
  add_subdirectory(${PLUM_COMMON_DIR} ${CMAKE_BINARY_DIR}/common)
endif()
# The processors and the sound chip come from the Sega core.
if(NOT TARGET plumsg_cpus)
  set(PLUMSG_BUILD_FRONTEND OFF CACHE BOOL "" FORCE)
  set(PLUMSG_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  add_subdirectory(${PLUM_ROOT}/sega ${CMAKE_BINARY_DIR}/sega)
endif()

add_library(plumneo_core STATIC
  src/core/neogeo.cpp
  src/core/video.cpp
  src/core/ym2610.cpp
  src/core/game_file.cpp
  src/core/titles.cpp
  src/core/vgm.cpp
  src/core/songs.cpp
  src/core/score.cpp
  src/core/cmc.cpp
  src/core/protection.cpp)
target_include_directories(plumneo_core PUBLIC src/core)
target_link_libraries(plumneo_core PUBLIC plum_common plumsg_cpus PRIVATE plumsg_ymfm plum_miniz)
if(MSVC)
  target_compile_options(plumneo_core PRIVATE /W4 /utf-8)
else()
  target_compile_options(plumneo_core PRIVATE -Wall -Wextra)
endif()

if(PLUMNEO_BUILD_TESTS)
  enable_testing()
  add_executable(plumneo_core_tests tests/core_tests.cpp)
  target_link_libraries(plumneo_core_tests PRIVATE plumneo_core plum_miniz)
  set_target_properties(plumneo_core_tests PROPERTIES OUTPUT_NAME core_tests)
  add_test(NAME neogeo_core_tests COMMAND plumneo_core_tests)
endif()
