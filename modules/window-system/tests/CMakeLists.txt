# In every test program, also those of the other modules.
add_library(WindowSystemTestEnvironment INTERFACE)
target_sources(WindowSystemTestEnvironment INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/test_environment.cpp")
target_include_directories(WindowSystemTestEnvironment INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}")
find_package(Qt6 REQUIRED COMPONENTS CorePrivate GuiPrivate)
target_include_directories(WindowSystemTestEnvironment SYSTEM INTERFACE
    $<TARGET_PROPERTY:Qt6::CorePrivate,INTERFACE_INCLUDE_DIRECTORIES>
    $<TARGET_PROPERTY:Qt6::GuiPrivate,INTERFACE_INCLUDE_DIRECTORIES>)

# A program for each layer that runs one of its suites at a time, so that a
# change in the library links three of them and not a hundred.
foreach(runner IN ITEMS model widget desktop)
    qt_add_executable(window-system-${runner}-tests support/test_runner_main.cpp)
    target_compile_features(window-system-${runner}-tests PRIVATE cxx_std_20)
    target_include_directories(window-system-${runner}-tests PRIVATE . ../src ../include)
    target_link_libraries(window-system-${runner}-tests PRIVATE Qt6::Gui Qt6::Test WindowSystemTestEnvironment)
    set_target_properties(window-system-${runner}-tests PROPERTIES AUTOMOC ON)
endforeach()

# <suite>_test.cpp, with its label from docs/testing.md. LINK defaults to
# WindowSystem::Core; SOURCES adds sources compiled into the program; SCALE is
# the one its windows have.
function(window_system_add_suite suite label)
    cmake_parse_arguments(PARSE_ARGV 2 arg "" "SCALE" "LINK;SOURCES")
    if(NOT arg_LINK)
        set(arg_LINK WindowSystem::Core)
    endif()
    set(target window-system-${label}-tests)
    if(label MATCHES "^(render|input)$")
        set(target window-system-desktop-tests)
    endif()
    string(REPLACE "-" "_" source_name ${suite})
    target_sources(${target} PRIVATE ${source_name}_test.cpp ${arg_SOURCES})
    target_link_libraries(${target} PRIVATE ${arg_LINK})
    set(arguments --suite ${suite} -o ${CMAKE_CURRENT_BINARY_DIR}/${suite}-results.txt,txt)
    if(target STREQUAL "window-system-desktop-tests")
        window_system_add_desktop_test(window-system.${suite} ${target} ${label} SCALE "${arg_SCALE}" ${arguments})
    else()
        add_test(NAME window-system.${suite} COMMAND ${target} ${arguments})
        set_tests_properties(window-system.${suite} PROPERTIES LABELS ${label})
    endif()
endfunction()

foreach(suite IN ITEMS frame-motion tab-position-motion label-presence tab-label-geometry tab-reorder
        tab-pointer-controller tab-hover-controller tab-keyboard-controller tab-wheel-controller tab-drag-geometry)
    window_system_add_suite(${suite} model LINK WindowSystemPresentation)
endforeach()
foreach(suite IN ITEMS layout-model tab-ordering-model tab-folder-model movement-model tab-viewport-reflow)
    window_system_add_suite(${suite} model LINK WindowSystem::Model)
endforeach()
window_system_add_suite(toolbar-layout model LINK WindowSystemPresentation)
window_system_add_suite(dock-guides-geometry model LINK WindowSystem::Model)
window_system_add_suite(quick-path model LINK WindowSystemSurfaces
    SOURCES ../src/quick/path_geometry.cpp)
# The surface geometry, renderer and shared raster resources link only to
# Qt Gui, just as the Quick adapter prepares GUI-thread resources.
foreach(suite IN ITEMS surface-elevation tab-carrier-presentation tab-label-store tab-strip-arrangement)
    window_system_add_suite(${suite} widget LINK WindowSystemSurfaces)
endforeach()

foreach(suite IN ITEMS quick-tab-bar-input quick-strip-resources quick-rail quick-tab-bars quick-tab-viewport
        quick-sticky-tabs quick-tab-strip quick-strip-drag quick-drag-presentation quick-drag-drops
        quick-workspace quick-workspace-content quick-workspace-lifecycle quick-toolbar
        quick-settings quick-dialogs quick-accessibility quick-menu-bar quick-group)
    window_system_add_suite(${suite} desktop LINK WindowSystemQuick)
endforeach()
# These read back what was drawn.
foreach(suite IN ITEMS quick-text-resources quick-label-resources quick-carrier-resources quick-foreground-resources
        quick-rendering quick-workspace-drag quick-popup-menu)
    window_system_add_suite(${suite} render LINK WindowSystemQuick)
endforeach()
window_system_add_suite(visibility-profile widget)
window_system_add_suite(view-state widget)
window_system_add_suite(peek-size desktop LINK WindowSystemQuick)
window_system_add_suite(view-commands desktop LINK WindowSystemQuick)
window_system_add_suite(menu-structure desktop LINK WindowSystemQuick)
window_system_add_suite(focus-mode desktop LINK WindowSystemQuick)
window_system_add_suite(floating-panel desktop LINK WindowSystemQuick)
window_system_add_suite(pane-bar-policy desktop LINK WindowSystemQuick)
window_system_add_suite(pane-minimum desktop LINK WindowSystemQuick)
window_system_add_suite(shortcut-list model)
window_system_add_suite(shortcut-settings desktop LINK WindowSystemQuick)
window_system_add_suite(shortcut-dispatch desktop LINK WindowSystemQuick)
window_system_add_suite(tab-group widget)
window_system_add_suite(closing widget)
window_system_add_suite(pane-activity desktop LINK WindowSystemQuick)
window_system_add_suite(commands widget)
window_system_add_suite(hierarchy-conversion widget)
window_system_add_suite(movement desktop LINK WindowSystemQuick)
window_system_add_suite(extension-api desktop LINK WindowSystemQuick)
window_system_add_suite(sidebar-menu desktop LINK WindowSystemQuick)
window_system_add_suite(localization widget LINK WindowSystemQuick)
window_system_add_suite(interface-appearance widget LINK WindowSystemQuick)
window_system_add_suite(setting-descriptions widget)
window_system_add_suite(settings-registry widget)
window_system_add_suite(drop-target model)
window_system_add_suite(popup-menu-position model LINK Qt6::Core
    SOURCES ../src/quick/popup_menu_position.cpp)
window_system_add_suite(window-normalization model LINK Qt6::Gui)
window_system_add_suite(color-registry model)
window_system_add_suite(when-expression model)
window_system_add_suite(context-keys desktop LINK WindowSystemQuick)
window_system_add_suite(directional-navigation widget)
window_system_add_suite(sidebar-presentation desktop LINK WindowSystemQuick)
window_system_add_suite(chrome-interaction desktop LINK WindowSystemQuick)
window_system_add_suite(toolbar-policy desktop LINK WindowSystemQuick)
window_system_add_suite(toolbar-reset desktop LINK WindowSystemQuick)
# The last screen pixels lie between two logical ones only at such a scale.
window_system_add_suite(caption-strip desktop SCALE 1.5 LINK WindowSystemQuick)
window_system_add_suite(custom-chrome desktop LINK WindowSystemQuick)
window_system_add_suite(multirow-toolbar desktop LINK WindowSystemQuick)
window_system_add_suite(status-bar desktop LINK WindowSystemQuick)
window_system_add_suite(tab-creation widget)
window_system_add_suite(toolbar-profile desktop LINK WindowSystemQuick)
window_system_add_suite(window-placement desktop LINK WindowSystemQuick)
window_system_add_suite(quick-content-host desktop LINK WindowSystemQuick WindowSystemPlatform WindowSystem::Model)
window_system_add_suite(quick-split-tree desktop LINK WindowSystemQuick WindowSystem::Model)
if(WIN32)
    window_system_add_suite(font-fallback widget LINK WindowSystem::Core Qt6::GuiPrivate)
    window_system_add_suite(quick-native-frame desktop LINK WindowSystemQuick WindowSystemPlatform user32)
    window_system_add_suite(native-pointer input LINK WindowSystemQuick user32)
    window_system_add_suite(native-frame render LINK WindowSystemQuick WindowSystemPlatform user32 dwmapi)
endif()

qt_add_executable(window-system-overlay-fixture fixtures/clickthrough-overlay/main.cpp)
target_link_libraries(window-system-overlay-fixture PRIVATE Qt6::Gui)
target_compile_features(window-system-overlay-fixture PRIVATE cxx_std_20)
if(WIN32)
    target_link_libraries(window-system-overlay-fixture PRIVATE user32)
endif()
add_dependencies(window-system-desktop-tests window-system-overlay-fixture)

# Layers follow docs/testing.md. These suites create no visible window.
set(window_system_model_suites pinned-layout pinned-positions tab-layout)
set(window_system_widget_suites menu-descriptions sticky-tab-strip tab-strip-motion mixed-tab-rows tab-appearance edge-tab-label input-method-scope
    tab-label-presentation tab-presentation-source external-presentation)

foreach(label model widget)
    foreach(suite IN LISTS window_system_${label}_suites)
        window_system_add_suite(${suite} ${label})
    endforeach()
endforeach()
window_system_add_suite(input-method-native desktop LINK WindowSystemQuick)
if(WIN32)
    target_link_libraries(window-system-desktop-tests PRIVATE user32 dwmapi imm32 ole32 uuid)
    window_system_add_suite(shortcut-priority desktop LINK WindowSystemPlatform)
endif()

# Benchmark statistics only exist when the opt-in benchmark build is enabled.
if(WINDOW_SYSTEM_BUILD_BENCHMARKS)
    window_system_add_suite(benchmark-support model LINK Qt6::Gui $<$<PLATFORM_ID:Windows>:psapi>
        SOURCES ../benchmarks/benchmark_support.cpp)
    target_include_directories(window-system-model-tests PRIVATE ../benchmarks)
endif()

# MSVC reads sources in the system code page unless told otherwise; these
# sources are UTF-8 (Chinese interface text and test data).
if(MSVC)
    get_property(_utf8_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(_utf8_target IN LISTS _utf8_targets)
        get_target_property(_utf8_type ${_utf8_target} TYPE)
        if(_utf8_type MATCHES "^(EXECUTABLE|STATIC_LIBRARY|SHARED_LIBRARY|MODULE_LIBRARY|OBJECT_LIBRARY)$")
            target_compile_options(${_utf8_target} PRIVATE /utf-8)
        endif()
    endforeach()
endif()
