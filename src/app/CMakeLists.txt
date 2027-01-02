function(muxora_use_utf8_process_manifest target)
    if(NOT WIN32)
        return()
    endif()
    # A manifest source tells Qt not to generate a second default manifest.
    # Preserve Qt's normal compatibility, long-path and UAC declarations in
    # this file; only activeCodePage differs from that generated default.
    # The MSVC linker embeds the manifest source as the single manifest.
    target_sources(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/muxora.manifest")
    target_link_options(${target} PRIVATE /MANIFEST:NO /MANIFESTUAC:NO)
endfunction()

find_package(Qt6 6.12 REQUIRED COMPONENTS Network Qml Quick)
find_package(OpenSSL 3.2 REQUIRED COMPONENTS Crypto)
# beep.cpp sounds the platform bell (QGuiApplicationPrivate).
find_package(Qt6 REQUIRED COMPONENTS GuiPrivate QuickPrivate)
# The application and its localization checks use the same compiled pages.
set(muxora_pages)
foreach(page IN ITEMS ComparePage ComposeBar FileIcon FileRenameField FileSearchPage FilesDivider FilesPage FilesTree FilesView KeysPage NotesPage SessionsPage SnippetBar StripButton StripMenuBackdrop TerminalAutocompleteHint TerminalAutocompletePopup TerminalFindBar TerminalGlass TerminalMarkSign TerminalScrollBar TerminalSizeSign TransfersPage TunnelsPage WelcomePage)
    set_source_files_properties(../workspace_host/qml/${page}.qml PROPERTIES QT_RESOURCE_ALIAS ${page}.qml)
    list(APPEND muxora_pages ../workspace_host/qml/${page}.qml)
endforeach()
qt_add_library(MuxoraWorkspaceHost STATIC)
set_target_properties(MuxoraWorkspaceHost PROPERTIES AUTOMOC ON)
qt_add_qml_module(MuxoraWorkspaceHost URI Muxora.WorkspaceHost VERSION 1.0 RESOURCE_PREFIX /qt/qml
    OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/Muxora/WorkspaceHost"
    QML_FILES ${muxora_pages}
    SOURCES ../workspace_host/file_icon_url.cpp ../workspace_host/file_icon_url.hpp
        ../workspace_host/placeholder_content.cpp ../workspace_host/placeholder_content.hpp
        ../workspace_host/quick_placeholder.cpp ../workspace_host/quick_placeholder.hpp)
target_include_directories(MuxoraWorkspaceHost PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/../workspace_host" "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(MuxoraWorkspaceHost PUBLIC WindowSystem::Quick Qt6::Qml PRIVATE GlassUi::GlassUi)
target_compile_features(MuxoraWorkspaceHost PRIVATE cxx_std_20)

# What the workspace holds: terminals, sessions, tunnels and files.
qt_add_library(MuxoraWorkspaceContent STATIC
    agent_control.cpp agent_control.hpp app_lock.cpp app_lock.hpp beep.cpp beep.hpp compare_page.cpp compare_page.hpp compose_bar.cpp compose_bar.hpp compose_strip.cpp compose_strip.hpp config_editor.cpp config_editor.hpp config_sync.cpp config_sync.hpp device_connections.cpp device_connections.hpp dropdown_terminal.cpp dropdown_terminal.hpp dropdown_window.hpp file_actions.cpp file_actions.hpp file_chooser.cpp file_chooser.hpp file_icon.hpp file_icon_provider.cpp file_icon_provider.hpp file_properties.cpp file_properties.hpp file_search_page.cpp file_search_page.hpp files_page.cpp files_page.hpp files_panes.cpp files_setup.cpp files_setup.hpp icon_picker.cpp icon_picker.hpp keys_page.cpp keys_page.hpp remote_systems.cpp remote_systems.hpp session_dialog.cpp session_dialog.hpp session_restore.cpp session_restore.hpp sessions_page.cpp sessions_page.hpp snippet_bar.cpp snippet_bar.hpp
    ssh_setup.cpp ssh_setup.hpp startup_options.cpp startup_options.hpp startup_requests.cpp startup_requests.hpp table_state.cpp table_state.hpp terminal_attention.cpp terminal_attention.hpp terminal_autocomplete.cpp terminal_autocomplete.hpp terminal_backgrounds.cpp terminal_backgrounds.hpp terminal_commands.cpp terminal_commands.hpp
    scroll_bar_marks.cpp scroll_bar_marks.hpp terminal_find.cpp terminal_find.hpp terminal_habits.cpp terminal_habits.hpp terminal_hints.cpp terminal_hints.hpp terminal_histories.cpp terminal_histories.hpp terminal_look.cpp terminal_look.hpp terminal_marks.cpp terminal_marks.hpp terminal_scroll_bar.cpp terminal_scroll_bar.hpp terminal_setup.cpp terminal_setup.hpp terminal_macros.cpp terminal_macros.hpp terminal_snippets.cpp terminal_snippets.hpp terminal_text.cpp terminal_text.hpp process_tree.hpp text_editor.hpp
    transfers_page.cpp transfers_page.hpp tunnels_page.cpp tunnels_page.hpp)
set_target_properties(MuxoraWorkspaceContent PROPERTIES AUTOMOC ON)
target_compile_features(MuxoraWorkspaceContent PUBLIC cxx_std_20)
target_include_directories(MuxoraWorkspaceContent PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(MuxoraWorkspaceContent PUBLIC MuxoraWorkspaceHost MuxoraWorkspaceHostplugin MuxoraControl MuxoraTerminal MuxoraDevices MuxoraSsh MuxoraSessions MuxoraFiles GlassUi::GlassUi
    PRIVATE MuxoraAgent MuxoraX11 OpenSSL::Crypto Qt6::GuiPrivate)
if(WIN32)
    target_sources(MuxoraWorkspaceContent PRIVATE ../platform/windows/dropdown_window.cpp ../platform/windows/file_icon.cpp ../platform/windows/login_command.cpp ../platform/windows/window_resizing.cpp ../platform/windows/process_tree.cpp ../platform/windows/session_lock.cpp ../platform/windows/system_notifications.cpp ../platform/windows/system_verification.cpp ../platform/windows/text_editor.cpp)
    target_link_libraries(MuxoraWorkspaceContent PRIVATE gdi32 ole32 shell32 shlwapi user32 windowsapp winmm wtsapi32)
endif()

set(muxora_script_service_sources
    script_services.cpp script_services.hpp
    script_services/clipboard_service.cpp script_services/clipboard_service.hpp
    script_services/files_service.cpp script_services/files_service.hpp
    script_services/http_service.cpp script_services/http_service.hpp
    script_services/process_service.cpp script_services/process_service.hpp
    script_services/service_arguments.hpp
    script_services/sessions_api.cpp script_services/sessions_api.hpp
    script_services/sftp_api.cpp script_services/sftp_api.hpp
    script_services/storage_service.cpp script_services/storage_service.hpp
    script_services/terminal_api.cpp script_services/terminal_api.hpp)

set(muxora_ai_sources ai_access.cpp ai_access.hpp ai_connection.cpp ai_connection.hpp ai_file_tools.cpp ai_file_tools.hpp ai_network.cpp ai_network.hpp ai_script_tools.cpp ai_script_tools.hpp ai_search.hpp
    ai_session_tools.cpp ai_session_tools.hpp
    ai_setting_tools.cpp ai_setting_tools.hpp ai_targets.cpp ai_targets.hpp ai_terminal_tools.cpp ai_terminal_tools.hpp
    ai_ui_tools.cpp ai_ui_tools.hpp ai_window_tools.cpp ai_window_tools.hpp)

qt_add_executable(muxora WIN32 main.cpp app_commands.cpp app_commands.hpp
    layout_file.cpp layout_file.hpp layout_store.cpp layout_store.hpp running_instance.cpp running_instance.hpp
    user_preferences.cpp
    scripting_setup.cpp scripting_setup.hpp ${muxora_script_service_sources} ${muxora_ai_sources})
muxora_use_utf8_process_manifest(muxora)
set_target_properties(muxora PROPERTIES AUTOMOC ON)
qt_add_lrelease(TS_FILES translations/muxora_en.ts translations/muxora_zh_CN.ts
    QM_FILES_OUTPUT_VARIABLE muxora_translation_files LRELEASE_TARGET muxora_lrelease OPTIONS -nounfinished)
qt_add_resources(muxora muxora_translations PREFIX "/muxora/i18n"
    BASE "${CMAKE_CURRENT_BINARY_DIR}" FILES ${muxora_translation_files})
set(QT_I18N_SOURCE_LANGUAGE en)
file(GLOB_RECURSE muxora_i18n_sources CONFIGURE_DEPENDS
    "../*.hpp" "../*.cpp" "../*.qml")
list(FILTER muxora_i18n_sources EXCLUDE REGEX "/tests/")
qt_add_lupdate(SOURCE_TARGETS muxora SOURCES ${muxora_i18n_sources}
    TS_FILES translations/muxora_en.ts translations/muxora_zh_CN.ts
    LUPDATE_TARGET muxora_lupdate OPTIONS -no-obsolete -locations none -source-language en)
target_link_libraries(muxora PRIVATE WindowSystemLua::Host MuxoraWorkspaceContent MuxoraMcp Jsonc Qt6::GuiPrivate Qt6::QuickPrivate Qt6::Network)
muxora_deploy_terminal(muxora)
muxora_deploy_ssh(muxora)
add_dependencies(muxora muxora-agent muxora-mcp) # They belong beside it.
target_compile_features(muxora PRIVATE cxx_std_20)
target_include_directories(muxora PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
set_target_properties(muxora PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
target_compile_definitions(muxora PRIVATE MUXORA_VERSION="${PROJECT_VERSION}")
if(WIN32)
    include(install.cmake)
endif()

if(BUILD_TESTING)
    find_package(Qt6 6.12 REQUIRED COMPONENTS QuickTest Test)
    qt_add_executable(muxora-localization-test tests/localization_test.cpp user_preferences.cpp)
    target_link_libraries(muxora-localization-test PRIVATE WindowSystemLua::Host MuxoraWorkspaceHost MuxoraWorkspaceHostplugin Jsonc MuxoraCommon Qt6::Test WindowSystemTestEnvironment)
    target_compile_features(muxora-localization-test PRIVATE cxx_std_20)
    # Shares the catalog readers of the WindowSystem localization tests.
    target_include_directories(muxora-localization-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..
        ${PROJECT_SOURCE_DIR}/modules/window-system/tests)
    target_compile_definitions(muxora-localization-test PRIVATE MUXORA_APPLICATION_PATH="$<TARGET_FILE:muxora>")
    add_dependencies(muxora-localization-test muxora)
    set_target_properties(muxora-localization-test PROPERTIES AUTOMOC ON)
    qt_add_resources(muxora-localization-test muxora_test_translations PREFIX "/muxora/i18n"
        BASE "${CMAKE_CURRENT_BINARY_DIR}" FILES ${muxora_translation_files})
    add_test(NAME muxora.localization COMMAND muxora-localization-test
        -o ${CMAKE_CURRENT_BINARY_DIR}/localization-results.txt,txt)
    set_tests_properties(muxora.localization PROPERTIES LABELS widget)

    qt_add_executable(muxora-file-icon-test tests/file_icon_test.cpp file_icon_provider.cpp file_icon_provider.hpp file_icon.hpp)
    if(WIN32)
        target_sources(muxora-file-icon-test PRIVATE ../platform/windows/file_icon.cpp)
        target_link_libraries(muxora-file-icon-test PRIVATE gdi32 ole32 shell32 user32)
    endif()
    target_link_libraries(muxora-file-icon-test PRIVATE MuxoraWorkspaceHost Qt6::Quick Qt6::Test WindowSystemTestEnvironment)
    target_compile_features(muxora-file-icon-test PRIVATE cxx_std_20)
    target_include_directories(muxora-file-icon-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/..)
    set_target_properties(muxora-file-icon-test PROPERTIES AUTOMOC ON)
    add_test(NAME muxora.file-icon COMMAND muxora-file-icon-test
        -o ${CMAKE_CURRENT_BINARY_DIR}/file-icon-results.txt,txt)
    set_tests_properties(muxora.file-icon PROPERTIES LABELS model
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QSG_RHI_BACKEND=null")

    qt_add_executable(muxora-startup-options-test tests/startup_options_test.cpp startup_options.cpp)
    target_link_libraries(muxora-startup-options-test PRIVATE Qt6::Core Qt6::Test WindowSystemTestEnvironment)
    qt_add_executable(muxora-running-instance-test tests/running_instance_test.cpp running_instance.cpp running_instance.hpp)
    target_link_libraries(muxora-running-instance-test PRIVATE MuxoraCommon Qt6::Network Qt6::Test WindowSystemTestEnvironment)
    foreach(name IN ITEMS startup-options running-instance)
        target_compile_features(muxora-${name}-test PRIVATE cxx_std_20)
        target_include_directories(muxora-${name}-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        set_target_properties(muxora-${name}-test PROPERTIES AUTOMOC ON)
        add_test(NAME muxora.${name} COMMAND muxora-${name}-test
            -o ${CMAKE_CURRENT_BINARY_DIR}/${name}-results.txt,txt)
        set_tests_properties(muxora.${name} PROPERTIES LABELS model)
    endforeach()

    qt_add_executable(muxora-layout-file-test tests/layout_file_test.cpp layout_file.cpp layout_file.hpp)
    target_link_libraries(muxora-layout-file-test PRIVATE WindowSystem::Core Qt6::Test WindowSystemTestEnvironment)
    target_compile_features(muxora-layout-file-test PRIVATE cxx_std_20)
    target_include_directories(muxora-layout-file-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    set_target_properties(muxora-layout-file-test PROPERTIES AUTOMOC ON)
    add_test(NAME muxora.layout-file COMMAND muxora-layout-file-test
        -o ${CMAKE_CURRENT_BINARY_DIR}/layout-file-results.txt,txt)
    set_tests_properties(muxora.layout-file PROPERTIES LABELS widget)

    qt_add_executable(muxora-user-preferences-test tests/user_preferences_test.cpp user_preferences.cpp)
    target_link_libraries(muxora-user-preferences-test PRIVATE WindowSystem::Core Jsonc MuxoraCommon Qt6::Test WindowSystemTestEnvironment)
    target_compile_features(muxora-user-preferences-test PRIVATE cxx_std_20)
    target_include_directories(muxora-user-preferences-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    set_target_properties(muxora-user-preferences-test PROPERTIES AUTOMOC ON)
    add_test(NAME muxora.user-preferences COMMAND muxora-user-preferences-test
        -o ${CMAKE_CURRENT_BINARY_DIR}/user-preferences-results.txt,txt)
    set_tests_properties(muxora.user-preferences PROPERTIES LABELS model)

    qt_add_executable(muxora-remote-systems-test tests/remote_systems_test.cpp remote_systems.cpp remote_systems.hpp)
    target_link_libraries(muxora-remote-systems-test PRIVATE MuxoraCommon Qt6::Core Qt6::Test WindowSystemTestEnvironment)
    target_compile_features(muxora-remote-systems-test PRIVATE cxx_std_20)
    target_include_directories(muxora-remote-systems-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    set_target_properties(muxora-remote-systems-test PROPERTIES AUTOMOC ON)
    add_test(NAME muxora.remote-systems COMMAND muxora-remote-systems-test
        -o ${CMAKE_CURRENT_BINARY_DIR}/remote-systems-results.txt,txt)
    set_tests_properties(muxora.remote-systems PROPERTIES LABELS model)

    qt_add_executable(muxora-table-state-test tests/table_state_test.cpp table_state.cpp table_state.hpp)
    target_link_libraries(muxora-table-state-test PRIVATE MuxoraCommon Qt6::Core Qt6::Test WindowSystemTestEnvironment)
    target_compile_features(muxora-table-state-test PRIVATE cxx_std_20)
    target_include_directories(muxora-table-state-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/..
        ${PROJECT_SOURCE_DIR}/modules/glass-ui/include)
    set_target_properties(muxora-table-state-test PROPERTIES AUTOMOC ON)
    add_test(NAME muxora.table-state COMMAND muxora-table-state-test
        -o ${CMAKE_CURRENT_BINARY_DIR}/table-state-results.txt,txt)
    set_tests_properties(muxora.table-state PROPERTIES LABELS model)

    qt_add_executable(muxora-terminal-setup-test tests/terminal_setup_test.cpp)
    target_link_libraries(muxora-terminal-setup-test PRIVATE MuxoraWorkspaceContent Qt6::Test Qt6::QuickTest WindowSystemTestEnvironment)
    set_target_properties(muxora-terminal-setup-test PROPERTIES AUTOMOC ON)
    muxora_deploy_terminal(muxora-terminal-setup-test)
    muxora_deploy_ssh(muxora-terminal-setup-test)
    window_system_add_desktop_test(muxora.terminal-setup muxora-terminal-setup-test desktop
        -o ${CMAKE_CURRENT_BINARY_DIR}/terminal-setup-results.txt,txt)

    qt_add_executable(muxora-dropdown-terminal-test tests/dropdown_terminal_test.cpp)
    target_link_libraries(muxora-dropdown-terminal-test PRIVATE MuxoraWorkspaceContent Qt6::Test WindowSystemTestEnvironment)
    set_target_properties(muxora-dropdown-terminal-test PROPERTIES AUTOMOC ON)
    muxora_deploy_terminal(muxora-dropdown-terminal-test)
    window_system_add_desktop_test(muxora.dropdown-terminal muxora-dropdown-terminal-test desktop
        -o ${CMAKE_CURRENT_BINARY_DIR}/dropdown-terminal-results.txt,txt)

    qt_add_executable(muxora-app-lock-test tests/app_lock_test.cpp)
    target_link_libraries(muxora-app-lock-test PRIVATE MuxoraWorkspaceContent Qt6::QuickTest Qt6::Test WindowSystemTestEnvironment)
    set_target_properties(muxora-app-lock-test PROPERTIES AUTOMOC ON)
    muxora_deploy_terminal(muxora-app-lock-test)
    window_system_add_desktop_test(muxora.app-lock muxora-app-lock-test desktop
        -o ${CMAKE_CURRENT_BINARY_DIR}/app-lock-results.txt,txt)

    qt_add_executable(muxora-terminal-marks-test tests/terminal_marks_test.cpp)
    target_link_libraries(muxora-terminal-marks-test PRIVATE MuxoraWorkspaceContent Qt6::Test WindowSystemTestEnvironment)
    set_target_properties(muxora-terminal-marks-test PROPERTIES AUTOMOC ON)
    muxora_deploy_terminal(muxora-terminal-marks-test)
    add_test(NAME muxora.terminal-marks COMMAND muxora-terminal-marks-test
        -o ${CMAKE_CURRENT_BINARY_DIR}/terminal-marks-results.txt,txt)
    set_tests_properties(muxora.terminal-marks PROPERTIES LABELS widget
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QSG_RHI_BACKEND=null")

    qt_add_executable(muxora-terminal-autocomplete-test tests/terminal_autocomplete_test.cpp tests/page_items.hpp)
    target_link_libraries(muxora-terminal-autocomplete-test PRIVATE MuxoraWorkspaceContent Qt6::Test Qt6::QuickTest WindowSystemTestEnvironment)
    set_target_properties(muxora-terminal-autocomplete-test PROPERTIES AUTOMOC ON)
    muxora_deploy_terminal(muxora-terminal-autocomplete-test)
    muxora_deploy_ssh(muxora-terminal-autocomplete-test)
    add_test(NAME muxora.terminal-autocomplete COMMAND muxora-terminal-autocomplete-test
        -o ${CMAKE_CURRENT_BINARY_DIR}/terminal-autocomplete-results.txt,txt)
    set_tests_properties(muxora.terminal-autocomplete PROPERTIES LABELS widget
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QSG_RHI_BACKEND=null")

    qt_add_executable(muxora-compose-bar-test tests/compose_bar_test.cpp)
    target_link_libraries(muxora-compose-bar-test PRIVATE MuxoraWorkspaceContent Qt6::Test WindowSystemTestEnvironment)
    set_target_properties(muxora-compose-bar-test PROPERTIES AUTOMOC ON)
    muxora_deploy_terminal(muxora-compose-bar-test)
    add_test(NAME muxora.compose-bar COMMAND muxora-compose-bar-test
        -o ${CMAKE_CURRENT_BINARY_DIR}/compose-bar-results.txt,txt)
    set_tests_properties(muxora.compose-bar PROPERTIES LABELS widget
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QSG_RHI_BACKEND=null")

    qt_add_executable(muxora-terminal-snippets-test tests/terminal_snippets_test.cpp tests/page_items.hpp)
    target_link_libraries(muxora-terminal-snippets-test PRIVATE MuxoraWorkspaceContent Qt6::Test Qt6::QuickTest WindowSystemTestEnvironment)
    set_target_properties(muxora-terminal-snippets-test PROPERTIES AUTOMOC ON)
    muxora_deploy_terminal(muxora-terminal-snippets-test)
    add_test(NAME muxora.terminal-snippets COMMAND muxora-terminal-snippets-test
        -o ${CMAKE_CURRENT_BINARY_DIR}/terminal-snippets-results.txt,txt)
    set_tests_properties(muxora.terminal-snippets PROPERTIES LABELS widget
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QSG_RHI_BACKEND=null")

    qt_add_executable(muxora-agent-control-test tests/agent_control_test.cpp user_preferences.cpp)
    target_link_libraries(muxora-agent-control-test PRIVATE MuxoraWorkspaceContent Jsonc Qt6::Network Qt6::Test advapi32 WindowSystemTestEnvironment)
    set_target_properties(muxora-agent-control-test PROPERTIES AUTOMOC ON)
    target_compile_definitions(muxora-agent-control-test PRIVATE MUXORA_AGENT_PATH="$<TARGET_FILE:muxora-agent>")
    add_dependencies(muxora-agent-control-test muxora-agent)
    muxora_deploy_terminal(muxora-agent-control-test)
    muxora_deploy_ssh(muxora-agent-control-test)
    add_test(NAME muxora.agent-control COMMAND muxora-agent-control-test
        -o ${CMAKE_CURRENT_BINARY_DIR}/agent-control-results.txt,txt)
    set_tests_properties(muxora.agent-control PROPERTIES LABELS model)

    qt_add_executable(muxora-config-editor-test tests/config_editor_test.cpp tests/page_items.hpp)
    target_link_libraries(muxora-config-editor-test PRIVATE MuxoraWorkspaceContent Qt6::Test Qt6::QuickTest WindowSystemTestEnvironment)
    set_target_properties(muxora-config-editor-test PROPERTIES AUTOMOC ON)
    muxora_deploy_terminal(muxora-config-editor-test)
    muxora_deploy_ssh(muxora-config-editor-test)
    window_system_add_desktop_test(muxora.config-editor muxora-config-editor-test desktop
        -o ${CMAKE_CURRENT_BINARY_DIR}/config-editor-results.txt,txt)

    qt_add_executable(muxora-config-sync-test tests/config_sync_test.cpp tests/page_items.hpp)
    target_link_libraries(muxora-config-sync-test PRIVATE MuxoraWorkspaceContent Qt6::Test Qt6::QuickTest WindowSystemTestEnvironment)
    set_target_properties(muxora-config-sync-test PROPERTIES AUTOMOC ON)
    target_compile_definitions(muxora-config-sync-test PRIVATE MUXORA_AGENT_PATH="$<TARGET_FILE:muxora-agent>")
    add_dependencies(muxora-config-sync-test muxora-agent)
    muxora_deploy_terminal(muxora-config-sync-test)
    muxora_deploy_ssh(muxora-config-sync-test)
    window_system_add_desktop_test(muxora.config-sync muxora-config-sync-test desktop
        -o ${CMAKE_CURRENT_BINARY_DIR}/config-sync-results.txt,txt)

    add_library(MuxoraAppTestServer OBJECT ../ssh/tests/ssh_test_server.cpp ../ssh/tests/ssh_test_server.hpp)
    target_link_libraries(MuxoraAppTestServer PUBLIC MuxoraWorkspaceContent ssh ws2_32)
    target_compile_definitions(MuxoraAppTestServer PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX)

    foreach(suite IN ITEMS file-details files-bookmarks files-page files-panes files-setup files-tree files-view
                           keys-page session-editing session-restore sessions-page ssh-setup tunnels-page)
        string(REPLACE "-" "_" source "${suite}")
        set(target muxora-${suite}-test)
        qt_add_executable(${target} tests/${source}_test.cpp tests/page_items.hpp tests/files_workspace.hpp tests/ssh_workspace.hpp)
        target_link_libraries(${target} PRIVATE MuxoraAppTestServer Qt6::Test Qt6::QuickTest WindowSystemTestEnvironment)
        set_target_properties(${target} PROPERTIES AUTOMOC ON)
        muxora_deploy_terminal(${target})
        muxora_deploy_ssh(${target})
        window_system_add_desktop_test(muxora.${suite} ${target} desktop
            -o ${CMAKE_CURRENT_BINARY_DIR}/${suite}-results.txt,txt)
    endforeach()

    qt_add_executable(muxora-startup-fonts-test tests/startup_fonts_test.cpp)
    target_link_libraries(muxora-startup-fonts-test PRIVATE Qt6::Gui Qt6::Test WindowSystemTestEnvironment)
    target_compile_definitions(muxora-startup-fonts-test PRIVATE MUXORA_APPLICATION_PATH="$<TARGET_FILE:muxora>")
    set_target_properties(muxora-startup-fonts-test PROPERTIES AUTOMOC ON)
    add_dependencies(muxora-startup-fonts-test muxora)
    window_system_add_desktop_test(muxora.startup-fonts muxora-startup-fonts-test desktop
        -o ${CMAKE_CURRENT_BINARY_DIR}/startup-fonts-results.txt,txt)

    qt_add_executable(muxora-script-child tests/script_child.cpp)
    muxora_use_utf8_process_manifest(muxora-script-child)
    target_link_libraries(muxora-script-child PRIVATE Qt6::Core)
    target_compile_features(muxora-script-child PRIVATE cxx_std_20)
    qt_add_executable(muxora-scripting-test tests/scripting_test.cpp
        scripting_setup.cpp scripting_setup.hpp ${muxora_script_service_sources} beep.cpp beep.hpp user_preferences.cpp)
    muxora_use_utf8_process_manifest(muxora-scripting-test)
    target_link_libraries(muxora-scripting-test PRIVATE WindowSystemLua::Host WindowSystemQuick MuxoraControl MuxoraTerminal Jsonc MuxoraCommon Qt6::GuiPrivate Qt6::Network Qt6::Test WindowSystemTestEnvironment)
    if(WIN32)
        target_link_libraries(muxora-scripting-test PRIVATE winmm)
    endif()
    muxora_deploy_terminal(muxora-scripting-test)
    target_compile_features(muxora-scripting-test PRIVATE cxx_std_20)
    target_include_directories(muxora-scripting-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    set_target_properties(muxora-scripting-test PROPERTIES AUTOMOC ON)
    qt_add_resources(muxora-scripting-test muxora_scripting_translations PREFIX "/muxora/i18n"
        BASE "${CMAKE_CURRENT_BINARY_DIR}" FILES ${muxora_translation_files})
    qt_add_executable(muxora-scripting-exit-child tests/scripting_exit_child.cpp
        scripting_setup.cpp scripting_setup.hpp ${muxora_script_service_sources} beep.cpp beep.hpp user_preferences.cpp)
    muxora_use_utf8_process_manifest(muxora-scripting-exit-child)
    target_link_libraries(muxora-scripting-exit-child PRIVATE WindowSystemLua::Host WindowSystemQuick MuxoraControl MuxoraTerminal Jsonc MuxoraCommon Qt6::GuiPrivate Qt6::Network)
    if(WIN32)
        target_link_libraries(muxora-scripting-exit-child PRIVATE winmm)
    endif()
    muxora_deploy_terminal(muxora-scripting-exit-child)
    target_compile_features(muxora-scripting-exit-child PRIVATE cxx_std_20)
    target_include_directories(muxora-scripting-exit-child PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    set_target_properties(muxora-scripting-exit-child PROPERTIES AUTOMOC ON)
    add_dependencies(muxora-scripting-test muxora-script-child muxora-scripting-exit-child muxora)
    window_system_add_desktop_test(muxora.scripting muxora-scripting-test desktop
        -o ${CMAKE_CURRENT_BINARY_DIR}/scripting-results.txt,txt)

    qt_add_executable(muxora-script-services-test tests/script_services_test.cpp
        scripting_setup.cpp scripting_setup.hpp ${muxora_script_service_sources} beep.cpp beep.hpp user_preferences.cpp)
    muxora_use_utf8_process_manifest(muxora-script-services-test)
    target_link_libraries(muxora-script-services-test PRIVATE WindowSystemLua::Host WindowSystemQuick MuxoraControl MuxoraTerminal Jsonc MuxoraCommon Qt6::GuiPrivate Qt6::Network Qt6::Test WindowSystemTestEnvironment)
    if(WIN32)
        target_link_libraries(muxora-script-services-test PRIVATE winmm)
    endif()
    muxora_deploy_terminal(muxora-script-services-test)
    target_compile_features(muxora-script-services-test PRIVATE cxx_std_20)
    target_include_directories(muxora-script-services-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    set_target_properties(muxora-script-services-test PROPERTIES AUTOMOC ON)
    add_dependencies(muxora-script-services-test muxora-script-child)
    add_test(NAME muxora.script-services COMMAND muxora-script-services-test
        -o ${CMAKE_CURRENT_BINARY_DIR}/script-services-results.txt,txt)
    set_tests_properties(muxora.script-services PROPERTIES LABELS widget
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QSG_RHI_BACKEND=null")

    qt_add_executable(muxora-terminal-api-test tests/terminal_api_test.cpp
        scripting_setup.cpp scripting_setup.hpp ${muxora_script_service_sources} user_preferences.cpp)
    muxora_use_utf8_process_manifest(muxora-terminal-api-test)
    target_link_libraries(muxora-terminal-api-test PRIVATE WindowSystemLua::Host MuxoraWorkspaceContent Jsonc Qt6::GuiPrivate Qt6::Network Qt6::Test WindowSystemTestEnvironment)
    if(WIN32)
        target_link_libraries(muxora-terminal-api-test PRIVATE winmm)
        target_compile_definitions(muxora-terminal-api-test PRIVATE TERMINAL_CHILD_PATH="$<TARGET_FILE:muxora-terminal-child>")
        add_dependencies(muxora-terminal-api-test muxora-terminal-child)
    endif()
    muxora_deploy_terminal(muxora-terminal-api-test)
    target_compile_features(muxora-terminal-api-test PRIVATE cxx_std_20)
    target_include_directories(muxora-terminal-api-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/..)
    set_target_properties(muxora-terminal-api-test PROPERTIES AUTOMOC ON)
    add_test(NAME muxora.terminal-api COMMAND muxora-terminal-api-test
        -o ${CMAKE_CURRENT_BINARY_DIR}/terminal-api-results.txt,txt)
    set_tests_properties(muxora.terminal-api PROPERTIES LABELS widget
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QSG_RHI_BACKEND=null")

    foreach(suite IN ITEMS lua-sessions lua-sftp)
        string(REPLACE "-" "_" source "${suite}")
        set(target muxora-${suite}-test)
        qt_add_executable(${target} tests/${source}_test.cpp tests/page_items.hpp
            scripting_setup.cpp scripting_setup.hpp ${muxora_script_service_sources} user_preferences.cpp)
        muxora_use_utf8_process_manifest(${target})
        target_link_libraries(${target} PRIVATE WindowSystemLua::Host MuxoraAppTestServer MuxoraWorkspaceContent Jsonc Qt6::GuiPrivate Qt6::Network Qt6::Test Qt6::QuickTest WindowSystemTestEnvironment)
        if(WIN32)
            target_link_libraries(${target} PRIVATE winmm)
        endif()
        muxora_deploy_terminal(${target})
        muxora_deploy_ssh(${target})
        target_compile_features(${target} PRIVATE cxx_std_20)
        target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/..)
        set_target_properties(${target} PROPERTIES AUTOMOC ON)
        add_test(NAME muxora.${suite} COMMAND ${target}
            -o ${CMAKE_CURRENT_BINARY_DIR}/${suite}-results.txt,txt)
        set_tests_properties(muxora.${suite} PROPERTIES LABELS widget
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QSG_RHI_BACKEND=null")
    endforeach()

    # From the request of an AI program to what the user sees.
    foreach(part access files network sessions settings terminals ui)
        set(target muxora-ai-${part}-test)
        qt_add_executable(${target} tests/ai_${part}_test.cpp tests/ai_program.hpp ${muxora_ai_sources} running_instance.cpp running_instance.hpp)
        muxora_use_utf8_process_manifest(${target})
        target_link_libraries(${target} PRIVATE WindowSystemLua::Host MuxoraWorkspaceContent MuxoraMcp Qt6::Network Qt6::QuickPrivate Qt6::Test Qt6::QuickTest WindowSystemTestEnvironment)
        muxora_deploy_terminal(${target})
        if(part MATCHES "^(files|sessions)$") # These talk to a server.
            target_sources(${target} PRIVATE tests/page_items.hpp ../ssh/tests/ssh_test_server.cpp ../ssh/tests/ssh_test_server.hpp)
            target_link_libraries(${target} PRIVATE ssh ws2_32)
            target_compile_definitions(${target} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
            muxora_deploy_ssh(${target})
        endif()
        target_compile_features(${target} PRIVATE cxx_std_20)
        target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/..)
        target_compile_definitions(${target} PRIVATE MUXORA_MCP_PATH="${CMAKE_BINARY_DIR}/bin/muxora-mcp${CMAKE_EXECUTABLE_SUFFIX}")
        add_dependencies(${target} muxora-mcp)
        set_target_properties(${target} PROPERTIES AUTOMOC ON)
        add_test(NAME muxora.ai-${part} COMMAND ${target} -o ${CMAKE_CURRENT_BINARY_DIR}/ai-${part}-results.txt,txt)
        set_tests_properties(muxora.ai-${part} PROPERTIES LABELS widget
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QSG_RHI_BACKEND=null")
    endforeach()
    target_sources(muxora-ai-ui-test PRIVATE tests/page_items.hpp ../ssh/tests/ssh_test_server.cpp ../ssh/tests/ssh_test_server.hpp)
    target_link_libraries(muxora-ai-ui-test PRIVATE ssh ws2_32)
    target_compile_definitions(muxora-ai-ui-test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    muxora_deploy_ssh(muxora-ai-ui-test)
endif()

# /utf-8: MSVC reads sources in the system code page unless told otherwise.
if(MSVC)
    get_property(app_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(target IN LISTS app_targets)
        get_target_property(type ${target} TYPE)
        if(type MATCHES "^(EXECUTABLE|STATIC_LIBRARY|SHARED_LIBRARY|MODULE_LIBRARY|OBJECT_LIBRARY)$")
            target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
        endif()
    endforeach()
endif()
