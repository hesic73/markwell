cmake_minimum_required(VERSION 3.21)
project(OpenTypora VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

include(GNUInstallDirs)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Widgets Svg Network PrintSupport Test)

# mathset draws LaTeX math via HarfBuzz + FreeType + Qt outlines.
set(MATHSET_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(MATHSET_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(MATHSET_QT ON CACHE BOOL "" FORCE)
add_subdirectory(third_party/mathset EXCLUDE_FROM_ALL)
install(DIRECTORY third_party/mathset/fonts/ DESTINATION ${CMAKE_INSTALL_DATADIR}/open-typora/fonts)

add_library(ot_warnings INTERFACE)
target_compile_options(ot_warnings INTERFACE -Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor)

# The editor and everything around it, as a library so that tests can drive it.
file(GLOB OT_SOURCES CONFIGURE_DEPENDS
  src/render/*.cpp src/render/*.h
  src/editor/*.cpp src/editor/*.h
  src/app/*.cpp src/app/*.h)
add_library(ot_lib STATIC ${OT_SOURCES})
target_include_directories(ot_lib PUBLIC src src/render src/editor src/app)
target_link_libraries(ot_lib PUBLIC Qt6::Widgets Qt6::Svg Qt6::Network Qt6::PrintSupport PRIVATE mathset_qt ot_warnings)
# Where the math fonts are once installed (/usr/share/open-typora/fonts) or while developing.
target_compile_definitions(ot_lib PRIVATE
  MATHSET_INSTALL_FONTS="/usr/share/open-typora/fonts"
  MATHSET_SOURCE_FONTS="${CMAKE_SOURCE_DIR}/third_party/mathset/fonts")

add_executable(open-typora src/main.cpp resources/resources.qrc)
target_link_libraries(open-typora PRIVATE ot_lib ot_warnings)
target_compile_definitions(open-typora PRIVATE OT_VERSION="${PROJECT_VERSION}")
set_target_properties(open-typora PROPERTIES INSTALL_RPATH_USE_LINK_PATH ON)
install(TARGETS open-typora RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES resources/open-typora.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES resources/open-typora.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES resources/open-typora.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/mime/packages)

enable_testing()
add_subdirectory(tests)
add_subdirectory(bench)

option(OT_DEB_SHLIBDEPS "Auto-detect Debian shared library dependencies when building .deb" ON)
set(CPACK_PACKAGE_NAME "open-typora")
set(CPACK_PACKAGE_VENDOR "Open Typora")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_PACKAGE_CONTACT "Open Typora Contributors <noreply@github.com>")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/hesic73/open-typora")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Typora-style live-preview Markdown editor in Qt 6")
set(CPACK_PACKAGE_DESCRIPTION
  "Open Typora is a native live-preview Markdown editor written in C++20 with Qt 6 Widgets.\nDocuments are formatted in place while hidden syntax is revealed only around the caret, and LaTeX math is typeset natively with mathset.")
set(CPACK_STRIP_FILES TRUE)
set(CPACK_GENERATOR "DEB")
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_SECTION "editors")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ${OT_DEB_SHLIBDEPS})
set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "qt6-svg-plugins, desktop-file-utils, shared-mime-info")
set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA
  "${CMAKE_CURRENT_SOURCE_DIR}/packaging/deb/postinst;${CMAKE_CURRENT_SOURCE_DIR}/packaging/deb/postrm")
include(CPack)
