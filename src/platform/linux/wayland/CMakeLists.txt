find_package(PkgConfig REQUIRED)
pkg_check_modules(WL REQUIRED IMPORTED_TARGET wayland-client xkbcommon)
pkg_get_variable(WL_PROTOCOLS wayland-protocols pkgdatadir)
pkg_get_variable(WL_SCANNER wayland-scanner wayland_scanner)

set(protos
  stable/xdg-shell/xdg-shell.xml
  stable/viewporter/viewporter.xml
  staging/fractional-scale/fractional-scale-v1.xml
  staging/cursor-shape/cursor-shape-v1.xml
  unstable/tablet/tablet-unstable-v2.xml          # referenced by cursor-shape
  unstable/primary-selection/primary-selection-unstable-v1.xml
  unstable/text-input/text-input-unstable-v3.xml
  staging/xdg-activation/xdg-activation-v1.xml
  unstable/xdg-decoration/xdg-decoration-unstable-v1.xml)
set(gen_dir ${CMAKE_CURRENT_BINARY_DIR}/proto)
file(MAKE_DIRECTORY ${gen_dir})
set(gen_src)
foreach(p ${protos})
  get_filename_component(name ${p} NAME_WE)
  set(xml ${WL_PROTOCOLS}/${p})
  add_custom_command(OUTPUT ${gen_dir}/${name}-client-protocol.h
    COMMAND ${WL_SCANNER} client-header ${xml} ${gen_dir}/${name}-client-protocol.h DEPENDS ${xml})
  add_custom_command(OUTPUT ${gen_dir}/${name}-protocol.c
    COMMAND ${WL_SCANNER} private-code ${xml} ${gen_dir}/${name}-protocol.c DEPENDS ${xml})
  list(APPEND gen_src ${gen_dir}/${name}-protocol.c ${gen_dir}/${name}-client-protocol.h)
endforeach()

add_library(aer_wl_proto STATIC ${gen_src})
target_include_directories(aer_wl_proto PUBLIC ${gen_dir})
target_link_libraries(aer_wl_proto PUBLIC PkgConfig::WL)

add_library(aer_wl STATIC wayland.c)
target_include_directories(aer_wl PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src/app) # win.h: shared window interface
target_link_libraries(aer_wl PUBLIC aer_render PRIVATE aer_wl_proto aer_warnings m)
