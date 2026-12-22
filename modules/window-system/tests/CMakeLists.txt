qt_add_executable(window-system-model-test layout_model_test.cpp)
target_link_libraries(window-system-model-test PRIVATE WindowSystem::Model Qt6::Test)
set_target_properties(window-system-model-test PROPERTIES AUTOMOC ON)
add_test(NAME window-system.model COMMAND window-system-model-test
    -o ${CMAKE_CURRENT_BINARY_DIR}/model-results.txt,txt)
set_tests_properties(window-system.model PROPERTIES LABELS model)

# Registers a test executable whose windows must show, on a desktop of its own
# on Windows. The label says what it needs: "desktop" only the windows, "render"
# also what they draw, "input" the real pointer, and with it the screen, one
# such test at a time. Further arguments go to the executable.
if(WIN32)
    qt_add_executable(window-system-test-desktop test_desktop/main.cpp)
    target_link_libraries(window-system-test-desktop PRIVATE user32)
    target_link_options(window-system-test-desktop PRIVATE $<$<CXX_COMPILER_ID:GNU>:-municode>)
endif()
function(window_system_add_desktop_test name target label)
    set(command ${target})
    if(WIN32)
        set(command window-system-test-desktop $<TARGET_FILE:${target}>)
        if(label STREQUAL "input")
            list(INSERT command 1 --input)
        endif()
    endif()
    add_test(NAME ${name} COMMAND ${command} ${ARGN})
    set_tests_properties(${name} PROPERTIES LABELS ${label})
    if(label STREQUAL "desktop")
        # Every window otherwise sets up the graphics card for itself, which
        # took more than half of these suites' time and slowed the whole
        # system down when many of them ran at once.
        set_tests_properties(${name} PROPERTIES ENVIRONMENT QSG_RHI_BACKEND=null)
    endif()
    if(NOT WIN32 OR label STREQUAL "input")
        set_tests_properties(${name} PROPERTIES RESOURCE_LOCK screen)
    endif()
endfunction()

# One test executable per suite: <suite>_test.cpp, its label from
# docs/testing.md. LINK defaults to WindowSystem::Core; SOURCES adds sources
# compiled into it.
function(window_system_add_suite suite label)
    cmake_parse_arguments(PARSE_ARGV 2 arg "" "" "LINK;SOURCES")
    if(NOT arg_LINK)
        set(arg_LINK WindowSystem::Core)
    endif()
    string(REPLACE "-" "_" source_name ${suite})
    qt_add_executable(window-system-${suite}-test ${source_name}_test.cpp ${arg_SOURCES})
    target_link_libraries(window-system-${suite}-test PRIVATE ${arg_LINK} Qt6::Test)
    target_compile_features(window-system-${suite}-test PRIVATE cxx_std_20)
    target_include_directories(window-system-${suite}-test PRIVATE ../src ../include)
    set_target_properties(window-system-${suite}-test PROPERTIES AUTOMOC ON)
    set(results -o ${CMAKE_CURRENT_BINARY_DIR}/${suite}-results.txt,txt)
    if(label MATCHES "^(desktop|render|input)$")
        window_system_add_desktop_test(window-system.${suite} window-system-${suite}-test ${label} ${results})
    else()
        add_test(NAME window-system.${suite} COMMAND window-system-${suite}-test ${results})
        set_tests_properties(window-system.${suite} PROPERTIES LABELS ${label})
    endif()
endfunction()

foreach(suite IN ITEMS frame-motion tab-position-motion label-presence tab-label-geometry tab-reorder
        tab-pointer-controller tab-hover-controller tab-keyboard-controller tab-wheel-controller tab-drag-geometry)
    window_system_add_suite(${suite} model LINK WindowSystemPresentation)
endforeach()
window_system_add_suite(tab-viewport-reflow model LINK WindowSystem::Model)
window_system_add_suite(toolbar-layout model LINK WindowSystemPresentation)
window_system_add_suite(dock-guides-geometry model LINK WindowSystem::Model)
window_system_add_suite(quick-path model LINK Qt6::Gui
    SOURCES ../src/quick/path_geometry.cpp ../src/docking/surface_geometry.cpp ../src/style/rounded_path.cpp)
# The surface geometry, renderer and shared raster resources link only to
# Qt Gui, just as the Quick adapter prepares GUI-thread resources.
foreach(suite IN ITEMS surface-elevation tab-carrier-presentation tab-label-store tab-strip-arrangement)
    window_system_add_suite(${suite} widget LINK WindowSystemSurfaces)
endforeach()

foreach(suite IN ITEMS quick-tab-bar-input quick-strip-resources quick-rail quick-tab-bars quick-tab-viewport
        quick-sticky-tabs quick-tab-strip quick-strip-drag quick-drag-presentation quick-drag-drops
        quick-workspace quick-workspace-content quick-workspace-lifecycle quick-toolbar
        quick-settings quick-dialogs quick-accessibility quick-menu-bar)
    window_system_add_suite(${suite} desktop LINK WindowSystemQuick)
endforeach()
# These read back what was drawn.
foreach(suite IN ITEMS quick-text-resources quick-label-resources quick-carrier-resources quick-foreground-resources
        quick-rendering quick-group quick-workspace-drag quick-popup-menu)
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
window_system_add_suite(shortcut-settings desktop LINK WindowSystemQuick)
window_system_add_suite(shortcut-dispatch desktop LINK WindowSystemQuick)
window_system_add_suite(tab-group widget)
window_system_add_suite(closing widget)
window_system_add_suite(commands widget)
window_system_add_suite(hierarchy-conversion widget)
window_system_add_suite(movement desktop LINK WindowSystemQuick)
window_system_add_suite(extension-api desktop LINK WindowSystemQuick)
window_system_add_suite(sidebar-menu desktop LINK WindowSystemQuick)
window_system_add_suite(localization widget LINK WindowSystemQuick)
window_system_add_suite(interface-appearance widget LINK WindowSystemQuick)
window_system_add_suite(setting-descriptions widget)
window_system_add_suite(drop-target model)
window_system_add_suite(directional-navigation widget)
window_system_add_suite(sidebar-presentation desktop LINK WindowSystemQuick)
window_system_add_suite(chrome-interaction desktop LINK WindowSystemQuick)
window_system_add_suite(toolbar-policy desktop LINK WindowSystemQuick)
window_system_add_suite(toolbar-reset desktop LINK WindowSystemQuick)
window_system_add_suite(caption-strip desktop LINK WindowSystemQuick)
window_system_add_suite(multirow-toolbar desktop LINK WindowSystemQuick)
window_system_add_suite(status-bar desktop LINK WindowSystemQuick)
window_system_add_suite(tab-creation widget)
window_system_add_suite(toolbar-profile desktop LINK WindowSystemQuick)
window_system_add_suite(window-placement desktop LINK WindowSystemQuick)
window_system_add_suite(quick-content-host desktop LINK WindowSystemQuick WindowSystemPlatform WindowSystem::Model)
window_system_add_suite(quick-split-tree desktop LINK WindowSystemQuick WindowSystem::Model)
window_system_add_suite(quick-tab-presentation desktop LINK WindowSystemQuick WindowSystem::Core)
if(WIN32)
    window_system_add_suite(font-fallback widget LINK WindowSystem::Core Qt6::GuiPrivate)
    window_system_add_suite(quick-native-frame desktop LINK WindowSystemQuick WindowSystemPlatform user32)
    window_system_add_suite(native-pointer input LINK WindowSystemQuick user32)
    window_system_add_suite(native-frame render LINK WindowSystemQuick WindowSystemPlatform user32 dwmapi)
    target_link_libraries(window-system-caption-strip-test PRIVATE user32 dwmapi)
endif()

qt_add_executable(window-system-overlay-fixture fixtures/clickthrough-overlay/main.cpp)
target_link_libraries(window-system-overlay-fixture PRIVATE Qt6::Gui)
target_compile_features(window-system-overlay-fixture PRIVATE cxx_std_20)
if(WIN32)
    target_link_libraries(window-system-overlay-fixture PRIVATE user32)
endif()
add_dependencies(window-system-quick-drag-drops-test window-system-overlay-fixture)

qt_add_executable(window-system-custom-chrome-test custom_chrome_test.cpp)
target_link_libraries(window-system-custom-chrome-test PRIVATE WindowSystemQuick Qt6::Test)
target_include_directories(window-system-custom-chrome-test PRIVATE ../src)
set_target_properties(window-system-custom-chrome-test PROPERTIES AUTOMOC ON)
window_system_add_desktop_test(window-system.custom-chrome window-system-custom-chrome-test desktop
    -o ${CMAKE_CURRENT_BINARY_DIR}/custom-chrome-results.txt,txt)

# Layers follow docs/testing.md. These suites create no visible window.
set(window_system_model_suites pinned-layout pinned-positions tab-layout)
set(window_system_widget_suites mixed-tab-rows tab-appearance edge-tab-label input-method-scope
    tab-label-presentation tab-presentation-source external-presentation)

foreach(label model widget)
    foreach(suite IN LISTS window_system_${label}_suites)
        window_system_add_suite(${suite} ${label})
    endforeach()
endforeach()
window_system_add_suite(input-method-native desktop LINK WindowSystemQuick)
# Screen-edge pixels at a second, fractional scale: QT_SCALE_FACTOR=0.75 turns
# a 200 % monitor into 1.5 (the last physical column maps to x.33 instead of
# x.5), as on a 150 % laptop panel.
window_system_add_desktop_test(window-system.caption-strip-scaled window-system-caption-strip-test desktop
    expandedCloseReachesEveryScreenCorner maximizedControlsOwnTheTopEdge
    -o ${CMAKE_CURRENT_BINARY_DIR}/caption-strip-scaled-results.txt,txt)
set_property(TEST window-system.caption-strip-scaled APPEND PROPERTY ENVIRONMENT QT_SCALE_FACTOR=0.75)
qt_add_executable(window-system-tab-ordering-model-test tab_ordering_model_test.cpp)
target_link_libraries(window-system-tab-ordering-model-test PRIVATE WindowSystem::Model Qt6::Test)
set_target_properties(window-system-tab-ordering-model-test PROPERTIES AUTOMOC ON)
add_test(NAME window-system.tab-ordering-model COMMAND window-system-tab-ordering-model-test
    -o ${CMAKE_CURRENT_BINARY_DIR}/tab-ordering-model-results.txt,txt)
set_tests_properties(window-system.tab-ordering-model PROPERTIES LABELS model)

qt_add_executable(window-system-tab-folder-model-test tab_folder_model_test.cpp)
target_link_libraries(window-system-tab-folder-model-test PRIVATE WindowSystem::Model Qt6::Test)
set_target_properties(window-system-tab-folder-model-test PROPERTIES AUTOMOC ON)
add_test(NAME window-system.tab-folder-model COMMAND window-system-tab-folder-model-test
    -o ${CMAKE_CURRENT_BINARY_DIR}/tab-folder-model-results.txt,txt)
set_tests_properties(window-system.tab-folder-model PROPERTIES LABELS model)

qt_add_executable(window-system-movement-model-test movement_model_test.cpp)
target_link_libraries(window-system-movement-model-test PRIVATE WindowSystem::Model Qt6::Test)
set_target_properties(window-system-movement-model-test PROPERTIES AUTOMOC ON)
add_test(NAME window-system.movement-model COMMAND window-system-movement-model-test
    -o ${CMAKE_CURRENT_BINARY_DIR}/movement-model-results.txt,txt)
set_tests_properties(window-system.movement-model PROPERTIES LABELS model)

if(WIN32)
    target_link_libraries(window-system-input-method-native-test PRIVATE user32 imm32 ole32 uuid)
endif()

# Benchmark statistics only exist when the opt-in benchmark build is enabled.
if(WINDOW_SYSTEM_BUILD_BENCHMARKS)
    qt_add_executable(window-system-benchmark-support-test benchmark_support_test.cpp
        ../benchmarks/benchmark_support.cpp)
    target_link_libraries(window-system-benchmark-support-test PRIVATE Qt6::Gui Qt6::Test)
    target_include_directories(window-system-benchmark-support-test PRIVATE ../benchmarks)
    target_compile_features(window-system-benchmark-support-test PRIVATE cxx_std_20)
    set_target_properties(window-system-benchmark-support-test PROPERTIES AUTOMOC ON)
    if(WIN32)
        target_link_libraries(window-system-benchmark-support-test PRIVATE psapi)
    endif()
    add_test(NAME window-system.benchmark-support COMMAND window-system-benchmark-support-test
        -o ${CMAKE_CURRENT_BINARY_DIR}/benchmark-support-results.txt,txt)
    set_tests_properties(window-system.benchmark-support PROPERTIES LABELS model)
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
