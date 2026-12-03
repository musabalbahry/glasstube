cmake_minimum_required(VERSION 3.25)
project(glasstube VERSION 0.2.5 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON) # for clang-tidy and editors
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(GLASSTUBE_TESTS "Build the test programs" ON) # packages turn this off
set(GLASSTUBE_QT Widgets OpenGLWidgets Network DBus)
if(GLASSTUBE_TESTS)
  list(APPEND GLASSTUBE_QT Test)
endif()
find_package(Qt6 6.8 REQUIRED COMPONENTS ${GLASSTUBE_QT})
find_package(KF6WindowSystem REQUIRED)
find_package(KF6Config REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(MPV REQUIRED IMPORTED_TARGET mpv)

file(GLOB_RECURSE CORE CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM CORE ${CMAKE_SOURCE_DIR}/src/app/main.cpp)
add_library(glasstube_core STATIC ${CORE})
target_include_directories(glasstube_core PUBLIC src)
set(GLASSTUBE_APP_ID "glasstube" CACHE STRING "The desktop entry's name; packages use io.github.musabalbahry.GlassTube")
target_compile_definitions(glasstube_core PUBLIC QT_NO_KEYWORDS GLASSTUBE_APP_ID="${GLASSTUBE_APP_ID}" GLASSTUBE_ENGINE_PATH="${CMAKE_SOURCE_DIR}/engine/run.sh"
  GLASSTUBE_WORKER_PATH="${CMAKE_SOURCE_DIR}/src/youtube/resolver_worker.py" GLASSTUBE_FONTS_PATH="${CMAKE_SOURCE_DIR}/data/fonts")
# The SmartTube engine is built separately: engine/build.sh
target_compile_options(glasstube_core PUBLIC -Wall -Wextra)
target_link_libraries(glasstube_core PUBLIC
  Qt6::Widgets Qt6::OpenGLWidgets Qt6::Network Qt6::DBus KF6::WindowSystem KF6::ConfigCore PkgConfig::MPV)

# HDR: asking the compositor whether a screen is in HDR mode (Wayland color management). Optional; without it
# "HDR: automatic" never turns HDR on.
pkg_check_modules(WAYLAND_CLIENT IMPORTED_TARGET wayland-client)
pkg_check_modules(WAYLAND_PROTOCOLS wayland-protocols>=1.41)
pkg_get_variable(WAYLAND_PROTOCOLS_DIR wayland-protocols pkgdatadir)
find_program(WAYLAND_SCANNER wayland-scanner)
set(GLASSTUBE_CM_XML ${WAYLAND_PROTOCOLS_DIR}/staging/color-management/color-management-v1.xml)
if(WAYLAND_CLIENT_FOUND AND WAYLAND_SCANNER AND EXISTS ${GLASSTUBE_CM_XML})
  enable_language(C)
  set(GLASSTUBE_CM_H ${CMAKE_BINARY_DIR}/protocols/color-management-v1-client-protocol.h)
  set(GLASSTUBE_CM_C ${CMAKE_BINARY_DIR}/protocols/color-management-v1-protocol.c)
  file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/protocols)
  add_custom_command(OUTPUT ${GLASSTUBE_CM_H} COMMAND ${WAYLAND_SCANNER} client-header ${GLASSTUBE_CM_XML} ${GLASSTUBE_CM_H} DEPENDS ${GLASSTUBE_CM_XML})
  add_custom_command(OUTPUT ${GLASSTUBE_CM_C} COMMAND ${WAYLAND_SCANNER} private-code ${GLASSTUBE_CM_XML} ${GLASSTUBE_CM_C} DEPENDS ${GLASSTUBE_CM_XML})
  target_sources(glasstube_core PRIVATE ${GLASSTUBE_CM_H} ${GLASSTUBE_CM_C})
  set_source_files_properties(${GLASSTUBE_CM_C} PROPERTIES SKIP_AUTOMOC ON COMPILE_OPTIONS "-w")
  target_include_directories(glasstube_core PRIVATE ${CMAKE_BINARY_DIR}/protocols)
  target_compile_definitions(glasstube_core PRIVATE GLASSTUBE_COLOR_MANAGEMENT)
  target_link_libraries(glasstube_core PUBLIC PkgConfig::WAYLAND_CLIENT)
endif()

# HDR on drivers where Qt cannot get a deep surface (NVIDIA): the HDR window makes its own EGL surface. Needs the
# wl_surface of a Qt window, which only Qt's platform headers give. Optional; without it such drivers play SDR.
pkg_check_modules(WAYLAND_EGL IMPORTED_TARGET wayland-egl egl)
find_package(Qt6 QUIET COMPONENTS GuiPrivate)
if(WAYLAND_CLIENT_FOUND AND WAYLAND_EGL_FOUND AND TARGET Qt6::GuiPrivate)
  target_compile_definitions(glasstube_core PRIVATE GLASSTUBE_OWN_EGL)
  target_link_libraries(glasstube_core PUBLIC PkgConfig::WAYLAND_CLIENT PkgConfig::WAYLAND_EGL Qt6::GuiPrivate)
endif()

add_executable(glasstube src/app/main.cpp)
target_link_libraries(glasstube PRIVATE glasstube_core)

if(GLASSTUBE_TESTS)
# Test programs share fakes and helpers from tests/support.
include_directories(tests)

add_executable(player_test tests/player_test.cpp)
target_link_libraries(player_test PRIVATE glasstube_core Qt6::Test)

add_executable(engine_test tests/engine_test.cpp)
target_link_libraries(engine_test PRIVATE glasstube_core Qt6::Test)

add_executable(layout_test tests/layout_test.cpp)
target_link_libraries(layout_test PRIVATE glasstube_core Qt6::Test)

add_executable(motion_test tests/motion_test.cpp)
target_link_libraries(motion_test PRIVATE glasstube_core Qt6::Test)

add_executable(captions_test tests/captions_test.cpp)
target_link_libraries(captions_test PRIVATE glasstube_core Qt6::Test)

add_executable(features_test tests/features_test.cpp tests/support/FakeDesktop.h tests/support/FakeSponsorBlock.h)
target_link_libraries(features_test PRIVATE glasstube_core Qt6::Test)

# The scenes recorded for the showcase (tools/showcase/scene.sh); built only when asked for.
add_executable(showcase EXCLUDE_FROM_ALL tools/showcase/showcase.cpp)
target_link_libraries(showcase PRIVATE glasstube_core Qt6::Test)

# ctest --test-dir build -LE network  every test that needs no network (each in a hidden KWin)
# ctest --test-dir build -L network   the tests that also talk to YouTube
enable_testing()
foreach(t player_test features_test layout_test motion_test)
  add_test(NAME ${t} COMMAND ${CMAKE_SOURCE_DIR}/tests/run.sh ${t})
  set_tests_properties(${t} PROPERTIES ENVIRONMENT "BUILD=${CMAKE_BINARY_DIR}" LABELS "ui")
endforeach()
add_test(NAME captions_test COMMAND captions_test)
set_tests_properties(captions_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" LABELS "unit")
add_test(NAME engine_test COMMAND ${CMAKE_SOURCE_DIR}/tests/run.sh engine_test)
set_tests_properties(engine_test PROPERTIES ENVIRONMENT "BUILD=${CMAKE_BINARY_DIR};GLASSTUBE_NET=1" LABELS "network")
endif()

# Installing (packages): the program, the engine, yt-dlp's worker, the caption fonts and the desktop files.
# The engine must be built first (engine/build.sh); Google's android.jar is never installed.
include(GNUInstallDirs)
install(TARGETS glasstube RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
set(GLASSTUBE_SHARE ${CMAKE_INSTALL_DATADIR}/glasstube)
install(PROGRAMS engine/run.sh DESTINATION ${GLASSTUBE_SHARE}/engine)
install(DIRECTORY engine/build/dist/ DESTINATION ${GLASSTUBE_SHARE}/engine PATTERN "zz-android.jar" EXCLUDE)
install(FILES src/youtube/resolver_worker.py DESTINATION ${GLASSTUBE_SHARE})
install(DIRECTORY data/fonts/ DESTINATION ${GLASSTUBE_SHARE}/fonts)
configure_file(packaging/glasstube.desktop.in ${GLASSTUBE_APP_ID}.desktop @ONLY)
configure_file(packaging/glasstube.metainfo.xml.in ${GLASSTUBE_APP_ID}.metainfo.xml @ONLY)
install(FILES ${CMAKE_BINARY_DIR}/${GLASSTUBE_APP_ID}.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES ${CMAKE_BINARY_DIR}/${GLASSTUBE_APP_ID}.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
install(FILES packaging/glasstube.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps RENAME ${GLASSTUBE_APP_ID}.svg)
install(FILES LICENSE NOTICE.md DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/glasstube)
