# Checks plumemu-headless end to end with the Virtual Boy; run by ctest as
#   cmake -DHEADLESS=path/to/plumemu-headless -DCORE_TESTS=path/to/virtualboy/core_tests
#         -DWORK=scratch/dir -P headless_tests.cmake
# The cartridge is the core tests' own (core_tests --write-cartridge): it draws a block for
# each eye, counts the game frames by the VIP's interrupt and plays a tone.

if(NOT HEADLESS OR NOT CORE_TESTS OR NOT WORK)
  message(FATAL_ERROR "HEADLESS, CORE_TESTS and WORK must be set")
endif()
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
set(card "${WORK}/card.vb")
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
set(hash 66916b85)
run(0 "${card}" --frames 120 --expect-hash ${hash} --expect-audio d35105d3 --quiet)
run(3 "${card}" --frames 120 --expect-hash 00000000 --quiet)
run(0 "${card}" --frames 10 --json "${WORK}/run.json" --quiet)
file(READ "${WORK}/run.json" json)
if(NOT json MATCHES "\"system\": \"VirtualBoy\"" OR NOT json MATCHES "\"width\": 384" OR NOT json MATCHES "\"height\": 224")
  message(FATAL_ERROR "--json did not describe the run:\n${json}")
endif()

# One eye alone is another picture.
run(3 "${card}" --frames 120 --stereo left --expect-hash ${hash} --quiet)
run(2 "${card}" --frames 1 --stereo both)

# A savestate after 60 frames, loaded and run 60 more: the frame 120 of a run in one go.
run(0 "${card}" --frames 60 --save-state "${WORK}/60.state" --quiet)
run(0 "${card}" --load-state "${WORK}/60.state" --frames 60 --expect-hash ${hash} --quiet)

# A zip with the cartridge inside opens too, and is the Virtual Boy's.
file(ARCHIVE_CREATE OUTPUT "${WORK}/card.zip" PATHS "${card}" FORMAT zip)
run(0 "${WORK}/card.zip" --frames 120 --expect-hash ${hash} --quiet)

# A cheat: the count the game keeps, held at 0x40.
run(0 "${card}" --frames 120 --cheat 0000:40 --dump-ram "${WORK}/ram.bin" --quiet)
file(READ "${WORK}/ram.bin" ram OFFSET 0 LIMIT 1 HEX)
if(NOT ram STREQUAL "40")
  message(FATAL_ERROR "--cheat 0000:40 did not hold the count (${ram})")
endif()
run(2 "${card}" --frames 5 --cheat 07000000:01)

# The PNG, and an option that is not one.
run(0 "${card}" --frames 5 --png "${WORK}/last.png" --quiet)
if(NOT EXISTS "${WORK}/last.png")
  message(FATAL_ERROR "--png wrote nothing")
endif()
run(2 "${card}" --no-such-option)
