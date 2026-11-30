# Checks plumemu-headless end to end with the Nintendo consoles; run by ctest as
#   cmake -DHEADLESS=path/to/plumemu-headless -DWORK=scratch/dir -P headless_tests.cmake
# Each check runs the program like a user would and looks at what it wrote. Until the
# consoles are emulated they run the test pattern (--test-rom); each console adds its
# own checks here as it arrives.

if(NOT HEADLESS OR NOT WORK)
  message(FATAL_ERROR "HEADLESS and WORK must be set")
endif()
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")

# The test program without --system is the NES's, as it was in plumnin-headless (in
# plumemu-headless it is the Mega Drive's).
function(run expect_code)
  set(args ${ARGN})
  list(FIND args --test-rom rom)
  list(FIND args --system system)
  if(NOT rom EQUAL -1 AND system EQUAL -1)
    list(APPEND args --system nes)
  endif()
  execute_process(COMMAND "${HEADLESS}" ${args} RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT code EQUAL expect_code)
    message(FATAL_ERROR "plumemu-headless ${args}\nexit code ${code}, expected ${expect_code}\n${out}${err}")
  endif()
  set(output "${out}${err}" PARENT_SCOPE)
endfunction()

# The test pattern draws the same picture on every build: a change here means the
# frame or the way it is hashed changed (on purpose or not; if on purpose, update it).
run(0 --test-rom --frames 120 --expect-hash 36e51785 --quiet)
run(0 --test-rom --system gb --frames 120 --expect-hash 8ed7be75 --quiet)
run(3 --test-rom --frames 120 --expect-hash 00000000 --quiet)
run(0 --test-rom --system snes --frames 10 --json "${WORK}/run.json" --quiet)
file(READ "${WORK}/run.json" json)
if(NOT json MATCHES "\"system\": \"SNES\"" OR NOT json MATCHES "\"width\": 256")
  message(FATAL_ERROR "--json did not describe the run:\n${json}")
endif()

# Two runs give the same frames and sound, and a savestate taken after frame 59 and
# loaded back before frame 60 changes nothing.
set(moves --do "10-80 right" --do "30+60 a" --do "100-150 up b")
run(0 --test-rom --frames 180 ${moves} --hash-log "${WORK}/log.txt" --png-every 60 --out-dir "${WORK}" --quiet)
run(0 --test-rom --frames 180 ${moves} --expect-log "${WORK}/log.txt" --quiet)
run(0 --test-rom --frames 180 ${moves} --expect-log "${WORK}/log.txt" --quiet
    --do "59 savestate ${WORK}/s.state" --do "60 loadstate ${WORK}/s.state")
foreach(f 000000 000060 000120)
  if(NOT EXISTS "${WORK}/frame_${f}.png")
    message(FATAL_ERROR "--png-every did not write frame_${f}.png")
  endif()
endforeach()
# --gif and --avi record the run: a GIF89a and an AVI with its picture and sound.
run(0 --test-rom --frames 120 --do "0-119 a" --gif "${WORK}/run.gif" --avi "${WORK}/run.avi" --quiet)
file(READ "${WORK}/run.gif" head LIMIT 6 HEX)
if(NOT head STREQUAL "474946383961")
  message(FATAL_ERROR "--gif did not write a GIF89a: ${head}")
endif()
file(READ "${WORK}/run.avi" head LIMIT 12 HEX)
if(NOT head MATCHES "^52494646........41564920$")
  message(FATAL_ERROR "--avi did not write an AVI: ${head}")
endif()
file(SIZE "${WORK}/run.avi" size)
if(size LESS 100000)
  message(FATAL_ERROR "--avi wrote only ${size} bytes")
endif()

# A run that goes different is caught on its first different frame.
run(3 --test-rom --frames 180 ${moves} --expect-log "${WORK}/log.txt" --do "100 left")
if(NOT output MATCHES "FAILED: frame 100:")
  message(FATAL_ERROR "the divergence was not reported at frame 100:\n${output}")
endif()

# The same savestate, loaded by a new process, carries on where it was saved (with the
# rest of the script, from frame 60 on).
run(0 --test-rom --load-state "${WORK}/s.state" --frames 120 --hash-log "${WORK}/resumed.txt" --quiet
    --do "0-20 right" --do "0-29 a" --do "40-90 up b")
file(STRINGS "${WORK}/log.txt" full REGEX "^119 ")
file(STRINGS "${WORK}/resumed.txt" resumed REGEX "^59 ")
string(REGEX REPLACE "^[0-9]+ " "" full "${full}")
string(REGEX REPLACE "^[0-9]+ " "" resumed "${resumed}")
if(NOT full STREQUAL resumed)
  message(FATAL_ERROR "a savestate loaded with --load-state did not continue the run: '${full}' vs '${resumed}'")
endif()
# A state of another console is refused.
run(1 --test-rom --system gb --load-state "${WORK}/s.state" --frames 10 --quiet)

# Input scripts reach the game: the test pattern keeps its sprite's place in its RAM
# (x low, x high, y), starting in the middle (120, 104).
file(WRITE "${WORK}/input.txt" "# moves\n10-19 right\n20 dump-ram ${WORK}/ram20.bin\n25+5 p2.down\n")
run(0 --test-rom --frames 40 --input "${WORK}/input.txt" --do "30 dump-ram ${WORK}/ram30.bin" --quiet)
foreach(check "20;820068" "30;82006d")
  list(GET check 0 frame)
  list(GET check 1 want)
  file(READ "${WORK}/ram${frame}.bin" got LIMIT 3 HEX)
  if(NOT got STREQUAL want)
    message(FATAL_ERROR "sprite bytes on frame ${frame}: ${got}, expected ${want}")
  endif()
endforeach()

# Bad scripts and options are refused with exit code 2.
run(2 --test-rom --do "10 jump")
run(2 --test-rom --do "ten start")
run(2 --test-rom --frames)
run(2 --test-rom --no-such-option)
run(2 --test-rom --system dreamcast)

# The light guns: each only with its console's games, aimed by the script's aim lines.
run(0 --test-rom --system nes --zapper --frames 10 --do "0-9 aim 100 100" --do "5 p2.a" --quiet)
run(0 --test-rom --system snes --super-scope --frames 10 --do "3+4 aim 10 20" --do "4 p2.a p2.x" --quiet)
run(2 --test-rom --system gb --zapper --frames 10)
run(2 --test-rom --system nes --super-scope --frames 10)
run(2 --test-rom --system nes --zapper --do "3 aim 1")

# Netplay over UDP on this machine: a host and a guest, each with its own player's
# script, see the same frames as one console fed both scripts.
file(WRITE "${WORK}/p1.txt" "10-40 right\n30+20 a\n100-150 up b\n")
file(WRITE "${WORK}/p2.txt" "5-25 p2.left\n60-90 p2.x p2.down\n120-200 p2.down\n")
execute_process(
  COMMAND "${HEADLESS}" --test-rom --system nes --frames 200 --netplay-host 47845 --input "${WORK}/p1.txt"
          --hash-log "${WORK}/net_host.txt" --quiet
  COMMAND "${HEADLESS}" --test-rom --system nes --frames 200 --netplay-join 127.0.0.1:47845 --input "${WORK}/p2.txt"
          --hash-log "${WORK}/net_guest.txt" --quiet
  RESULTS_VARIABLE codes OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT codes STREQUAL "0;0")
  message(FATAL_ERROR "netplay host and guest ended with ${codes}\n${out}${err}")
endif()
file(READ "${WORK}/p1.txt" p1)
file(READ "${WORK}/p2.txt" p2)
file(WRITE "${WORK}/both.txt" "${p1}${p2}")
run(0 --test-rom --frames 200 --input "${WORK}/both.txt" --expect-log "${WORK}/net_host.txt" --quiet)
run(0 --test-rom --frames 200 --input "${WORK}/both.txt" --expect-log "${WORK}/net_guest.txt" --quiet)
# And the log really depends on pad 2: without its script it goes different.
run(3 --test-rom --frames 200 --input "${WORK}/p1.txt" --expect-log "${WORK}/net_guest.txt" --quiet)
# Only buttons and aim lines can be scripted in netplay.
run(2 --test-rom --netplay-host 47846 --do "10 reset")

# The Zapper in netplay: the guest holds it (the second port), and its aim travels with
# its buttons, so both sides and one console fed both scripts see the same frames.
file(WRITE "${WORK}/g1.txt" "10-40 right\n")
file(WRITE "${WORK}/g2.txt" "0-59 aim 120 100\n20+5 p2.a\n60-99 aim 30 200\n70+3 p2.a\n")
execute_process(
  COMMAND "${HEADLESS}" --test-rom --system nes --zapper --frames 100 --netplay-host 47847 --input "${WORK}/g1.txt"
          --hash-log "${WORK}/gun_host.txt" --quiet
  COMMAND "${HEADLESS}" --test-rom --system nes --frames 100 --netplay-join 127.0.0.1:47847 --input "${WORK}/g2.txt"
          --hash-log "${WORK}/gun_guest.txt" --quiet
  RESULTS_VARIABLE codes OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT codes STREQUAL "0;0")
  message(FATAL_ERROR "netplay with the Zapper: host and guest ended with ${codes}\n${out}${err}")
endif()
file(READ "${WORK}/g1.txt" g1)
file(READ "${WORK}/g2.txt" g2)
file(WRITE "${WORK}/gun_both.txt" "${g1}${g2}")
run(0 --test-rom --zapper --frames 100 --input "${WORK}/gun_both.txt" --expect-log "${WORK}/gun_host.txt" --quiet)
run(0 --test-rom --zapper --frames 100 --input "${WORK}/gun_both.txt" --expect-log "${WORK}/gun_guest.txt" --quiet)

# Savestates saved by earlier versions (tests/states/VERSION-SYSTEM.state, each the test
# pattern after frame 89) still load, and carry on with the picture and sound that
# version showed at frame 119 (tests/states/carry_on.txt).
if(STATES)
  file(STRINGS "${STATES}/carry_on.txt" carry_on REGEX "^[^#]")
  file(GLOB states "${STATES}/*.state")
  if(NOT states)
    message(FATAL_ERROR "no savestates in ${STATES}")
  endif()
  foreach(state ${states})
    get_filename_component(name "${state}" NAME)
    string(REGEX REPLACE "\\.state$" "" stem "${name}")
    string(REGEX REPLACE "^.*-" "" system "${stem}")
    set(want "")
    foreach(line ${carry_on})
      if(line MATCHES "^${stem} (.+)$")
        set(want "${CMAKE_MATCH_1}")
      endif()
    endforeach()
    if(NOT want)
      message(FATAL_ERROR "no ${stem} line in ${STATES}/carry_on.txt")
    endif()
    run(0 --test-rom --system ${system} --load-state "${state}" --frames 30 --hash-log "${WORK}/old.txt" --quiet)
    file(STRINGS "${WORK}/old.txt" got REGEX "^29 ")
    string(REGEX REPLACE "^[0-9]+ " "" got "${got}")
    if(NOT got STREQUAL want)
      message(FATAL_ERROR "the savestate ${name} loads but does not carry on as it should: '${got}' vs '${want}'")
    endif()
  endforeach()
endif()

# Sacar canciones of a Game Boy Advance game with Nintendo's sound driver (m4a): the core
# tests' cartridge, whose one song comes out as a MIDI and an MP3, with the SoundFont.
if(CORE_TESTS)
  execute_process(COMMAND "${CORE_TESTS}" --write-m4a-rom "${WORK}/m4a.gba" RESULT_VARIABLE code)
  if(NOT code EQUAL 0)
    message(FATAL_ERROR "core_tests --write-m4a-rom failed")
  endif()
  run(0 "${WORK}/m4a.gba" --rip-songs "${WORK}/m4a")
  if(NOT output MATCHES "0: 2 tracks, 8\\.[0-9] s, loop from 0\\.2[0-9]* s" OR NOT output MATCHES "1 songs, 1 instrument banks")
    message(FATAL_ERROR "--rip-songs did not find the m4a song:\n${output}")
  endif()
  foreach(pair "song 000.mid:4D546864" "song 000.mp3:494433" "instruments.sf2:52494646")
    string(REPLACE ":" ";" pair "${pair}")
    list(GET pair 0 file)
    list(GET pair 1 magic)
    string(LENGTH "${magic}" n)
    math(EXPR n "${n} / 2")
    file(READ "${WORK}/m4a/${file}" head LIMIT ${n} HEX)
    string(TOUPPER "${head}" head)
    if(NOT head STREQUAL magic)
      message(FATAL_ERROR "--rip-songs wrote no good ${file}: ${head}")
    endif()
  endforeach()
endif()
