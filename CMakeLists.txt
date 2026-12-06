cmake_minimum_required(VERSION 3.20)
project(aer VERSION 0.1.0 LANGUAGES C)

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
  target_compile_options(aer_warnings INTERFACE -fstack-protector-strong -D_FORTIFY_SOURCE=3)
  target_link_options(aer_warnings INTERFACE -Wl,-z,relro,-z,now -Wl,--gc-sections)
endif()

enable_testing()

# Engine (parser/grid/unicode): owned by src/core/CMakeLists.txt, defines target aer_core.
add_subdirectory(src/core)
# Settings schema/config file, PTY, event loop + front-ends.
add_subdirectory(src/config)
add_subdirectory(src/render)
add_subdirectory(src/layout)
add_subdirectory(src/font)
add_subdirectory(src/wl)
add_subdirectory(src/pty)
add_subdirectory(src/app)

include(GNUInstallDirs)
install(TARGETS aer RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES data/dev.aer.terminal.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(DIRECTORY data/icons/ DESTINATION ${CMAKE_INSTALL_DATADIR}/icons)
