foreach(suite IN ITEMS terminal-view link-finder looks)
    string(REPLACE "-" "_" source ${suite})
    set(target ${suite}-test)
    qt_add_executable(${target} ${source}_test.cpp)
    target_link_libraries(${target} PRIVATE TerminalView::View Qt6::QuickPrivate Qt6::Test $<TARGET_NAME_IF_EXISTS:WindowSystemTestEnvironment>)
    target_include_directories(${target} PRIVATE ../src)
    target_compile_features(${target} PRIVATE cxx_std_20)
    set_target_properties(${target} PROPERTIES AUTOMOC ON)
    if(MSVC)
        target_compile_options(${target} PRIVATE /utf-8)
    endif()
    terminal_core_deploy(${target})
endforeach()

foreach(suite IN ITEMS link-finder looks)
    add_test(NAME terminal-view.${suite} COMMAND ${suite}-test -o ${CMAKE_CURRENT_BINARY_DIR}/${suite}-results.txt,txt)
    set_tests_properties(terminal-view.${suite} PROPERTIES LABELS model)
endforeach()

# Characters have to sit on whole pixels, which only such a scale puts to the
# test.
if(COMMAND window_system_add_desktop_test)
    window_system_add_desktop_test(terminal-view.view terminal-view-test render SCALE 1.5
        -o ${CMAKE_CURRENT_BINARY_DIR}/view-results.txt,txt)
else()
    add_test(NAME terminal-view.view COMMAND terminal-view-test -o ${CMAKE_CURRENT_BINARY_DIR}/view-results.txt,txt)
    set_tests_properties(terminal-view.view PROPERTIES LABELS render ENVIRONMENT QT_SCALE_FACTOR=1.5)
endif()
