cmake_minimum_required(VERSION 3.21)
project(lxcad VERSION 6.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick Quick3D QuickControls2 Svg Xml Test)
# The desktop portal's file picker and libsecret's keyring on Linux; Qt
# Widgets' dialogs and the Keychain on macOS, or the Credential Manager on
# Windows. Archives through libarchive, or on Windows Qt's own zip code.
if(APPLE OR WIN32)
  find_package(Qt6 REQUIRED COMPONENTS Widgets)
  if(WIN32)
    find_package(Qt6 REQUIRED COMPONENTS CorePrivate)
  endif()
else()
  find_package(Qt6 REQUIRED COMPONENTS DBus)
endif()
if(NOT WIN32)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(LibArchive REQUIRED IMPORTED_TARGET libarchive)
endif()

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB lxcad_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM lxcad_sources ${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp)
if(APPLE)
  list(REMOVE_ITEM lxcad_sources ${CMAKE_CURRENT_SOURCE_DIR}/src/portalfilepicker.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/portalfilepicker.h)
  list(APPEND lxcad_sources src/platform/keyring_keychain.cpp src/platform/dialogfilepicker.cpp src/platform/dialogfilepicker.h)
elseif(WIN32)
  list(REMOVE_ITEM lxcad_sources ${CMAKE_CURRENT_SOURCE_DIR}/src/portalfilepicker.cpp ${CMAKE_CURRENT_SOURCE_DIR}/src/portalfilepicker.h
       ${CMAKE_CURRENT_SOURCE_DIR}/src/ziparchive.cpp)
  list(APPEND lxcad_sources src/platform/keyring_wincred.cpp src/platform/dialogfilepicker.cpp src/platform/dialogfilepicker.h
       src/platform/ziparchive_qt.cpp)
else()
  list(APPEND lxcad_sources src/platform/keyring_secret.cpp)
endif()
add_library(lxcad_core STATIC ${lxcad_sources})
target_include_directories(lxcad_core PUBLIC src src/platform)
target_link_libraries(lxcad_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::Quick3D Qt6::QuickControls2 Qt6::Svg Qt6::Xml)
if(WIN32)
  target_link_libraries(lxcad_core PUBLIC Qt6::Widgets Qt6::CorePrivate advapi32)
else()
  target_link_libraries(lxcad_core PUBLIC PkgConfig::LibArchive)
endif()
if(APPLE)
  target_link_libraries(lxcad_core PUBLIC Qt6::Widgets "-framework Security" "-framework CoreFoundation")
  # Before anything else in every file: Qt's headers call __yield on arm64,
  # which recent Apple clang no longer declares (as in RDM Wizard).
  target_compile_options(lxcad_core PUBLIC -include ${CMAKE_CURRENT_SOURCE_DIR}/src/platform/macos_prefix.h)
elseif(NOT WIN32)
  target_link_libraries(lxcad_core PUBLIC Qt6::DBus)
endif()
target_compile_options(lxcad_core PUBLIC -Wall -Wextra)

if(APPLE)
  # LXCAD.app: its icon (share/lxcad.svg made into an .icns once, so a
  # Mac needs no SVG tools) and its Info.plist.
  set(lxcad_icon ${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/lxcad.icns)
  set_source_files_properties(${lxcad_icon} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  add_executable(lxcad MACOSX_BUNDLE src/main.cpp src/resources.qrc ${lxcad_icon})
  set_target_properties(lxcad PROPERTIES
    OUTPUT_NAME "LXCAD"
    MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/Info.plist.in
    MACOSX_BUNDLE_GUI_IDENTIFIER org.lxcad.LXCAD
    MACOSX_BUNDLE_BUNDLE_NAME "LXCAD"
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_ICON_FILE lxcad.icns)
elseif(WIN32)
  # LXCAD.exe: a window, no console; its icon and version in Explorer.
  configure_file(packaging/windows/lxcad.rc.in ${CMAKE_BINARY_DIR}/lxcad.rc @ONLY)
  add_executable(lxcad WIN32 src/main.cpp src/resources.qrc ${CMAKE_BINARY_DIR}/lxcad.rc)
  set_target_properties(lxcad PROPERTIES OUTPUT_NAME "LXCAD")
else()
  add_executable(lxcad src/main.cpp src/resources.qrc)
endif()
target_link_libraries(lxcad PRIVATE lxcad_core)
# The version, set once in project() above.
target_compile_definitions(lxcad PRIVATE LXCAD_VERSION="${PROJECT_VERSION}")

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(lxcad_tests tests/lxcad_tests.cpp src/resources.qrc)
target_link_libraries(lxcad_tests PRIVATE lxcad_core Qt6::Test)
add_test(NAME lxcad_tests COMMAND lxcad_tests)
set_tests_properties(lxcad_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
if(APPLE)
  install(TARGETS lxcad BUNDLE DESTINATION .)
elseif(WIN32)
  install(TARGETS lxcad RUNTIME DESTINATION .)
else()
  install(TARGETS lxcad RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  install(FILES share/lxcad.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
  install(FILES share/lxcad.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
  install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/lxcad)
endif()

# A developer's tool that prints what the parser reads; not installed.
add_executable(gdtfprobe tools/gdtfprobe.cpp)
target_link_libraries(gdtfprobe PRIVATE lxcad_core)
add_executable(mvrprobe tools/mvrprobe.cpp)
target_link_libraries(mvrprobe PRIVATE lxcad_core)
add_executable(cadprobe tools/cadprobe.cpp)
target_link_libraries(cadprobe PRIVATE lxcad_core)
