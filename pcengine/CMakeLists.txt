# The PC Engine / TurboGrafx-16 core (namespace plumpce): plumpce_core, with no SDL or OS
# dependencies but plum_common, and its tests. Added by plumemu's root CMakeLists.txt, or built alone.
cmake_minimum_required(VERSION 3.16)
project(plumpce LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(PLUMPCE_BUILD_TESTS "Build the core's tests" ON)

# The code shared with the other cores (plumemu's common/, namespace plum): the frame.
set(PLUM_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(PLUM_COMMON_DIR ${PLUM_ROOT}/common)
if(NOT TARGET plum_common)
  add_subdirectory(${PLUM_COMMON_DIR} ${CMAKE_BINARY_DIR}/common)
endif()

add_library(plumpce_core STATIC
  src/core/huc6280.cpp
  src/core/huc6260.cpp
  src/core/huc6270.cpp
  src/core/psg.cpp
  src/core/songs.cpp
  src/core/vgm.cpp
  src/core/pads.cpp
  src/core/pc_engine.cpp
  src/core/game_file.cpp
  src/core/cd_unit.cpp
  src/core/level_reader.cpp)
target_include_directories(plumpce_core PUBLIC src/core)
target_link_libraries(plumpce_core PUBLIC plum_common plum_cd)
if(MSVC)
  target_compile_options(plumpce_core PRIVATE /W4 /utf-8)
else()
  target_compile_options(plumpce_core PRIVATE -Wall -Wextra)
endif()

if(PLUMPCE_BUILD_TESTS)
  enable_testing()
  add_executable(plumpce_core_tests tests/core_tests.cpp)
  target_link_libraries(plumpce_core_tests PRIVATE plumpce_core)
  set_target_properties(plumpce_core_tests PROPERTIES OUTPUT_NAME core_tests)
  add_test(NAME pcengine_core_tests COMMAND plumpce_core_tests)

  # SingleStepTests' tests of the HuC6280, when their folder is given:
  # -DHUC6280_TESTS=path/to/HuC6280/v1 (https://github.com/SingleStepTests/HuC6280; the
  # .json.bin files, which may be cut short).
  add_executable(huc6280-single-step tests/huc6280_single_step.cpp)
  target_link_libraries(huc6280-single-step PRIVATE plumpce_core)
  set(HUC6280_TESTS "" CACHE PATH "Folder of SingleStepTests' HuC6280 .json.bin files")
  if(HUC6280_TESTS)
    add_test(NAME pcengine_huc6280_tests COMMAND huc6280-single-step ${HUC6280_TESTS})
  endif()
endif()
