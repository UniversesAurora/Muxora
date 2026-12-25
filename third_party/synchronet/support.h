#pragma once

// What the engines take from the libraries of Synchronet. Include it before
// xmodem.h and zmodem.h.

#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

typedef int BOOL;
typedef uint8_t BYTE;
typedef unsigned char uchar;
typedef unsigned long ulong;

#ifndef MAX_PATH
#define MAX_PATH 260
#endif

#ifndef SOH
#define SOH 0x01
#define STX 0x02
#define ETX 0x03
#define EOT 0x04
#define ENQ 0x05
#define ACK 0x06
#define DLE 0x10
#define XON 0x11
#define XOFF 0x13
#define NAK 0x15
#define CAN 0x18
#define CTRL_Z 0x1a
#endif

// Distinct from the positive control bytes that xmodem_get_block() also returns.
enum {
    SUCCESS = 0,
    NOINP = -1, // Nothing was received in time.
    FAILURE = -2,
    NOT_XMODEM = -3,
    NOT_YMODEM = -4,
};

enum {
    XMODEM = 1 << 0,
    YMODEM = 1 << 1,
    CRC = 1 << 2,
    GMODE = 1 << 3,
};

#ifndef __cplusplus

typedef unsigned int uint;

#ifdef _WIN32
// It would not get beyond 2 GB with those of the C library.
#define off_t __int64
#define fseeko _fseeki64
#define ftello _ftelli64
#define fstat _fstat64
#define stat _stat64
#endif

#ifdef _MSC_VER
#define THREAD_LOCAL __declspec(thread)
#else
#define THREAD_LOCAL _Thread_local
#endif

#define TRUE 1
#define FALSE 0
#define INT_TO_BOOL(value) ((value) != 0)
#define SLEEP(milliseconds) ((void)(milliseconds))
enum { LOG_ERR = 3, LOG_WARNING, LOG_NOTICE, LOG_INFO, LOG_DEBUG };

#define SAFECOPY(to, from) snprintf(to, sizeof(to), "%s", from)
#define SAFEPRINTF2(to, format, first, second) snprintf(to, sizeof(to), format, first, second)

uint16_t ucrc16(uint8_t byte, uint16_t crc);
uint32_t ucrc32(uint8_t byte, uint32_t crc);
uint32_t crc32_update(uint32_t crc, const void* data, size_t length);
#define ucrc32_4(bytes, crc) crc32_update(crc, bytes, 4)
uint32_t fcrc32(FILE* file, size_t length); // Of the first bytes; 0: of all.
const char* getfname(const char* path);

#define getfreediskspace(path, unit) UINT64_MAX // "Unlimited".

// For zmodem_recv_files() only, which knows no Unicode names and is not used.
#define fexist(path) FALSE
#define flength(path) 0
#define filelength(file) 0
#define setfdate(path, time) 0
#define byte_estimate_and_count_to_str(bytes, text, size, separator) ""

#endif
