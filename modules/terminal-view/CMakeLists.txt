cmake_minimum_required(VERSION 3.25)
project(TerminalView VERSION 0.1.0 LANGUAGES CXX)

if(PROJECT_IS_TOP_LEVEL)
    include(CTest)
endif()
option(TERMINAL_VIEW_BUILD_TESTS "Build terminal view automated tests" ${BUILD_TESTING})
option(TERMINAL_VIEW_BUILD_BENCHMARKS "Build the terminal view benchmark" OFF)
find_package(Qt6 6.12 REQUIRED COMPONENTS Quick ShaderTools)
# QRhi, for the glyph texture. Qt calls it private because it may change with
# every version, which this project builds against anyway.
set(QT_NO_PRIVATE_MODULE_WARNING ON)
find_package(Qt6 REQUIRED COMPONENTS GuiPrivate)

if(NOT TARGET TerminalCore::Core)
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../terminal-core" "${CMAKE_CURRENT_BINARY_DIR}/terminal-core")
endif()

add_library(TerminalView STATIC
    include/terminal_view/background_picture.hpp
    include/terminal_view/cursor_options.hpp
    include/terminal_view/glyph_options.hpp
    include/terminal_view/image.hpp
    include/terminal_view/input_options.hpp
    include/terminal_view/terminal_view.hpp
    src/background_node.cpp
    src/background_node.hpp
    src/box_glyphs.cpp
    src/box_glyphs.hpp
    src/cell_material.cpp
    src/cell_material.hpp
    src/contrast.cpp
    src/contrast.hpp
    src/cursor_animation.cpp
    src/cursor_animation.hpp
    src/glyph_atlas.cpp
    src/glyph_atlas.hpp
    src/image.cpp
    src/link_finder.cpp
    src/link_finder.hpp
    src/row_builder.cpp
    src/row_builder.hpp
    src/terminal_node.cpp
    src/terminal_node.hpp
    src/terminal_view.cpp)
add_library(TerminalView::View ALIAS TerminalView)
set_target_properties(TerminalView PROPERTIES AUTOMOC ON)
target_compile_features(TerminalView PUBLIC cxx_std_20)
target_include_directories(TerminalView PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(TerminalView PUBLIC Qt6::Quick TerminalCore::Core PRIVATE Qt6::GuiPrivate)
qt_add_shaders(TerminalView terminal_view_shaders
    PREFIX /terminal-view/shaders BASE src BATCHABLE GLSL "330" FILES src/cell.vert src/cell.frag
    OUTPUT_TARGETS terminal_view_shader_objects)

if(MSVC)
    target_compile_options(TerminalView PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(TerminalView PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(TERMINAL_VIEW_BUILD_TESTS)
    enable_testing()
    find_package(Qt6 6.12 REQUIRED COMPONENTS Test QuickPrivate)
    add_subdirectory(tests)
endif()
if(TERMINAL_VIEW_BUILD_BENCHMARKS)
    add_subdirectory(benchmarks)
endif()
