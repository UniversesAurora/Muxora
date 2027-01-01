cmake_minimum_required(VERSION 3.25)
project(Muxora VERSION 0.1.0 LANGUAGES C CXX)

include(CTest)
find_package(Qt6 6.12 REQUIRED COMPONENTS Core Gui)
include(modules/window-system/tests/desktop_test.cmake) # also for the tests of GlassUi
add_subdirectory(modules/glass-ui)
add_subdirectory(modules/window-system)
add_subdirectory(modules/lua-runtime)
add_subdirectory(modules/window-system-lua)
add_subdirectory(modules/jsonc)
add_subdirectory(modules/terminal-core)
add_subdirectory(modules/terminal-view)
add_subdirectory(src/common)
add_subdirectory(src/files)
add_subdirectory(src/completion)
add_subdirectory(src/terminal)
add_subdirectory(src/control)
add_subdirectory(src/devices)
add_subdirectory(src/x11)
add_subdirectory(src/ssh)
add_subdirectory(src/keys)
if(WIN32)
    add_subdirectory(src/agent)
endif()
add_subdirectory(src/sessions)
add_subdirectory(src/mcp)
add_subdirectory(src/app)

if(BUILD_TESTING)
    # Compares a fresh extraction of every first-party source with the
    # catalogs, using this build's own lupdate, and checks that the checker
    # rejects each broken input it is meant to catch.
    find_package(Qt6 6.12 REQUIRED COMPONENTS LinguistTools QmlTools)
    find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
    add_test(NAME translations.coverage
        COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/check-translations.py"
            --lupdate "$<TARGET_FILE:Qt6::lupdate>")
    add_test(NAME translations.checker
        COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/tests/translations-test.py"
            --lupdate "$<TARGET_FILE:Qt6::lupdate>")
    add_test(NAME qml.properties
        COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/check-qml.py"
            --qmllint "$<TARGET_FILE:Qt6::qmllint>" --build "${PROJECT_BINARY_DIR}")
    set_tests_properties(translations.coverage translations.checker qml.properties PROPERTIES TIMEOUT 300 LABELS model)
endif()
