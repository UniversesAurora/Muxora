# Small helpers that several parts of the application need.
add_library(MuxoraCommon STATIC background_jobs.hpp foreground.hpp json_file.cpp json_file.hpp overrides_file.cpp overrides_file.hpp retry_waits.hpp save_file.cpp save_file.hpp
    secret_store.hpp system_encoding.hpp system_notifications.hpp user_directory.cpp user_directory.hpp watched_files.cpp watched_files.hpp)
if(WIN32)
    target_sources(MuxoraCommon PRIVATE ../platform/windows/directory_watcher.cpp ../platform/windows/directory_watcher.hpp
        ../platform/windows/file_replace.cpp ../platform/windows/file_replace.hpp ../platform/windows/foreground.cpp
        ../platform/windows/secret_store.cpp ../platform/windows/system_encoding.cpp)
endif()
target_compile_features(MuxoraCommon PUBLIC cxx_std_20)
target_include_directories(MuxoraCommon PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(MuxoraCommon PUBLIC Qt6::Core PRIVATE Jsonc)
set_target_properties(MuxoraCommon PROPERTIES AUTOMOC ON)

if(MSVC)
    target_compile_options(MuxoraCommon PRIVATE /W4 /permissive- /utf-8)
endif()
