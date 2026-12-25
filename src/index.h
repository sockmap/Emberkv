#ifndef EKV_INDEX_H
#define EKV_INDEX_H

#include "siphash.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct ekv_location {
    uint64_t offset;
    uint64_t sequence;
    uint32_t segment;
    uint32_t value_size;
} ekv_location;

typedef struct ekv_entry {
    ekv_location location;
    uint32_t key_size;
    uint8_t key[1];
} ekv_entry;

typedef struct ekv_slot {
    uint64_t hash;
    ekv_entry *entry;
} ekv_slot;

typedef struct ekv_index {
    ekv_slot *slots;
    size_t capacity;
    size_t count;
    ekv_hash_seed seed;
} ekv_index;

ekv_entry *ekv_entry_create(const void *key, size_t key_size, ekv_location location);

void ekv_index_init(ekv_index *index, ekv_hash_seed seed);
void ekv_index_destroy(ekv_index *index);
bool ekv_index_reserve(ekv_index *index, size_t additional);
ekv_entry *ekv_index_find(const ekv_index *index, const void *key, size_t key_size);
ekv_entry *ekv_index_insert(ekv_index *index, ekv_entry *entry);
ekv_entry *ekv_index_remove(ekv_index *index, const void *key, size_t key_size);

#endif
