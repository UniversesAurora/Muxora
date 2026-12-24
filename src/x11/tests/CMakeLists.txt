find_package(Qt6 REQUIRED COMPONENTS Test)

qt_add_executable(muxora-x11-greeting-test x11_greeting_test.cpp)
target_link_libraries(muxora-x11-greeting-test PRIVATE MuxoraX11 Qt6::Test WindowSystemTestEnvironment)
set_target_properties(muxora-x11-greeting-test PROPERTIES AUTOMOC ON)
target_compile_options(muxora-x11-greeting-test PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
add_test(NAME muxora.x11-greeting COMMAND muxora-x11-greeting-test -o ${CMAKE_CURRENT_BINARY_DIR}/x11-greeting-results.txt,txt)
set_tests_properties(muxora.x11-greeting PROPERTIES LABELS model)
