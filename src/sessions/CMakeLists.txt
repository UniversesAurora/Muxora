# Where sessions come from.
add_library(MuxoraSessions STATIC ssh_hosts.cpp ssh_hosts.hpp)
target_compile_features(MuxoraSessions PUBLIC cxx_std_20)
target_include_directories(MuxoraSessions PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(MuxoraSessions PUBLIC MuxoraCommon)
set_target_properties(MuxoraSessions PROPERTIES AUTOMOC ON)

if(MSVC)
    target_compile_options(MuxoraSessions PRIVATE /W4 /permissive- /utf-8)
endif()

if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    qt_add_executable(muxora-ssh-hosts-test tests/ssh_hosts_test.cpp)
    target_link_libraries(muxora-ssh-hosts-test PRIVATE MuxoraSessions Qt6::Test WindowSystemTestEnvironment)
    set_target_properties(muxora-ssh-hosts-test PROPERTIES AUTOMOC ON)
    target_compile_options(muxora-ssh-hosts-test PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
    add_test(NAME muxora.ssh-hosts COMMAND muxora-ssh-hosts-test
        -o ${CMAKE_CURRENT_BINARY_DIR}/ssh-hosts-results.txt,txt)
    set_tests_properties(muxora.ssh-hosts PROPERTIES LABELS model)
endif()
