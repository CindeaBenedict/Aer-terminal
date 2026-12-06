add_library(air_pty STATIC pty.c)
target_include_directories(air_pty PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(air_pty PRIVATE air_warnings)

add_executable(test_pty ${PROJECT_SOURCE_DIR}/tests/pty/test_pty.c)
target_link_libraries(test_pty PRIVATE air_pty air_warnings)
add_test(NAME pty COMMAND test_pty)
