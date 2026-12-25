#include "store.h"

#include <stdlib.h>
#include <string.h>

typedef struct iterator_key {
    uint8_t *data;
    size_t size;
} iterator_key;

struct ember_iterator {
    ember_db *db;
    iterator_key *keys;
    size_t count;
    size_t position;
    void *value;
};

static int compare_keys(const void *left, const void *right)
{
    const iterator_key *a = left;
    const iterator_key *b = right;
    size_t shared = a->size < b->size ? a->size : b->size;
    int order = memcmp(a->data, b->data, shared);
    if (order != 0) {
        return order;
    }
    return (a->size > b->size) - (a->size < b->size);
}

static bool has_prefix(const ekv_entry *entry, const void *prefix, size_t prefix_size)
{
    return entry->key_size >= prefix_size && (prefix_size == 0 || memcmp(entry->key, prefix, prefix_size) == 0);
}

static size_t count_matches(const ekv_index *index, const void *prefix, size_t prefix_size)
{
    size_t matches = 0;
    for (size_t i = 0; i < index->capacity; ++i) {
        const ekv_entry *entry = index->slots[i].entry;
        matches += entry && has_prefix(entry, prefix, prefix_size);
    }
    return matches;
}

static ember_status copy_key(ember_iterator *iterator, const ekv_entry *entry)
{
    iterator_key key = {malloc(entry->key_size), entry->key_size};
    if (!key.data) {
        return EMBER_NO_MEMORY;
    }
    memcpy(key.data, entry->key, entry->key_size);
    iterator->keys[iterator->count++] = key;
    return EMBER_OK;
}

static ember_status snapshot_keys(ember_iterator *iterator, const ekv_index *index, const void *prefix,
                                  size_t prefix_size)
{
    size_t matches = count_matches(index, prefix, prefix_size);
    if (matches == 0) {
        return EMBER_OK;
    }
    iterator->keys = calloc(matches, sizeof *iterator->keys);
    if (!iterator->keys) {
        return EMBER_NO_MEMORY;
    }
    ember_status status = EMBER_OK;
    for (size_t i = 0; i < index->capacity && status == EMBER_OK; ++i) {
        const ekv_entry *entry = index->slots[i].entry;
        if (entry && has_prefix(entry, prefix, prefix_size)) {
            status = copy_key(iterator, entry);
        }
    }
    return status;
}

ember_status ember_iterator_create(ember_db *db, const void *prefix, size_t prefix_size,
                                   ember_iterator **out_iterator)
{
    if (!db || !out_iterator || (!prefix && prefix_size > 0)) {
        return EMBER_INVALID_ARGUMENT;
    }
    *out_iterator = NULL;
    ember_iterator *iterator = calloc(1, sizeof *iterator);
    if (!iterator) {
        return EMBER_NO_MEMORY;
    }
    iterator->db = db;
    ekv_rwlock_lock_shared(&db->lock);
    ember_status status = snapshot_keys(iterator, &db->index, prefix, prefix_size);
    ekv_rwlock_unlock_shared(&db->lock);
    if (status != EMBER_OK) {
        ember_iterator_destroy(iterator);
        return status;
    }
    if (iterator->count > 0) {
        qsort(iterator->keys, iterator->count, sizeof *iterator->keys, compare_keys);
    }
    *out_iterator = iterator;
    return EMBER_OK;
}

ember_status ember_iterator_next(ember_iterator *iterator, const void **out_key, size_t *out_key_size,
                                 const void **out_value, size_t *out_value_size)
{
    if (!iterator || !out_key || !out_key_size || !out_value || !out_value_size) {
        return EMBER_INVALID_ARGUMENT;
    }
    while (iterator->position < iterator->count) {
        const iterator_key *key = &iterator->keys[iterator->position++];
        ember_free(iterator->value);
        ember_status status = ember_get(iterator->db, key->data, key->size, &iterator->value, out_value_size);
        if (status != EMBER_NOT_FOUND) {
            *out_key = key->data;
            *out_key_size = key->size;
            *out_value = iterator->value;
            return status;
        }
    }
    return EMBER_NOT_FOUND;
}

static void release_key(iterator_key *key)
{
    uint8_t *data = key->data;
    key->data = NULL;
    free(data);
}

void ember_iterator_destroy(ember_iterator *iterator)
{
    if (!iterator) {
        return;
    }
    for (size_t i = 0; i < iterator->count; ++i) {
        release_key(&iterator->keys[i]);
    }
    free(iterator->keys);
    ember_free(iterator->value);
    free(iterator);
}
