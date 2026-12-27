cmake_minimum_required(VERSION 3.22)
project(Velune VERSION 0.8.2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.6 REQUIRED COMPONENTS Concurrent Network Qml Quick)
include(GNUInstallDirs)
find_package(PkgConfig REQUIRED)
if(WIN32)
  set(velune_platform windows)
  find_package(Qt6 REQUIRED COMPONENTS OpenGL)
  pkg_check_modules(MPV REQUIRED IMPORTED_TARGET mpv)
  add_library(VelunePlayer ALIAS PkgConfig::MPV)
  add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(velune_platform linux)
  add_link_options("LINKER:--as-needed")
  find_package(Qt6 REQUIRED COMPONENTS DBus)
  find_package(Qt6GuiPrivate QUIET)
  set(VELUNE_VULKAN AUTO CACHE STRING "Embedded Linux Vulkan backend (AUTO, ON, OFF)")
  set_property(CACHE VELUNE_VULKAN PROPERTY STRINGS AUTO ON OFF)
  if(NOT VELUNE_VULKAN MATCHES "^(AUTO|ON|OFF)$")
    message(FATAL_ERROR "VELUNE_VULKAN must be AUTO, ON or OFF")
  endif()
  if(NOT VELUNE_VULKAN STREQUAL "OFF")
    find_package(Vulkan QUIET)
    find_package(Qt6ShaderTools QUIET)
    find_program(MESON_EXECUTABLE meson)
    find_program(PATCH_EXECUTABLE patch)
    pkg_check_modules(PLACEBO QUIET IMPORTED_TARGET libplacebo>=7.387)
    pkg_check_modules(ENGINE_DEPS QUIET vulkan>=1.4.309 libavcodec>=60.31.102
      libavformat>=60.16.100 libavfilter>=9.12.100 libavutil>=58.29.100
      libswresample>=4.12.100 libswscale>=7.5.100 libass>=0.12.2)
    if(Qt6Core_VERSION VERSION_GREATER_EQUAL 6.10 AND Vulkan_FOUND AND TARGET Qt6::GuiPrivate
       AND TARGET Qt6::ShaderTools AND ENGINE_DEPS_FOUND AND PLACEBO_FOUND AND MESON_EXECUTABLE AND PATCH_EXECUTABLE)
      set(velune_gpu ON)
    elseif(VELUNE_VULKAN STREQUAL "ON")
      message(FATAL_ERROR "Vulkan build requires Qt 6.10+ private headers and ShaderTools, Meson, patch, libass, FFmpeg 6.1+, libplacebo 7.387+ and Vulkan 1.4.309+ development packages")
    endif()
  endif()
  if(velune_gpu)
    message(STATUS "Velune Linux renderer: Vulkan gpu-next and software fallback")
    add_subdirectory(third_party/mpv)
  else()
    message(STATUS "Velune Linux renderer: software with distribution libmpv")
    pkg_check_modules(MPV REQUIRED IMPORTED_TARGET mpv>=2.0)
    add_library(VelunePlayer ALIAS PkgConfig::MPV)
  endif()
  pkg_check_modules(GIO REQUIRED IMPORTED_TARGET gio-2.0)
else()
  message(FATAL_ERROR "Unsupported Velune platform: ${CMAKE_SYSTEM_NAME}")
endif()
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavformat libavcodec libavutil libswscale)

find_program(LRELEASE_EXECUTABLE NAMES lrelease-qt6 lrelease6 lrelease HINTS "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_BINS}" /usr/lib/qt6/bin REQUIRED)
set(velune_qm_directory "${CMAKE_CURRENT_BINARY_DIR}/i18n")
foreach(language IN ITEMS en zh_CN zh_TW ja ko)
  set(ts "${CMAKE_CURRENT_SOURCE_DIR}/i18n/velune_${language}.ts")
  set(qm "${velune_qm_directory}/velune_${language}.qm")
  add_custom_command(OUTPUT "${qm}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${velune_qm_directory}"
    COMMAND "${LRELEASE_EXECUTABLE}" -nounfinished "${ts}" -qm "${qm}"
    DEPENDS "${ts}"
    VERBATIM
  )
  list(APPEND velune_qm_files "${qm}")
endforeach()
add_custom_target(velune-translations DEPENDS ${velune_qm_files})

# Keep platform headers and dependencies out of the shared player.
set(platform_dir "src/platform/${velune_platform}")
add_library(velune-platform OBJECT
  src/platform/Desktop.h
  src/platform/MediaIO.h
  src/platform/NativeDisplay.h
  ${platform_dir}/Desktop.cpp
  ${platform_dir}/MediaIO.cpp
  ${platform_dir}/NativeDisplay.cpp
)
target_include_directories(velune-platform PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(velune-platform PRIVATE Qt6::Gui VelunePlayer)
if(velune_platform STREQUAL "linux")
  target_sources(velune-platform PRIVATE src/platform/linux/PlaybackInhibitor.cpp)
  target_link_libraries(velune-platform PRIVATE PkgConfig::GIO Qt6::DBus)
endif()

add_library(velune-language STATIC src/LanguageManager.cpp src/LanguageManager.h)
target_include_directories(velune-language PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(velune-language PUBLIC Qt6::Qml)

add_library(velune-playback STATIC
  src/InputMonitor.h
  src/Preferences.h
  src/renderer/VideoSurface.h
  src/SeekPreview.h
  src/SeekPreview.cpp
  src/playback/HdrOutput.h
  src/playback/HdrOutput.cpp
  src/playback/ExtraControls.h
  src/playback/ExtraControls.cpp
  src/playback/MediaSource.cpp
  src/playback/MediaSource.h
  src/playback/OnlineSubtitles.cpp
  src/playback/OnlineSubtitles.h
  src/playback/SubtitleDocument.cpp
  src/playback/SubtitleDocument.h
  src/playback/SubtitleMatch.cpp
  src/playback/SubtitleMatch.h
  src/playback/TrackPolicy.cpp
  src/playback/TrackPolicy.h
  src/playback/VideoItem.cpp
  src/playback/VideoItem.h
)
target_include_directories(velune-playback PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(velune-playback PUBLIC Qt6::Quick
  PRIVATE velune-platform Qt6::Network Qt6::Concurrent VelunePlayer PkgConfig::FFMPEG
)

if(velune_platform STREQUAL "linux")
  target_sources(velune-playback PRIVATE src/renderer/SoftwareVideoItem.cpp)
  # The D-Bus inhibitor remains available without private Qt/Wayland headers.
  pkg_check_modules(WAYLAND QUIET IMPORTED_TARGET wayland-client)
  pkg_get_variable(protocols_dir wayland-protocols pkgdatadir)
  find_program(WAYLAND_SCANNER wayland-scanner)
  set(idle_protocol "${protocols_dir}/unstable/idle-inhibit/idle-inhibit-unstable-v1.xml")
  if(Qt6Core_VERSION VERSION_GREATER_EQUAL 6.11 AND TARGET Qt6::GuiPrivate AND WAYLAND_FOUND
     AND WAYLAND_SCANNER AND EXISTS "${idle_protocol}" AND NOT QT_FEATURE_wayland STREQUAL "OFF")
    enable_language(C)
    set(idle_header "${CMAKE_CURRENT_BINARY_DIR}/idle-inhibit-unstable-v1-client-protocol.h")
    set(idle_code "${CMAKE_CURRENT_BINARY_DIR}/idle-inhibit-unstable-v1-protocol.c")
    add_custom_command(OUTPUT "${idle_header}" "${idle_code}"
      COMMAND "${WAYLAND_SCANNER}" client-header "${idle_protocol}" "${idle_header}"
      COMMAND "${WAYLAND_SCANNER}" private-code "${idle_protocol}" "${idle_code}"
      DEPENDS "${idle_protocol}" VERBATIM)
    target_sources(velune-playback PRIVATE src/platform/linux/WaylandIdle.cpp "${idle_header}" "${idle_code}")
    target_include_directories(velune-playback PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    target_compile_definitions(velune-playback PRIVATE VELUNE_WAYLAND_IDLE)
    target_link_libraries(velune-playback PRIVATE Qt6::GuiPrivate PkgConfig::WAYLAND)
  endif()
endif()
if(velune_gpu)
  target_sources(velune-playback PRIVATE
    src/renderer/VulkanVideoItem.h src/renderer/VulkanVideoItem.cpp
    src/renderer/VulkanMailbox.cpp src/renderer/HdrSwapchain.cpp
  )
  target_compile_definitions(velune-playback PUBLIC VELUNE_VULKAN)
  target_link_libraries(velune-playback PRIVATE Vulkan::Vulkan PkgConfig::PLACEBO Qt6::GuiPrivate)
elseif(WIN32)
  target_sources(velune-playback PRIVATE src/renderer/OpenGLRenderer.cpp)
  target_link_libraries(velune-playback PRIVATE Qt6::OpenGL)
endif()

set(velune_qml_files
  qml/LanguagePicker.qml
  qml/Main.qml
  qml/GlassSurface.qml
  qml/PlaylistPanel.qml
  qml/PlaybackSettings.qml
  qml/PlayerButton.qml
  qml/PlayerIcon.qml
  qml/PlayerSlider.qml
  qml/velune.png
  qml/velune.svg
)

function(velune_add_resources target)
  add_dependencies(${target} velune-translations)
  if(velune_gpu)
    qt_add_shaders(${target} velune_shaders PREFIX "/velune" BASE "${CMAKE_CURRENT_SOURCE_DIR}/qml"
      NOHLSL NOMSL NOGLSL FILES qml/shaders/hdr-ui.frag qml/shaders/hdr-backdrop.frag)
  endif()
  qt_add_resources(${target} velune_qml
    PREFIX "/"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/qml"
    FILES ${velune_qml_files}
  )
  qt_add_resources(${target} velune_i18n
    PREFIX "/i18n"
    BASE "${velune_qm_directory}"
    FILES ${velune_qm_files}
  )
endfunction()

qt_add_executable(velune src/main.cpp)
target_compile_definitions(velune PRIVATE VELUNE_VERSION="${PROJECT_VERSION}")
target_link_libraries(velune PRIVATE velune-language velune-playback)
velune_add_resources(velune)

install(TARGETS velune RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
if(velune_platform STREQUAL "linux")
  if(velune_gpu)
    set_target_properties(velune PROPERTIES INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}/velune")
  endif()
  configure_file(packaging/velune.desktop "${CMAKE_CURRENT_BINARY_DIR}/velune.desktop" @ONLY)
  install(FILES "${CMAKE_CURRENT_BINARY_DIR}/velune.desktop"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/applications"
  )
  install(FILES qml/velune.png
    DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/512x512/apps"
  )
  install(FILES qml/velune.svg
    DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps"
  )
endif()

include(CTest)
if(BUILD_TESTING)
  find_package(Qt6 REQUIRED COMPONENTS Test)
  qt_add_executable(velune-subtitle-document tests/SubtitleDocument.cpp)
  target_link_libraries(velune-subtitle-document PRIVATE velune-playback Qt6::Test)
  add_test(NAME subtitle-document COMMAND velune-subtitle-document)
  qt_add_executable(velune-online-subtitles tests/OnlineSubtitles.cpp)
  target_link_libraries(velune-online-subtitles PRIVATE velune-playback Qt6::Network Qt6::Test)
  add_test(NAME online-subtitles COMMAND velune-online-subtitles)
  if(velune_gpu)
    qt_add_executable(velune-vulkan-mailbox tests/VulkanMailboxSmoke.cpp)
    target_link_libraries(velune-vulkan-mailbox PRIVATE velune-playback Vulkan::Vulkan PkgConfig::PLACEBO Qt6::GuiPrivate)
    option(VELUNE_GPU_TESTS "Run Vulkan tests on the current display" OFF)
    if(VELUNE_GPU_TESTS)
      add_test(NAME vulkan-mailbox COMMAND velune-vulkan-mailbox)
      set_tests_properties(vulkan-mailbox PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 45)
      add_test(NAME vulkan-playback COMMAND velune-playback-smoke)
      set_tests_properties(vulkan-playback PROPERTIES ENVIRONMENT "VELUNE_TEST_VULKAN=1" TIMEOUT 120)
    endif()
  endif()
  qt_add_executable(velune-playback-smoke tests/PlaybackSmoke.cpp)
  target_link_libraries(velune-playback-smoke PRIVATE velune-language velune-playback Qt6::Test)
  velune_add_resources(velune-playback-smoke)

  qt_add_executable(velune-platform-smoke tests/PlatformSmoke.cpp)
  target_link_libraries(velune-platform-smoke PRIVATE velune-playback Qt6::Test)
  add_test(NAME platform-smoke COMMAND velune-platform-smoke)

  if(velune_platform STREQUAL "linux")
    find_program(XVFB_RUN xvfb-run)
    find_program(XAUTH xauth)
    if(XVFB_RUN)
      cmake_path(GET XVFB_RUN PARENT_PATH xvfb_run_dir)
      find_program(XVFB Xvfb HINTS "${xvfb_run_dir}")
    endif()
  endif()
  if(velune_platform STREQUAL "linux" AND XVFB_RUN AND XVFB AND XAUTH)
    cmake_path(GET XVFB PARENT_PATH xvfb_dir)
    cmake_path(GET XAUTH PARENT_PATH xauth_dir)
    add_test(NAME playback-smoke COMMAND "${XVFB_RUN}" -a $<TARGET_FILE:velune-playback-smoke>)
    set_tests_properties(playback-smoke PROPERTIES
      ENVIRONMENT "QT_QPA_PLATFORM=xcb;LIBGL_ALWAYS_SOFTWARE=1"
      ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${xvfb_dir};PATH=path_list_prepend:${xauth_dir}"
    )
  else()
    add_test(NAME playback-smoke COMMAND velune-playback-smoke)
  endif()
  set_tests_properties(playback-smoke PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 90)
  if(velune_platform STREQUAL "linux")
    find_program(DBUS_RUN_SESSION dbus-run-session)
    if(DBUS_RUN_SESSION)
      qt_add_executable(velune-idle-inhibit tests/IdleInhibit.cpp)
      target_link_libraries(velune-idle-inhibit PRIVATE velune-playback Qt6::Test Qt6::DBus)
      add_test(NAME idle-inhibit COMMAND "${DBUS_RUN_SESSION}" -- $<TARGET_FILE:velune-idle-inhibit>)
      set_tests_properties(idle-inhibit PROPERTIES ENVIRONMENT "VELUNE_TEST_PRIVATE_BUS=1" SKIP_RETURN_CODE 77 TIMEOUT 35)
      qt_add_executable(velune-kde-drop tests/KdeDrop.cpp)
      target_link_libraries(velune-kde-drop PRIVATE velune-language velune-playback Qt6::Test Qt6::DBus)
      velune_add_resources(velune-kde-drop)
      set(kde_test_command "${DBUS_RUN_SESSION}" -- $<TARGET_FILE:velune-kde-drop>)
      if(XVFB_RUN AND XVFB AND XAUTH)
        list(PREPEND kde_test_command "${XVFB_RUN}" -a)
      endif()
      add_test(NAME kde-drop COMMAND ${kde_test_command})
      set_tests_properties(kde-drop PROPERTIES ENVIRONMENT "VELUNE_TEST_PRIVATE_BUS=1;GIO_USE_VFS=local;XDG_CURRENT_DESKTOP=KDE"
        SKIP_RETURN_CODE 77 TIMEOUT 45)
      if(XVFB_RUN AND XVFB AND XAUTH)
        # Concurrent xvfb-run -a processes can select the same free display.
        set_tests_properties(playback-smoke kde-drop PROPERTIES RESOURCE_LOCK velune_xvfb)
        set_property(TEST kde-drop APPEND PROPERTY ENVIRONMENT "QT_QPA_PLATFORM=xcb;LIBGL_ALWAYS_SOFTWARE=1")
        set_property(TEST kde-drop PROPERTY ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${xvfb_dir};PATH=path_list_prepend:${xauth_dir}")
      endif()
    endif()
  endif()
endif()
