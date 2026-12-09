cmake_minimum_required(VERSION 3.20)
# macOS: AppKit/Core Text port (docs/engineering/MACOS-PORT.md); oldest supported release 11.
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
project(aer VERSION 0.1.0 LANGUAGES C)
if(APPLE)
  enable_language(OBJC)
endif()

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(AER_FUZZ "Build libFuzzer targets (clang only)" OFF)
option(AER_WERROR "Treat warnings as errors" OFF)

add_library(aer_warnings INTERFACE)
target_compile_options(aer_warnings INTERFACE
  -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wvla -Wformat=2
  -Wnull-dereference -Wstrict-prototypes -Wmissing-prototypes
  $<$<BOOL:${AER_WERROR}>:-Werror>)
target_compile_definitions(aer_warnings INTERFACE _GNU_SOURCE)
if(CMAKE_BUILD_TYPE STREQUAL "Release" OR CMAKE_BUILD_TYPE STREQUAL "MinSizeRel")
  if(APPLE)
    # ld64: -dead_strip removes unused code and data; Mach-O binding is already immediate+read-only.
    target_compile_options(aer_warnings INTERFACE -fstack-protector-strong -D_FORTIFY_SOURCE=2)
    target_link_options(aer_warnings INTERFACE -Wl,-dead_strip)
  else()
    target_compile_options(aer_warnings INTERFACE -fstack-protector-strong -D_FORTIFY_SOURCE=3
      -ffunction-sections -fdata-sections) # lets --gc-sections drop unused functions
    target_link_options(aer_warnings INTERFACE -Wl,-z,relro,-z,now -Wl,--gc-sections)
  endif()
endif()

enable_testing()

# Engine (parser/grid/unicode): owned by src/core/CMakeLists.txt, defines target aer_core.
add_subdirectory(src/core)
target_compile_definitions(aer_core PRIVATE AER_VERSION="${PROJECT_VERSION}")
target_compile_definitions(test_core PRIVATE AER_VERSION="${PROJECT_VERSION}")
if(TARGET aer_core_fuzz)
  target_compile_definitions(aer_core_fuzz PRIVATE AER_VERSION="${PROJECT_VERSION}")
endif()
# Settings schema/config file, PTY, event loop + front-ends.
add_subdirectory(src/config)
add_subdirectory(src/render)
add_subdirectory(src/layout)
add_subdirectory(src/font)
if(NOT APPLE) # Linux desktop: Wayland window, session D-Bus. macOS: src/platform/macos.
  add_subdirectory(src/platform/linux/wayland)
  add_subdirectory(src/platform/linux/dbus)
endif()
add_subdirectory(src/pty)
add_subdirectory(src/app)
add_subdirectory(src/platform/macos)

include(GNUInstallDirs)
if(APPLE)
  install(TARGETS aer BUNDLE DESTINATION . RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
else()
  install(TARGETS aer RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  install(FILES data/dev.aer.terminal.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
  install(DIRECTORY data/icons/ DESTINATION ${CMAKE_INSTALL_DATADIR}/icons)
endif()
install(DIRECTORY data/shell-integration/ DESTINATION ${CMAKE_INSTALL_DATADIR}/aer/shell-integration)

# terminfo: compiled at build time when ncurses' tic is present; installed under share/terminfo.
add_executable(terminfo_probe tests/terminfo/probe.c)
target_include_directories(terminfo_probe PRIVATE src/core)
target_link_libraries(terminfo_probe PRIVATE aer_core aer_warnings)
add_test(NAME terminfo COMMAND ${PROJECT_SOURCE_DIR}/tests/terminfo/check.sh $<TARGET_FILE:terminfo_probe>
         ${PROJECT_SOURCE_DIR}/data/terminfo/aer.terminfo ${CMAKE_CURRENT_BINARY_DIR}/terminfo-test)
# The system ncurses first (HINTS precede PATH): a tic from a user environment may be a broken build.
find_program(AER_TIC tic HINTS /usr/bin)
if(AER_TIC)
  get_filename_component(AER_TIC_DIR ${AER_TIC} DIRECTORY)
  set_tests_properties(terminfo PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "PATH=${AER_TIC_DIR}:$ENV{PATH}")
else()
  set_tests_properties(terminfo PROPERTIES SKIP_RETURN_CODE 77)
endif()
if(AER_TIC)
  # Stamp: tic hashes the directory by first letter ("a/" on Linux, "61/" on case-insensitive macOS).
  add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/terminfo.stamp
                     COMMAND ${AER_TIC} -x -o ${CMAKE_CURRENT_BINARY_DIR}/terminfo ${PROJECT_SOURCE_DIR}/data/terminfo/aer.terminfo
                     COMMAND ${CMAKE_COMMAND} -E touch ${CMAKE_CURRENT_BINARY_DIR}/terminfo.stamp
                     DEPENDS ${PROJECT_SOURCE_DIR}/data/terminfo/aer.terminfo)
  add_custom_target(aer_terminfo ALL DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/terminfo.stamp)
  install(DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/terminfo/ DESTINATION ${CMAKE_INSTALL_DATADIR}/terminfo)
endif()
