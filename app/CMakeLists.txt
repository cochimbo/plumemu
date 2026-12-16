# plumemu: one emulator for Sega's consoles and Nintendo's, the sega/ core (plumsg_core)
# and the nintendo/ core (plumnin_core) in one program. Added by the root CMakeLists.txt
# when both cores are built.
#
# plumemu (the window) and plumemu-headless. plumsg and plumnin still come out of sega/
# and nintendo/ until plumemu takes their place.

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

# What plumemu tells the common code about itself (its name, its twelve consoles, the pad of
# the game being run) and how it tells a Sega game from a Nintendo one.
# plumemu_app_use: only what compiling against it takes (the cores, the include folder, the namespace);
# plumemu_app adds its two sources to whoever links it.
add_library(plumemu_app_use INTERFACE)
target_include_directories(plumemu_app_use INTERFACE src)
target_link_libraries(plumemu_app_use INTERFACE plumsg_core plumnin_core plumpce_core plumws_core plumatari_core plumneo_core plumngp_core plumcv_core plummsx_core plumvb_core plumvec_core)
target_compile_definitions(plumemu_app_use INTERFACE PLUM_APP_NAMESPACE=plumemu)
add_library(plumemu_app INTERFACE)
target_sources(plumemu_app INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/src/app_info.cpp
               ${CMAKE_CURRENT_SOURCE_DIR}/src/core/system.cpp)
target_link_libraries(plumemu_app INTERFACE plumemu_app_use)

# The emulator without a window: each core's runner (sega/src/headless/headless.cpp,
# nintendo/src/headless/headless.cpp, pcengine/src/headless/headless.cpp,
# wonderswan/src/headless/headless.cpp, atari/src/headless/headless.cpp,
# neogeo/src/headless/headless.cpp, ngpocket/src/headless/headless.cpp,
# coleco/src/headless/headless.cpp, msx/src/headless/headless.cpp,
# virtualboy/src/headless/headless.cpp, vectrex/src/headless/headless.cpp), chosen by the game.
add_executable(plumemu-headless src/headless/main.cpp
               ${PLUM_ROOT}/sega/src/headless/headless.cpp
               ${PLUM_ROOT}/nintendo/src/headless/headless.cpp
               ${PLUM_ROOT}/pcengine/src/headless/headless.cpp
               ${PLUM_ROOT}/wonderswan/src/headless/headless.cpp
               ${PLUM_ROOT}/atari/src/headless/headless.cpp
               ${PLUM_ROOT}/neogeo/src/headless/headless.cpp
               ${PLUM_ROOT}/ngpocket/src/headless/headless.cpp
               ${PLUM_ROOT}/coleco/src/headless/headless.cpp
               ${PLUM_ROOT}/msx/src/headless/headless.cpp
               ${PLUM_ROOT}/virtualboy/src/headless/headless.cpp
               ${PLUM_ROOT}/vectrex/src/headless/headless.cpp
               ${PLUM_COMMON_DIR}/src/headless/headless_tools.cpp
               ${PLUM_COMMON_DIR}/src/headless/headless_run.cpp)
target_link_libraries(plumemu-headless PRIVATE plumemu_app plum_net)

# plumemu as a Model Context Protocol server (src/mcp): an AI client loads a game, runs
# frames, pushes buttons, takes screenshots and reads memory over stdio. See docs/mcp.md.
add_library(plumemu_mcp_lib STATIC src/core/game_console.cpp src/mcp/json.cpp src/mcp/game_loader.cpp src/mcp/session.cpp src/mcp/bot.cpp src/mcp/pad_names.cpp
            src/mcp/tools.cpp src/mcp/server.cpp ${PLUM_COMMON_DIR}/src/headless/headless_tools.cpp)
target_include_directories(plumemu_mcp_lib PUBLIC src)
target_link_libraries(plumemu_mcp_lib PUBLIC plumemu_app plum_net)
add_executable(plumemu-mcp src/mcp/main.cpp)
target_link_libraries(plumemu-mcp PRIVATE plumemu_mcp_lib)
# plumemu-lag: a game's input lag, measured without a window (common/src/core/input_lag.h).
add_executable(plumemu-lag src/headless/input_lag_main.cpp)
target_link_libraries(plumemu-lag PRIVATE plumemu_mcp_lib)

set(SEGA ${PLUM_ROOT}/sega)
set(NINTENDO ${PLUM_ROOT}/nintendo)
set(PCENGINE ${PLUM_ROOT}/pcengine)
set(WONDERSWAN ${PLUM_ROOT}/wonderswan)
set(ATARI ${PLUM_ROOT}/atari)
set(NEOGEO ${PLUM_ROOT}/neogeo)
set(NGPOCKET ${PLUM_ROOT}/ngpocket)
set(COLECO ${PLUM_ROOT}/coleco)
set(MSX ${PLUM_ROOT}/msx)
set(VIRTUALBOY ${PLUM_ROOT}/virtualboy)
set(VECTREX ${PLUM_ROOT}/vectrex)

if(PLUM_BUILD_FRONTEND)
include(FetchContent)
# The window: the common main loop and interface with plumemu's frontend (src/frontend,
# src/render), which runs a Sega game with the sega/ core and a Nintendo one with the
# nintendo/ core; each core's own windows (Sega's instrument editor, Partitura and music
# batch, Nintendo's instrument editor) and 3D models come with it. SDL2 and ImGui are
# sega/'s.
# Everything but main() is an object library, so that the interface's tests (tests/ui_tests.cpp)
# link the very same code.
add_library(plumemu_frontend OBJECT
  src/frontend/app_main.cpp
  src/frontend/neogeo_music.cpp
  src/core/game_console.cpp
  src/mcp/json.cpp
  src/mcp/bot.cpp
  src/mcp/pad_names.cpp
  ${PLUM_COMMON_DIR}/src/frontend/crash.cpp
  ${PLUM_COMMON_DIR}/src/frontend/input.cpp
  src/frontend/buttons.cpp
  src/frontend/controllers.cpp
  src/frontend/controller_icons.cpp
  ${PLUM_COMMON_DIR}/src/frontend/audio.cpp
  src/frontend/settings.cpp
  src/frontend/migrate.cpp
  ${PLUM_COMMON_DIR}/src/frontend/settings_ini.cpp
  ${PLUM_COMMON_DIR}/src/frontend/game_options.cpp
  ${SEGA}/src/frontend/instrument_editor.cpp
  ${SEGA}/src/frontend/score_view.cpp
  ${SEGA}/src/frontend/music_batch.cpp
  ${NINTENDO}/src/frontend/instrument_editor.cpp
  ${PLUM_COMMON_DIR}/src/frontend/file_dialog.cpp
  src/frontend/ui.cpp
  src/frontend/level_maps.cpp
  src/frontend/map_viewer.cpp
  src/frontend/map_window.cpp
  src/frontend/level_games.cpp
  ${PLUM_COMMON_DIR}/src/frontend/handheld.cpp
  ${PLUM_COMMON_DIR}/src/frontend/osk.cpp
  ${PLUM_COMMON_DIR}/src/frontend/theme.cpp
  src/frontend/library.cpp
  src/frontend/library_scan.cpp
  ${PLUM_COMMON_DIR}/src/frontend/texture_cache.cpp
  ${PLUM_COMMON_DIR}/src/frontend/library_names.cpp
  ${PLUM_COMMON_DIR}/src/frontend/game_info.cpp
  ${PLUM_COMMON_DIR}/src/frontend/game_info_data.cpp
  ${PLUM_COMMON_DIR}/src/frontend/genre_data.cpp
  ${PLUM_COMMON_DIR}/src/frontend/genres.cpp
  ${PLUM_COMMON_DIR}/src/frontend/http.cpp
  src/frontend/screenscraper.cpp
  src/frontend/video_player.cpp
  ${PLUM_COMMON_DIR}/src/frontend/screenscraper_data.cpp
  ${PLUM_COMMON_DIR}/src/frontend/ui_media.cpp
  ${PLUM_COMMON_DIR}/src/frontend/ui_base.cpp
  ${PLUM_COMMON_DIR}/src/frontend/ui_states.cpp
  ${PLUM_COMMON_DIR}/src/frontend/ui_controls.cpp
  ${PLUM_COMMON_DIR}/src/frontend/ui_library_list.cpp
  ${PLUM_COMMON_DIR}/src/frontend/ui_genres.cpp
  ${PLUM_COMMON_DIR}/src/frontend/manual.cpp
  ${PLUM_COMMON_DIR}/src/frontend/cheat_database.cpp
  ${PLUM_COMMON_DIR}/src/frontend/languages.cpp
  ${PLUM_COMMON_DIR}/src/frontend/achievements_ui.cpp
  ${PLUM_COMMON_DIR}/src/frontend/achievements.cpp
  ${PLUM_COMMON_DIR}/src/render/gl.cpp
  ${PLUM_COMMON_DIR}/src/render/gl_renderers.cpp
  ${PLUM_COMMON_DIR}/src/render/box_shelf.cpp
  src/render/shelf_consoles.cpp
  ${PLUM_COMMON_DIR}/src/render/room.cpp
  src/render/console_models.cpp
  ${SEGA}/src/render/console_models.cpp
  ${NINTENDO}/src/render/console_models.cpp
  ${PCENGINE}/src/render/console_models.cpp
  ${WONDERSWAN}/src/render/console_models.cpp
  ${ATARI}/src/render/console_models.cpp
  ${NEOGEO}/src/render/console_models.cpp
  ${NGPOCKET}/src/render/console_models.cpp
  ${COLECO}/src/render/console_models.cpp
  ${MSX}/src/render/console_models.cpp
  ${VIRTUALBOY}/src/render/console_models.cpp
  ${VECTREX}/src/render/console_models.cpp
  ${PLUM_COMMON_DIR}/src/render/gltf_model.cpp
  ${PLUM_COMMON_DIR}/src/render/upscale.cpp
)
add_executable(plumemu WIN32 ${PLUM_COMMON_DIR}/src/frontend/main.cpp)
if(WIN32)
  target_sources(plumemu PRIVATE src/frontend/plumemu.rc)
endif()
FetchContent_GetProperties(rcheevos)
target_include_directories(plumemu_frontend PUBLIC src/frontend ${PLUM_ROOT}/third_party/stb ${PLUM_ROOT}/third_party/cgltf
                           ${rcheevos_SOURCE_DIR}/src/rhash)

# The PLUMEMU logo, the plum icon and the interface's fonts, built into the executable as
# byte arrays (logo_png.h, vt323_ttf.h...).
function(plumemu_embed file var)
  set(path ${CMAKE_CURRENT_SOURCE_DIR}/src/frontend/assets/${file})
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${path})
  file(READ ${path} hex HEX)
  string(REPEAT "[0-9a-f][0-9a-f]" 32 line)
  string(REGEX REPLACE "(${line})" "\\1\n" hex "${hex}")
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," hex "${hex}")
  get_filename_component(name ${file} NAME)
  string(MAKE_C_IDENTIFIER ${name} header)
  set(out ${CMAKE_CURRENT_BINARY_DIR}/generated/${header}.h)
  file(WRITE ${out}.tmp
    "// Generated by CMakeLists.txt from src/frontend/assets/${file}.\n#pragma once\n"
    "static const unsigned char ${var}[] = {\n${hex}\n};\n")
  configure_file(${out}.tmp ${out} COPYONLY)
endfunction()
plumemu_embed(logo.png kLogoPng)
plumemu_embed(icon.png kIconPng)
plumemu_embed(fonts/vt323.ttf kVT323)
plumemu_embed(fonts/press_start_2p.ttf kPressStart2P)

# Photos of what can be plugged into a console's ports (src/frontend/assets/pads/<its word in
# plumemu.ini>.png), as the table kPadPhotos in pad_photos.h: none is fine, the drawing is used.
file(GLOB pad_photos CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/frontend/assets/pads/*.png)
list(SORT pad_photos)
set(pad_table "")
set(pad_includes "")
foreach(photo ${pad_photos})
  get_filename_component(word ${photo} NAME_WE)
  string(MAKE_C_IDENTIFIER ${word} id)
  plumemu_embed(pads/${word}.png kPadPhoto_${id})
  string(APPEND pad_includes "#include \"${id}_png.h\"\n")
  string(APPEND pad_table "    {\"${word}\", kPadPhoto_${id}, sizeof(kPadPhoto_${id})},\n")
endforeach()
set(out ${CMAKE_CURRENT_BINARY_DIR}/generated/pad_photos.h)
file(WRITE ${out}.tmp
  "// Generated by CMakeLists.txt from src/frontend/assets/pads/.\n#pragma once\n#include <cstddef>\n"
  "${pad_includes}struct PadPhoto { const char* word; const unsigned char* data; size_t size; };\n"
  "static const PadPhoto kPadPhotos[] = {\n${pad_table}    {nullptr, nullptr, 0}\n};\n")
configure_file(${out}.tmp ${out} COPYONLY)

# The translations (lang_po.h): the common texts' .po, then Sega's, Nintendo's, the PC Engine's,
# the WonderSwan's and plumemu's.
set(PLUMEMU_LANGUAGES en fr pt)
set(lang_header "// Generated by CMakeLists.txt from the .po files of common/, sega/, nintendo/, pcengine/,\n// wonderswan/, atari/, neogeo/, ngpocket/, coleco/, msx/, virtualboy/, vectrex/ and app/.\n#pragma once\n")
foreach(lang ${PLUMEMU_LANGUAGES})
  set(hex "")
  foreach(dir ${PLUM_COMMON_DIR} ${SEGA} ${NINTENDO} ${PCENGINE} ${WONDERSWAN} ${ATARI} ${NEOGEO} ${NGPOCKET} ${COLECO} ${MSX} ${VIRTUALBOY} ${VECTREX} ${CMAKE_CURRENT_SOURCE_DIR})
    get_filename_component(po ${dir}/src/frontend/lang/${lang}.po ABSOLUTE)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${po})
    file(READ ${po} part HEX)
    if(hex)
      set(hex "${hex}0a${part}")
    else()
      set(hex "${part}")
    endif()
  endforeach()
  string(REPEAT "[0-9a-f][0-9a-f]" 32 line)
  string(REGEX REPLACE "(${line})" "\\1\n" hex "${hex}")
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," hex "${hex}")
  string(APPEND lang_header "static const unsigned char kLangPo_${lang}[] = {\n${hex}\n};\n")
endforeach()
set(out ${CMAKE_CURRENT_BINARY_DIR}/generated/lang_po.h)
file(WRITE ${out}.tmp "${lang_header}")
configure_file(${out}.tmp ${out} COPYONLY)
target_include_directories(plumemu_frontend PUBLIC ${CMAKE_CURRENT_BINARY_DIR}/generated)

# SDL2 as sega/ found it (an installed one is imported in each folder that asks).
if(NOT TARGET SDL2::SDL2 AND NOT TARGET SDL2::SDL2-static)
  find_package(SDL2 CONFIG QUIET)
endif()
if(TARGET SDL2::SDL2)
  set(plumemu_sdl2 SDL2::SDL2)
else()
  set(plumemu_sdl2 SDL2::SDL2-static)
endif()
find_package(Threads REQUIRED)
# plumemu_app (an interface library with sources of its own) is compiled once, here; whoever links the
# objects gets what compiling against it takes through plumemu_app_use.
target_link_libraries(plumemu_frontend PRIVATE plumemu_app)
target_link_libraries(plumemu_frontend PUBLIC plumemu_app_use plum_net plumsg_rcheevos plumsg_imgui ${plumemu_sdl2} Threads::Threads)
target_link_libraries(plumemu PRIVATE plumemu_frontend)
if(TARGET SDL2::SDL2main)
  target_link_libraries(plumemu PRIVATE SDL2::SDL2main)  # (main() is plumemu's)
endif()
if(WIN32)
  target_link_libraries(plumemu_frontend PUBLIC comdlg32 wininet crypt32 dbghelp advapi32 mfplat mfreadwrite mfuuid ole32 propsys)
endif()
# ScreenScraper's developer account for plumemu: the installer's build passes it from the
# repository's secrets. Without one the user can type one in the library's media window.
set(PLUMEMU_SCREENSCRAPER_DEVID "" CACHE STRING "ScreenScraper developer id built into plumemu")
set(PLUMEMU_SCREENSCRAPER_DEVPASSWORD "" CACHE STRING "ScreenScraper developer password built into plumemu")
if(PLUMEMU_SCREENSCRAPER_DEVID)
  set_source_files_properties(src/frontend/screenscraper.cpp PROPERTIES COMPILE_DEFINITIONS
    "PLUMEMU_SS_DEVID=\"${PLUMEMU_SCREENSCRAPER_DEVID}\";PLUMEMU_SS_DEVPASSWORD=\"${PLUMEMU_SCREENSCRAPER_DEVPASSWORD}\"")
endif()

if(WIN32 AND TARGET SDL2::SDL2)
  add_custom_command(TARGET plumemu POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL2::SDL2> $<TARGET_FILE_DIR:plumemu>)
endif()
# The 3D view's console models, both cores', in models/ beside the executable.
add_custom_command(TARGET plumemu POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${SEGA}/assets/models $<TARGET_FILE_DIR:plumemu>/models
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${NINTENDO}/assets/models $<TARGET_FILE_DIR:plumemu>/models
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${PCENGINE}/assets/models $<TARGET_FILE_DIR:plumemu>/models
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${VECTREX}/assets/models $<TARGET_FILE_DIR:plumemu>/models
  COMMAND ${CMAKE_COMMAND} -E copy ${SEGA}/assets/models/CREDITS.txt $<TARGET_FILE_DIR:plumemu>/models/CREDITS-sega.txt
  COMMAND ${CMAKE_COMMAND} -E copy ${NINTENDO}/assets/models/CREDITS.txt $<TARGET_FILE_DIR:plumemu>/models/CREDITS-nintendo.txt
  COMMAND ${CMAKE_COMMAND} -E copy ${PCENGINE}/assets/models/CREDITS.txt $<TARGET_FILE_DIR:plumemu>/models/CREDITS-pcengine.txt
  COMMAND ${CMAKE_COMMAND} -E copy ${VECTREX}/assets/models/CREDITS.txt $<TARGET_FILE_DIR:plumemu>/models/CREDITS-vectrex.txt
  COMMAND ${CMAKE_COMMAND} -E rm -f $<TARGET_FILE_DIR:plumemu>/models/CREDITS.txt)
endif()  # PLUM_BUILD_FRONTEND

if(PLUM_BUILD_TESTS)
  # Taking in plumsg's and plumnin's data the first time (src/frontend/migrate.cpp).
  if(PLUM_BUILD_FRONTEND)
    add_executable(plumemu_migrate_tests tests/migrate_tests.cpp src/frontend/migrate.cpp src/frontend/settings.cpp
                   src/frontend/buttons.cpp src/frontend/controllers.cpp ${PLUM_COMMON_DIR}/src/frontend/settings_ini.cpp ${PLUM_COMMON_DIR}/src/frontend/genre_data.cpp
                   ${PLUM_COMMON_DIR}/src/frontend/game_options.cpp ${PLUM_COMMON_DIR}/src/frontend/input.cpp
                   ${PLUM_COMMON_DIR}/src/frontend/crash.cpp ${PLUM_COMMON_DIR}/src/frontend/handheld.cpp)
    target_include_directories(plumemu_migrate_tests PRIVATE src/frontend)
    target_link_libraries(plumemu_migrate_tests PRIVATE plumemu_app ${plumemu_sdl2})
    add_test(NAME plumemu_migrate COMMAND plumemu_migrate_tests ${CMAKE_CURRENT_BINARY_DIR}/migrate_test)
    # The interface itself, drawn in a window nobody sees and driven by a virtual pad: screenshots of
    # the main screens against tests/ui_golden, and walks with the pad (tests/ui_tests.cpp). It needs an X
    # server and OpenGL 3.3: with xvfb-run at hand it runs in one (Mesa's software renderer), else on the
    # display there is; with neither it is skipped (exit code 77).
    add_executable(plumemu_ui_tests tests/ui_tests.cpp)
    target_include_directories(plumemu_ui_tests PRIVATE ${PLUM_ROOT}/third_party/stb ${PLUM_ROOT}/third_party/miniz
                               ${imgui_SOURCE_DIR})
    target_link_libraries(plumemu_ui_tests PRIVATE plumemu_frontend)
    find_program(PLUM_XVFB_RUN xvfb-run)
    set(ui_test_command $<TARGET_FILE:plumemu_ui_tests> ${CMAKE_CURRENT_SOURCE_DIR}/tests/ui_golden ${CMAKE_CURRENT_BINARY_DIR}/ui_test)
    if(PLUM_XVFB_RUN AND UNIX AND NOT APPLE)
      set(ui_test_command ${PLUM_XVFB_RUN} -a -s "-screen 0 1920x1080x24" ${ui_test_command})
    endif()
    add_test(NAME plumemu_ui COMMAND ${ui_test_command})
    set_tests_properties(plumemu_ui PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300
                         ENVIRONMENT "LIBGL_ALWAYS_SOFTWARE=1;SDL_AUDIODRIVER=dummy")
  endif()
  # Every text in plumemu's tr() has its translation in every .po it reads.
  find_package(Python3 COMPONENTS Interpreter QUIET)
  if(Python3_Interpreter_FOUND)
    add_test(NAME plumemu_i18n COMMAND Python3::Interpreter ${PLUM_ROOT}/tools/i18n.py --check common sega nintendo pcengine wonderswan atari neogeo ngpocket coleco msx virtualboy vectrex app)
  endif()
  # plumemu-headless end to end, with the checks plumsg-headless and plumnin-headless had
  # (and the PC Engine's):
  # hashes, savestates of earlier versions, input scripts, netplay, recordings...
  add_test(NAME sega_headless COMMAND ${CMAKE_COMMAND} -DHEADLESS=$<TARGET_FILE:plumemu-headless>
           -DWORK=${CMAKE_CURRENT_BINARY_DIR}/sega_headless_test -DSTATES=${SEGA}/tests/states
           -P ${SEGA}/tests/headless_tests.cmake)
  add_test(NAME nintendo_headless COMMAND ${CMAKE_COMMAND} -DHEADLESS=$<TARGET_FILE:plumemu-headless>
           -DCORE_TESTS=$<TARGET_FILE:plumnin_core_tests> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/nintendo_headless_test -DSTATES=${NINTENDO}/tests/states
           -P ${NINTENDO}/tests/headless_tests.cmake)
  add_test(NAME pcengine_headless COMMAND ${CMAKE_COMMAND} -DHEADLESS=$<TARGET_FILE:plumemu-headless>
           -DCORE_TESTS=$<TARGET_FILE:plumpce_core_tests> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/pcengine_headless_test
           -P ${PCENGINE}/tests/headless_tests.cmake)
  add_test(NAME wonderswan_headless COMMAND ${CMAKE_COMMAND} -DHEADLESS=$<TARGET_FILE:plumemu-headless>
           -DCORE_TESTS=$<TARGET_FILE:plumws_core_tests> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/wonderswan_headless_test
           -P ${WONDERSWAN}/tests/headless_tests.cmake)
  add_test(NAME atari_headless COMMAND ${CMAKE_COMMAND} -DHEADLESS=$<TARGET_FILE:plumemu-headless>
           -DCORE_TESTS=$<TARGET_FILE:plumatari_core_tests> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/atari_headless_test
           -P ${ATARI}/tests/headless_tests.cmake)
  add_test(NAME neogeo_headless COMMAND ${CMAKE_COMMAND} -DHEADLESS=$<TARGET_FILE:plumemu-headless>
           -DCORE_TESTS=$<TARGET_FILE:plumneo_core_tests> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/neogeo_headless_test
           -P ${NEOGEO}/tests/headless_tests.cmake)
  add_test(NAME ngpocket_headless COMMAND ${CMAKE_COMMAND} -DHEADLESS=$<TARGET_FILE:plumemu-headless>
           -DCORE_TESTS=$<TARGET_FILE:plumngp_core_tests> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/ngpocket_headless_test
           -P ${NGPOCKET}/tests/headless_tests.cmake)
  add_test(NAME coleco_headless COMMAND ${CMAKE_COMMAND} -DHEADLESS=$<TARGET_FILE:plumemu-headless>
           -DCORE_TESTS=$<TARGET_FILE:plumcv_core_tests> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/coleco_headless_test
           -P ${COLECO}/tests/headless_tests.cmake)
  add_test(NAME msx_headless COMMAND ${CMAKE_COMMAND} -DHEADLESS=$<TARGET_FILE:plumemu-headless>
           -DCORE_TESTS=$<TARGET_FILE:plummsx_core_tests> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/msx_headless_test
           -P ${MSX}/tests/headless_tests.cmake)
  add_test(NAME virtualboy_headless COMMAND ${CMAKE_COMMAND} -DHEADLESS=$<TARGET_FILE:plumemu-headless>
           -DCORE_TESTS=$<TARGET_FILE:plumvb_core_tests> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/virtualboy_headless_test
           -P ${VIRTUALBOY}/tests/headless_tests.cmake)
  add_test(NAME vectrex_headless COMMAND ${CMAKE_COMMAND} -DHEADLESS=$<TARGET_FILE:plumemu-headless>
           -DCORE_TESTS=$<TARGET_FILE:plumvec_core_tests> -DWORK=${CMAKE_CURRENT_BINARY_DIR}/vectrex_headless_test
           -P ${VECTREX}/tests/headless_tests.cmake)
  # The 240p Test Suite's screens (sega/tests/240p): each must draw as it did.
  add_test(NAME sega_240p COMMAND ${CMAKE_COMMAND} -DHEADLESS=$<TARGET_FILE:plumemu-headless>
           -DWORK=${CMAKE_CURRENT_BINARY_DIR}/240p_test -P ${SEGA}/tests/240p_tests.cmake)
endif()

if(PLUM_BUILD_TESTS)
  # plumemu-mcp's JSON, protocol and tools, on a tiny NES program.
  add_executable(plumemu_mcp_tests tests/mcp_tests.cpp)
  target_link_libraries(plumemu_mcp_tests PRIVATE plumemu_mcp_lib)
  add_test(NAME plumemu_mcp COMMAND plumemu_mcp_tests)
endif()

if(PLUM_BUILD_FUZZERS)
  # libFuzzer targets: ./fuzz_zip corpus/ (see docs/security-fuzzing.md).
  foreach(f json zip game state)
    add_executable(fuzz_${f} tests/fuzz/fuzz_${f}.cpp)
    target_link_libraries(fuzz_${f} PRIVATE plumemu_mcp_lib)
    target_include_directories(fuzz_${f} PRIVATE ${PLUM_COMMON_DIR}/src ${CMAKE_SOURCE_DIR}/third_party/miniz)
    target_link_options(fuzz_${f} PRIVATE -fsanitize=fuzzer)
  endforeach()
endif()

if(PLUM_BUILD_TESTS)
  # The library's scan and its cache (src/frontend/library_scan.cpp); with --bench FOLDER it
  # times the scan of a real library.
  add_executable(plumemu_library_scan_tests tests/library_scan_tests.cpp src/frontend/library_scan.cpp)
  target_include_directories(plumemu_library_scan_tests PRIVATE src)
  target_link_libraries(plumemu_library_scan_tests PRIVATE plumemu_app)
  add_test(NAME plumemu_library_scan COMMAND plumemu_library_scan_tests ${CMAKE_CURRENT_BINARY_DIR}/library_scan_test)
endif()
