# The MSX and MSX2 core (namespace plummsx): plummsx_core, with no SDL or OS dependencies but
# plum_common and the Sega core's Z80, and its tests. C-BIOS (bios/, free) is built in. Added by
# plumemu's root CMakeLists.txt, or built alone.
cmake_minimum_required(VERSION 3.16)
project(plummsx LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(PLUMMSX_BUILD_TESTS "Build the core's tests" ON)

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

add_library(plummsx_core STATIC
  src/core/v9938.cpp
  src/core/ay8910.cpp
  src/core/scc.cpp
  src/core/msx.cpp
  src/core/game_file.cpp
  src/core/level_reader.cpp
  ${CMAKE_CURRENT_BINARY_DIR}/cbios.h)
target_include_directories(plummsx_core PUBLIC src/core PRIVATE ${CMAKE_CURRENT_BINARY_DIR})

# C-BIOS's ROMs as arrays (cbios.h), made again when they change.
set(cbios_roms main_msx1 main_msx2 logo_msx1 logo_msx2 sub)
set(cbios_files "")
foreach(rom ${cbios_roms})
  list(APPEND cbios_files ${CMAKE_CURRENT_SOURCE_DIR}/bios/cbios_${rom}.rom)
endforeach()
add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/cbios.h
  COMMAND ${CMAKE_COMMAND} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/cbios.h -DDIR=${CMAKE_CURRENT_SOURCE_DIR}/bios
          -P ${CMAKE_CURRENT_SOURCE_DIR}/bios/embed.cmake
  DEPENDS ${cbios_files} ${CMAKE_CURRENT_SOURCE_DIR}/bios/embed.cmake)
target_link_libraries(plummsx_core PUBLIC plum_common plumsg_cpus PRIVATE plum_miniz)
if(MSVC)
  target_compile_options(plummsx_core PRIVATE /W4 /utf-8)
else()
  target_compile_options(plummsx_core PRIVATE -Wall -Wextra)
endif()

if(PLUMMSX_BUILD_TESTS)
  enable_testing()
  add_executable(plummsx_core_tests tests/core_tests.cpp)
  target_link_libraries(plummsx_core_tests PRIVATE plummsx_core plum_miniz)
  set_target_properties(plummsx_core_tests PROPERTIES OUTPUT_NAME core_tests)
  add_test(NAME msx_core_tests COMMAND plummsx_core_tests)
endif()
