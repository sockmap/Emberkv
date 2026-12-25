#include "crc32c.h"
#include "harness.h"
#include "siphash.h"

#include <string.h>

static uint32_t crc_of(const void *data, size_t size)
{
    uint32_t fast = ekv_crc32c_extend(0, data, size);
    CHECK(fast == ekv_crc32c_extend_portable(0, data, size));
    return fast;
}

static void crc32c_matches_published_vectors(void)
{
    uint8_t block[32];
    CHECK(crc_of("", 0) == 0);
    CHECK(crc_of("123456789", 9) == 0xE3069283u);
    memset(block, 0x00, sizeof block);
    CHECK(crc_of(block, sizeof block) == 0x8A9136AAu);
    memset(block, 0xFF, sizeof block);
    CHECK(crc_of(block, sizeof block) == 0x62A8AB43u);
    for (int i = 0; i < 32; ++i) {
        block[i] = (uint8_t)i;
    }
    CHECK(crc_of(block, sizeof block) == 0x46DD794Eu);
    for (int i = 0; i < 32; ++i) {
        block[i] = (uint8_t)(31 - i);
    }
    CHECK(crc_of(block, sizeof block) == 0x113FDB5Cu);
}

static void crc32c_can_be_computed_in_pieces(void)
{
    uint8_t data[257];
    for (size_t i = 0; i < sizeof data; ++i) {
        data[i] = (uint8_t)(i * 31 + 7);
    }
    uint32_t whole = crc_of(data, sizeof data);
    for (size_t split = 0; split <= sizeof data; ++split) {
        uint32_t partial = ekv_crc32c_extend(0, data, split);
        CHECK(ekv_crc32c_extend(partial, data + split, sizeof data - split) == whole);
        partial = ekv_crc32c_extend_portable(0, data, split);
        CHECK(ekv_crc32c_extend_portable(partial, data + split, sizeof data - split) == whole);
    }
}

static void siphash_matches_reference_vectors(void)
{
    ekv_hash_seed seed = {0x0706050403020100ull, 0x0f0e0d0c0b0a0908ull};
    uint8_t input[15];
    for (int i = 0; i < 15; ++i) {
        input[i] = (uint8_t)i;
    }
    CHECK(ekv_siphash(seed, input, 0) == 0x726fdb47dd0e0e31ull);
    CHECK(ekv_siphash(seed, input, 1) == 0x74f839c593dc67fdull);
    CHECK(ekv_siphash(seed, input, 8) == 0x93f5f5799a932462ull);
    CHECK(ekv_siphash(seed, input, 15) == 0xa129ca6149be45e5ull);
}

int main(void)
{
    RUN(crc32c_matches_published_vectors);
    RUN(crc32c_can_be_computed_in_pieces);
    RUN(siphash_matches_reference_vectors);
    return 0;
}
