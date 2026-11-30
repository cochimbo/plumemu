# Checks plumemu-headless end to end with the WonderSwan; run by ctest as
#   cmake -DHEADLESS=path/to/plumemu-headless -DCORE_TESTS=path/to/wonderswan/core_tests
#         -DWORK=scratch/dir -P headless_tests.cmake
# The cartridge is the core tests' own (core_tests --write-cartridge): it counts the frames
# by the vertical blank interrupt, shows the count as the backdrop's shade and plays a
# square wave.

if(NOT HEADLESS OR NOT CORE_TESTS OR NOT WORK)
  message(FATAL_ERROR "HEADLESS, CORE_TESTS and WORK must be set")
endif()
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
set(card "${WORK}/card.wsc")
execute_process(COMMAND "${CORE_TESTS}" --write-cartridge "${card}" RESULT_VARIABLE code)
if(NOT code EQUAL 0)
  message(FATAL_ERROR "core_tests --write-cartridge failed")
endif()

function(run expect_code)
  execute_process(COMMAND "${HEADLESS}" ${ARGN} RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT code EQUAL expect_code)
    message(FATAL_ERROR "plumemu-headless ${ARGN}\nexit code ${code}, expected ${expect_code}\n${out}${err}")
  endif()
  set(output "${out}${err}" PARENT_SCOPE)
endfunction()

# The same picture and sound on every build: a change here means the console or the way
# a frame is hashed changed (on purpose or not; if on purpose, update them).
run(0 "${card}" --frames 120 --expect-hash 6a9c35c5 --expect-audio 9cc90435 --quiet)
run(3 "${card}" --frames 120 --expect-hash 00000000 --quiet)
run(0 "${card}" --frames 10 --json "${WORK}/run.json" --quiet)
file(READ "${WORK}/run.json" json)
if(NOT json MATCHES "\"system\": \"WonderSwanColor\"" OR NOT json MATCHES "\"width\": 224" OR NOT json MATCHES "\"height\": 144")
  message(FATAL_ERROR "--json did not describe the run:\n${json}")
endif()

# A savestate after 60 frames, loaded and run 60 more: the frame 120 of a run in one go.
run(0 "${card}" --frames 60 --save-state "${WORK}/60.state" --quiet)
run(0 "${card}" --load-state "${WORK}/60.state" --frames 60 --expect-hash 6a9c35c5 --quiet)

# A zip with the cartridge inside opens too, and is the WonderSwan's.
file(ARCHIVE_CREATE OUTPUT "${WORK}/card.zip" PATHS "${card}" FORMAT zip)
run(0 "${WORK}/card.zip" --frames 120 --expect-hash 6a9c35c5 --quiet)

# On a WonderSwan (--mono): the same game in its greys, and its own state refused on the Color.
run(0 "${card}" --frames 10 --mono --json "${WORK}/mono.json" --quiet)
file(READ "${WORK}/mono.json" json)
if(NOT json MATCHES "\"system\": \"WonderSwan\"")
  message(FATAL_ERROR "--mono did not run it on a WonderSwan:\n${json}")
endif()
run(1 "${card}" --mono --load-state "${WORK}/60.state" --frames 1 --quiet)

# Its own options, and the PNG.
run(0 "${card}" --frames 5 --png "${WORK}/last.png" --quiet)
if(NOT EXISTS "${WORK}/last.png")
  message(FATAL_ERROR "--png wrote nothing")
endif()
run(2 "${card}" --frames 5 --cheat 1000:01)
run(2 "${card}" --no-such-option)

# Sacar canciones, with the core tests' music cartridge (core_tests --write-music-cartridge):
# its three songs, each a .vgz and an .mp3; the short effect and the repeated song left out.
set(music "${WORK}/music.wsc")
execute_process(COMMAND "${CORE_TESTS}" --write-music-cartridge "${music}" RESULT_VARIABLE code)
if(NOT code EQUAL 0)
  message(FATAL_ERROR "core_tests --write-music-cartridge failed")
endif()
run(0 "${music}" --rip-songs "${WORK}/songs")
if(NOT output MATCHES "3 songs")
  message(FATAL_ERROR "--rip-songs did not find the cartridge's three songs:\n${output}")
endif()
foreach(n 001 002 003)
  foreach(ext vgz mp3)
    if(NOT EXISTS "${WORK}/songs/song ${n}.${ext}")
      message(FATAL_ERROR "--rip-songs wrote no song ${n}.${ext}:\n${output}")
    endif()
  endforeach()
endforeach()
if(EXISTS "${WORK}/songs/song 004.vgz" OR EXISTS "${WORK}/songs/song 005.vgz")
  message(FATAL_ERROR "--rip-songs kept the effect or the repeated song:\n${output}")
endif()
