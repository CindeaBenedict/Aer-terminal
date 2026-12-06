# Integration: real PTY + engine. Colours/cursor moves must be interpreted, not printed.
execute_process(COMMAND ${AER} --headless --size 40x5 -- /bin/sh -c
  "printf '\\033[31mred\\033[0m plain\\r\\nline2\\033[2;10Hx\\n\\346\\227\\245\\346\\234\\254'"
  INPUT_FILE /dev/null OUTPUT_VARIABLE out RESULT_VARIABLE rc TIMEOUT 10)
set(expected "red plain\nline2    x\n日本\n\n\n")
if(NOT rc EQUAL 0 OR NOT out STREQUAL expected)
  message(FATAL_ERROR "rc=${rc}\n--- got ---\n${out}--- expected ---\n${expected}")
endif()
execute_process(COMMAND ${AER} --headless -- /bin/sh -c "exit 3"
  INPUT_FILE /dev/null OUTPUT_QUIET RESULT_VARIABLE rc TIMEOUT 10)
if(NOT rc EQUAL 3)
  message(FATAL_ERROR "exit status not propagated: ${rc}")
endif()
