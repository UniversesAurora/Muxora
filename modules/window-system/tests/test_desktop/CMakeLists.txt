# Runs a program on a desktop of its own; the suites and the benchmarks use it.
qt_add_executable(window-system-test-desktop main.cpp)
target_link_libraries(window-system-test-desktop PRIVATE user32 shcore)
target_link_options(window-system-test-desktop PRIVATE $<$<CXX_COMPILER_ID:GNU>:-municode>)
set_target_properties(window-system-test-desktop PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/..")
