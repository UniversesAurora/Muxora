find_package(Qt6 REQUIRED COMPONENTS LinguistTools Network)
find_package(OpenSSL REQUIRED COMPONENTS Crypto)

# Lets ssh and other programs use the private keys that Muxora keeps.
add_library(MuxoraAgent STATIC agent.cpp agent.hpp key_approvals.cpp key_approvals.hpp ../platform/windows/agent_pipe.cpp)
target_compile_features(MuxoraAgent PUBLIC cxx_std_20)
target_link_libraries(MuxoraAgent PUBLIC MuxoraKeys PRIVATE ssh OpenSSL::Crypto advapi32 shell32)

qt_add_executable(muxora-agent WIN32 main.cpp approval_dialog.hpp
    ../platform/windows/approval_dialog.cpp ../platform/windows/common_controls.manifest ../platform/windows/session_lock.cpp ../platform/windows/system_notifications.cpp)
target_link_libraries(muxora-agent PRIVATE MuxoraAgent Qt6::Network windowsapp comctl32 wtsapi32)
qt_add_lrelease(TS_FILES ../app/translations/muxora_en.ts ../app/translations/muxora_zh_CN.ts
    QM_FILES_OUTPUT_VARIABLE muxora_agent_texts LRELEASE_TARGET muxora_agent_lrelease OPTIONS -nounfinished)
qt_add_resources(muxora-agent muxora_agent_texts PREFIX "/muxora/i18n" BASE "${CMAKE_CURRENT_BINARY_DIR}" FILES ${muxora_agent_texts})
# Beside the application, which starts it.
set_target_properties(muxora-agent PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
muxora_deploy_ssh(muxora-agent)

if(MSVC)
    target_compile_options(MuxoraAgent PRIVATE /W4 /permissive- /utf-8)
    target_compile_options(muxora-agent PRIVATE /W4 /permissive- /utf-8)
endif()

if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    qt_add_executable(muxora-agent-test tests/agent_test.cpp)
    target_link_libraries(muxora-agent-test PRIVATE MuxoraAgent Qt6::Network Qt6::Test OpenSSL::Crypto WindowSystemTestEnvironment)
    set_target_properties(muxora-agent-test PROPERTIES AUTOMOC ON)
    target_compile_options(muxora-agent-test PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
    target_compile_definitions(muxora-agent-test PRIVATE MUXORA_AGENT_PATH="$<TARGET_FILE:muxora-agent>")
    add_dependencies(muxora-agent-test muxora-agent)
    muxora_deploy_ssh(muxora-agent-test)
    add_test(NAME muxora.agent COMMAND muxora-agent-test -o ${CMAKE_CURRENT_BINARY_DIR}/agent-results.txt,txt)
    set_tests_properties(muxora.agent PROPERTIES LABELS model)

    qt_add_executable(muxora-agent-other-program WIN32 tests/other_program.cpp)
    target_link_libraries(muxora-agent-other-program PRIVATE Qt6::Network)
    qt_add_executable(muxora-agent-approval-test tests/agent_approval_test.cpp)
    target_link_libraries(muxora-agent-approval-test PRIVATE MuxoraAgent Qt6::Network Qt6::Test WindowSystemTestEnvironment)
    set_target_properties(muxora-agent-approval-test PROPERTIES AUTOMOC ON)
    target_compile_options(muxora-agent-approval-test PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
    target_compile_definitions(muxora-agent-approval-test PRIVATE MUXORA_AGENT_PATH="$<TARGET_FILE:muxora-agent>"
        OTHER_PROGRAM_PATH="$<TARGET_FILE:muxora-agent-other-program>")
    add_dependencies(muxora-agent-approval-test muxora-agent muxora-agent-other-program)
    muxora_deploy_ssh(muxora-agent-approval-test)
    window_system_add_desktop_test(muxora.agent-approval muxora-agent-approval-test desktop
        -o ${CMAKE_CURRENT_BINARY_DIR}/agent-approval-results.txt,txt)
endif()
