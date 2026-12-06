set(AIR_CORE_SOURCES term.c grid.c parser.c dispatch.c wcwidth.c)

add_library(air_core STATIC ${AIR_CORE_SOURCES})
target_include_directories(air_core PUBLIC ${PROJECT_SOURCE_DIR}/include
                                   PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(air_core PRIVATE air_warnings)

# Unit/conformance tests (self-contained runner, no framework).
add_executable(test_core ${PROJECT_SOURCE_DIR}/tests/core/test_core.c)
target_include_directories(test_core PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(test_core PRIVATE air_core air_warnings)
add_test(NAME core_unit COMMAND test_core)

add_executable(test_reflow ${PROJECT_SOURCE_DIR}/tests/core/test_reflow.c)
target_include_directories(test_reflow PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(test_reflow PRIVATE air_core air_warnings)
add_test(NAME core_reflow COMMAND test_reflow)

# Throughput benchmark: bench_core FILE (not a test).
add_executable(bench_core ${CMAKE_CURRENT_SOURCE_DIR}/bench_core.c)
target_link_libraries(bench_core PRIVATE air_core air_warnings)

if(AIR_FUZZ)
  if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "AIR_FUZZ requires clang")
  endif()
  add_library(air_core_fuzz STATIC ${AIR_CORE_SOURCES})
  target_include_directories(air_core_fuzz PUBLIC ${PROJECT_SOURCE_DIR}/include
                                         PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_compile_options(air_core_fuzz PRIVATE -O1 -g -fsanitize=fuzzer-no-link,address,undefined
                         -fno-sanitize-recover=undefined)
  target_link_libraries(air_core_fuzz PRIVATE air_warnings)
  add_executable(fuzz_term ${PROJECT_SOURCE_DIR}/fuzz/fuzz_term.c)
  target_compile_options(fuzz_term PRIVATE -O1 -g -fsanitize=fuzzer,address,undefined)
  target_link_options(fuzz_term PRIVATE -fsanitize=fuzzer,address,undefined)
  target_link_libraries(fuzz_term PRIVATE air_core_fuzz air_warnings)
  add_executable(fuzz_text_diff ${PROJECT_SOURCE_DIR}/fuzz/fuzz_text_diff.c)
  target_include_directories(fuzz_text_diff PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_compile_options(fuzz_text_diff PRIVATE -O1 -g -fsanitize=fuzzer,address,undefined)
  target_link_options(fuzz_text_diff PRIVATE -fsanitize=fuzzer,address,undefined)
  target_link_libraries(fuzz_text_diff PRIVATE air_core_fuzz air_warnings)
endif()
