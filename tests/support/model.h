#ifndef EKV_TEST_MODEL_H
#define EKV_TEST_MODEL_H

#include "emberkv/emberkv.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { MODEL_KEYS = 256, MODEL_MAX_BATCH = 8 };

typedef struct model_operation {
    uint32_t key;
    bool is_delete;
    uint64_t value_seed;
    uint32_t value_size;
} model_operation;

typedef struct model_step {
    bool is_compaction;
    size_t count;
    model_operation operations[MODEL_MAX_BATCH];
} model_step;

typedef struct model {
    struct {
        bool present;
        uint64_t value_seed;
        uint32_t value_size;
    } slots[MODEL_KEYS];
} model;

typedef struct random_source {
    uint64_t state;
} random_source;

uint64_t random_next(random_source *source);
uint32_t random_below(random_source *source, uint32_t limit);

model_step model_make_step(uint64_t seed, uint64_t index, uint32_t key_count, uint32_t max_value_size,
                           uint32_t compaction_interval);
void model_apply(model *expected, const model_step *step);
ember_status model_execute(ember_db *db, const model_step *step);
bool model_matches(const model *expected, ember_db *db);

#endif
