# The PC Engine / TurboGrafx-16 core (namespace plumpce): plumpce_core, with no SDL or OS
# dependencies, and its tests. Added by plumemu's root CMakeLists.txt, or built alone.
cmake_minimum_required(VERSION 3.16)
project(plumpce LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(PLUMPCE_BUILD_TESTS "Build the core's tests" ON)

add_library(plumpce_core STATIC
  src/core/huc6280.cpp)
target_include_directories(plumpce_core PUBLIC src/core)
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
endif()
