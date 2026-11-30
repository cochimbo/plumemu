# Checks plumemu-headless end to end with the Neo Geo; run by ctest as
#   cmake -DHEADLESS=path/to/plumemu-headless -DCORE_TESTS=path/to/neogeo/core_tests
#         -DWORK=scratch/dir -P headless_tests.cmake
# The sets are the core tests' own (core_tests --write-sets): test.zip, a game that draws a
# sprite, a fix tile and the backdrop and has its Z80 answer and play a tone; testa.zip, a
# clone of it with only its P ROM; and neogeo.zip, a BIOS of their own that starts it.

if(NOT HEADLESS OR NOT CORE_TESTS OR NOT WORK)
  message(FATAL_ERROR "HEADLESS, CORE_TESTS and WORK must be set")
endif()
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}/sets")
execute_process(COMMAND "${CORE_TESTS}" --write-sets "${WORK}/sets" RESULT_VARIABLE code)
if(NOT code EQUAL 0)
  message(FATAL_ERROR "core_tests --write-sets failed")
endif()
set(game "${WORK}/sets/test.zip")

function(run expect_code)
  execute_process(COMMAND "${HEADLESS}" ${ARGN} RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT code EQUAL expect_code)
    message(FATAL_ERROR "plumemu-headless ${ARGN}\nexit code ${code}, expected ${expect_code}\n${out}${err}")
  endif()
  set(output "${out}${err}" PARENT_SCOPE)
endfunction()

# The same picture and sound on every build: a change here means the console or the way
# a frame is hashed changed (on purpose or not; if on purpose, update them).
set(hash e375b305)
set(audio 4c49b48f)
run(0 "${game}" --frames 120 --expect-hash ${hash} --expect-audio ${audio} --quiet)
run(3 "${game}" --frames 120 --expect-hash 00000000 --quiet)
run(0 "${game}" --frames 10 --json "${WORK}/run.json" --quiet)
file(READ "${WORK}/run.json" json)
if(NOT json MATCHES "\"system\": \"NeoGeo\"" OR NOT json MATCHES "\"width\": 320" OR NOT json MATCHES "\"height\": 224")
  message(FATAL_ERROR "--json did not describe the run:\n${json}")
endif()

# A savestate after 60 frames, loaded and run 60 more: the frame 120 of a run in one go.
run(0 "${game}" --frames 60 --save-state "${WORK}/60.state" --quiet)
run(0 "${game}" --load-state "${WORK}/60.state" --frames 60 --expect-hash ${hash} --quiet)
# --mvs with no arcade BIOS in the set takes the home console's.
run(0 "${game}" --mvs --load-state "${WORK}/60.state" --frames 60 --expect-hash ${hash} --quiet)
# An arcade's BIOS set (the same program as an MVS's, sp-s2.sp1): a state of the home
# console's does not load into it.
file(MAKE_DIRECTORY "${WORK}/mvs")
file(ARCHIVE_EXTRACT INPUT "${WORK}/sets/neogeo.zip" DESTINATION "${WORK}/mvs")
file(RENAME "${WORK}/mvs/neo-epo.bin" "${WORK}/mvs/sp-s2.sp1")
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar cf "${WORK}/mvs.zip" --format=zip sp-s2.sp1 sfix.sfix 000-lo.lo sm1.sm1
                WORKING_DIRECTORY "${WORK}/mvs" RESULT_VARIABLE code)
if(NOT code EQUAL 0)
  message(FATAL_ERROR "could not make the MVS BIOS set")
endif()
run(0 "${game}" --bios "${WORK}/mvs.zip" --frames 120 --quiet)
run(1 "${game}" --bios "${WORK}/mvs.zip" --load-state "${WORK}/60.state" --frames 1 --quiet)

# The clone, with its parent's chips.
run(0 "${WORK}/sets/testa.zip" --frames 120 --expect-hash ${hash} --quiet)

# The BIOS: given, or missing (the game alone in a folder of its own).
run(0 "${game}" --bios "${WORK}/sets/neogeo.zip" --frames 120 --expect-hash ${hash} --quiet)
run(1 "${game}" --bios "${game}" --frames 1 --quiet)
file(MAKE_DIRECTORY "${WORK}/alone/games")
file(COPY "${game}" DESTINATION "${WORK}/alone/games")
run(1 "${WORK}/alone/games/test.zip" --frames 1 --quiet)

# Sacar canciones: the test game's one tune, as a .vgz, an .mp3 and a MIDI with its
# instruments, in a folder it makes.
run(0 "${game}" --rip-songs "${WORK}/songs/new" --rip-range 10-11 --rip-max 8)
foreach(f song01.vgz song01.mp3 song01.mid instruments.sf2)
  if(NOT EXISTS "${WORK}/songs/new/${f}")
    message(FATAL_ERROR "--rip-songs wrote no ${f}:\n${output}")
  endif()
endforeach()
file(SIZE "${WORK}/songs/new/song01.mp3" mp3size)
if(mp3size LESS 50000)
  message(FATAL_ERROR "--rip-songs: song01.mp3 is too short (${mp3size} bytes)")
endif()

# The PNG, a cheat (RAM is 100000-10FFFF) and an unknown option.
run(0 "${game}" --frames 5 --png "${WORK}/last.png" --quiet)
if(NOT EXISTS "${WORK}/last.png")
  message(FATAL_ERROR "--png wrote nothing")
endif()
run(0 "${game}" --frames 5 --cheat 100000:09 --quiet)
run(2 "${game}" --frames 5 --cheat 200000:09)
run(2 "${game}" --no-such-option)
