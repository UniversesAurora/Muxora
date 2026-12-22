qt_add_executable(terminal-core-test terminal_test.cpp)
target_link_libraries(terminal-core-test PRIVATE TerminalCore::Core Qt6::Test)
target_compile_features(terminal-core-test PRIVATE cxx_std_20)
set_target_properties(terminal-core-test PROPERTIES AUTOMOC ON)
if(MSVC)
    target_compile_options(terminal-core-test PRIVATE /utf-8)
endif()
# The terminal library is a DLL; Windows looks for it beside the executable.
add_custom_command(TARGET terminal-core-test POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_RUNTIME_DLLS:terminal-core-test> $<TARGET_FILE_DIR:terminal-core-test>
    COMMAND_EXPAND_LISTS)
add_test(NAME terminal-core.terminal COMMAND terminal-core-test
    -o ${CMAKE_CURRENT_BINARY_DIR}/terminal-results.txt,txt)
set_tests_properties(terminal-core.terminal PROPERTIES LABELS model)
