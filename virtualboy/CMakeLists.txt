# The Virtual Boy core (namespace plumvb): plumvb_core, with no SDL or OS dependencies but
# plum_common, and its tests. Added by plumemu's root CMakeLists.txt, or built alone.
cmake_minimum_required(VERSION 3.16)
project(plumvb LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(PLUMVB_BUILD_TESTS "Build the core's tests" ON)

set(PLUM_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(PLUM_COMMON_DIR ${PLUM_ROOT}/common)
if(NOT TARGET plum_common)
  add_subdirectory(${PLUM_COMMON_DIR} ${CMAKE_BINARY_DIR}/common)
endif()

add_library(plumvb_core STATIC
  src/core/v810.cpp
  src/core/vip.cpp
  src/core/vsu.cpp
  src/core/virtualboy.cpp
  src/core/game_file.cpp)
target_include_directories(plumvb_core PUBLIC src/core)
target_link_libraries(plumvb_core PUBLIC plum_common PRIVATE plum_miniz)
if(MSVC)
  target_compile_options(plumvb_core PRIVATE /W4 /utf-8)
else()
  target_compile_options(plumvb_core PRIVATE -Wall -Wextra)
endif()

if(PLUMVB_BUILD_TESTS)
  enable_testing()
  add_executable(plumvb_core_tests tests/core_tests.cpp)
  target_link_libraries(plumvb_core_tests PRIVATE plumvb_core plum_miniz)
  set_target_properties(plumvb_core_tests PROPERTIES OUTPUT_NAME core_tests)
  add_test(NAME virtualboy_core_tests COMMAND plumvb_core_tests)
endif()
