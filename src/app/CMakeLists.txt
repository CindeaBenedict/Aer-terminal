add_library(air_app STATIC headless.c session.c loop.c input.c search.c keymap.c)
target_include_directories(air_app PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
find_package(PkgConfig REQUIRED)
pkg_check_modules(XKB REQUIRED IMPORTED_TARGET xkbcommon)
target_link_libraries(air_app PUBLIC air_core air_pty air_config PkgConfig::XKB PRIVATE air_warnings)

add_executable(air main.c gui.c)
target_link_libraries(air PRIVATE air_app air_config air_layout air_render air_font air_wl air_warnings)

add_executable(test_input ${PROJECT_SOURCE_DIR}/tests/app/test_input.c)
target_link_libraries(test_input PRIVATE air_app air_warnings)
add_test(NAME input COMMAND test_input)
add_executable(test_session ${PROJECT_SOURCE_DIR}/tests/app/test_session.c)
target_link_libraries(test_session PRIVATE air_app air_warnings)
add_test(NAME session COMMAND test_session)

add_test(NAME headless_echo COMMAND ${CMAKE_COMMAND} -DAIR=$<TARGET_FILE:air>
  -P ${PROJECT_SOURCE_DIR}/tests/app/headless.cmake)

# Renderer benchmark (not a test): bench_render FILE [FRAMES] [SCALE].
add_executable(bench_render ${PROJECT_SOURCE_DIR}/src/render/bench_render.c)
target_include_directories(bench_render PRIVATE ${PROJECT_SOURCE_DIR}/src/font)
target_link_libraries(bench_render PRIVATE air_core air_render air_font air_warnings)
add_executable(test_search ${PROJECT_SOURCE_DIR}/tests/app/test_search.c)
target_link_libraries(test_search PRIVATE air_app air_warnings)
add_test(NAME search COMMAND test_search)
add_executable(test_keymap ${PROJECT_SOURCE_DIR}/tests/app/test_keymap.c)
target_link_libraries(test_keymap PRIVATE air_app air_warnings)
add_test(NAME keymap COMMAND test_keymap)
