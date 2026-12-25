#include "crc32c.h"

#include <stdbool.h>
#include <string.h>

#if defined(_M_X64)
#include <intrin.h>
#include <nmmintrin.h>
#define EKV_HAS_SSE42_PATH 1
#endif

static const uint32_t nibble_table[16] = {
    0x00000000u, 0x105EC76Fu, 0x20BD8EDEu, 0x30E349B1u,
    0x417B1DBCu, 0x5125DAD3u, 0x61C69362u, 0x7198540Du,
    0x82F63B78u, 0x92A8FC17u, 0xA24BB5A6u, 0xB21572C9u,
    0xC38D26C4u, 0xD3D3E1ABu, 0xE330A81Au, 0xF36E6F75u,
};

uint32_t ekv_crc32c_extend_portable(uint32_t crc, const void *data, size_t size)
{
    const uint8_t *bytes = data;
    uint32_t state = ~crc;
    for (size_t i = 0; i < size; ++i) {
        state ^= bytes[i];
        state = (state >> 4) ^ nibble_table[state & 0x0F];
        state = (state >> 4) ^ nibble_table[state & 0x0F];
    }
    return ~state;
}

#if defined(EKV_HAS_SSE42_PATH)
static bool cpu_has_sse42(void)
{
    int registers[4];
    __cpuid(registers, 1);
    return (registers[2] & (1 << 20)) != 0;
}

static uint32_t extend_sse42(uint32_t crc, const void *data, size_t size)
{
    const uint8_t *bytes = data;
    uint64_t state = (uint32_t)~crc;
    while (size >= sizeof(uint64_t)) {
        uint64_t word;
        memcpy(&word, bytes, sizeof word);
        state = _mm_crc32_u64(state, word);
        bytes += sizeof word;
        size -= sizeof word;
    }
    uint32_t tail_state = (uint32_t)state;
    while (size > 0) {
        tail_state = _mm_crc32_u8(tail_state, *bytes);
        ++bytes;
        --size;
    }
    return ~tail_state;
}
#endif

uint32_t ekv_crc32c_extend(uint32_t crc, const void *data, size_t size)
{
#if defined(EKV_HAS_SSE42_PATH)
    static volatile long support = -1;
    if (support < 0) {
        _InterlockedExchange(&support, cpu_has_sse42() ? 1 : 0);
    }
    if (support == 1) {
        return extend_sse42(crc, data, size);
    }
#endif
    return ekv_crc32c_extend_portable(crc, data, size);
}
