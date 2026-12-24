find_package(Qt6 REQUIRED COMPONENTS Test)

function(muxora_add_files_test name)
    set(target muxora-${name}-test)
    string(REPLACE "-" "_" source ${name})
    qt_add_executable(${target} ${source}_test.cpp ${ARGN})
    target_link_libraries(${target} PRIVATE MuxoraFiles Qt6::Test WindowSystemTestEnvironment)
    set_target_properties(${target} PROPERTIES AUTOMOC ON)
    target_compile_options(${target} PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
    add_test(NAME muxora.${name} COMMAND ${target} -o ${CMAKE_CURRENT_BINARY_DIR}/${name}-results.txt,txt)
    set_tests_properties(muxora.${name} PROPERTIES LABELS model)
endfunction()

muxora_add_files_test(local-files)
