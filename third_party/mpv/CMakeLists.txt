# Keep the offscreen gpu-next ABI private. Nothing here installs over system mpv.
include(ExternalProject)
find_program(MESON_EXECUTABLE meson REQUIRED)
find_program(PATCH_EXECUTABLE patch REQUIRED)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/meson-options.txt" player_options)
separate_arguments(player_options UNIX_COMMAND "${player_options}")
set(player_source "${CMAKE_CURRENT_BINARY_DIR}/source")
set(player_build "${CMAKE_CURRENT_BINARY_DIR}/build")
set(player_lib "${player_build}/libvelune-mpv.so.2.6.0")
file(MAKE_DIRECTORY "${player_source}/include")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  embedded.patch context_velune.c velune_output.h meson-options.txt)
file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/embedded.patch" mp_patch)
file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/context_velune.c" mp_context)
file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/velune_output.h" mp_api)
string(SHA256 revision "${mp_patch}${mp_context}${mp_api}${player_options}")
if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()
ExternalProject_Add(velune-engine
  URL "${CMAKE_CURRENT_SOURCE_DIR}/mpv-0.42.0.tar.gz"
  URL_HASH SHA256=bcfebbfa2b65a6d88dc97ea18117831072373e38b5785a2afb874ed4df5070dd
  SOURCE_DIR "${player_source}"
  BINARY_DIR "${player_build}"
  STAMP_DIR "${CMAKE_CURRENT_BINARY_DIR}/stamp-${revision}"
  PATCH_COMMAND "${PATCH_EXECUTABLE}" -p1 -i "${CMAKE_CURRENT_SOURCE_DIR}/embedded.patch"
    COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_SOURCE_DIR}/context_velune.c"
      "${CMAKE_CURRENT_SOURCE_DIR}/velune_output.h" <SOURCE_DIR>/video/out/vulkan/
  CONFIGURE_COMMAND "${MESON_EXECUTABLE}" setup --reconfigure --wrap-mode=nodownload
    <BINARY_DIR> <SOURCE_DIR> ${player_options}
  BUILD_COMMAND "${MESON_EXECUTABLE}" compile -C <BINARY_DIR> -j 10
  BUILD_BYPRODUCTS "${player_lib}"
  INSTALL_COMMAND ""
)
add_library(VelunePlayer SHARED IMPORTED GLOBAL)
set_target_properties(VelunePlayer PROPERTIES IMPORTED_LOCATION "${player_lib}"
  INTERFACE_INCLUDE_DIRECTORIES "${player_source}/include;${CMAKE_CURRENT_SOURCE_DIR}")
add_dependencies(VelunePlayer velune-engine)
install(FILES "${player_lib}" DESTINATION "${CMAKE_INSTALL_LIBDIR}/velune" RENAME libvelune-mpv.so.2)
