#include "siphash.h"

#include "bytes.h"

typedef struct sip_state {
    uint64_t v0;
    uint64_t v1;
    uint64_t v2;
    uint64_t v3;
} sip_state;

static uint64_t rotate_left(uint64_t value, int bits)
{
    return (value << bits) | (value >> (64 - bits));
}

static void sip_rounds(sip_state *s, int rounds)
{
    for (int i = 0; i < rounds; ++i) {
        s->v0 += s->v1;
        s->v1 = rotate_left(s->v1, 13) ^ s->v0;
        s->v0 = rotate_left(s->v0, 32);
        s->v2 += s->v3;
        s->v3 = rotate_left(s->v3, 16) ^ s->v2;
        s->v0 += s->v3;
        s->v3 = rotate_left(s->v3, 21) ^ s->v0;
        s->v2 += s->v1;
        s->v1 = rotate_left(s->v1, 17) ^ s->v2;
        s->v2 = rotate_left(s->v2, 32);
    }
}

static void absorb(sip_state *s, uint64_t word)
{
    s->v3 ^= word;
    sip_rounds(s, 2);
    s->v0 ^= word;
}

uint64_t ekv_siphash(ekv_hash_seed seed, const void *data, size_t size)
{
    const uint8_t *bytes = data;
    sip_state s = {
        0x736f6d6570736575ull ^ seed.low,
        0x646f72616e646f6dull ^ seed.high,
        0x6c7967656e657261ull ^ seed.low,
        0x7465646279746573ull ^ seed.high,
    };
    size_t whole = size - size % 8;
    for (size_t i = 0; i < whole; i += 8) {
        absorb(&s, ekv_load_u64(bytes + i));
    }
    uint64_t last = (uint64_t)size << 56;
    for (size_t i = whole; i < size; ++i) {
        last |= (uint64_t)bytes[i] << (8 * (i - whole));
    }
    absorb(&s, last);
    s.v2 ^= 0xff;
    sip_rounds(&s, 4);
    return s.v0 ^ s.v1 ^ s.v2 ^ s.v3;
}
