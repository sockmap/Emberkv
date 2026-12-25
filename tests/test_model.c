#include "harness.h"
#include "support/model.h"
#include "support/scratch.h"

static ember_db *open_with(const char *path, uint64_t segment_size)
{
    ember_options options;
    ember_db *db;
    ember_options_init(&options);
    options.sync_mode = EMBER_SYNC_NONE;
    options.segment_size = segment_size;
    CHECK_STATUS(ember_open(path, &options, &db), EMBER_OK);
    return db;
}

static void run_seed(uint64_t seed, uint64_t steps, uint64_t segment_size, uint32_t max_value_size)
{
    char *path = scratch_path("model");
    model expected = {0};
    random_source source = {seed};
    ember_db *db = open_with(path, segment_size);
    for (uint64_t i = 0; i < steps; ++i) {
        model_step step = model_make_step(seed, i, MODEL_KEYS, max_value_size, 400);
        CHECK_STATUS(model_execute(db, &step), EMBER_OK);
        model_apply(&expected, &step);
        if (random_below(&source, 250) == 0) {
            CHECK(model_matches(&expected, db));
            CHECK_STATUS(ember_close(db), EMBER_OK);
            db = open_with(path, segment_size);
            CHECK(model_matches(&expected, db));
        }
    }
    CHECK(model_matches(&expected, db));
    CHECK_STATUS(ember_close(db), EMBER_OK);
    ember_verify_report report;
    CHECK_STATUS(ember_verify(path, &report), EMBER_OK);
    CHECK(report.clean_close && report.torn_tail_bytes == 0);
    scratch_reset(path);
    free(path);
}

static void random_histories_match_the_reference_map(void)
{
    for (uint64_t seed = 1; seed <= 8; ++seed) {
        run_seed(seed, 3000, seed % 2 ? 4096 : 65536, seed % 3 ? 200 : 3000);
    }
}

static void large_values_match_the_reference_map(void)
{
    run_seed(99, 600, 1024 * 1024, 300000);
}

int main(void)
{
    RUN(random_histories_match_the_reference_map);
    RUN(large_values_match_the_reference_map);
    return 0;
}
