# Shells on servers. libssh is dynamically linked, as its license asks.
find_package(libssh 0.12 CONFIG REQUIRED GLOBAL)
find_package(OpenSSL 3.2 REQUIRED COMPONENTS Crypto)

add_library(MuxoraSsh STATIC
    local_socket.cpp local_socket.hpp server_files.cpp server_files.hpp
    ppk_key.cpp ppk_key.hpp
    proxy_conversation.cpp proxy_conversation.hpp remote_completion.cpp remote_completion.hpp remote_system.cpp remote_system.hpp shell_command.cpp shell_command.hpp
    sftp_files.cpp sftp_files.hpp shell_files.cpp shell_files.hpp
    ssh_bridge.cpp ssh_bridge.hpp
    ssh_config.cpp ssh_config.hpp ssh_config_document.cpp ssh_config_document.hpp ssh_connection.cpp ssh_connection.hpp
    ssh_connections.cpp ssh_connections.hpp ssh_forward.cpp ssh_forward.hpp ssh_listeners.cpp ssh_listeners.hpp
    ssh_login.cpp ssh_login.hpp ssh_loop.cpp ssh_loop.hpp ssh_proxy.cpp ssh_proxy.hpp ssh_shell_transport.cpp ssh_shell_transport.hpp
    ssh_target.cpp ssh_target.hpp ssh_tunnel.cpp ssh_tunnel.hpp)
target_compile_features(MuxoraSsh PUBLIC cxx_std_20)
target_include_directories(MuxoraSsh PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(MuxoraSsh PUBLIC MuxoraCompletion MuxoraFiles TerminalCore::Core Qt6::Core PRIVATE MuxoraCommon MuxoraKeys MuxoraX11 Qt6::Network ssh OpenSSL::Crypto ws2_32)
target_compile_definitions(MuxoraSsh PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)

if(MSVC)
    target_compile_options(MuxoraSsh PRIVATE /W4 /permissive- /utf-8)
endif()

# Puts libssh and the library it uses beside an executable. Only those: with a
# copy of Qt there, Qt would look for its plugins there as well.
set_property(GLOBAL PROPERTY MUXORA_SSH_FILES $<TARGET_FILE:ssh> $<TARGET_FILE_DIR:ssh>/libcrypto-4-x64.dll)
function(muxora_deploy_ssh target)
    get_property(files GLOBAL PROPERTY MUXORA_SSH_FILES)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${files} $<TARGET_FILE_DIR:${target}>)
endfunction()

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
