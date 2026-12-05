add_library(nt_render STATIC render.c theme.c)
target_include_directories(nt_render PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(nt_render PRIVATE nt_warnings PUBLIC m)

add_executable(test_render ${PROJECT_SOURCE_DIR}/tests/render/test_render.c)
target_link_libraries(test_render PRIVATE nt_render nt_warnings)
add_test(NAME render COMMAND test_render)
