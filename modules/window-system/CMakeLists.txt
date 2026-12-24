cmake_minimum_required(VERSION 3.25)
project(WindowSystem VERSION 0.1.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
if(PROJECT_IS_TOP_LEVEL)
    include(CTest)
endif()
option(WINDOW_SYSTEM_BUILD_TESTS "Build WindowSystem automated tests" ${BUILD_TESTING})
option(WINDOW_SYSTEM_BUILD_BENCHMARKS "Build WindowSystem scale benchmarks" OFF)

find_package(Qt6 6.12 REQUIRED COMPONENTS Core Gui LinguistTools)
if(WIN32)
    # The font fallback cache (src/platform/windows/font_families.cpp).
    find_package(Qt6 REQUIRED COMPONENTS GuiPrivate)
endif()

add_library(WindowSystemModel STATIC src/model/layout_model.cpp src/model/tab_ordering.cpp
    src/model/pinned_layout.cpp src/model/pinned_positions.cpp src/model/hierarchy_conversion.cpp)
add_library(WindowSystem::Model ALIAS WindowSystemModel)
set_target_properties(WindowSystemModel PROPERTIES EXPORT_NAME Model)
target_compile_features(WindowSystemModel PUBLIC cxx_std_20)
target_include_directories(WindowSystemModel PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(WindowSystemModel PUBLIC Qt6::Core)

# Presentation state and layout, apart from how they are drawn. This
# target has no widget, scene graph or platform-window dependency.
add_library(WindowSystemPresentation STATIC
    src/docking/tab_layout.cpp src/docking/tab_wheel_controller.cpp
    src/docking/tab_drag_geometry.cpp src/style/frame_motion.cpp src/style/scroll_motion_state.cpp
    src/chrome/strip_layout.cpp
    src/chrome/strip_layout_state.cpp
    src/panes/split_tree_layout.cpp)
set_target_properties(WindowSystemPresentation PROPERTIES EXPORT_NAME Presentation)
target_compile_features(WindowSystemPresentation PUBLIC cxx_std_20)
target_include_directories(WindowSystemPresentation PRIVATE src include)
target_link_libraries(WindowSystemPresentation PRIVATE Qt6::Core)

# GUI values and bounded surface resources the Quick items draw from.
add_library(WindowSystemSurfaces STATIC
    src/style/elevation.cpp src/style/rounded_path.cpp src/docking/surface_geometry.cpp
    src/style/tab_visual_style.cpp src/style/tab_outline.cpp src/style/edge_tab_label.cpp
    src/style/theme_resources.cpp src/style/tab_departure.cpp
    src/style/tab_appearance_values.cpp
    src/docking/tab_incoming_state.cpp src/docking/tab_label_store.cpp
    src/docking/tab_strip_arrangement.cpp src/docking/tab_group_geometry.cpp
    src/docking/tab_group_surface.cpp src/docking/tab_group_controller.cpp
    src/docking/tab_strip_controller.cpp src/docking/tab_strip_controller_layout.cpp
    src/docking/tab_strip_controller_input.cpp src/docking/tab_strip_controller_motion.cpp
    src/docking/tab_strip_frame.cpp src/docking/tab_foreground_frame.cpp src/docking/drop_target.cpp)
set_target_properties(WindowSystemSurfaces PROPERTIES EXPORT_NAME Surfaces)
target_compile_features(WindowSystemSurfaces PUBLIC cxx_std_20)
target_include_directories(WindowSystemSurfaces PRIVATE src include)
target_link_libraries(WindowSystemSurfaces PUBLIC Qt6::Gui PRIVATE WindowSystem::Model WindowSystemPresentation)

add_library(WindowSystemPlatform STATIC
    src/input_method_scopes.cpp src/platform/input_method_state.cpp src/platform/window_order.cpp
    src/platform/popup_frame.cpp src/platform/keyboard_cues.cpp)
set_target_properties(WindowSystemPlatform PROPERTIES EXPORT_NAME Platform)
target_compile_features(WindowSystemPlatform PUBLIC cxx_std_20)
target_include_directories(WindowSystemPlatform PRIVATE src include)
target_link_libraries(WindowSystemPlatform PUBLIC Qt6::Gui PRIVATE WindowSystem::Model)
if(WIN32)
    target_sources(WindowSystemPlatform PRIVATE src/platform/windows/window_frame.cpp src/platform/windows/window_menu.cpp)
    target_link_libraries(WindowSystemPlatform PRIVATE dwmapi user32 imm32 ole32 uuid Qt6::GuiPrivate)
endif()

# The manager, commands, settings and toolbar descriptions, layout saving,
# themes and localization: everything that does not depend on a presentation.
add_library(WindowSystemCore STATIC
    src/localization/localization.cpp
    src/window_manager.cpp
    src/view_state.cpp
    src/navigation/workspace_navigation.cpp
    src/layout_persistence.cpp
    src/custom_chrome.cpp
    src/commands/command_registry.cpp
    src/commands/context_keys.cpp
    src/commands/when_expression.cpp
    src/commands/menu_definition.cpp
    src/commands/menu_description.cpp
    src/commands/panel_rows.cpp
    src/commands/dialogs.cpp
    src/settings/settings_registry.cpp
    src/settings/setting_description.cpp
    src/settings/setting_view_description.cpp
    src/settings/setting_tab_description.cpp
    src/settings/shortcut_edit.cpp
    src/chrome/toolbar_description.cpp
    src/commands/tab_group_commands.cpp
    src/commands/tab_folder_commands.cpp
    src/tab_group_api.cpp
    src/tab_folder_api.cpp
    src/hierarchy_api.cpp
    src/commands/hierarchy_commands.cpp
    src/commands/window_commands.cpp
    src/commands/interface_appearance_commands.cpp
    src/commands/tab_presentation_commands.cpp
    src/commands/toolbar_move_command.cpp
    src/commands/peek_size_command.cpp
    src/commands/command_dialogs.cpp
    src/style/theme.cpp
    src/style/interface_appearance.cpp
    src/style/tab_appearance.cpp
    include/window_system/window_manager.hpp
    include/window_system/pane_activity.hpp
    include/window_system/localization.hpp
    include/window_system/interface_appearance.hpp
    include/window_system/settings_registry.hpp
    include/window_system/floating_panel.hpp)
add_library(WindowSystem::Core ALIAS WindowSystemCore)
set_target_properties(WindowSystemCore PROPERTIES EXPORT_NAME Core AUTOMOC ON)
target_compile_features(WindowSystemCore PUBLIC cxx_std_20)
target_include_directories(WindowSystemCore PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(WindowSystemCore PUBLIC WindowSystem::Model Qt6::Gui PRIVATE WindowSystemPresentation WindowSystemSurfaces WindowSystemPlatform)

find_package(Qt6 6.12 REQUIRED GLOBAL COMPONENTS Quick QuickControls2 QuickShapes ShaderTools)
include(tests/desktop_test.cmake)
# Its controls. A build with Muxora has them already.
if(NOT TARGET GlassUi::GlassUi)
    set(GLASS_UI_BUILD_TESTS OFF)
    set(GLASS_UI_BUILD_GALLERY OFF)
    add_subdirectory(../glass-ui glass-ui)
endif()
# The Qt Quick presentation of the manager.
add_library(WindowSystemQuick STATIC
    src/quick/path_geometry.cpp src/quick/path_item.cpp
    src/quick/body_shadow_item.cpp src/quick/anchor_shadow_item.cpp
    src/quick/group_surface_item.cpp src/quick/tab_label_text_item.cpp
    src/quick/tab_icon_item.cpp src/quick/tab_label_item.cpp
    src/quick/tab_folder_item.cpp src/quick/overlay_band_item.cpp
    src/quick/tab_strip_item.cpp src/quick/tab_carrier_item.cpp src/quick/tab_foreground_item.cpp
    src/quick/masked_item.cpp src/quick/qml_scene_component.cpp
    src/quick/path_stroke_item.cpp src/quick/split_tree_item.cpp src/quick/content_host.cpp src/quick/content_bars.cpp
    src/quick/tab_bar_item.cpp src/quick/button_item.cpp src/quick/group_item.cpp
    src/quick/popup_menu.cpp src/quick/popup_menu.hpp
    src/quick/menu_bar_overflow.cpp src/quick/menu_bar_overflow.hpp
    src/quick/command_strip_item.cpp src/quick/command_strip_host_item.cpp
    src/quick/window_drag_area_item.cpp
    src/quick/text_edit_menu.cpp
    src/quick/tool_tip.cpp
    src/quick/status_bar_item.cpp src/quick/text_bar_item.cpp
    src/quick/command_panel.cpp
      src/quick/settings_page_model.cpp src/quick/shortcuts_page_model.cpp src/quick/settings_style.cpp src/quick/key_sequence_capture.cpp
      src/quick/accessibility.cpp src/quick/tab_accessibility.cpp
    src/quick/dialog_window.cpp
    src/quick/rail_button_item.cpp src/quick/rail_item.cpp src/quick/picture_item.cpp src/quick/card_corners_item.cpp
    src/quick/tab_content_item.cpp src/quick/peek_item.cpp src/quick/window_chrome_item.cpp src/quick/dock_guide_item.cpp src/quick/tab_drag.cpp src/quick/dock_surface_item.cpp src/quick/quick_workspace.cpp
    include/window_system/quick_workspace.hpp)
add_library(WindowSystem::Quick ALIAS WindowSystemQuick)
set_target_properties(WindowSystemQuick PROPERTIES EXPORT_NAME Quick AUTOMOC ON)
target_compile_features(WindowSystemQuick PUBLIC cxx_std_20)
# Its public header is in Core's include directory.
target_include_directories(WindowSystemQuick PRIVATE src src/quick)
foreach(menu_file IN ITEMS PopupMenuNode PopupMenuRow PopupMenuSeparator ApplicationMenuBar HoverToolTip CommandPanelView
        SettingsPageView SettingRow SettingCheckBox SettingComboBox SettingSpinBox SettingTextField SettingSlider
        SettingKeySequenceField SettingButton SettingTextArea SettingTable DialogView DialogField DialogForm DialogShade ShortcutsPageView AccessibleMetadata)
    set_source_files_properties(src/quick/${menu_file}.qml PROPERTIES QT_RESOURCE_ALIAS ${menu_file}.qml)
endforeach()
# The QML files are compiled into the library's resources; the object
# libraries holding them install with it (OUTPUT_TARGETS).
qt_add_qml_module(WindowSystemQuick URI WindowSystem.Internal VERSION 1.0 NO_PLUGIN
    OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/WindowSystem/Internal"
    RESOURCE_PREFIX /qt/qml
    OUTPUT_TARGETS window_system_quick_objects
    QML_FILES src/quick/PopupMenuNode.qml src/quick/PopupMenuRow.qml src/quick/PopupMenuSeparator.qml src/quick/ApplicationMenuBar.qml
        src/quick/HoverToolTip.qml src/quick/CommandPanelView.qml
        src/quick/SettingsPageView.qml src/quick/SettingRow.qml src/quick/SettingCheckBox.qml src/quick/SettingComboBox.qml
        src/quick/SettingSpinBox.qml src/quick/SettingTextField.qml src/quick/SettingSlider.qml
        src/quick/SettingKeySequenceField.qml src/quick/SettingButton.qml src/quick/SettingTextArea.qml src/quick/SettingTable.qml
        src/quick/DialogView.qml src/quick/DialogField.qml src/quick/DialogForm.qml src/quick/DialogShade.qml src/quick/ShortcutsPageView.qml src/quick/AccessibleMetadata.qml)
target_link_libraries(WindowSystemQuick PUBLIC Qt6::Quick WindowSystem::Core PRIVATE GlassUi::GlassUi Qt6::QuickControls2 WindowSystemPresentation WindowSystemSurfaces WindowSystemPlatform)
qt_add_resources(window_system_masks src/quick/window_system_masks.qrc)
target_sources(WindowSystemQuick PRIVATE ${window_system_masks})
qt_add_shaders(WindowSystemQuick window_system_mask_shaders
    PREFIX /window-system/shaders BASE src/quick FILES src/quick/alpha_mask.frag
    OUTPUT_TARGETS window_system_shader_objects)

# Keep editable Qt Linguist sources in version control; compiled catalogs are
# generated and embedded for SDK-independent deployment and module consumers.
set(window_system_translation_sources
    translations/window_system_en.ts translations/window_system_zh_CN.ts)
qt_add_lrelease(TS_FILES ${window_system_translation_sources}
    QM_FILES_OUTPUT_VARIABLE window_system_translation_files
    LRELEASE_TARGET window_system_lrelease OPTIONS -nounfinished)
get_target_property(window_system_qtpaths Qt6::qtpaths IMPORTED_LOCATION)
execute_process(COMMAND "${window_system_qtpaths}" --query QT_INSTALL_TRANSLATIONS
    OUTPUT_VARIABLE window_system_qt_translations_dir OUTPUT_STRIP_TRAILING_WHITESPACE
    RESULT_VARIABLE window_system_qtpaths_result)
if(NOT window_system_qtpaths_result EQUAL 0)
    message(FATAL_ERROR "Could not locate the installed Qt translations using qtpaths")
endif()
find_file(window_system_qt_zh_catalog qtbase_zh_CN.qm
    PATHS "${window_system_qt_translations_dir}" NO_DEFAULT_PATH REQUIRED)
# The source-file resource form puts rcc output directly into this static
# archive. Installed consumers need no separate object/resource export targets.
set(window_system_catalog_qrc_entries "")
foreach(catalog IN LISTS window_system_translation_files)
    get_filename_component(catalog_name "${catalog}" NAME)
    string(REPLACE "&" "&amp;" catalog_qrc_path "${catalog}")
    string(REPLACE "<" "&lt;" catalog_qrc_path "${catalog_qrc_path}")
    string(APPEND window_system_catalog_qrc_entries "        <file alias=\"${catalog_name}\">${catalog_qrc_path}</file>\n")
endforeach()
string(REPLACE "&" "&amp;" window_system_qt_zh_catalog_qrc_path "${window_system_qt_zh_catalog}")
string(REPLACE "<" "&lt;" window_system_qt_zh_catalog_qrc_path "${window_system_qt_zh_catalog_qrc_path}")
configure_file(cmake/window_system_translations.qrc.in
    "${CMAKE_CURRENT_BINARY_DIR}/window_system_translations.qrc" @ONLY)
qt_add_resources(window_system_translation_resource
    "${CMAKE_CURRENT_BINARY_DIR}/window_system_translations.qrc")
target_sources(WindowSystemCore PRIVATE ${window_system_translation_resource})
add_dependencies(WindowSystemCore window_system_lrelease)
set(QT_I18N_SOURCE_LANGUAGE en)
# Extract public defaults, model errors, and the Lua adapter's diagnostics as
# well as interface text. LuaRuntime keeps its own catalog.
file(GLOB_RECURSE window_system_i18n_sources CONFIGURE_DEPENDS
    "include/*.hpp" "src/*.hpp" "src/*.cpp" "src/*.qml"
    "../window-system-lua/include/*.hpp" "../window-system-lua/src/*.hpp" "../window-system-lua/src/*.cpp")
qt_add_lupdate(SOURCE_TARGETS WindowSystemCore WindowSystemModel
    SOURCES ${window_system_i18n_sources}
    TS_FILES ${window_system_translation_sources}
    LUPDATE_TARGET window_system_lupdate OPTIONS -no-obsolete -locations none -source-language en)
if(WIN32)
    target_sources(WindowSystemCore PRIVATE src/platform/windows/font_families.cpp)
    target_link_libraries(WindowSystemCore PRIVATE dwmapi user32 imm32 ole32 uuid dwrite Qt6::GuiPrivate)
endif()
set(window_system_compile_targets WindowSystemModel WindowSystemPresentation WindowSystemSurfaces WindowSystemPlatform WindowSystemCore
    WindowSystemQuick)
foreach(target IN LISTS window_system_compile_targets)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endforeach()

if(WIN32 AND (WINDOW_SYSTEM_BUILD_TESTS OR WINDOW_SYSTEM_BUILD_BENCHMARKS))
    add_subdirectory(tests/test_desktop)
endif()
if(WINDOW_SYSTEM_BUILD_TESTS)
    enable_testing()
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_subdirectory(tests)
endif()
# Benchmarks build in their own directory (tools/bench.ps1) and add no tests.
if(WINDOW_SYSTEM_BUILD_BENCHMARKS)
    add_subdirectory(benchmarks)
endif()

install(TARGETS WindowSystemModel WindowSystemPresentation WindowSystemSurfaces WindowSystemPlatform WindowSystemCore
        WindowSystemQuick ${window_system_quick_objects} ${window_system_shader_objects} EXPORT WindowSystemTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    OBJECTS DESTINATION ${CMAKE_INSTALL_LIBDIR}/objects
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/window_system DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT WindowSystemTargets FILE WindowSystemTargets.cmake
    NAMESPACE WindowSystem:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/WindowSystem)
configure_package_config_file(cmake/WindowSystemConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/WindowSystemConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/WindowSystem)
write_basic_package_version_file(${CMAKE_CURRENT_BINARY_DIR}/WindowSystemConfigVersion.cmake
    VERSION ${PROJECT_VERSION} COMPATIBILITY SameMajorVersion)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/WindowSystemConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/WindowSystemConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/WindowSystem)
