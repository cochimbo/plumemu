# plumemu: one emulator for Sega's consoles and Nintendo's, the sega/ core (plumsg_core)
# and the nintendo/ core (plumnin_core) in one program. Added by the root CMakeLists.txt
# when both cores are built.
#
# For now: plumemu-headless. (The window comes next; until then plumsg and plumnin still
# come out of sega/ and nintendo/.)

# The version About, the crash reports and netplay show: -DPLUMEMU_VERSION=... (the
# release workflow passes the release's), else the v* tag and commit it was built from.
set(PLUMEMU_VERSION "" CACHE STRING "Version shown in About and in crash reports (empty: git describe)")
set(plumemu_version "${PLUMEMU_VERSION}")
find_package(Git QUIET)
if(NOT plumemu_version AND GIT_FOUND)
  execute_process(COMMAND ${GIT_EXECUTABLE} describe --tags --match "v[0-9]*" --always --dirty
                  WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
                  OUTPUT_VARIABLE plumemu_version OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  string(REGEX REPLACE "^v" "" plumemu_version "${plumemu_version}")
endif()
if(NOT plumemu_version)
  set(plumemu_version "dev")
endif()
set_source_files_properties(src/app_info.cpp PROPERTIES COMPILE_DEFINITIONS "PLUM_VERSION=\"${plumemu_version}\"")

# What plumemu tells the common code about itself (its name, its nine consoles, the pad of
# the game being run) and how it tells a Sega game from a Nintendo one.
add_library(plumemu_app INTERFACE)
target_sources(plumemu_app INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/src/app_info.cpp
               ${CMAKE_CURRENT_SOURCE_DIR}/src/core/system.cpp)
target_include_directories(plumemu_app INTERFACE src)
target_link_libraries(plumemu_app INTERFACE plumsg_core plumnin_core)
target_compile_definitions(plumemu_app INTERFACE PLUM_APP_NAMESPACE=plumemu)

# The emulator without a window: each core's runner (sega/src/headless/headless.cpp,
# nintendo/src/headless/headless.cpp), chosen by the game.
add_executable(plumemu-headless src/headless/main.cpp
               ${PLUM_ROOT}/sega/src/headless/headless.cpp
               ${PLUM_ROOT}/nintendo/src/headless/headless.cpp
               ${PLUM_COMMON_DIR}/src/headless/headless_tools.cpp
               ${PLUM_COMMON_DIR}/src/headless/headless_run.cpp)
target_link_libraries(plumemu-headless PRIVATE plumemu_app plum_net)

if(PLUM_BUILD_TESTS)
  # plumemu-headless gives what plumsg-headless and plumnin-headless gave, frame by frame
  # and in the sound, for each console's built-in test program.
  add_test(NAME plumemu_headless COMMAND ${CMAKE_COMMAND} -DPLUMEMU=$<TARGET_FILE:plumemu-headless>
           -DSEGA=$<TARGET_FILE:plumsg-headless> -DNINTENDO=$<TARGET_FILE:plumnin-headless>
           -DWORK=${CMAKE_CURRENT_BINARY_DIR}/headless_test -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/headless_same.cmake)
endif()
