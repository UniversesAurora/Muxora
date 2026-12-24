include_guard(GLOBAL)

# Registers a test executable whose windows must show, on a desktop of its own
# on Windows. The label says what it needs: "desktop" only the windows, "render"
# also what they draw, "input" the real pointer, and with it the user's
# desktop, one such test at a time. Its windows have the scale SCALE, 1 by
# default, whatever the display is set to. Further arguments go to the
# executable.
function(window_system_add_desktop_test name target label)
    cmake_parse_arguments(PARSE_ARGV 3 arg "" "SCALE" "")
    if(NOT arg_SCALE)
        set(arg_SCALE 1)
    endif()
    set(command ${target})
    if(WIN32)
        set(command window-system-test-desktop --scale ${arg_SCALE} $<TARGET_FILE:${target}>)
        if(label STREQUAL "input")
            list(INSERT command 1 --input)
        endif()
    endif()
    add_test(NAME ${name} COMMAND ${command} ${arg_UNPARSED_ARGUMENTS})
    set_tests_properties(${name} PROPERTIES LABELS ${label})
    if(label STREQUAL "desktop")
        # Every window otherwise sets up the graphics card for itself, which
        # took more than half of these suites' time and slowed the whole
        # system down when many of them ran at once.
        set_tests_properties(${name} PROPERTIES ENVIRONMENT QSG_RHI_BACKEND=null)
    endif()
    if(NOT WIN32 OR label STREQUAL "input")
        set_tests_properties(${name} PROPERTIES RESOURCE_LOCK screen)
    endif()
endfunction()
