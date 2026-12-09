add_library(aer_dbus STATIC dbus.c)
# Cold code (notifications, theme changes): optimize for size, like the Settings page.
if(CMAKE_BUILD_TYPE MATCHES "Rel")
  set_source_files_properties(dbus.c PROPERTIES COMPILE_OPTIONS "-Os")
endif()
target_include_directories(aer_dbus PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(aer_dbus PRIVATE aer_warnings)

# aer_desktop on Linux: notifications and colour scheme over the session bus.
add_library(aer_desktop STATIC desktop_dbus.c)
if(CMAKE_BUILD_TYPE MATCHES "Rel")
  set_source_files_properties(desktop_dbus.c PROPERTIES COMPILE_OPTIONS "-Os")
endif()
target_link_libraries(aer_desktop PUBLIC aer_app PRIVATE aer_dbus aer_warnings)

add_executable(test_dbus ${PROJECT_SOURCE_DIR}/tests/platform/linux/test_dbus.c)
target_link_libraries(test_dbus PRIVATE aer_dbus aer_warnings)
add_test(NAME dbus COMMAND test_dbus)
# Live check against the real session bus (read-only GetId); skipped when no bus is reachable.
add_test(NAME dbus_live COMMAND test_dbus live)
set_tests_properties(dbus_live PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 20)

if(AER_FUZZ)
  if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "AER_FUZZ requires clang")
  endif()
  add_executable(fuzz_dbus fuzz_dbus.c dbus.c)
  target_include_directories(fuzz_dbus PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_compile_definitions(fuzz_dbus PRIVATE _GNU_SOURCE)
  target_compile_options(fuzz_dbus PRIVATE -O1 -g -fsanitize=fuzzer,address,undefined)
  target_link_options(fuzz_dbus PRIVATE -fsanitize=fuzzer,address,undefined)
endif()
