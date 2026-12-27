function(glass_ui_add_test suite)
    string(REPLACE "-" "_" source ${suite})
    qt_add_executable(glass-ui-${suite}-test ${source}_test.cpp)
    target_link_libraries(glass-ui-${suite}-test PRIVATE GlassUi::GlassUi Qt6::Test
        $<TARGET_NAME_IF_EXISTS:WindowSystemTestEnvironment>)
    target_include_directories(glass-ui-${suite}-test PRIVATE ../src)
    target_compile_features(glass-ui-${suite}-test PRIVATE cxx_std_20)
    set_target_properties(glass-ui-${suite}-test PROPERTIES AUTOMOC ON)
    if(MSVC)
        target_compile_options(glass-ui-${suite}-test PRIVATE /W4 /permissive- /utf-8)
    endif()
endfunction()

glass_ui_add_test(motion)
add_test(NAME glass-ui.motion COMMAND glass-ui-motion-test -o ${CMAKE_CURRENT_BINARY_DIR}/motion-results.txt,txt)
set_tests_properties(glass-ui.motion PROPERTIES LABELS model)

glass_ui_add_test(tab-layout)
add_test(NAME glass-ui.tab-layout COMMAND glass-ui-tab-layout-test -o ${CMAKE_CURRENT_BINARY_DIR}/tab-layout-results.txt,txt)
set_tests_properties(glass-ui.tab-layout PROPERTIES LABELS model)

glass_ui_add_test(list-model)
add_test(NAME glass-ui.list-model COMMAND glass-ui-list-model-test -o ${CMAKE_CURRENT_BINARY_DIR}/list-model-results.txt,txt)
set_tests_properties(glass-ui.list-model PROPERTIES LABELS model)

# Glass is what it makes of the pixels behind it.
glass_ui_add_test(glass)
if(COMMAND window_system_add_desktop_test)
    window_system_add_desktop_test(glass-ui.glass glass-ui-glass-test render
        -o ${CMAKE_CURRENT_BINARY_DIR}/glass-results.txt,txt)
else()
    add_test(NAME glass-ui.glass COMMAND glass-ui-glass-test -o ${CMAKE_CURRENT_BINARY_DIR}/glass-results.txt,txt)
    set_tests_properties(glass-ui.glass PROPERTIES LABELS render)
endif()

# Nothing here depends on what is drawn.
find_package(Qt6 6.12 REQUIRED COMPONENTS QuickTest)
set(environment QT_QPA_PLATFORM=offscreen QSG_RHI_BACKEND=null)
if(WIN32)
    # The offscreen platform has no fonts there, and text no width then.
    file(TO_CMAKE_PATH "$ENV{SystemRoot}/Fonts" system_fonts)
    list(APPEND environment QT_QPA_FONTDIR=${system_fonts})
endif()
foreach(suite controls tab-bar item-views)
    glass_ui_add_test(${suite})
    target_link_libraries(glass-ui-${suite}-test PRIVATE Qt6::QuickTest)
    add_test(NAME glass-ui.${suite} COMMAND glass-ui-${suite}-test -o ${CMAKE_CURRENT_BINARY_DIR}/${suite}-results.txt,txt)
    set_tests_properties(glass-ui.${suite} PROPERTIES LABELS model ENVIRONMENT "${environment}")
endforeach()
