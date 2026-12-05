add_library(nt_pty STATIC pty.c)
target_include_directories(nt_pty PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(nt_pty PRIVATE nt_warnings)

add_executable(test_pty ${PROJECT_SOURCE_DIR}/tests/pty/test_pty.c)
target_link_libraries(test_pty PRIVATE nt_pty nt_warnings)
add_test(NAME pty COMMAND test_pty)
