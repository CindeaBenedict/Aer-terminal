add_library(air_render STATIC render.c theme.c)
target_include_directories(air_render PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(air_render PRIVATE air_warnings PUBLIC m)

add_executable(test_render ${PROJECT_SOURCE_DIR}/tests/render/test_render.c)
target_link_libraries(test_render PRIVATE air_render air_warnings)
add_test(NAME render COMMAND test_render)
