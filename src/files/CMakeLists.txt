# Files of this computer and of servers, and the way between them.
add_library(MuxoraFiles STATIC
    file_system.cpp file_system.hpp local_files.cpp local_files.hpp)
target_compile_features(MuxoraFiles PUBLIC cxx_std_20)
target_include_directories(MuxoraFiles PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(MuxoraFiles PUBLIC Qt6::Core)
target_compile_definitions(MuxoraFiles PRIVATE NOMINMAX)

if(MSVC)
    target_compile_options(MuxoraFiles PRIVATE /W4 /permissive- /utf-8)
endif()

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
