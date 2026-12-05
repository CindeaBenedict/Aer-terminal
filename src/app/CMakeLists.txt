add_executable(nt main.c headless.c session.c loop.c)
target_link_libraries(nt PRIVATE nt_core nt_pty nt_warnings)

add_test(NAME headless_echo COMMAND ${CMAKE_COMMAND} -DNT=$<TARGET_FILE:nt>
  -P ${PROJECT_SOURCE_DIR}/tests/app/headless.cmake)
