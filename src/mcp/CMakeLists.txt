# What muxora-mcp and the application have to agree on: the tools and the pipe.
qt_add_library(MuxoraMcp STATIC tool_catalog.cpp tool_catalog.hpp)
qt_add_resources(MuxoraMcp muxora_mcp_tools PREFIX "/muxora/mcp" FILES tools.json)
target_compile_features(MuxoraMcp PUBLIC cxx_std_20)
target_include_directories(MuxoraMcp PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(MuxoraMcp PUBLIC Qt6::Core)

if(MSVC)
    target_compile_options(MuxoraMcp PRIVATE /W4 /permissive- /utf-8)
endif()

find_program(GO_EXECUTABLE go)
if(NOT GO_EXECUTABLE)
    message(FATAL_ERROR "Go was not found in PATH. Install Go (see src/mcp/go.mod) to build muxora-mcp.")
endif()

set(muxora_mcp_binary "${CMAKE_BINARY_DIR}/bin/muxora-mcp${CMAKE_EXECUTABLE_SUFFIX}")
set(muxora_mcp_sources
    "${CMAKE_CURRENT_SOURCE_DIR}/go.mod"
    "${CMAKE_CURRENT_SOURCE_DIR}/go.sum"
    "${CMAKE_CURRENT_SOURCE_DIR}/link.go"
    "${CMAKE_CURRENT_SOURCE_DIR}/main.go"
    "${CMAKE_CURRENT_SOURCE_DIR}/platform_other.go"
    "${CMAKE_CURRENT_SOURCE_DIR}/platform_windows.go"
    "${CMAKE_CURRENT_SOURCE_DIR}/tools.json")
add_custom_command(OUTPUT "${muxora_mcp_binary}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_BINARY_DIR}/bin"
    COMMAND "${CMAKE_COMMAND}" -E env CGO_ENABLED=0
        "${GO_EXECUTABLE}" build -trimpath -ldflags "-s -w -X main.version=${PROJECT_VERSION}"
        -o "${muxora_mcp_binary}" .
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    DEPENDS ${muxora_mcp_sources}
    COMMENT "Building muxora-mcp"
    VERBATIM)
add_custom_target(muxora-mcp ALL DEPENDS "${muxora_mcp_binary}")

if(BUILD_TESTING)
    add_test(NAME muxora.mcp-server
        COMMAND "${CMAKE_COMMAND}" -E env CGO_ENABLED=0 "${GO_EXECUTABLE}" test -count=1 .
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    set_tests_properties(muxora.mcp-server PROPERTIES LABELS model)

    find_package(Qt6 REQUIRED COMPONENTS Test)
    qt_add_executable(muxora-tool-catalog-test tests/tool_catalog_test.cpp)
    target_link_libraries(muxora-tool-catalog-test PRIVATE MuxoraMcp MuxoraCommon Qt6::Test WindowSystemTestEnvironment)
    target_compile_definitions(muxora-tool-catalog-test PRIVATE MUXORA_MCP_PATH="${muxora_mcp_binary}")
    add_dependencies(muxora-tool-catalog-test muxora-mcp)
    set_target_properties(muxora-tool-catalog-test PROPERTIES AUTOMOC ON)
    target_compile_options(muxora-tool-catalog-test PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
    add_test(NAME muxora.tool-catalog COMMAND muxora-tool-catalog-test -o ${CMAKE_CURRENT_BINARY_DIR}/tool-catalog-results.txt,txt)
    set_tests_properties(muxora.tool-catalog PROPERTIES LABELS model)
endif()
