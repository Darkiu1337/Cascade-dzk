cmake_minimum_required(VERSION 3.21)
project(cascade VERSION 1.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network Qml Quick QuickControls2 Svg DBus Sql Test Concurrent)
find_package(PkgConfig REQUIRED)
pkg_check_modules(CURL REQUIRED IMPORTED_TARGET libcurl)
pkg_check_modules(ARCHIVE IMPORTED_TARGET libarchive)
pkg_check_modules(TORRENT IMPORTED_TARGET libtorrent-rasterbar)

# Everything but main.cpp and the native host, shared by the app and the tests,
# so each source compiles once and a new file in src/ needs no line here.
file(GLOB cascade_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM cascade_sources
  ${CMAKE_SOURCE_DIR}/src/main.cpp
  ${CMAKE_SOURCE_DIR}/src/nativehost.cpp)
add_library(cascade_core STATIC ${cascade_sources})
target_include_directories(cascade_core PUBLIC src)
target_link_libraries(cascade_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Svg Qt6::DBus Qt6::Sql Qt6::Concurrent
  PkgConfig::CURL)
if(ARCHIVE_FOUND)
  target_link_libraries(cascade_core PUBLIC PkgConfig::ARCHIVE)
  target_compile_definitions(cascade_core PUBLIC CASCADE_HAVE_LIBARCHIVE=1)
endif()
if(TORRENT_FOUND)
  target_link_libraries(cascade_core PUBLIC PkgConfig::TORRENT)
  target_compile_definitions(cascade_core PUBLIC CASCADE_HAVE_LIBTORRENT=1)
endif()
target_compile_options(cascade_core PUBLIC -Wall -Wextra)

add_executable(cascade src/main.cpp src/resources.qrc)
target_link_libraries(cascade PRIVATE cascade_core)

# The browser's native messaging host: a tiny, windowless stdio bridge.
add_executable(cascade-native-host src/nativehost.cpp)
target_link_libraries(cascade-native-host PRIVATE Qt6::Core Qt6::Network)
target_compile_options(cascade-native-host PRIVATE -Wall -Wextra)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(cascade_tests tests/cascade_tests.cpp src/resources.qrc)
target_link_libraries(cascade_tests PRIVATE cascade_core Qt6::Test)
add_test(NAME cascade_tests COMMAND cascade_tests)
set_tests_properties(cascade_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS cascade cascade-native-host RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/cascade.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/cascade.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/cascade)
install(FILES share/dev.cascade.Cascade.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
install(FILES share/man/cascade.1 DESTINATION ${CMAKE_INSTALL_MANDIR}/man1)
install(FILES share/completions/cascade.bash
        DESTINATION ${CMAKE_INSTALL_DATADIR}/bash-completion/completions
        RENAME cascade)
install(FILES share/completions/cascade.zsh
        DESTINATION ${CMAKE_INSTALL_DATADIR}/zsh/site-functions
        RENAME _cascade)
install(FILES share/completions/cascade.fish
        DESTINATION ${CMAKE_INSTALL_DATADIR}/fish/vendor_completions.d)
