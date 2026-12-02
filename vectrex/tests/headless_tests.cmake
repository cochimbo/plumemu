# Checks plumemu-headless end to end with the Vectrex; run by ctest as
#   cmake -DHEADLESS=path/to/plumemu-headless -DCORE_TESTS=path/to/vectrex/core_tests
#         -DWORK=scratch/dir -P headless_tests.cmake
# The cartridge and the BIOS are the core tests' own (core_tests --write-cartridge and
# --write-bios): the BIOS only starts the cartridge, which draws a square, counts the frames by
# timer 2's interrupt, reads the buttons and plays a tone.

if(NOT HEADLESS OR NOT CORE_TESTS OR NOT WORK)
  message(FATAL_ERROR "HEADLESS, CORE_TESTS and WORK must be set")
endif()
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}/alone")
set(card "${WORK}/card.vec")
set(bios "${WORK}/bios.bin")
execute_process(COMMAND "${CORE_TESTS}" --write-cartridge "${card}" RESULT_VARIABLE code1)
execute_process(COMMAND "${CORE_TESTS}" --write-bios "${bios}" RESULT_VARIABLE code2)
if(NOT code1 EQUAL 0 OR NOT code2 EQUAL 0)
  message(FATAL_ERROR "core_tests --write-cartridge or --write-bios failed")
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
set(hash 56051a3e)
run(0 "${card}" --bios "${bios}" --frames 120 --expect-hash ${hash} --expect-audio b9034e0d --quiet)
run(3 "${card}" --bios "${bios}" --frames 120 --expect-hash 00000000 --quiet)
run(0 "${card}" --bios "${bios}" --frames 10 --json "${WORK}/run.json" --quiet)
file(READ "${WORK}/run.json" json)
if(NOT json MATCHES "\"system\": \"Vectrex\"" OR NOT json MATCHES "\"width\": 360" OR NOT json MATCHES "\"height\": 448")
  message(FATAL_ERROR "--json did not describe the run:\n${json}")
endif()

# Without its BIOS it does not start; with vectrex.bin beside the game it does.
file(COPY "${card}" DESTINATION "${WORK}/alone")
run(1 "${WORK}/alone/card.vec" --frames 1)
file(COPY_FILE "${bios}" "${WORK}/alone/vectrex.bin")
run(0 "${WORK}/alone/card.vec" --frames 120 --expect-hash ${hash} --quiet)

# A .bin that starts as a Vectrex cartridge is one.
file(COPY_FILE "${card}" "${WORK}/alone/card.bin")
run(0 "${WORK}/alone/card.bin" --frames 120 --expect-hash ${hash} --quiet)

# A savestate after 60 frames, loaded and run 60 more: the frame 120 of a run in one go.
run(0 "${card}" --bios "${bios}" --frames 60 --save-state "${WORK}/60.state" --quiet)
run(0 "${card}" --bios "${bios}" --load-state "${WORK}/60.state" --frames 60 --expect-hash ${hash} --quiet)

# A zip with the cartridge inside opens too, and is the Vectrex's.
file(ARCHIVE_CREATE OUTPUT "${WORK}/card.zip" PATHS "${card}" FORMAT zip)
run(0 "${WORK}/card.zip" --bios "${bios}" --frames 120 --expect-hash ${hash} --quiet)

# A cheat: the frames the game counts, held at 0x40.
run(0 "${card}" --bios "${bios}" --frames 120 --cheat C880:40 --dump-ram "${WORK}/ram.bin" --quiet)
file(READ "${WORK}/ram.bin" ram OFFSET 128 LIMIT 1 HEX)
if(NOT ram STREQUAL "40")
  message(FATAL_ERROR "--cheat C880:40 did not hold the count (${ram})")
endif()
run(2 "${card}" --bios "${bios}" --frames 5 --cheat 0100:01)

# The PNG, and an option that is not one.
run(0 "${card}" --bios "${bios}" --frames 5 --png "${WORK}/last.png" --quiet)
if(NOT EXISTS "${WORK}/last.png")
  message(FATAL_ERROR "--png wrote nothing")
endif()
run(2 "${card}" --no-such-option)
