cmake_minimum_required(VERSION 3.25)
project(GlassUi VERSION 0.1.0 LANGUAGES CXX)

if(PROJECT_IS_TOP_LEVEL)
    include(CTest)
endif()
option(GLASS_UI_BUILD_TESTS "Build glass UI automated tests" ${BUILD_TESTING})
option(GLASS_UI_BUILD_GALLERY "Build the program that shows every material and control" ON)
find_package(Qt6 6.12 REQUIRED COMPONENTS Quick QuickTemplates2 ShaderTools)
# QRhi, to blur the background. Qt calls it private because it may change with
# every version, which this project builds against anyway.
set(QT_NO_PRIVATE_MODULE_WARNING ON)
find_package(Qt6 REQUIRED COMPONENTS GuiPrivate)

add_library(GlassUi STATIC
    include/glass_ui/glass_ui.hpp
    src/glass_ui.cpp)
add_library(GlassUi::GlassUi ALIAS GlassUi)
set_target_properties(GlassUi PROPERTIES AUTOMOC ON)
target_compile_features(GlassUi PUBLIC cxx_std_20)
target_include_directories(GlassUi PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/items" "${CMAKE_CURRENT_SOURCE_DIR}/src/material")
target_link_libraries(GlassUi PUBLIC Qt6::Quick PRIVATE Qt6::GuiPrivate Qt6::QuickTemplates2)

set(controls
    src/controls/GlassBackdrop.qml)
foreach(file IN LISTS controls)
    get_filename_component(name "${file}" NAME)
    set_source_files_properties("${file}" PROPERTIES QT_RESOURCE_ALIAS "${name}")
endforeach()
qt_add_qml_module(GlassUi
    URI GlassUi
    VERSION 1.0
    NO_PLUGIN
    OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/GlassUi"
    RESOURCE_PREFIX /qt/qml
    OUTPUT_TARGETS glass_ui_qml_objects
    SOURCES
        src/items/backdrop_item.cpp
        src/items/backdrop_item.hpp
        src/items/glass_item.cpp
        src/items/glass_item.hpp
        src/material/color_matrix.cpp
        src/material/color_matrix.hpp
        src/material/glass_recipe.cpp
        src/material/glass_recipe.hpp
        src/motion/press_motion.cpp
        src/motion/press_motion.hpp
        src/motion/spring.cpp
        src/motion/spring.hpp
        src/motion/ticker.hpp
        src/render/backdrop_texture.cpp
        src/render/backdrop_texture.hpp
        src/render/glass_material.cpp
        src/render/glass_material.hpp
        src/render/glass_node.cpp
        src/render/glass_node.hpp
    QML_FILES ${controls})
qt_add_shaders(GlassUi glass_ui_shaders
    PREFIX /glass-ui/shaders BASE src/render BATCHABLE GLSL "330"
    FILES src/render/glass.vert src/render/glass.frag src/render/soften.vert src/render/soften.frag
    OUTPUT_TARGETS glass_ui_shader_objects)

if(MSVC)
    target_compile_options(GlassUi PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(GlassUi PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(GLASS_UI_BUILD_GALLERY)
    add_subdirectory(gallery)
endif()
if(GLASS_UI_BUILD_TESTS)
    enable_testing()
    find_package(Qt6 6.12 REQUIRED COMPONENTS Test)
    add_subdirectory(tests)
endif()
