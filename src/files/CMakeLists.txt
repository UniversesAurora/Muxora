# Files of this computer and of servers, and the way between them.
add_library(MuxoraFiles STATIC
    directory_compare.cpp directory_compare.hpp directory_tree.cpp directory_tree.hpp
    folder_sync.cpp folder_sync.hpp file_bookmarks.cpp file_bookmarks.hpp file_browser.cpp file_browser.hpp file_copy.cpp file_copy.hpp file_masks.cpp file_masks.hpp file_operations.cpp file_operations.hpp file_place.hpp file_search.cpp file_search.hpp
    file_system.cpp file_system.hpp local_files.cpp local_files.hpp offered_files.hpp
    remote_edits.cpp remote_edits.hpp speed_limit.hpp transfer_queue.cpp transfer_queue.hpp watched_tree.hpp)
if(WIN32)
    target_sources(MuxoraFiles PRIVATE ../platform/windows/file_attributes.cpp ../platform/windows/file_attributes.hpp
        ../platform/windows/offered_files.cpp ../platform/windows/offered_files.hpp
        ../platform/windows/watched_tree.cpp)
    target_link_libraries(MuxoraFiles PRIVATE ole32 runtimeobject shell32 uuid)
endif()
target_compile_features(MuxoraFiles PUBLIC cxx_std_20)
target_include_directories(MuxoraFiles PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(MuxoraFiles PUBLIC MuxoraCommon Qt6::Core)
target_compile_definitions(MuxoraFiles PRIVATE NOMINMAX)
set_target_properties(MuxoraFiles PROPERTIES AUTOMOC ON)

if(MSVC)
    target_compile_options(MuxoraFiles PRIVATE /W4 /permissive- /utf-8)
endif()

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
