# Terminals in the workspace: what they show and what is at their other end.
if(WIN32)
    add_subdirectory("${PROJECT_SOURCE_DIR}/third_party/conpty" "${CMAKE_CURRENT_BINARY_DIR}/third_party/conpty")
endif()
add_library(MuxoraTerminal STATIC
    terminal_pane.cpp terminal_pane.hpp terminal_session.cpp terminal_session.hpp terminal_transport.hpp)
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
        FILES shell_integration/report.ps1 shell_integration/report.bash shell_integration/report.zsh
            shell_integration/startup_file.sh shell_integration/replace_file.sh)
    target_link_libraries(MuxoraTerminal PRIVATE MuxoraConpty shell32 advapi32)
endif()
target_compile_features(MuxoraTerminal PUBLIC cxx_std_20)
target_include_directories(MuxoraTerminal PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(MuxoraTerminal PUBLIC TerminalView::View MuxoraCommon PRIVATE Jsonc)
set_target_properties(MuxoraTerminal PROPERTIES AUTOMOC ON)

if(MSVC)
    target_compile_options(MuxoraTerminal PRIVATE /W4 /permissive- /utf-8)
endif()

# Puts what terminals need to run beside an executable.
function(muxora_deploy_terminal target)
    terminal_core_deploy(${target})
    if(WIN32)
        # The library looks for the console host in its own directory.
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:MuxoraConpty>
                $<TARGET_PROPERTY:MuxoraConpty,CONSOLE_HOST> $<TARGET_FILE_DIR:${target}>)
    endif()
endfunction()

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
