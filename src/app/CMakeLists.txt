add_library(nt_app STATIC headless.c session.c loop.c input.c)
target_include_directories(nt_app PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
find_package(PkgConfig REQUIRED)
pkg_check_modules(XKB REQUIRED IMPORTED_TARGET xkbcommon)
target_link_libraries(nt_app PUBLIC nt_core nt_pty PkgConfig::XKB PRIVATE nt_warnings)

add_executable(nt main.c gui.c)
target_link_libraries(nt PRIVATE nt_app nt_config nt_render nt_font nt_wl nt_warnings)

add_executable(test_input ${PROJECT_SOURCE_DIR}/tests/app/test_input.c)
target_link_libraries(test_input PRIVATE nt_app nt_warnings)
add_test(NAME input COMMAND test_input)

add_test(NAME headless_echo COMMAND ${CMAKE_COMMAND} -DNT=$<TARGET_FILE:nt>
  -P ${PROJECT_SOURCE_DIR}/tests/app/headless.cmake)

# Renderer benchmark (not a test): bench_render FILE [FRAMES] [SCALE].
add_executable(bench_render ${PROJECT_SOURCE_DIR}/src/render/bench_render.c)
target_include_directories(bench_render PRIVATE ${PROJECT_SOURCE_DIR}/src/font)
target_link_libraries(bench_render PRIVATE nt_core nt_render nt_font nt_warnings)
