# The X server of this computer, for graphical programs on servers.
add_library(MuxoraX11 STATIC own_x11_server.hpp x11_greeting.cpp x11_greeting.hpp x11_server.cpp x11_server.hpp)
if(WIN32)
    target_sources(MuxoraX11 PRIVATE ../platform/windows/own_x11_server.cpp)
    target_link_libraries(MuxoraX11 PRIVATE iphlpapi)
endif()
target_compile_features(MuxoraX11 PUBLIC cxx_std_20)
target_include_directories(MuxoraX11 PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(MuxoraX11 PUBLIC Qt6::Core PRIVATE Qt6::Network)
target_compile_definitions(MuxoraX11 PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)

if(MSVC)
    target_compile_options(MuxoraX11 PRIVATE /W4 /permissive- /utf-8)
endif()

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
