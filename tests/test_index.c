#include "harness.h"
#include "index.h"

#include <string.h>

static const ekv_hash_seed seed = {11, 22};

static ekv_location at(uint64_t offset)
{
    ekv_location location = {offset, 0, 0, 0};
    return location;
}

static void put(ekv_index *index, uint32_t key, uint64_t offset)
{
    CHECK(ekv_index_reserve(index, 1));
    ekv_entry *entry = ekv_entry_create(&key, sizeof key, at(offset));
    CHECK(entry);
    free(ekv_index_insert(index, entry));
}

static void empty_index_finds_nothing(void)
{
    ekv_index index;
    ekv_index_init(&index, seed);
    CHECK(!ekv_index_find(&index, "a", 1));
    CHECK(!ekv_index_remove(&index, "a", 1));
    ekv_index_destroy(&index);
}

static void insert_returns_the_replaced_entry(void)
{
    ekv_index index;
    ekv_index_init(&index, seed);
    CHECK(ekv_index_reserve(&index, 2));
    ekv_entry *first = ekv_entry_create("k", 1, at(1));
    ekv_entry *second = ekv_entry_create("k", 1, at(2));
    CHECK(!ekv_index_insert(&index, first));
    CHECK(ekv_index_insert(&index, second) == first);
    CHECK(index.count == 1);
    CHECK(ekv_index_find(&index, "k", 1)->location.offset == 2);
    CHECK(!ekv_index_find(&index, "k\0", 2));
    free(first);
    ekv_index_destroy(&index);
}

static void random_inserts_and_removes_match_an_array(void)
{
    enum { KEYS = 3000, STEPS = 200000 };
    static uint64_t expected[KEYS];
    memset(expected, 0, sizeof expected);
    ekv_index index;
    ekv_index_init(&index, seed);
    uint32_t state = 12345;
    size_t live = 0;
    for (uint64_t step = 1; step <= STEPS; ++step) {
        state = state * 1664525u + 1013904223u;
        uint32_t key = (state >> 8) % KEYS;
        if (state >> 31) {
            ekv_entry *removed = ekv_index_remove(&index, &key, sizeof key);
            CHECK((removed != NULL) == (expected[key] != 0));
            live -= removed != NULL;
            free(removed);
            expected[key] = 0;
        } else {
            live += expected[key] == 0;
            put(&index, key, step);
            expected[key] = step;
        }
        CHECK(index.count == live);
    }
    for (uint32_t key = 0; key < KEYS; ++key) {
        ekv_entry *entry = ekv_index_find(&index, &key, sizeof key);
        CHECK((entry ? entry->location.offset : 0) == expected[key]);
    }
    ekv_index_destroy(&index);
}

int main(void)
{
    RUN(empty_index_finds_nothing);
    RUN(insert_returns_the_replaced_entry);
    RUN(random_inserts_and_removes_match_an_array);
    return 0;
}
