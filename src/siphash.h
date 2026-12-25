#ifndef EKV_SIPHASH_H
#define EKV_SIPHASH_H

#include <stddef.h>
#include <stdint.h>

typedef struct ekv_hash_seed {
    uint64_t low;
    uint64_t high;
} ekv_hash_seed;

uint64_t ekv_siphash(ekv_hash_seed seed, const void *data, size_t size);

#endif
