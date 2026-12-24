# The ZMODEM engine of Synchronet, which SyncTERM uses as well. Only these two
# files are under a BSD license; the headers they include are not, so support.h
# has what they need of those.
set(revision 9cad7fff8aa477381636cf0401626e2e4139d251)
set(sources "${CMAKE_CURRENT_BINARY_DIR}/${revision}")
foreach(name IN ITEMS zmodem.c zmodem.h)
    if(EXISTS "${sources}/${name}")
        continue()
    endif()
    file(DOWNLOAD "https://raw.githubusercontent.com/SynchronetBBS/sbbs/${revision}/src/sbbs3/${name}" "${sources}/${name}.part" STATUS status)
    if(NOT status MATCHES "^0;")
        message(FATAL_ERROR "${name} of Synchronet could not be downloaded: ${status}")
    endif()
    file(RENAME "${sources}/${name}.part" "${sources}/${name}")
endforeach()
foreach(name IN ITEMS crc16.h crc32.h dirwrap.h filewrap.h genwrap.h sexyz.h telnet.h)
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/support/${name}" CONTENT "#include <support.h>\n")
endforeach()

# It did not send an empty file, as the receiver asks for it from its end on.
file(READ "${sources}/zmodem.c" engine)
set(original "if (zm->rxd_header_pos < zm->current_file_size) {")
string(FIND "${engine}" "${original}" location)
if(location LESS 0)
    message(FATAL_ERROR "The correction for empty files requires review for this version of Synchronet")
endif()
string(REPLACE "${original}" "if (zm->rxd_header_pos <= zm->current_file_size) {" engine "${engine}")
file(CONFIGURE OUTPUT zmodem.c CONTENT "${engine}" @ONLY)

add_library(MuxoraSynchronet STATIC "${CMAKE_CURRENT_BINARY_DIR}/zmodem.c" support.c support.h)
target_compile_features(MuxoraSynchronet PRIVATE c_std_11)
target_include_directories(MuxoraSynchronet SYSTEM PUBLIC "${sources}" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/support")
if(MSVC)
    target_compile_options(MuxoraSynchronet PRIVATE /utf-8 /W0)
    target_compile_definitions(MuxoraSynchronet PRIVATE _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS)
endif()
