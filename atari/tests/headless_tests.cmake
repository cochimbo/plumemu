# Checks plumemu-headless end to end with the Atari 2600; run by ctest as
#   cmake -DHEADLESS=path/to/plumemu-headless -DCORE_TESTS=path/to/atari/core_tests
#         -DWORK=scratch/dir -P headless_tests.cmake
# The cartridge is the core tests' own (core_tests --write-cartridge): it counts the frames,
# shows the count as the background's colour and plays a tone.

if(NOT HEADLESS OR NOT CORE_TESTS OR NOT WORK)
  message(FATAL_ERROR "HEADLESS, CORE_TESTS and WORK must be set")
endif()
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
set(cart "${WORK}/cart.a26")
execute_process(COMMAND "${CORE_TESTS}" --write-cartridge "${cart}" RESULT_VARIABLE code)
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
set(hash 1ad7b6c5)
set(audio e1f66ed5)
run(0 "${cart}" --frames 120 --expect-hash ${hash} --expect-audio ${audio} --quiet)
run(3 "${cart}" --frames 120 --expect-hash 00000000 --quiet)
run(0 "${cart}" --frames 10 --json "${WORK}/run.json" --quiet)
file(READ "${WORK}/run.json" json)
if(NOT json MATCHES "\"system\": \"Atari2600\"" OR NOT json MATCHES "\"width\": 160")
  message(FATAL_ERROR "--json did not describe the run:\n${json}")
endif()

# A savestate after 60 frames, loaded and run 60 more: the frame 120 of a run in one go.
run(0 "${cart}" --frames 60 --save-state "${WORK}/60.state" --quiet)
run(0 "${cart}" --load-state "${WORK}/60.state" --frames 60 --expect-hash ${hash} --quiet)

# A zip with the cartridge inside opens too, and is Atari's.
file(ARCHIVE_CREATE OUTPUT "${WORK}/cart.zip" PATHS "${cart}" FORMAT zip)
run(0 "${WORK}/cart.zip" --frames 120 --expect-hash ${hash} --quiet)

# The PNG, a cheat (RAM is 80-FF) and an unknown option.
run(0 "${cart}" --frames 5 --png "${WORK}/last.png" --quiet)
if(NOT EXISTS "${WORK}/last.png")
  message(FATAL_ERROR "--png wrote nothing")
endif()
run(0 "${cart}" --frames 5 --cheat 85:09 --quiet)
run(2 "${cart}" --frames 5 --cheat 1000:01)
run(2 "${cart}" --no-such-option)

# The 7800: the core tests' cartridge for it (a .a78 with its header), the same checks.
set(cart78 "${WORK}/cart.a78")
execute_process(COMMAND "${CORE_TESTS}" --write-7800-cartridge "${cart78}" RESULT_VARIABLE code)
if(NOT code EQUAL 0)
  message(FATAL_ERROR "core_tests --write-7800-cartridge failed")
endif()
set(hash78 8342a125)
run(0 "${cart78}" --frames 120 --expect-hash ${hash78} --expect-audio 37fe935b --quiet)
run(0 "${cart78}" --frames 10 --json "${WORK}/run78.json" --quiet)
file(READ "${WORK}/run78.json" json)
if(NOT json MATCHES "\"system\": \"Atari7800\"" OR NOT json MATCHES "\"width\": 320" OR NOT json MATCHES "\"title\": \"plumemu test\"")
  message(FATAL_ERROR "--json did not describe the 7800's run:\n${json}")
endif()
run(0 "${cart78}" --frames 60 --save-state "${WORK}/78.state" --quiet)
run(0 "${cart78}" --load-state "${WORK}/78.state" --frames 60 --expect-hash ${hash78} --quiet)
run(1 "${cart}" --load-state "${WORK}/78.state" --frames 1 --quiet)
file(ARCHIVE_CREATE OUTPUT "${WORK}/cart78.zip" PATHS "${cart78}" FORMAT zip)
run(0 "${WORK}/cart78.zip" --frames 120 --expect-hash ${hash78} --quiet)
run(0 "${cart78}" --frames 5 --cheat 1805:09 --quiet)
run(2 "${cart78}" --frames 5 --cheat 4000:09)

# The Lynx: the core tests' BLL program, and their cartridge with their own boot ROM.
execute_process(COMMAND "${CORE_TESTS}" --write-lynx "${WORK}" RESULT_VARIABLE code)
if(NOT code EQUAL 0)
  message(FATAL_ERROR "core_tests --write-lynx failed")
endif()
set(lynx "${WORK}/program.lnx")
set(lnx "${WORK}/cart.lnx")
set(hashlx 50c4d4c5)
set(audiolx df78ba07)
run(0 "${lynx}" --frames 120 --expect-hash ${hashlx} --expect-audio ${audiolx} --quiet)
run(0 "${lynx}" --frames 10 --json "${WORK}/runlx.json" --quiet)
file(READ "${WORK}/runlx.json" json)
if(NOT json MATCHES "\"system\": \"AtariLynx\"" OR NOT json MATCHES "\"width\": 160")
  message(FATAL_ERROR "--json did not describe the Lynx's run:\n${json}")
endif()
run(0 "${lynx}" --frames 60 --save-state "${WORK}/lx.state" --quiet)
run(0 "${lynx}" --load-state "${WORK}/lx.state" --frames 60 --expect-hash ${hashlx} --quiet)
run(1 "${lnx}" --frames 1 --quiet)
run(1 "${lnx}" --bios "${lnx}" --frames 1 --quiet)
run(0 "${lnx}" --bios "${WORK}/boot.img" --frames 120 --quiet)
run(0 "${lynx}" --frames 5 --cheat 0310:05 --quiet)
run(2 "${lynx}" --frames 5 --cheat 10000:05)
