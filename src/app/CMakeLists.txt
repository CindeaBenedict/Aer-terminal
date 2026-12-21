add_library(aer_app STATIC headless.c session.c loop.c input.c search.c keymap.c keysym.c)
target_include_directories(aer_app PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(aer_app PUBLIC aer_core aer_pty aer_config PRIVATE aer_warnings)

# Settings page: model and drawing, separate from gui.c so it is testable headlessly.
add_library(aer_sui STATIC settings_ui.c)
# Cold interface code (runs only while the Settings tab is open): optimize for size, not speed.
if(CMAKE_BUILD_TYPE MATCHES "Rel")
  set_source_files_properties(settings_ui.c PROPERTIES COMPILE_OPTIONS "-Os")
endif()
target_include_directories(aer_sui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(aer_sui PUBLIC aer_app aer_config aer_layout aer_render aer_font aer_core PRIVATE aer_warnings)

set(AER_ICNS ${PROJECT_SOURCE_DIR}/packaging/macos/aer.icns) # from data/logos/app_icon.png via sips + iconutil
if(APPLE)
  set_source_files_properties(${AER_ICNS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  add_executable(aer main.c gui.c ${AER_ICNS})
else()
  add_executable(aer main.c gui.c)
endif()
target_compile_definitions(aer PRIVATE AER_VERSION="${PROJECT_VERSION}")
if(APPLE)
  # aer.app: the window and desktop libraries are defined in src/platform/macos (added after this directory).
  set_target_properties(aer PROPERTIES MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION} MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_INFO_PLIST ${PROJECT_SOURCE_DIR}/packaging/macos/Info.plist.in)
  target_link_libraries(aer PRIVATE aer_app aer_sui aer_config aer_layout aer_render aer_font aer_macwin aer_desktop aer_warnings)
  # Ad-hoc sign the whole bundle so its signature carries the bundle id: with only the linker's
  # signature of the executable, the notification centre answers "not allowed" (UNErrorDomain 1).
  find_program(AER_CODESIGN codesign)
  if(AER_CODESIGN)
    add_custom_command(TARGET aer POST_BUILD
      COMMAND ${AER_CODESIGN} -s - --force $<TARGET_BUNDLE_DIR:aer> VERBATIM)
  endif()
else()
  target_link_libraries(aer PRIVATE aer_app aer_sui aer_config aer_layout aer_render aer_font aer_wl aer_desktop aer_warnings)
endif()

add_executable(test_input ${PROJECT_SOURCE_DIR}/tests/app/test_input.c)
target_link_libraries(test_input PRIVATE aer_app aer_warnings)
add_test(NAME input COMMAND test_input)
add_executable(test_session ${PROJECT_SOURCE_DIR}/tests/app/test_session.c)
target_link_libraries(test_session PRIVATE aer_app aer_warnings)
add_test(NAME session COMMAND test_session)

add_test(NAME headless_echo COMMAND ${CMAKE_COMMAND} -DAER=$<TARGET_FILE:aer>
  -P ${PROJECT_SOURCE_DIR}/tests/app/headless.cmake)

# Renderer benchmark (not a test): bench_render FILE [FRAMES] [SCALE].
add_executable(bench_render ${PROJECT_SOURCE_DIR}/src/render/bench_render.c)
target_include_directories(bench_render PRIVATE ${PROJECT_SOURCE_DIR}/src/font)
target_link_libraries(bench_render PRIVATE aer_core aer_render aer_font aer_warnings)
add_executable(test_loop ${PROJECT_SOURCE_DIR}/tests/app/test_loop.c)
target_link_libraries(test_loop PRIVATE aer_app aer_warnings)
add_test(NAME loop COMMAND test_loop)
# Keysym table against xkbcommon (Linux has the reference implementation).
find_package(PkgConfig REQUIRED)
pkg_check_modules(XKB IMPORTED_TARGET xkbcommon)
if(XKB_FOUND)
  add_executable(test_keysym ${PROJECT_SOURCE_DIR}/tests/app/test_keysym.c)
  target_link_libraries(test_keysym PRIVATE aer_app PkgConfig::XKB aer_warnings)
  add_test(NAME keysym COMMAND test_keysym)
endif()
add_executable(test_search ${PROJECT_SOURCE_DIR}/tests/app/test_search.c)
target_link_libraries(test_search PRIVATE aer_app aer_warnings)
add_test(NAME search COMMAND test_search)
add_executable(test_keymap ${PROJECT_SOURCE_DIR}/tests/app/test_keymap.c)
target_link_libraries(test_keymap PRIVATE aer_app aer_warnings)
add_test(NAME keymap COMMAND test_keymap)
add_executable(test_settings_ui ${PROJECT_SOURCE_DIR}/tests/app/test_settings_ui.c)
target_link_libraries(test_settings_ui PRIVATE aer_sui aer_warnings)
add_test(NAME settings_ui COMMAND test_settings_ui)
