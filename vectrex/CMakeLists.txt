# The Vectrex core (namespace plumvec): plumvec_core, with no SDL or OS dependencies but
# plum_common and the MSX core's AY-3-8910 (the Vectrex has its AY-3-8912), and its tests.
# Added by plumemu's root CMakeLists.txt, or built alone.
cmake_minimum_required(VERSION 3.16)
project(plumvec LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(PLUMVEC_BUILD_TESTS "Build the core's tests" ON)

set(PLUM_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(PLUM_COMMON_DIR ${PLUM_ROOT}/common)
if(NOT TARGET plum_common)
  add_subdirectory(${PLUM_COMMON_DIR} ${CMAKE_BINARY_DIR}/common)
endif()
# The AY-3-8910 comes from the MSX core.
if(NOT TARGET plummsx_core)
  set(PLUMMSX_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  add_subdirectory(${PLUM_ROOT}/msx ${CMAKE_BINARY_DIR}/msx)
endif()

add_library(plumvec_core STATIC
  src/core/m6809.cpp
  src/core/via6522.cpp
  src/core/vectrex.cpp
  src/core/game_file.cpp)
target_include_directories(plumvec_core PUBLIC src/core)
target_link_libraries(plumvec_core PUBLIC plum_common plummsx_core PRIVATE plum_miniz)
if(MSVC)
  target_compile_options(plumvec_core PRIVATE /W4 /utf-8)
else()
  target_compile_options(plumvec_core PRIVATE -Wall -Wextra)
endif()

if(PLUMVEC_BUILD_TESTS)
  enable_testing()
  add_executable(plumvec_core_tests tests/core_tests.cpp)
  target_link_libraries(plumvec_core_tests PRIVATE plumvec_core plum_miniz)
  set_target_properties(plumvec_core_tests PROPERTIES OUTPUT_NAME core_tests)
  add_test(NAME vectrex_core_tests COMMAND plumvec_core_tests)
endif()
