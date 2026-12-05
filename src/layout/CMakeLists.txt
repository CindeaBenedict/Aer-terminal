add_library(nt_layout STATIC layout.c)
target_include_directories(nt_layout PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(nt_layout PRIVATE nt_warnings)

add_executable(test_layout ${PROJECT_SOURCE_DIR}/tests/layout/test_layout.c)
target_link_libraries(test_layout PRIVATE nt_layout nt_warnings)
add_test(NAME layout COMMAND test_layout)
