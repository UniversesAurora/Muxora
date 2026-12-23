# Where sessions come from.
add_library(MuxoraSessions STATIC ssh_hosts.cpp ssh_hosts.hpp
    app_session_store.cpp app_session_store.hpp
    ssh_config/ssh_config_document.cpp
    ssh_config/ssh_config_edit.cpp
    ssh_config/ssh_config_writer.cpp)
if(WIN32)
    target_sources(MuxoraSessions PRIVATE ../platform/windows/file_replace.cpp)
endif()
target_compile_features(MuxoraSessions PUBLIC cxx_std_20)
target_include_directories(MuxoraSessions PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(MuxoraSessions PUBLIC MuxoraCommon MuxoraSsh PRIVATE Jsonc)
set_target_properties(MuxoraSessions PROPERTIES AUTOMOC ON)

if(MSVC)
    target_compile_options(MuxoraSessions PRIVATE /W4 /permissive- /utf-8)
endif()

if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    foreach(suite IN ITEMS ssh-hosts ssh-config app-sessions)
        string(REPLACE "-" "_" source "${suite}")
        qt_add_executable(muxora-${suite}-test tests/${source}_test.cpp)
        target_link_libraries(muxora-${suite}-test PRIVATE MuxoraSessions Qt6::Test WindowSystemTestEnvironment)
        set_target_properties(muxora-${suite}-test PROPERTIES AUTOMOC ON)
        target_compile_options(muxora-${suite}-test PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
        add_test(NAME muxora.${suite} COMMAND muxora-${suite}-test
            -o ${CMAKE_CURRENT_BINARY_DIR}/${suite}-results.txt,txt)
        set_tests_properties(muxora.${suite} PROPERTIES LABELS model)
    endforeach()
endif()
