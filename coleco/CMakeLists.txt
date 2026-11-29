# The ColecoVision core (namespace plumcv): plumcv_core, with no SDL or OS dependencies but
# plum_common and the Sega core's Z80, and its tests. Added by
# plumemu's root CMakeLists.txt, or built alone.
cmake_minimum_required(VERSION 3.16)
project(plumcv LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(PLUMCV_BUILD_TESTS "Build the core's tests" ON)

set(PLUM_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(PLUM_COMMON_DIR ${PLUM_ROOT}/common)
if(NOT TARGET plum_common)
  add_subdirectory(${PLUM_COMMON_DIR} ${CMAKE_BINARY_DIR}/common)
endif()
# The Z80 comes from the Sega core.
if(NOT TARGET plumsg_cpus)
  set(PLUMSG_BUILD_FRONTEND OFF CACHE BOOL "" FORCE)
  set(PLUMSG_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  add_subdirectory(${PLUM_ROOT}/sega ${CMAKE_BINARY_DIR}/sega)
endif()

add_library(plumcv_core STATIC
  src/core/tms9918.cpp
  src/core/sn76489.cpp
  src/core/colecovision.cpp
  src/core/game_file.cpp)
target_include_directories(plumcv_core PUBLIC src/core)
target_link_libraries(plumcv_core PUBLIC plum_common plumsg_cpus PRIVATE plum_miniz)
if(MSVC)
  target_compile_options(plumcv_core PRIVATE /W4 /utf-8)
else()
  target_compile_options(plumcv_core PRIVATE -Wall -Wextra)
endif()

if(PLUMCV_BUILD_TESTS)
  enable_testing()
  add_executable(plumcv_core_tests tests/core_tests.cpp)
  target_link_libraries(plumcv_core_tests PRIVATE plumcv_core plum_miniz)
  set_target_properties(plumcv_core_tests PROPERTIES OUTPUT_NAME core_tests)
  add_test(NAME coleco_core_tests COMMAND plumcv_core_tests)
endif()
