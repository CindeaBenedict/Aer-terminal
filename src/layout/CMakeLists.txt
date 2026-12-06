add_library(aer_layout STATIC layout.c)
target_include_directories(aer_layout PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(aer_layout PRIVATE aer_warnings)

add_executable(test_layout ${PROJECT_SOURCE_DIR}/tests/layout/test_layout.c)
target_link_libraries(test_layout PRIVATE aer_layout aer_warnings)
add_test(NAME layout COMMAND test_layout)
target_compile_options(aer_layout PRIVATE $<$<CONFIG:Release>:-Os>) # cold (split/resize only): size over speed
