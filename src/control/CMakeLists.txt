# What can be done with the program from outside its interface, in plain C++:
# Lua and AI programs both use it and only translate what goes in and comes out.
add_library(MuxoraControl STATIC
    file_control.cpp file_control.hpp
    session_control.cpp session_control.hpp
    terminal_control.cpp terminal_control.hpp
    terminal_info.cpp terminal_info.hpp
    terminal_text.cpp terminal_text.hpp)
target_compile_features(MuxoraControl PUBLIC cxx_std_20)
target_include_directories(MuxoraControl PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
set_target_properties(MuxoraControl PROPERTIES AUTOMOC ON)
target_link_libraries(MuxoraControl PUBLIC MuxoraFiles MuxoraSessions MuxoraTerminal WindowSystem::Quick)
if(MSVC)
    target_compile_options(MuxoraControl PRIVATE /W4 /permissive- /utf-8)
endif()
