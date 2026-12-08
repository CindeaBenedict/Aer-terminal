# macOS platform layer. The key tables are pure C and build everywhere so they are tested on
# Linux too; the AppKit/Core Text parts build only on Apple platforms.
add_library(aer_mackeys STATIC mackeys.c)
target_include_directories(aer_mackeys PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(aer_mackeys PUBLIC aer_app PRIVATE aer_warnings)

add_executable(test_mackeys ${PROJECT_SOURCE_DIR}/tests/app/test_mackeys.c)
target_link_libraries(test_mackeys PRIVATE aer_mackeys aer_app aer_warnings)
if(APPLE)
  target_link_libraries(test_mackeys PRIVATE "-framework Carbon")
endif()
add_test(NAME mackeys COMMAND test_mackeys)
