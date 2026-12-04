cmake_minimum_required(VERSION 3.21)
project(TaskTrackerGlass LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.10 REQUIRED COMPONENTS DBus Widgets)
find_package(KWin 6.7.5 EXACT REQUIRED)
include(GNUInstallDirs)
set(TRACKER_GLASS_PLUGIN_DIR "${CMAKE_INSTALL_LIBDIR}/qt6/plugins" CACHE STRING "Qt 6 plugin directory")

add_library(tasktrackerglass MODULE effect.cpp)
set_target_properties(tasktrackerglass PROPERTIES
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/kwin/effects/plugins")
qt_add_resources(tasktrackerglass shaders PREFIX "/tasktrackerglass-reference" FILES glass.vert sampling.glsl frost.frag glass.frag)
target_link_libraries(tasktrackerglass PRIVATE KWin::kwin)
target_link_options(tasktrackerglass PRIVATE -Wl,--no-undefined)
target_compile_options(tasktrackerglass PRIVATE -Wall -Wextra -Wpedantic)
install(TARGETS tasktrackerglass LIBRARY DESTINATION "${TRACKER_GLASS_PLUGIN_DIR}/kwin/effects/plugins")
