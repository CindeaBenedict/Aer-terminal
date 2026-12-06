add_library(aer_render STATIC render.c theme.c)
target_include_directories(aer_render PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(aer_render PRIVATE aer_warnings PUBLIC m)

add_executable(test_render ${PROJECT_SOURCE_DIR}/tests/render/test_render.c)
target_link_libraries(test_render PRIVATE aer_render aer_warnings)
add_test(NAME render COMMAND test_render)
