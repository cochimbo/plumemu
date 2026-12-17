# The code plumsg (sega/) and plumnin (nintendo/) share, in namespace plum.
#
# plum_common: what needs no SDL (the Console base with its savestates, texts and
# translations, rewind, recordings, the split of a frame into the 3D view's planes). Both
# programs link it through their cores, so in plumemu's build it is built once.
#
# The common frontend and render files (common/src/frontend, common/src/render) need
# SDL2, OpenGL and ImGui, which each program sets up for itself, so each program still
# lists them among its own sources: PLUM_COMMON_DIR/src/frontend/audio.cpp...
#
# Added by the root CMakeLists.txt, or by sega/ or nintendo/ when either is built alone.
cmake_minimum_required(VERSION 3.16)
project(plum_common LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(MSVC)
  add_compile_options(/W4 /utf-8)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
  add_compile_options(-Wall -Wextra)
endif()

find_package(Threads REQUIRED)
include(FetchContent)

# shine (LGPL 2, fixed point): the MP3 encoder of the instrument editor's Exportar a MP3.
# Pinned; built as a library of its own, so it can be swapped (its source is shine's).
FetchContent_Declare(shine
  GIT_REPOSITORY https://github.com/toots/shine.git
  GIT_TAG ab5e3526b64af1a2eaa43aa6f441a7312e013519)
FetchContent_GetProperties(shine)
if(NOT shine_POPULATED)
  FetchContent_Populate(shine)
endif()
add_library(plum_shine STATIC
  ${shine_SOURCE_DIR}/src/lib/bitstream.c
  ${shine_SOURCE_DIR}/src/lib/huffman.c
  ${shine_SOURCE_DIR}/src/lib/l3bitstream.c
  ${shine_SOURCE_DIR}/src/lib/l3loop.c
  ${shine_SOURCE_DIR}/src/lib/l3mdct.c
  ${shine_SOURCE_DIR}/src/lib/l3subband.c
  ${shine_SOURCE_DIR}/src/lib/layer3.c
  ${shine_SOURCE_DIR}/src/lib/reservoir.c
  ${shine_SOURCE_DIR}/src/lib/tables.c)
target_include_directories(plum_shine SYSTEM PUBLIC ${shine_SOURCE_DIR}/src/lib)
if(MSVC)
  target_compile_options(plum_shine PRIVATE /W0)
  # (GCC's __attribute__((unused)) on two variables.)
  target_compile_options(plum_shine PRIVATE /FI${CMAKE_CURRENT_SOURCE_DIR}/tools/shine/msvc_compat.h)
else()
  target_compile_options(plum_shine PRIVATE -w)
endif()
if(NOT MSVC)
  find_library(PLUM_LIBM m)
  if(PLUM_LIBM)
    target_link_libraries(plum_shine PUBLIC ${PLUM_LIBM})
  endif()
endif()

# miniz (vendored, MIT): zip files, savestate compression and PNG screenshots.
add_library(plum_miniz STATIC ../third_party/miniz/miniz.c)
set_target_properties(plum_miniz PROPERTIES LINKER_LANGUAGE C)
target_include_directories(plum_miniz PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/miniz)
target_compile_definitions(plum_miniz PUBLIC MINIZ_NO_STDIO MINIZ_NO_TIME MINIZ_NO_ZLIB_COMPATIBLE_NAMES)
if(MSVC)
  target_compile_options(plum_miniz PRIVATE /W0)
else()
  target_compile_options(plum_miniz PRIVATE -w)
endif()

add_library(plum_common STATIC
  src/core/console_base.cpp
  src/core/game_file_util.cpp
  src/core/video_frame.cpp
  src/core/seven_zip.cpp
  src/core/song_hunt.cpp
  src/core/sound_font.cpp
  src/core/vgm_format.cpp
  src/core/gm_sound.cpp
  src/core/mp3_encode.cpp
  src/core/i18n.cpp
  src/core/recording.cpp
  src/core/rewind.cpp
  src/core/input_lag.cpp
  src/core/cheat_list.cpp
  src/core/netplay.cpp
  src/core/level_map.cpp
  src/render/planes.cpp
  src/render/profile3d.cpp
)
# Its headers are included as "core/i18n.h", "frontend/audio.h", "render/gl.h"...
target_include_directories(plum_common PUBLIC src)
target_include_directories(plum_common PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/tsf)
# stb_image_write (public domain / MIT, vendored) encodes the JPEG frames of the AVI recordings.
target_include_directories(plum_common PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/stb)
target_link_libraries(plum_common PUBLIC plum_miniz Threads::Threads PRIVATE plum_shine)

# libchdr (BSD-3-Clause) reads CDs compressed as .chd (the Mega CD's, the PC Engine CD's).
# Pinned to a known commit.
# It brings its own copy of miniz for decompressing; its symbols are renamed so they
# do not clash with plum_miniz.
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(CHDR_WANT_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(libchdr
  GIT_REPOSITORY https://github.com/rtissera/libchdr.git
  GIT_TAG 47d794151b2b64f6aba60304e6480f4f5a2bc24b)
FetchContent_GetProperties(libchdr)
if(NOT libchdr_POPULATED)
  FetchContent_Populate(libchdr)
  add_subdirectory(${libchdr_SOURCE_DIR} ${libchdr_BINARY_DIR} EXCLUDE_FROM_ALL)
endif()
foreach(sym miniz_def_alloc_func miniz_def_free_func miniz_def_realloc_func mz_adler32 mz_crc32 mz_error mz_free
    mz_inflate mz_inflateEnd mz_inflateInit mz_inflateInit2 mz_inflateReset mz_uncompress mz_uncompress2 mz_version
    tinfl_decompress tinfl_decompress_mem_to_callback tinfl_decompress_mem_to_heap tinfl_decompress_mem_to_mem
    tinfl_decompressor_alloc tinfl_decompressor_free)
  target_compile_definitions(miniz PRIVATE ${sym}=chdr_${sym})
  target_compile_definitions(chdr-static PRIVATE ${sym}=chdr_${sym})
endforeach()
foreach(t chdr-static miniz chdr-lzma zstd)
  if(MSVC)
    target_compile_options(${t} PRIVATE /W0)
  else()
    target_compile_options(${t} PRIVATE -w)
  endif()
endforeach()

# plum_cd: the CD images (core/cd_image.cpp), for the cores with a CD drive.
add_library(plum_cd STATIC src/core/cd_image.cpp)
target_include_directories(plum_cd PUBLIC src)
target_link_libraries(plum_cd PUBLIC plum_common PRIVATE chdr-static plum_miniz)

# UDP sockets for netplay (the session itself, core/netplay.cpp, is in plum_common).
add_library(plum_net STATIC src/net/udp.cpp)
target_link_libraries(plum_net PUBLIC plum_common)
if(WIN32)
  target_link_libraries(plum_net PUBLIC ws2_32)
endif()
