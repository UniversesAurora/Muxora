# Small helpers that several parts of the application need.
find_package(Qt6 REQUIRED COMPONENTS Network)
add_library(MuxoraCommon STATIC background_jobs.hpp foreground.hpp json_file.cpp json_file.hpp json_file_writer.cpp json_file_writer.hpp lan_addresses.hpp line_diff.cpp line_diff.hpp overrides_file.cpp overrides_file.hpp retry_waits.hpp save_file.cpp save_file.hpp
    secret_store.cpp secret_store.hpp shell_quote.hpp socket.hpp state_paths.cpp state_paths.hpp system_encoding.hpp system_notifications.hpp user_directory.cpp user_directory.hpp watched_files.cpp watched_files.hpp)
if(WIN32)
    target_sources(MuxoraCommon PRIVATE ../platform/windows/directory_watcher.cpp ../platform/windows/directory_watcher.hpp
        ../platform/windows/file_replace.cpp ../platform/windows/file_replace.hpp ../platform/windows/foreground.cpp ../platform/windows/lan_addresses.cpp
        ../platform/windows/secret_store.cpp ../platform/windows/socket.cpp ../platform/windows/system_encoding.cpp)
    set_source_files_properties(../platform/windows/lan_addresses.cpp ../platform/windows/socket.cpp PROPERTIES COMPILE_DEFINITIONS "WIN32_LEAN_AND_MEAN;NOMINMAX")
    target_link_libraries(MuxoraCommon PRIVATE iphlpapi ws2_32)
endif()
target_compile_features(MuxoraCommon PUBLIC cxx_std_20)
target_include_directories(MuxoraCommon PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(MuxoraCommon PUBLIC Qt6::Core PRIVATE Jsonc Qt6::Network)
set_target_properties(MuxoraCommon PROPERTIES AUTOMOC ON)

if(MSVC)
    target_compile_options(MuxoraCommon PRIVATE /W4 /permissive- /utf-8)
endif()

if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    foreach(name json-file-writer line-diff state-paths watched-files)
        string(REPLACE - _ file ${name})
        qt_add_executable(muxora-${name}-test tests/${file}_test.cpp)
        target_link_libraries(muxora-${name}-test PRIVATE MuxoraCommon Qt6::Test WindowSystemTestEnvironment)
        set_target_properties(muxora-${name}-test PROPERTIES AUTOMOC ON)
        target_compile_options(muxora-${name}-test PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
        add_test(NAME muxora.${name} COMMAND muxora-${name}-test -o ${CMAKE_CURRENT_BINARY_DIR}/${name}-results.txt,txt)
        set_tests_properties(muxora.${name} PROPERTIES LABELS model)
    endforeach()
endif()
