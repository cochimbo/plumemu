# Runs each built-in test program with plumemu-headless and with the headless of the
# program it comes from (plumsg-headless or plumnin-headless), and checks that both give
# the same per-frame log (each frame's picture and sound hashes).
#   cmake -DPLUMEMU=... -DSEGA=... -DNINTENDO=... -DWORK=dir -P headless_same.cmake
file(MAKE_DIRECTORY ${WORK})

function(same name old)
  set(args ${ARGN})
  execute_process(COMMAND ${PLUMEMU} ${args} --hash-log ${WORK}/${name}_new.txt --quiet RESULT_VARIABLE r1)
  execute_process(COMMAND ${old} ${args} --hash-log ${WORK}/${name}_old.txt --quiet RESULT_VARIABLE r2)
  if(NOT r1 EQUAL 0 OR NOT r2 EQUAL 0)
    message(FATAL_ERROR "${name}: plumemu-headless exited with ${r1}, the old one with ${r2}")
  endif()
  file(READ ${WORK}/${name}_new.txt new)
  file(READ ${WORK}/${name}_old.txt was)
  if(NOT new STREQUAL was)
    message(FATAL_ERROR "${name}: plumemu-headless does not give the frames it gave before")
  endif()
  message(STATUS "${name}: the same")
endfunction()

same(md ${SEGA} --test-rom --frames 300)
same(md_pad ${SEGA} --pad-test-rom --frames 120 --do "30+30 start" --do "60+30 c")
same(sms ${SEGA} --sms-test-rom --frames 300)
same(gg ${SEGA} --gg-test-rom --frames 300)
same(nes ${NINTENDO} --test-rom --system nes --frames 300 --do "30+60 right" --do "100-200 a")
same(gb ${NINTENDO} --test-rom --system gb --frames 300)
same(gbc ${NINTENDO} --test-rom --system gbc --frames 300)
same(snes ${NINTENDO} --test-rom --system snes --frames 300 --do "40+20 select")
