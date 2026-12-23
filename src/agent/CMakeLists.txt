find_package(Qt6 REQUIRED COMPONENTS Network)
find_package(OpenSSL REQUIRED COMPONENTS Crypto)

# Lets ssh and other programs use the private keys that Muxora keeps.
add_library(MuxoraAgent STATIC agent.cpp agent.hpp ../platform/windows/agent_pipe_name.cpp)
target_compile_features(MuxoraAgent PUBLIC cxx_std_20)
target_link_libraries(MuxoraAgent PUBLIC MuxoraKeys PRIVATE ssh OpenSSL::Crypto advapi32)

qt_add_executable(muxora-agent WIN32 main.cpp)
target_link_libraries(muxora-agent PRIVATE MuxoraAgent Qt6::Network)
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
    add_dependencies(muxora-agent-test muxora-agent)
    add_test(NAME muxora.agent COMMAND muxora-agent-test -o ${CMAKE_CURRENT_BINARY_DIR}/agent-results.txt,txt)
    set_tests_properties(muxora.agent PROPERTIES LABELS model)
endif()
