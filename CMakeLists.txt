cmake_minimum_required(VERSION 3.21)
project(rigplan LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(LibArchive REQUIRED IMPORTED_TARGET libarchive)
find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick Quick3D QuickControls2 DBus Xml Test)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB rigplan_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM rigplan_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(rigplan_core STATIC ${rigplan_sources})
target_include_directories(rigplan_core PUBLIC src)
target_link_libraries(rigplan_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::Quick3D Qt6::QuickControls2 Qt6::DBus Qt6::Xml
  PkgConfig::LibArchive)
target_compile_options(rigplan_core PUBLIC -Wall -Wextra)

add_executable(rigplan src/main.cpp src/resources.qrc)
target_link_libraries(rigplan PRIVATE rigplan_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(rigplan_tests tests/rigplan_tests.cpp src/resources.qrc)
target_link_libraries(rigplan_tests PRIVATE rigplan_core Qt6::Test)
add_test(NAME rigplan_tests COMMAND rigplan_tests)
set_tests_properties(rigplan_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS rigplan RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/rigplan.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/rigplan.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/rigplan)

# A developer's tool that prints what the parser reads; not installed.
add_executable(gdtfprobe tools/gdtfprobe.cpp)
target_link_libraries(gdtfprobe PRIVATE rigplan_core)
add_executable(mvrprobe tools/mvrprobe.cpp)
target_link_libraries(mvrprobe PRIVATE rigplan_core)
