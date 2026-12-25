#include "model.h"

#include "../harness.h"

#include <string.h>

enum { KEY_CAPACITY = 64 };

uint64_t random_next(random_source *source)
{
    source->state += 0x9E3779B97F4A7C15ull;
    uint64_t mixed = source->state;
    mixed = (mixed ^ (mixed >> 30)) * 0xBF58476D1CE4E5B9ull;
    mixed = (mixed ^ (mixed >> 27)) * 0x94D049BB133111EBull;
    return mixed ^ (mixed >> 31);
}

uint32_t random_below(random_source *source, uint32_t limit)
{
    return (uint32_t)(random_next(source) % limit);
}

static size_t make_key(uint32_t key, char out[KEY_CAPACITY])
{
    int prefix = snprintf(out, KEY_CAPACITY, "key-%03u-", key);
    CHECK(prefix > 0);
    size_t padding = key % 40;
    memset(out + prefix, 'x', padding);
    return (size_t)prefix + padding;
}

static void fill_value(uint8_t *out, uint64_t seed, uint32_t size)
{
    random_source source = {seed};
    for (uint32_t i = 0; i < size; i += 8) {
        uint64_t word = random_next(&source);
        memcpy(out + i, &word, size - i < 8 ? size - i : 8);
    }
}

model_step model_make_step(uint64_t seed, uint64_t index, uint32_t key_count, uint32_t max_value_size,
                           uint32_t compaction_interval)
{
    random_source source = {seed ^ (index * 0xD6E8FEB86659FD93ull)};
    model_step step = {0};
    step.is_compaction = compaction_interval > 0 && random_below(&source, compaction_interval) == 0;
    step.count = random_below(&source, 4) == 0 ? 1 + random_below(&source, MODEL_MAX_BATCH) : 1;
    for (size_t i = 0; i < step.count; ++i) {
        model_operation *operation = &step.operations[i];
        operation->key = random_below(&source, key_count);
        operation->is_delete = random_below(&source, 4) == 0;
        operation->value_seed = random_next(&source);
        operation->value_size = random_below(&source, max_value_size + 1);
    }
    return step;
}

void model_apply(model *expected, const model_step *step)
{
    if (step->is_compaction) {
        return;
    }
    for (size_t i = 0; i < step->count; ++i) {
        const model_operation *operation = &step->operations[i];
        expected->slots[operation->key].present = !operation->is_delete;
        expected->slots[operation->key].value_seed = operation->value_seed;
        expected->slots[operation->key].value_size = operation->value_size;
    }
}

static ember_status add_to_batch(ember_batch *batch, const model_operation *operation)
{
    char key[KEY_CAPACITY];
    size_t key_size = make_key(operation->key, key);
    if (operation->is_delete) {
        return ember_batch_delete(batch, key, key_size);
    }
    uint8_t *value = malloc((size_t)operation->value_size + 1);
    CHECK(value);
    fill_value(value, operation->value_seed, operation->value_size);
    ember_status status = ember_batch_put(batch, key, key_size, value, operation->value_size);
    free(value);
    return status;
}

ember_status model_execute(ember_db *db, const model_step *step)
{
    if (step->is_compaction) {
        return ember_compact(db);
    }
    ember_batch *batch;
    CHECK_STATUS(ember_batch_create(&batch), EMBER_OK);
    for (size_t i = 0; i < step->count; ++i) {
        CHECK_STATUS(add_to_batch(batch, &step->operations[i]), EMBER_OK);
    }
    ember_status status = ember_write(db, batch);
    ember_batch_destroy(batch);
    return status;
}

static bool value_matches(const void *actual, size_t actual_size, uint64_t seed, uint32_t size)
{
    if (actual_size != size) {
        return false;
    }
    uint8_t *expected = malloc((size_t)size + 1);
    CHECK(expected);
    fill_value(expected, seed, size);
    bool same = memcmp(expected, actual, size) == 0;
    free(expected);
    return same;
}

static bool lookups_match(const model *expected, ember_db *db, size_t *out_present)
{
    bool matches = true;
    *out_present = 0;
    for (uint32_t key = 0; key < MODEL_KEYS && matches; ++key) {
        char name[KEY_CAPACITY];
        void *value;
        size_t value_size;
        ember_status status = ember_get(db, name, make_key(key, name), &value, &value_size);
        if (expected->slots[key].present) {
            ++*out_present;
            matches = status == EMBER_OK && value_matches(value, value_size, expected->slots[key].value_seed,
                                                          expected->slots[key].value_size);
        } else {
            matches = status == EMBER_NOT_FOUND;
        }
        ember_free(value);
    }
    return matches;
}

static bool iteration_matches(const model *expected, ember_db *db, size_t present)
{
    ember_iterator *iterator;
    const void *key;
    const void *value;
    size_t key_size;
    size_t value_size;
    size_t visited = 0;
    int previous = -1;
    bool matches = true;
    CHECK_STATUS(ember_iterator_create(db, NULL, 0, &iterator), EMBER_OK);
    while (matches && ember_iterator_next(iterator, &key, &key_size, &value, &value_size) == EMBER_OK) {
        char name[KEY_CAPACITY];
        int index = atoi((const char *)key + 4);
        matches = index > previous && index < MODEL_KEYS && expected->slots[index].present &&
                  make_key((uint32_t)index, name) == key_size && memcmp(name, key, key_size) == 0 &&
                  value_matches(value, value_size, expected->slots[index].value_seed,
                                expected->slots[index].value_size);
        previous = index;
        ++visited;
    }
    ember_iterator_destroy(iterator);
    return matches && visited == present;
}

bool model_matches(const model *expected, ember_db *db)
{
    size_t present;
    ember_stats stats;
    CHECK_STATUS(ember_get_stats(db, &stats), EMBER_OK);
    return lookups_match(expected, db, &present) && stats.keys == present &&
           iteration_matches(expected, db, present);
}
