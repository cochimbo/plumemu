# Checks plumemu-headless end to end with the MSX; run by ctest as
#   cmake -DHEADLESS=path/to/plumemu-headless -DCORE_TESTS=path/to/msx/core_tests
#         -DWORK=scratch/dir -P headless_tests.cmake
# The cartridge is the core tests' own (core_tests --write-cartridge): it counts the frames
# by the VDP's interrupt and plays a tone.

if(NOT HEADLESS OR NOT CORE_TESTS OR NOT WORK)
  message(FATAL_ERROR "HEADLESS, CORE_TESTS and WORK must be set")
endif()
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
set(card "${WORK}/card.rom")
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
set(hash cafa3cc5)
run(0 "${card}" --frames 300 --expect-hash ${hash} --expect-audio 2a336443 --quiet)
run(3 "${card}" --frames 300 --expect-hash 00000000 --quiet)
run(0 "${card}" --frames 10 --json "${WORK}/run.json" --quiet)
file(READ "${WORK}/run.json" json)
if(NOT json MATCHES "\"system\": \"MSX2\"" OR NOT json MATCHES "\"width\": 256" OR NOT json MATCHES "\"height\": 192")
  message(FATAL_ERROR "--json did not describe the run:\n${json}")
endif()

# A savestate after 150 frames, loaded and run 150 more: the frame 300 of a run in one go.
run(0 "${card}" --frames 150 --save-state "${WORK}/150.state" --quiet)
run(0 "${card}" --load-state "${WORK}/150.state" --frames 150 --expect-hash ${hash} --quiet)

# A zip with the cartridge inside opens too, and is the MSX's (on an MSX2).
file(ARCHIVE_CREATE OUTPUT "${WORK}/card.zip" PATHS "${card}" FORMAT zip)
run(0 "${WORK}/card.zip" --frames 300 --expect-hash ${hash} --quiet)

# A cheat: the count the game keeps, held at 0x40.
run(0 "${card}" --frames 300 --cheat E000:40 --dump-ram "${WORK}/ram.bin" --quiet)
file(READ "${WORK}/ram.bin" ram OFFSET 8192 LIMIT 1 HEX)
if(NOT ram STREQUAL "40")
  message(FATAL_ERROR "--cheat E000:40 did not hold the count (${ram})")
endif()
run(2 "${card}" --frames 5 --cheat 8000:01)

# On the first MSX (--msx1, and a .mx1 by its name): its own state refused on the MSX2.
run(0 "${card}" --frames 10 --msx1 --json "${WORK}/msx1.json" --quiet)
file(READ "${WORK}/msx1.json" json)
if(NOT json MATCHES "\"system\": \"MSX\"")
  message(FATAL_ERROR "--msx1 did not run it on the first MSX:\n${json}")
endif()
configure_file("${card}" "${WORK}/card.mx1" COPYONLY)
run(0 "${WORK}/card.mx1" --frames 200 --save-state "${WORK}/msx1.state" --json "${WORK}/mx1.json" --quiet)
file(READ "${WORK}/mx1.json" json)
if(NOT json MATCHES "\"system\": \"MSX\"")
  message(FATAL_ERROR "a .mx1 did not run on the first MSX:\n${json}")
endif()
run(1 "${card}" --msx2 --load-state "${WORK}/msx1.state" --frames 1 --quiet)
run(2 "${card}" --mapper nonsense)
run(0 "${card}" --mapper plain --frames 5 --quiet)

# The PNG, and an option that is not one.
run(0 "${card}" --frames 5 --png "${WORK}/last.png" --quiet)
if(NOT EXISTS "${WORK}/last.png")
  message(FATAL_ERROR "--png wrote nothing")
endif()
run(2 "${card}" --no-such-option)
