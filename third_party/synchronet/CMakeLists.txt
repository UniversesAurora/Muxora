# The X/Y/ZMODEM engines of Synchronet, which SyncTERM uses as well. Only these
# four files are under a BSD license; the headers they include are not, so
# support.h has what they need of those.
set(revision 9cad7fff8aa477381636cf0401626e2e4139d251)
set(sources "${CMAKE_CURRENT_BINARY_DIR}/${revision}")
foreach(name IN ITEMS xmodem.c xmodem.h zmodem.c zmodem.h)
    if(EXISTS "${sources}/${name}")
        continue()
    endif()
    file(DOWNLOAD "https://raw.githubusercontent.com/SynchronetBBS/sbbs/${revision}/src/sbbs3/${name}" "${sources}/${name}.part" STATUS status)
    if(NOT status MATCHES "^0;")
        message(FATAL_ERROR "${name} of Synchronet could not be downloaded: ${status}")
    endif()
    file(RENAME "${sources}/${name}.part" "${sources}/${name}")
endforeach()
foreach(name IN ITEMS crc16.h crc32.h dirwrap.h filewrap.h gen_defs.h genwrap.h telnet.h)
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/support/${name}" CONTENT "#include <support.h>\n")
endforeach()
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/support/sexyz.h" CONTENT "#include <support.h>\n#include <xmodem.h>\n")

function(correct original corrected)
    string(FIND "${engine}" "${original}" location)
    if(location LESS 0)
        message(FATAL_ERROR "This version of Synchronet needs another look at the correction of: ${original}")
    endif()
    string(REPLACE "${original}" "${corrected}" engine "${engine}")
    set(engine "${engine}" PARENT_SCOPE)
endfunction()

file(READ "${sources}/zmodem.c" engine)
# It did not send an empty file, as the receiver asks for it from its end on.
correct("if (zm->rxd_header_pos < zm->current_file_size) {" "if (zm->rxd_header_pos <= zm->current_file_size) {")
# What the other side says of a file is read as text, which it may not have
# ended, and the time is optional. Two ends of text: after the name as well.
correct("result = zmodem_recv_data(zm, zm->rx_data_subpacket, sizeof(zm->rx_data_subpacket), &len, ack, type)"
    "memset(zm->rx_data_subpacket, 0, sizeof(zm->rx_data_subpacket));
	result = zmodem_recv_data(zm, zm->rx_data_subpacket, sizeof(zm->rx_data_subpacket) - 2, &len, ack, type)")
correct("ulong tmptime" "ulong tmptime = 0")
# Several transfers run at the same time.
correct("static char str[25]" "static THREAD_LOCAL char str[25]")
file(CONFIGURE OUTPUT zmodem.c CONTENT "${engine}" @ONLY)

file(READ "${sources}/xmodem.c" engine)
correct("static char str[25]" "static THREAD_LOCAL char str[25]")
correct("xm->flush(xm);" "xm->flush(xm->cbdata);")
# Once the other side has canceled, our side still has not, and must not clear
# that or answer with cancels of its own; FileTransfer cancels when we fail.
correct("if (xm->is_cancelled != NULL)" "if (!xm->cancelled && xm->is_cancelled != NULL)")
correct("if (!success)
		xmodem_cancel(xm);" "")
correct("xmodem_cancel(xm);" "xm->cancelled = TRUE;")
correct("lprintf(xm, LOG_WARNING, \"Block %u: Canceled remotely\", expected_block_num);"
    "xm->cancelled = TRUE;
				lprintf(xm, LOG_WARNING, \"Block %u: Canceled remotely\", expected_block_num);")
correct("lprintf(xm, LOG_WARNING, \"Canceled remotely\");"
    "xm->cancelled = TRUE;
					lprintf(xm, LOG_WARNING, \"Canceled remotely\");")
correct("if (ch == CAN && ++cans > 1)
			break;"
    "if (ch != CAN)
			cans = 0;
		if (ch == CAN && ++cans > 1) {
			xm->cancelled = TRUE;
			break;
		}")
# The first EOT of an empty file arrives at block 1, where 1 would ask for CRC.
correct("xmodem_put_nak(xm, expected_block_num); /* chuck's double EOT trick */"
    "xmodem_put_nak(xm, 2);")
# When an ACK is lost, the other side repeats the block and waits for another.
correct("continue;   /* silently discard repeated packets (ymodem.doc 7.3.2) */"
    "{
				putcom(ACK);
				xmodem_flush(xm);
				continue;
			}")
# Plain NAK is original XMODEM with 128-byte blocks; CRC uses 1K blocks.
correct("*(xm->mode) &= ~(GMODE | CRC);"
    "*(xm->mode) &= ~(GMODE | CRC);
	xm->block_size = xm->max_block_size;")
correct("case NAK:       /* checksum */"
    "case NAK:       /* checksum */
				xm->block_size = XMODEM_MIN_BLOCK_SIZE;")
# What did not arrive was taken for bytes of the check, and could match.
correct("crc = getcom(xm->byte_timeout) << 8;
			crc |= getcom(xm->byte_timeout);"
    "if ((i = getcom(xm->byte_timeout)) == NOINP)
				break;
			crc = i << 8;
			if ((i = getcom(xm->byte_timeout)) == NOINP)
				break;
			crc |= i;")
correct("chksum = getcom(xm->byte_timeout);"
    "{
			if ((i = getcom(xm->byte_timeout)) == NOINP)
				break;
			chksum = i;
		}")
# A side that has the first block, but whose answer was lost, would take the
# shorter one for the same and miss the rest. One that refuses each has not.
correct("if (xmodem_get_ack(xm, /* tries: */ 5, block_num) != ACK) {"
    "const int answer = xmodem_get_ack(xm, /* tries: */ 5, block_num);
			if (answer != ACK) {
				if (answer == NAK || answer == 'C')
					refused++;")
correct("if (xm->errors == 3 && block_num == 1 &&" "if (refused == 3 && xm->errors == 3 && block_num == 1 &&")
correct("BOOL             sent_header = FALSE;" "BOOL             sent_header = FALSE;
	unsigned         refused = 0;")
file(CONFIGURE OUTPUT xmodem.c CONTENT "${engine}" @ONLY)

add_library(MuxoraSynchronet STATIC
    "${CMAKE_CURRENT_BINARY_DIR}/xmodem.c" "${CMAKE_CURRENT_BINARY_DIR}/zmodem.c" support.c support.h)
target_compile_features(MuxoraSynchronet PRIVATE c_std_11)
target_include_directories(MuxoraSynchronet SYSTEM PUBLIC
    "${sources}" "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/support")
if(MSVC)
    target_compile_options(MuxoraSynchronet PRIVATE /utf-8 /W0)
    target_compile_definitions(MuxoraSynchronet PRIVATE _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS)
endif()
