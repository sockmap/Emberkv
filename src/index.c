#include "index.h"

#include <stdlib.h>
#include <string.h>

#define MIN_CAPACITY 16

ekv_entry *ekv_entry_create(const void *key, size_t key_size, ekv_location location)
{
    ekv_entry *entry = malloc(sizeof *entry + key_size);
    if (!entry) {
        return NULL;
    }
    entry->location = location;
    entry->key_size = (uint32_t)key_size;
    memcpy(entry->key, key, key_size);
    return entry;
}

void ekv_index_init(ekv_index *index, ekv_hash_seed seed)
{
    memset(index, 0, sizeof *index);
    index->seed = seed;
}

static void release_slot(ekv_slot *slot)
{
    ekv_entry *entry = slot->entry;
    slot->entry = NULL;
    free(entry);
}

void ekv_index_destroy(ekv_index *index)
{
    for (size_t i = 0; i < index->capacity; ++i) {
        release_slot(&index->slots[i]);
    }
    free(index->slots);
    index->slots = NULL;
    index->capacity = 0;
    index->count = 0;
}

static size_t free_slot_for(const ekv_slot *slots, size_t capacity, uint64_t hash)
{
    size_t position = (size_t)hash & (capacity - 1);
    while (slots[position].entry) {
        position = (position + 1) & (capacity - 1);
    }
    return position;
}

static bool resize(ekv_index *index, size_t capacity)
{
    ekv_slot *slots = calloc(capacity, sizeof *slots);
    if (!slots) {
        return false;
    }
    for (size_t i = 0; i < index->capacity; ++i) {
        ekv_slot slot = index->slots[i];
        if (slot.entry) {
            slots[free_slot_for(slots, capacity, slot.hash)] = slot;
        }
    }
    free(index->slots);
    index->slots = slots;
    index->capacity = capacity;
    return true;
}

bool ekv_index_reserve(ekv_index *index, size_t additional)
{
    if (additional > SIZE_MAX / 64 - index->count) {
        return false;
    }
    size_t needed = index->count + additional;
    size_t capacity = index->capacity ? index->capacity : MIN_CAPACITY;
    while (needed > capacity / 4 * 3) {
        capacity *= 2;
    }
    return capacity == index->capacity || resize(index, capacity);
}

static bool slot_matches(const ekv_slot *slot, uint64_t hash, const void *key, size_t key_size)
{
    return slot->hash == hash && slot->entry->key_size == key_size &&
           memcmp(slot->entry->key, key, key_size) == 0;
}

static ekv_slot *locate(const ekv_index *index, uint64_t hash, const void *key, size_t key_size)
{
    if (index->count == 0) {
        return NULL;
    }
    size_t mask = index->capacity - 1;
    for (size_t position = (size_t)hash & mask;; position = (position + 1) & mask) {
        ekv_slot *slot = &index->slots[position];
        if (!slot->entry) {
            return NULL;
        }
        if (slot_matches(slot, hash, key, key_size)) {
            return slot;
        }
    }
}

ekv_entry *ekv_index_find(const ekv_index *index, const void *key, size_t key_size)
{
    ekv_slot *slot = locate(index, ekv_siphash(index->seed, key, key_size), key, key_size);
    return slot ? slot->entry : NULL;
}

ekv_entry *ekv_index_insert(ekv_index *index, ekv_entry *entry)
{
    uint64_t hash = ekv_siphash(index->seed, entry->key, entry->key_size);
    ekv_slot *existing = locate(index, hash, entry->key, entry->key_size);
    if (existing) {
        ekv_entry *replaced = existing->entry;
        existing->entry = entry;
        return replaced;
    }
    ekv_slot *slot = &index->slots[free_slot_for(index->slots, index->capacity, hash)];
    slot->hash = hash;
    slot->entry = entry;
    ++index->count;
    return NULL;
}

static bool can_move_into_gap(size_t home, size_t gap, size_t position)
{
    if (gap <= position) {
        return home <= gap || home > position;
    }
    return home <= gap && home > position;
}

static void close_gap(ekv_index *index, size_t gap)
{
    size_t mask = index->capacity - 1;
    size_t position = (gap + 1) & mask;
    while (index->slots[position].entry) {
        size_t home = (size_t)index->slots[position].hash & mask;
        if (can_move_into_gap(home, gap, position)) {
            index->slots[gap] = index->slots[position];
            gap = position;
        }
        position = (position + 1) & mask;
    }
    index->slots[gap].entry = NULL;
    index->slots[gap].hash = 0;
}

ekv_entry *ekv_index_remove(ekv_index *index, const void *key, size_t key_size)
{
    ekv_slot *slot = locate(index, ekv_siphash(index->seed, key, key_size), key, key_size);
    if (!slot) {
        return NULL;
    }
    ekv_entry *removed = slot->entry;
    close_gap(index, (size_t)(slot - index->slots));
    --index->count;
    return removed;
}
