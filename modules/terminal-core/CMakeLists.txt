cmake_minimum_required(VERSION 3.25)
project(TerminalCore VERSION 0.1.0 LANGUAGES CXX)

if(PROJECT_IS_TOP_LEVEL)
    include(CTest)
endif()
option(TERMINAL_CORE_BUILD_TESTS "Build terminal core automated tests" ${BUILD_TESTING})
find_package(Qt6 6.12 REQUIRED COMPONENTS Core)

if(NOT TARGET Muxora::GhosttyVt)
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/ghostty"
        "${CMAKE_CURRENT_BINARY_DIR}/third_party/ghostty")
endif()
if(NOT TARGET Muxora::NodeSixel)
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/node-sixel"
        "${CMAKE_CURRENT_BINARY_DIR}/third_party/node-sixel")
endif()

add_library(TerminalCore STATIC
    include/terminal_core/frame.hpp
    include/terminal_core/input.hpp
    include/terminal_core/shared_terminal.hpp
    include/terminal_core/terminal.hpp
    src/frame_reader.cpp
    src/frame_reader.hpp
    src/grid.hpp
    src/handles.hpp
    src/highlighter.cpp
    src/highlighter.hpp
    src/image_protocols.cpp
    src/image_protocols.hpp
    src/input_encoder.cpp
    src/input_encoder.hpp
    src/line_reader.cpp
    src/line_reader.hpp
    src/marking.cpp
    src/marking.hpp
    src/command_places.cpp
    src/command_places.hpp
    src/prompt_input.cpp
    src/prompt_input.hpp
    src/search.cpp
    src/search.hpp
    src/sixel_image.cpp
    src/sixel_image.hpp
    src/selection.cpp
    src/selection.hpp
    src/shared_terminal.cpp
    src/terminal.cpp)
add_library(TerminalCore::Core ALIAS TerminalCore)
set_target_properties(TerminalCore PROPERTIES AUTOMOC ON)
target_compile_features(TerminalCore PUBLIC cxx_std_20)
target_include_directories(TerminalCore PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(TerminalCore PUBLIC Qt6::Core PRIVATE Muxora::GhosttyVt Muxora::NodeSixel)

if(MSVC)
    target_compile_options(TerminalCore PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(TerminalCore PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Puts the terminal library's DLL beside an executable that uses it. Only that
# one: with a copy of Qt there, Qt would look for its plugins there as well.
function(terminal_core_deploy target)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:Muxora::GhosttyVt> $<TARGET_FILE_DIR:${target}>)
endfunction()

if(TERMINAL_CORE_BUILD_TESTS)
    enable_testing()
    find_package(Qt6 6.12 REQUIRED COMPONENTS Test)
    add_subdirectory(tests)
endif()
