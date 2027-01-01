find_package(Qt6 REQUIRED COMPONENTS Network)

# What muxora-mcp and the application have to agree on, and the protocol.
qt_add_library(MuxoraMcp STATIC app_link.cpp app_link.hpp mcp_server.cpp mcp_server.hpp tool_catalog.cpp tool_catalog.hpp)
set_target_properties(MuxoraMcp PROPERTIES AUTOMOC ON)
qt_add_resources(MuxoraMcp muxora_mcp_tools PREFIX "/muxora/mcp" FILES tools.json)
target_compile_features(MuxoraMcp PUBLIC cxx_std_20)
target_include_directories(MuxoraMcp PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(MuxoraMcp PUBLIC Qt6::Network PRIVATE MuxoraCommon)
if(WIN32)
    target_sources(MuxoraMcp PRIVATE ../platform/windows/desktop_start.cpp ../platform/windows/desktop_start.hpp
        ../platform/windows/user_environment.cpp ../platform/windows/user_environment.hpp)
    target_link_libraries(MuxoraMcp PRIVATE advapi32 userenv)
endif()

# AI programs start it and talk to it on standard input and output.
qt_add_executable(muxora-mcp main.cpp)
target_link_libraries(muxora-mcp PRIVATE MuxoraMcp MuxoraCommon)
target_compile_definitions(muxora-mcp PRIVATE MUXORA_VERSION="${PROJECT_VERSION}")
set_target_properties(muxora-mcp PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin") # Beside the application.

if(MSVC)
    target_compile_options(MuxoraMcp PRIVATE /W4 /permissive- /utf-8)
    target_compile_options(muxora-mcp PRIVATE /W4 /permissive- /utf-8)
endif()

if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    qt_add_executable(muxora-mcp-server-test tests/mcp_server_test.cpp)
    target_link_libraries(muxora-mcp-server-test PRIVATE MuxoraMcp Qt6::Test WindowSystemTestEnvironment)
    set_target_properties(muxora-mcp-server-test PROPERTIES AUTOMOC ON)
    target_compile_options(muxora-mcp-server-test PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
    add_test(NAME muxora.mcp-server COMMAND muxora-mcp-server-test -o ${CMAKE_CURRENT_BINARY_DIR}/mcp-server-results.txt,txt)
    set_tests_properties(muxora.mcp-server PROPERTIES LABELS model)
    if(WIN32)
        add_executable(muxora-desktop-start-other tests/desktop_start_other.cpp)
        if(CMAKE_CXX_FLAGS MATCHES "fsanitize=address")
            # startFromDesktop uses the user's environment, without the compiler's PATH.
            cmake_path(GET CMAKE_CXX_COMPILER PARENT_PATH muxora_compiler_dir)
            file(GLOB muxora_asan_runtimes "${muxora_compiler_dir}/clang_rt.asan*_dynamic-*.dll")
            if(muxora_asan_runtimes)
                add_custom_command(TARGET muxora-desktop-start-other POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${muxora_asan_runtimes} $<TARGET_FILE_DIR:muxora-desktop-start-other>)
            endif()
        endif()
        qt_add_executable(muxora-desktop-start-test tests/desktop_start_test.cpp ../app/process_tree.hpp ../platform/windows/process_tree.cpp)
        target_include_directories(muxora-desktop-start-test PRIVATE ../app) # process_tree.hpp
        target_link_libraries(muxora-desktop-start-test PRIVATE MuxoraMcp Qt6::Test WindowSystemTestEnvironment)
        add_dependencies(muxora-desktop-start-test muxora-desktop-start-other)
        set_target_properties(muxora-desktop-start-test PROPERTIES AUTOMOC ON)
        target_compile_options(muxora-desktop-start-test PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
        add_test(NAME muxora.desktop-start COMMAND muxora-desktop-start-test -o ${CMAKE_CURRENT_BINARY_DIR}/desktop-start-results.txt,txt)
        set_tests_properties(muxora.desktop-start PROPERTIES LABELS model)
    endif()
endif()
