# Where sessions come from.
add_library(MuxoraSessions STATIC ssh_hosts.cpp ssh_hosts.hpp
    app_session_store.cpp app_session_store.hpp edited_json.hpp
    host_settings.cpp host_settings.hpp
    login_secrets.cpp login_secrets.hpp
    recent_servers.cpp recent_servers.hpp
    session_catalog.cpp session_catalog.hpp session_options.cpp session_options.hpp
    session_import.cpp session_import.hpp session_keys.cpp session_keys.hpp session_target.cpp session_target.hpp session_tree.cpp session_tree.hpp
    tunnel_store.cpp tunnel_store.hpp tunnels.cpp tunnels.hpp
    ssh_config/managed_config_file.cpp ssh_config/managed_config_file.hpp
    ssh_config/managed_config_sync.cpp ssh_config/managed_config_sync.hpp
    ssh_config/ssh_config_edit.cpp
    ssh_config/ssh_config_writer.cpp)
target_compile_features(MuxoraSessions PUBLIC cxx_std_20)
target_include_directories(MuxoraSessions PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(MuxoraSessions PUBLIC MuxoraCommon MuxoraDevices MuxoraKeys MuxoraSsh PRIVATE Jsonc)
set_target_properties(MuxoraSessions PROPERTIES AUTOMOC ON)

if(MSVC)
    target_compile_options(MuxoraSessions PRIVATE /W4 /permissive- /utf-8)
endif()

if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Network Test)
    foreach(suite IN ITEMS ssh-hosts host-settings ssh-config app-sessions login-secrets session-catalog session-import session-keys managed-config-sync tunnels)
        string(REPLACE "-" "_" source "${suite}")
        qt_add_executable(muxora-${suite}-test tests/${source}_test.cpp)
        target_link_libraries(muxora-${suite}-test PRIVATE MuxoraSessions Qt6::Test WindowSystemTestEnvironment)
        set_target_properties(muxora-${suite}-test PROPERTIES AUTOMOC ON)
        target_compile_options(muxora-${suite}-test PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
        add_test(NAME muxora.${suite} COMMAND muxora-${suite}-test
            -o ${CMAKE_CURRENT_BINARY_DIR}/${suite}-results.txt,txt)
        set_tests_properties(muxora.${suite} PROPERTIES LABELS model)
    endforeach()
    target_sources(muxora-tunnels-test PRIVATE ../ssh/tests/ssh_test_server.cpp ../ssh/tests/ssh_test_server.hpp)
    target_compile_definitions(muxora-tunnels-test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_link_libraries(muxora-tunnels-test PRIVATE ssh ws2_32 Qt6::Network)
    muxora_deploy_ssh(muxora-tunnels-test)
endif()
