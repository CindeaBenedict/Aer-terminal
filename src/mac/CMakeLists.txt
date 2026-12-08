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

if(APPLE)
  # Window (win.h) and desktop services (desktop.h) over AppKit, Core Animation and IOSurface.
  # Manual reference counting: no -fobjc-arc.
  add_library(aer_macwin STATIC win_mac.m)
  target_include_directories(aer_macwin PUBLIC ${PROJECT_SOURCE_DIR}/src/wl) # win.h (platform-neutral)
  target_link_libraries(aer_macwin PUBLIC aer_render aer_app aer_mackeys "-framework AppKit" "-framework QuartzCore"
                        "-framework IOSurface" PRIVATE aer_warnings)
  add_library(aer_desktop STATIC desktop_mac.m)
  target_link_libraries(aer_desktop PUBLIC aer_app "-framework AppKit" "-framework UserNotifications" PRIVATE aer_warnings)
endif()
