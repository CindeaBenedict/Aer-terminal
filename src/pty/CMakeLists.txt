add_library(aer_pty STATIC pty.c)
target_include_directories(aer_pty PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(aer_pty PRIVATE aer_warnings)

add_executable(test_pty ${PROJECT_SOURCE_DIR}/tests/pty/test_pty.c)
target_link_libraries(test_pty PRIVATE aer_pty aer_warnings)
add_test(NAME pty COMMAND test_pty)
