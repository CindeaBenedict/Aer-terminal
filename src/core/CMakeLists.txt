set(NT_CORE_SOURCES term.c grid.c parser.c dispatch.c wcwidth.c)

add_library(nt_core STATIC ${NT_CORE_SOURCES})
target_include_directories(nt_core PUBLIC ${PROJECT_SOURCE_DIR}/include
                                   PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(nt_core PRIVATE nt_warnings)

# Unit/conformance tests (self-contained runner, no framework).
add_executable(test_core ${PROJECT_SOURCE_DIR}/tests/core/test_core.c)
target_include_directories(test_core PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(test_core PRIVATE nt_core nt_warnings)
add_test(NAME core_unit COMMAND test_core)

# Throughput benchmark: bench_core FILE (not a test).
add_executable(bench_core ${CMAKE_CURRENT_SOURCE_DIR}/bench_core.c)
target_link_libraries(bench_core PRIVATE nt_core nt_warnings)

if(NT_FUZZ)
  if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "NT_FUZZ requires clang")
  endif()
  add_library(nt_core_fuzz STATIC ${NT_CORE_SOURCES})
  target_include_directories(nt_core_fuzz PUBLIC ${PROJECT_SOURCE_DIR}/include
                                         PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_compile_options(nt_core_fuzz PRIVATE -O1 -g -fsanitize=fuzzer-no-link,address,undefined
                         -fno-sanitize-recover=undefined)
  target_link_libraries(nt_core_fuzz PRIVATE nt_warnings)
  add_executable(fuzz_term ${PROJECT_SOURCE_DIR}/fuzz/fuzz_term.c)
  target_compile_options(fuzz_term PRIVATE -O1 -g -fsanitize=fuzzer,address,undefined)
  target_link_options(fuzz_term PRIVATE -fsanitize=fuzzer,address,undefined)
  target_link_libraries(fuzz_term PRIVATE nt_core_fuzz nt_warnings)
endif()
