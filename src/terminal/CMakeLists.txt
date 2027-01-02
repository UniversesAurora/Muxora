# Terminals in the workspace: what they show and what is at their other end.
# The one that Qt has with it, or the one of the system that it uses itself.
find_package(Qt6 QUIET COMPONENTS ZlibPrivate)
if(TARGET Qt6::ZlibPrivate)
    set(muxora_zlib Qt6::ZlibPrivate)
else()
    find_package(ZLIB REQUIRED)
    set(muxora_zlib ZLIB::ZLIB)
endif()
if(WIN32)
    add_subdirectory("${PROJECT_SOURCE_DIR}/third_party/conpty" "${CMAKE_CURRENT_BINARY_DIR}/third_party/conpty")
endif()
add_subdirectory("${PROJECT_SOURCE_DIR}/third_party/synchronet" "${CMAKE_CURRENT_BINARY_DIR}/third_party/synchronet")
add_library(MuxoraTerminal STATIC
    color_scheme.cpp color_scheme.hpp connection_icons.cpp connection_icons.hpp file_transfer.cpp file_transfer.hpp output_rules.cpp output_rules.hpp
    session_log.cpp session_log.hpp snippets.cpp snippets.hpp terminal_activity.cpp terminal_activity.hpp
    terminal_pane.cpp terminal_pane.hpp terminal_session.cpp terminal_session.hpp terminal_transport.hpp text_conversion.cpp text_conversion.hpp
    text_options.hpp trzsz.cpp trzsz.hpp xmodem.cpp zmodem.cpp zmodem.hpp
    shell_integration/unix_shell.cpp shell_integration/unix_shell.hpp)
qt_add_resources(MuxoraTerminal muxora_unix_shell PREFIX "/muxora/shell_integration" BASE shell_integration
    FILES shell_integration/start.sh shell_integration/remote.sh shell_integration/remote_command.sh
        shell_integration/bashrc shell_integration/zshenv shell_integration/fish shell_integration/transfer)
qt_add_resources(MuxoraTerminal muxora_color_schemes PREFIX "/muxora" FILES color_schemes.json)
if(WIN32)
    target_sources(MuxoraTerminal PRIVATE
        ../platform/windows/conpty_transport.cpp ../platform/windows/conpty_transport.hpp
        ../platform/windows/handles.hpp
        ../platform/windows/system_probe.cpp ../platform/windows/system_probe.hpp
        profiles/local_profiles.cpp profiles/local_profiles.hpp
        profiles/profile_catalog.cpp profiles/profile_catalog.hpp
        profiles/shell_paths.cpp profiles/shell_paths.hpp
        shell_integration/shell_integration.cpp shell_integration/shell_integration.hpp)
    qt_add_resources(MuxoraTerminal muxora_shell_integration PREFIX "/muxora/shell_integration" BASE shell_integration
        FILES shell_integration/report.ps1)
    target_link_libraries(MuxoraTerminal PRIVATE MuxoraConpty shell32 advapi32)
endif()
target_compile_features(MuxoraTerminal PUBLIC cxx_std_20)
target_include_directories(MuxoraTerminal PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(MuxoraTerminal PUBLIC TerminalView::View MuxoraCommon PRIVATE Jsonc MuxoraFiles MuxoraSynchronet ${muxora_zlib})
set_target_properties(MuxoraTerminal PROPERTIES AUTOMOC ON)

if(MSVC)
    target_compile_options(MuxoraTerminal PRIVATE /W4 /permissive- /utf-8)
    set_source_files_properties(file_transfer.cpp PROPERTIES COMPILE_DEFINITIONS _CRT_SECURE_NO_WARNINGS) # fopen
endif()

# What terminals need beside the executable. The library looks for the console
# host in its own directory.
set(muxora_terminal_files $<TARGET_FILE:Muxora::GhosttyVt>)
if(WIN32)
    list(APPEND muxora_terminal_files $<TARGET_FILE:MuxoraConpty> $<TARGET_PROPERTY:MuxoraConpty,CONSOLE_HOST>)
endif()
set_property(GLOBAL PROPERTY MUXORA_TERMINAL_FILES ${muxora_terminal_files})
function(muxora_deploy_terminal target)
    get_property(files GLOBAL PROPERTY MUXORA_TERMINAL_FILES)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${files} $<TARGET_FILE_DIR:${target}>)
endfunction()

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
