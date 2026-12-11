cmake_minimum_required(VERSION 3.21)
project(rigplan VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(LibArchive REQUIRED IMPORTED_TARGET libarchive)
find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick Quick3D QuickControls2 Xml Test)
# The desktop portal's file picker and libsecret's keyring on Linux; Qt
# Widgets' dialogs and the Keychain on macOS.
if(APPLE)
  find_package(Qt6 REQUIRED COMPONENTS Widgets)
else()
  find_package(Qt6 REQUIRED COMPONENTS DBus)
endif()

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB rigplan_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM rigplan_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
if(APPLE)
  list(REMOVE_ITEM rigplan_sources ${CMAKE_SOURCE_DIR}/src/portalfilepicker.cpp ${CMAKE_SOURCE_DIR}/src/portalfilepicker.h)
  list(APPEND rigplan_sources src/platform/keyring_keychain.cpp src/platform/dialogfilepicker.cpp src/platform/dialogfilepicker.h)
else()
  list(APPEND rigplan_sources src/platform/keyring_secret.cpp)
endif()
add_library(rigplan_core STATIC ${rigplan_sources})
target_include_directories(rigplan_core PUBLIC src src/platform)
target_link_libraries(rigplan_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::Quick3D Qt6::QuickControls2 Qt6::Xml
  PkgConfig::LibArchive)
if(APPLE)
  target_link_libraries(rigplan_core PUBLIC Qt6::Widgets "-framework Security" "-framework CoreFoundation")
  # Before anything else in every file: Qt's headers call __yield on arm64,
  # which recent Apple clang no longer declares (as in RDM Wizard).
  target_compile_options(rigplan_core PUBLIC -include ${CMAKE_SOURCE_DIR}/src/platform/macos_prefix.h)
else()
  target_link_libraries(rigplan_core PUBLIC Qt6::DBus)
endif()
target_compile_options(rigplan_core PUBLIC -Wall -Wextra)

if(APPLE)
  # Rig Plan.app: its icon (share/rigplan.svg made into an .icns once, so a
  # Mac needs no SVG tools) and its Info.plist.
  set(rigplan_icon ${CMAKE_SOURCE_DIR}/packaging/macos/rigplan.icns)
  set_source_files_properties(${rigplan_icon} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  add_executable(rigplan MACOSX_BUNDLE src/main.cpp src/resources.qrc ${rigplan_icon})
  set_target_properties(rigplan PROPERTIES
    OUTPUT_NAME "Rig Plan"
    MACOSX_BUNDLE_INFO_PLIST ${CMAKE_SOURCE_DIR}/packaging/macos/Info.plist.in
    MACOSX_BUNDLE_GUI_IDENTIFIER org.rigplan.RigPlan
    MACOSX_BUNDLE_BUNDLE_NAME "Rig Plan"
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_ICON_FILE rigplan.icns)
else()
  add_executable(rigplan src/main.cpp src/resources.qrc)
endif()
target_link_libraries(rigplan PRIVATE rigplan_core)
# The version, set once in project() above.
target_compile_definitions(rigplan PRIVATE RIGPLAN_VERSION="${PROJECT_VERSION}")

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(rigplan_tests tests/rigplan_tests.cpp src/resources.qrc)
target_link_libraries(rigplan_tests PRIVATE rigplan_core Qt6::Test)
add_test(NAME rigplan_tests COMMAND rigplan_tests)
set_tests_properties(rigplan_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
if(APPLE)
  install(TARGETS rigplan BUNDLE DESTINATION .)
else()
  install(TARGETS rigplan RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  install(FILES share/rigplan.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
  install(FILES share/rigplan.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
  install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/rigplan)
endif()

# A developer's tool that prints what the parser reads; not installed.
add_executable(gdtfprobe tools/gdtfprobe.cpp)
target_link_libraries(gdtfprobe PRIVATE rigplan_core)
add_executable(mvrprobe tools/mvrprobe.cpp)
target_link_libraries(mvrprobe PRIVATE rigplan_core)
