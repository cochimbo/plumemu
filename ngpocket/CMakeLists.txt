# The Neo Geo Pocket and Neo Geo Pocket Color core (namespace plumngp): plumngp_core, with no
# SDL or OS dependencies but plum_common and the Sega core's Z80, and its tests. Added by
# plumemu's root CMakeLists.txt, or built alone.
cmake_minimum_required(VERSION 3.16)
project(plumngp LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(PLUMNGP_BUILD_TESTS "Build the core's tests" ON)

set(PLUM_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(PLUM_COMMON_DIR ${PLUM_ROOT}/common)
if(NOT TARGET plum_common)
  add_subdirectory(${PLUM_COMMON_DIR} ${CMAKE_BINARY_DIR}/common)
endif()
# The Z80 that plays the sound comes from the Sega core.
if(NOT TARGET plumsg_cpus)
  set(PLUMSG_BUILD_FRONTEND OFF CACHE BOOL "" FORCE)
  set(PLUMSG_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  add_subdirectory(${PLUM_ROOT}/sega ${CMAKE_BINARY_DIR}/sega)
endif()

add_library(plumngp_core STATIC
  src/core/tlcs900h.cpp
  src/core/k2ge.cpp
  src/core/sound.cpp
  src/core/bios.cpp
  src/core/ngpocket.cpp
  src/core/game_file.cpp)
target_include_directories(plumngp_core PUBLIC src/core)
target_link_libraries(plumngp_core PUBLIC plum_common plumsg_cpus PRIVATE plum_miniz)
if(MSVC)
  target_compile_options(plumngp_core PRIVATE /W4 /utf-8)
else()
  target_compile_options(plumngp_core PRIVATE -Wall -Wextra)
endif()

if(PLUMNGP_BUILD_TESTS)
  enable_testing()
  add_executable(plumngp_core_tests tests/core_tests.cpp)
  target_link_libraries(plumngp_core_tests PRIVATE plumngp_core plum_miniz)
  set_target_properties(plumngp_core_tests PROPERTIES OUTPUT_NAME core_tests)
  add_test(NAME ngpocket_core_tests COMMAND plumngp_core_tests)
endif()
