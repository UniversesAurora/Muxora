#pragma once

// What the engine takes from the libraries of Synchronet. Include it before
// zmodem.h.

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

enum { NOINP = -1 }; // Nothing was received in time.

#ifndef __cplusplus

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
