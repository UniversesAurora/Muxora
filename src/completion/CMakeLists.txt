# Histories, command specs, paths and merged candidates for terminal command completion.
add_library(MuxoraCompletion STATIC
    command_completion.cpp command_completion.hpp
    command_history.cpp command_history.hpp
    command_specs.cpp command_specs.hpp
    fuzzy_match.cpp fuzzy_match.hpp
    shell_history.cpp shell_history.hpp)
file(GLOB muxora_command_specs CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" "specs/*.json")
qt_add_resources(MuxoraCompletion muxora_command_specs PREFIX "/muxora/command_specs" BASE specs FILES ${muxora_command_specs})
qt_add_resources(MuxoraCompletion muxora_completion_data PREFIX "/muxora/completion" FILES allowed_dynamic_commands.json)
target_compile_features(MuxoraCompletion PUBLIC cxx_std_20)
target_include_directories(MuxoraCompletion PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(MuxoraCompletion PUBLIC MuxoraCommon MuxoraFiles TerminalCore::Core Qt6::Core)
set_target_properties(MuxoraCompletion PROPERTIES AUTOMOC ON)

if(MSVC)
    target_compile_options(MuxoraCompletion PRIVATE /W4 /permissive- /utf-8)
endif()

if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    foreach(name command-completion command-history command-specs fuzzy-match shell-history)
        string(REPLACE - _ file ${name})
        qt_add_executable(muxora-${name}-test tests/${file}_test.cpp)
        target_link_libraries(muxora-${name}-test PRIVATE MuxoraCompletion Qt6::Test WindowSystemTestEnvironment)
        set_target_properties(muxora-${name}-test PROPERTIES AUTOMOC ON)
        target_compile_options(muxora-${name}-test PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
        add_test(NAME muxora.${name} COMMAND muxora-${name}-test -o ${CMAKE_CURRENT_BINARY_DIR}/${name}-results.txt,txt)
        set_tests_properties(muxora.${name} PROPERTIES LABELS model)
    endforeach()
endif()
