cmake_minimum_required(VERSION 3.20)
project(air VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(AIR_FUZZ "Build libFuzzer targets (clang only)" OFF)
option(AIR_WERROR "Treat warnings as errors" OFF)

add_library(air_warnings INTERFACE)
target_compile_options(air_warnings INTERFACE
  -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wvla -Wformat=2
  -Wnull-dereference -Wstrict-prototypes -Wmissing-prototypes
  $<$<BOOL:${AIR_WERROR}>:-Werror>)
target_compile_definitions(air_warnings INTERFACE _GNU_SOURCE)
if(CMAKE_BUILD_TYPE STREQUAL "Release" OR CMAKE_BUILD_TYPE STREQUAL "MinSizeRel")
  target_compile_options(air_warnings INTERFACE -fstack-protector-strong -D_FORTIFY_SOURCE=3
    -ffunction-sections -fdata-sections) # lets --gc-sections drop unused functions
  target_link_options(air_warnings INTERFACE -Wl,-z,relro,-z,now -Wl,--gc-sections)
endif()

enable_testing()

# Engine (parser/grid/unicode): owned by src/core/CMakeLists.txt, defines target air_core.
add_subdirectory(src/core)
target_compile_definitions(air_core PRIVATE AIR_VERSION="${PROJECT_VERSION}")
target_compile_definitions(test_core PRIVATE AIR_VERSION="${PROJECT_VERSION}")
if(TARGET air_core_fuzz)
  target_compile_definitions(air_core_fuzz PRIVATE AIR_VERSION="${PROJECT_VERSION}")
endif()
# Settings schema/config file, PTY, event loop + front-ends.
add_subdirectory(src/config)
add_subdirectory(src/render)
add_subdirectory(src/layout)
add_subdirectory(src/font)
add_subdirectory(src/wl)
add_subdirectory(src/pty)
add_subdirectory(src/app)

include(GNUInstallDirs)
install(TARGETS air RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES data/dev.air.terminal.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(DIRECTORY data/icons/ DESTINATION ${CMAKE_INSTALL_DATADIR}/icons)

# terminfo: compiled at build time when ncurses' tic is present; installed under share/terminfo.
add_executable(terminfo_probe tests/terminfo/probe.c)
target_include_directories(terminfo_probe PRIVATE src/core)
target_link_libraries(terminfo_probe PRIVATE air_core air_warnings)
add_test(NAME terminfo COMMAND ${PROJECT_SOURCE_DIR}/tests/terminfo/check.sh $<TARGET_FILE:terminfo_probe>
         ${PROJECT_SOURCE_DIR}/data/terminfo/air.terminfo ${CMAKE_CURRENT_BINARY_DIR}/terminfo-test)
set_tests_properties(terminfo PROPERTIES SKIP_RETURN_CODE 77)
find_program(AIR_TIC tic)
if(AIR_TIC)
  add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/terminfo/a/air
                     COMMAND ${AIR_TIC} -x -o ${CMAKE_CURRENT_BINARY_DIR}/terminfo ${PROJECT_SOURCE_DIR}/data/terminfo/air.terminfo
                     DEPENDS ${PROJECT_SOURCE_DIR}/data/terminfo/air.terminfo)
  add_custom_target(air_terminfo ALL DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/terminfo/a/air)
  install(DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/terminfo/ DESTINATION ${CMAKE_INSTALL_DATADIR}/terminfo)
endif()
