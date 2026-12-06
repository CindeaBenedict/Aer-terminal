add_library(air_layout STATIC layout.c)
target_include_directories(air_layout PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(air_layout PRIVATE air_warnings)

add_executable(test_layout ${PROJECT_SOURCE_DIR}/tests/layout/test_layout.c)
target_link_libraries(test_layout PRIVATE air_layout air_warnings)
add_test(NAME layout COMMAND test_layout)
target_compile_options(air_layout PRIVATE $<$<CONFIG:Release>:-Os>) # cold (split/resize only): size over speed
