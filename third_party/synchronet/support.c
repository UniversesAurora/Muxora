#include "support.h"

uint16_t ucrc16(uint8_t byte, uint16_t crc)
{
    crc ^= (uint16_t)(byte << 8);
    for (int bit = 0; bit < 8; ++bit)
        crc = (uint16_t)(crc & 0x8000 ? crc << 1 ^ 0x1021 : crc << 1);
    return crc;
}

// Four bits at a time.
uint32_t ucrc32(uint8_t byte, uint32_t crc)
{
    static const uint32_t table[16] = {0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
                                       0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C};
    crc ^= byte;
    crc = crc >> 4 ^ table[crc & 0xF];
    return crc >> 4 ^ table[crc & 0xF];
}

uint32_t crc32_update(uint32_t crc, const void* data, size_t length)
{
    const uint8_t* bytes = data;
    for (size_t i = 0; i < length; ++i)
        crc = ucrc32(bytes[i], crc);
    return crc;
}

uint32_t fcrc32(FILE* file, size_t length)
{
    uint8_t bytes[16 * 1024];
    uint32_t crc = 0xFFFFFFFF;
    size_t left = length == 0 ? SIZE_MAX : length;
    rewind(file);
    while (left > 0) {
        const size_t count = fread(bytes, 1, left < sizeof(bytes) ? left : sizeof(bytes), file);
        if (count == 0)
            break;
        crc = crc32_update(crc, bytes, count);
        left -= count;
    }
    return ~crc;
}

const char* getfname(const char* path)
{
    const char* name = path;
    for (; *path; ++path) {
        if (*path == '/' || *path == '\\')
            name = path + 1;
    }
    return name;
}
