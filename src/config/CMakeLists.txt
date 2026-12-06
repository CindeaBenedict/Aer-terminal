add_library(aer_config STATIC config.c)
target_include_directories(aer_config PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(aer_config PRIVATE aer_warnings PUBLIC m)

add_executable(test_config ${PROJECT_SOURCE_DIR}/tests/config/test_config.c)
target_link_libraries(test_config PRIVATE aer_config aer_warnings)
add_test(NAME config COMMAND test_config)

if(AER_FUZZ)
  add_executable(fuzz_config ${PROJECT_SOURCE_DIR}/tests/config/fuzz_config.c)
  target_compile_options(fuzz_config PRIVATE -fsanitize=fuzzer,address,undefined)
  target_link_options(fuzz_config PRIVATE -fsanitize=fuzzer,address,undefined)
  target_link_libraries(fuzz_config PRIVATE aer_config)
endif()
