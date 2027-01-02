cmake_minimum_required(VERSION 3.25)
project(GlassUi VERSION 0.1.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
if(PROJECT_IS_TOP_LEVEL)
    include(CTest)
endif()
option(GLASS_UI_BUILD_TESTS "Build glass UI automated tests" ${BUILD_TESTING})
option(GLASS_UI_BUILD_GALLERY "Build the program that shows every material and control" ${GLASS_UI_BUILD_TESTS})
find_package(Qt6 6.12 REQUIRED COMPONENTS LinguistTools Quick QuickTemplates2 ShaderTools)
# QRhi, to blur the background. Qt calls it private because it may change with
# every version, which this project builds against anyway.
set(QT_NO_PRIVATE_MODULE_WARNING ON)
find_package(Qt6 REQUIRED COMPONENTS GuiPrivate QmlModelsPrivate QuickPrivate QuickTemplates2Private)

add_library(GlassUi STATIC
    include/glass_ui/context_menu.hpp
    include/glass_ui/glass_ui.hpp
    include/glass_ui/list_model.hpp
    include/glass_ui/table_columns.hpp
    include/glass_ui/wheel_motion.hpp
    src/glass_ui.cpp)
add_library(GlassUi::GlassUi ALIAS GlassUi)
set_target_properties(GlassUi PROPERTIES AUTOMOC ON)
target_compile_features(GlassUi PUBLIC cxx_std_20)
target_include_directories(GlassUi PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/items" "${CMAKE_CURRENT_SOURCE_DIR}/src/material" "${CMAKE_CURRENT_SOURCE_DIR}/src/platform")
target_link_libraries(GlassUi PUBLIC Qt6::Quick PRIVATE Qt6::GuiPrivate Qt6::QmlModelsPrivate Qt6::QuickPrivate Qt6::QuickTemplates2Private)

set(controls
    src/controls/Alert.qml
    src/controls/AlertBody.qml
    src/controls/BusyIndicator.qml
    src/controls/Button.qml
    src/controls/ButtonFace.qml
    src/controls/Card.qml
    src/controls/CardRow.qml
    src/controls/Caret.qml
    src/controls/CheckBox.qml
    src/controls/ChoiceField.qml
    src/controls/ColorDots.qml
    src/controls/ColorPanel.qml
    src/controls/ComboBox.qml
    src/controls/CountMark.qml
    src/controls/Disclosure.qml
    src/controls/DisclosureMark.qml
    src/controls/DropLevel.qml
    src/controls/DropContent.qml
    src/controls/DropMenu.qml
    src/controls/DropMenuItem.qml
    src/controls/DropRows.qml
    src/controls/DropSubmenu.qml
    src/controls/DropTiles.qml
    src/controls/EmptyNote.qml
    src/controls/FieldFrame.qml
    src/controls/FocusRing.qml
    src/controls/FolderFace.qml
    src/controls/GlassBackdrop.qml
    src/controls/GlassPanel.qml
    src/controls/Arrival.qml
    src/controls/GlassTheme.qml
    src/controls/IconButton.qml
    src/controls/ItemDelegate.qml
    src/controls/ItemGrid.qml
    src/controls/ItemGridCell.qml
    src/controls/Label.qml
    src/controls/LensKnob.qml
    src/controls/Mark.qml
    src/controls/Menu.qml
    src/controls/MenuBase.qml
    src/controls/MenuFade.qml
    src/controls/MenuItem.qml
    src/controls/MenuList.qml
    src/controls/MenuPointer.qml
    src/controls/MenuRow.qml
    src/controls/MenuSeparator.qml
    src/controls/MenuTitle.qml
    src/controls/NameField.qml
    src/controls/NumberField.qml
    src/controls/PaleWindow.qml
    src/controls/Page.qml
    src/controls/Popover.qml
    src/controls/PressHold.qml
    src/controls/ProgressBar.qml
    src/controls/RadioButton.qml
    src/controls/ScrollBar.qml
    src/controls/ScrollEdge.qml
    src/controls/SearchField.qml
    src/controls/SegmentedControl.qml
    src/controls/SelectionBand.qml
    src/controls/Sheet.qml
    src/controls/SheetPanel.qml
    src/controls/Slider.qml
    src/controls/SnugTab.qml
    src/controls/SpinBox.qml
    src/controls/StatusDot.qml
    src/controls/Switch.qml
    src/controls/Symbol.qml
    src/controls/SymbolSet.qml
    src/controls/SymbolTile.qml
    src/controls/TabBar.qml
    src/controls/TabFace.qml
    src/controls/TabShell.qml
    src/controls/TabSheet.qml
    src/controls/Table.qml
    src/controls/TableCell.qml
    src/controls/TableColumn.qml
    src/controls/TextArea.qml
    src/controls/TextField.qml
    src/controls/TextMenu.qml
    src/controls/TextPointer.qml
    src/controls/Toolbar.qml
    src/controls/ToolButton.qml
    src/controls/ToolGroup.qml
    src/controls/ToolTip.qml
    src/controls/WindowBackdrop.qml
    src/controls/WindowButton.qml
    src/controls/WindowButtons.qml
    src/controls/WindowContents.qml)
set_source_files_properties(src/controls/Arrival.qml src/controls/GlassTheme.qml src/controls/SymbolSet.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
set(fonts fonts/Phosphor.ttf fonts/Phosphor-Fill.ttf fonts/Phosphor-Duotone.ttf fonts/font-logos.ttf)
foreach(file IN LISTS controls fonts)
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
        src/items/behind_window.cpp
        src/items/behind_window.hpp
        src/items/context_menu.cpp
        src/items/context_menu.hpp
        src/items/control_font.hpp
        src/items/control_value.cpp
        src/items/control_value.hpp
        src/items/glass_item.cpp
        src/items/glass_item.hpp
        src/items/lens_transform.cpp
        src/items/lens_transform.hpp
        src/items/live_layer.cpp
        src/items/live_layer.hpp
        src/items/menu_morph.cpp
        src/items/menu_morph.hpp
        src/items/menu_opener.cpp
        src/items/menu_opener.hpp
        src/items/morph.cpp
        src/items/morph.hpp
        src/items/popup_window.cpp
        src/items/popup_window.hpp
        src/items/round_rect.cpp
        src/items/round_rect.hpp
        src/items/spring_value.cpp
        src/items/spring_value.hpp
        src/items/submenu_morph.cpp
        src/items/submenu_morph.hpp
        src/items/surface.cpp
        src/items/surface.hpp
        src/items/tab_flow.cpp
        src/items/tab_flow.hpp
        src/items/tab_item.hpp
        src/items/wheel_scroll.cpp
        src/items/wheel_scroll.hpp
        src/layout/tab_layout.cpp
        src/layout/tab_layout.hpp
        src/material/color_matrix.cpp
        src/material/color_matrix.hpp
        src/material/glass_recipe.cpp
        src/material/glass_recipe.hpp
        src/motion/animation_pace.cpp
        src/motion/animation_pace.hpp
        src/motion/lens_motion.cpp
        src/motion/lens_motion.hpp
        src/motion/menu_motion.cpp
        src/motion/menu_motion.hpp
        src/motion/opening_motion.hpp
        src/motion/press_motion.cpp
        src/motion/press_motion.hpp
        src/motion/scroll_motion.cpp
        src/motion/scroll_motion.hpp
        src/motion/soft_limit.hpp
        src/motion/spring.cpp
        src/motion/spring.hpp
        src/motion/submenu_motion.cpp
        src/motion/submenu_motion.hpp
        src/motion/tab_motion.cpp
        src/motion/tab_motion.hpp
        src/motion/ticker.hpp
        src/motion/wheel_motion.cpp
        src/platform/display_state.hpp
        src/platform/screen_capture.hpp
        src/platform/window_cloak.hpp
        src/render/backdrop_texture.cpp
        src/render/backdrop_texture.hpp
        src/render/corner.hpp
        src/render/field_texture.cpp
        src/render/field_texture.hpp
        src/render/glass_material.cpp
        src/render/glass_material.hpp
        src/render/glass_node.cpp
        src/render/glass_node.hpp
        src/render/offscreen.hpp
    QML_FILES ${controls}
    RESOURCES ${fonts})
if(WIN32)
    target_sources(GlassUi PRIVATE src/platform/windows/display_state.cpp src/platform/windows/screen_capture.cpp src/platform/windows/window_cloak.cpp)
    target_link_libraries(GlassUi PRIVATE d3dcompiler dwmapi powrprof windowsapp)
endif()
qt_add_shaders(GlassUi glass_ui_shaders
    PREFIX /glass-ui/shaders BASE src/render BATCHABLE PRECOMPILE GLSL "330"
    FILES src/render/drops.frag src/render/field.frag src/render/glass.vert src/render/glass.frag src/render/round_rect.vert src/render/round_rect.frag
          src/render/scroll_edge.frag src/render/soften.vert src/render/soften.frag src/render/window_button.frag
    OUTPUT_TARGETS glass_ui_shader_objects)

# The controls have a few words of their own.
set(glass_ui_translation_sources translations/glass_ui_en.ts translations/glass_ui_zh_CN.ts)
qt_add_lrelease(TS_FILES ${glass_ui_translation_sources}
    QM_FILES_OUTPUT_VARIABLE glass_ui_translation_files
    LRELEASE_TARGET glass_ui_lrelease OPTIONS -nounfinished)
set(glass_ui_catalog_qrc_entries "")
foreach(catalog IN LISTS glass_ui_translation_files)
    get_filename_component(catalog_name "${catalog}" NAME)
    string(REPLACE "&" "&amp;" catalog_qrc_path "${catalog}")
    string(REPLACE "<" "&lt;" catalog_qrc_path "${catalog_qrc_path}")
    string(APPEND glass_ui_catalog_qrc_entries "        <file alias=\"${catalog_name}\">${catalog_qrc_path}</file>\n")
endforeach()
configure_file(cmake/glass_ui_translations.qrc.in
    "${CMAKE_CURRENT_BINARY_DIR}/glass_ui_translations.qrc" @ONLY)
qt_add_resources(glass_ui_translation_resource "${CMAKE_CURRENT_BINARY_DIR}/glass_ui_translations.qrc")
target_sources(GlassUi PRIVATE ${glass_ui_translation_resource})
add_dependencies(GlassUi glass_ui_lrelease)
set(QT_I18N_SOURCE_LANGUAGE en)
qt_add_lupdate(SOURCE_TARGETS GlassUi TS_FILES ${glass_ui_translation_sources}
    LUPDATE_TARGET glass_ui_lupdate OPTIONS -no-obsolete -locations none -source-language en)

if(MSVC)
    target_compile_options(GlassUi PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(GlassUi PRIVATE -Wall -Wextra -Wpedantic)
endif()

install(TARGETS GlassUi ${glass_ui_qml_objects} ${glass_ui_shader_objects} EXPORT GlassUiTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    OBJECTS DESTINATION ${CMAKE_INSTALL_LIBDIR}/objects)
install(DIRECTORY include/glass_ui DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT GlassUiTargets NAMESPACE GlassUi:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/GlassUi)
configure_package_config_file(cmake/GlassUiConfig.cmake.in ${CMAKE_CURRENT_BINARY_DIR}/GlassUiConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/GlassUi)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/GlassUiConfig.cmake DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/GlassUi)

if(GLASS_UI_BUILD_GALLERY)
    add_subdirectory(gallery)
endif()
if(GLASS_UI_BUILD_TESTS)
    enable_testing()
    find_package(Qt6 6.12 REQUIRED COMPONENTS Test)
    add_subdirectory(tests)
endif()
