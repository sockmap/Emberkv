#include "harness.h"
#include "support/fault.h"
#include "support/model.h"
#include "support/scratch.h"

#include <string.h>

enum { STEPS = 40, KEYS = 20, MAX_VALUE = 900, COMPACTION_INTERVAL = 9, SEED = 5 };

typedef struct outcome {
    model before;
    model after;
    size_t completed;
} outcome;

static char *directory;

static ember_status open_store(ember_db **out_db)
{
    ember_options options;
    ember_options_init(&options);
    options.segment_size = EMBER_MIN_SEGMENT_SIZE;
    return ember_open(directory, &options, out_db);
}

static void run_until_failure(ember_db *db, outcome *result)
{
    while (result->completed < STEPS) {
        model_step step = model_make_step(SEED, result->completed, KEYS, MAX_VALUE, COMPACTION_INTERVAL);
        result->after = result->before;
        model_apply(&result->after, &step);
        if (model_execute(db, &step) != EMBER_OK) {
            CHECK(fault_was_triggered());
            return;
        }
        result->before = result->after;
        ++result->completed;
    }
}

static uint64_t count_steps(void)
{
    outcome result = {0};
    ember_db *db;
    scratch_reset(directory);
    fault_arm(FAULT_NONE, 0);
    CHECK_STATUS(open_store(&db), EMBER_OK);
    run_until_failure(db, &result);
    CHECK(result.completed == STEPS);
    CHECK(model_matches(&result.before, db));
    CHECK_STATUS(ember_close(db), EMBER_OK);
    return fault_steps_taken();
}

static void check_reopened_state(outcome *result)
{
    ember_db *db;
    CHECK_STATUS(open_store(&db), EMBER_OK);
    if (!model_matches(&result->before, db)) {
        CHECK(model_matches(&result->after, db));
        result->before = result->after;
    }
    model_step extra = model_make_step(SEED + 1, 0, KEYS, MAX_VALUE, 0);
    CHECK_STATUS(model_execute(db, &extra), EMBER_OK);
    model_apply(&result->before, &extra);
    CHECK_STATUS(ember_compact(db), EMBER_OK);
    CHECK_STATUS(ember_close(db), EMBER_OK);
    CHECK_STATUS(open_store(&db), EMBER_OK);
    CHECK(model_matches(&result->before, db));
    CHECK_STATUS(ember_close(db), EMBER_OK);
}

static void halt_at_every_step(fault_loss loss)
{
    uint64_t total = count_steps();
    for (uint64_t step = 1; step <= total; ++step) {
        outcome result = {0};
        ember_db *db;
        scratch_reset(directory);
        fault_arm(FAULT_HALT, step);
        if (open_store(&db) == EMBER_OK) {
            run_until_failure(db, &result);
            ember_close(db);
        }
        CHECK(fault_was_triggered());
        fault_lose_unflushed_data(loss);
        fault_arm(FAULT_NONE, 0);
        check_reopened_state(&result);
    }
    printf("   %llu halt points\n", (unsigned long long)total);
}

static void stopping_at_any_step_keeps_acknowledged_writes(void)
{
    halt_at_every_step(FAULT_KEEP_UNFLUSHED);
}

static void losing_the_unflushed_tail_keeps_acknowledged_writes(void)
{
    halt_at_every_step(FAULT_DROP_UNFLUSHED);
}

static void zeroing_the_unflushed_tail_keeps_acknowledged_writes(void)
{
    halt_at_every_step(FAULT_ZERO_UNFLUSHED);
}

static void put_filler(ember_db *db, const char *key, ember_status expected)
{
    static const uint8_t value[3000] = {0};
    CHECK_STATUS(ember_put(db, key, 1, value, sizeof value), expected);
}

static void dying_after_a_rotation_is_not_a_clean_close(void)
{
    ember_db *db;
    ember_stats stats;
    ember_verify_report report;
    uint64_t steps_before;
    scratch_reset(directory);
    fault_arm(FAULT_NONE, 0);
    CHECK_STATUS(open_store(&db), EMBER_OK);
    put_filler(db, "a", EMBER_OK);
    steps_before = fault_steps_taken();
    put_filler(db, "b", EMBER_OK);
    uint64_t frame_write_step = fault_steps_taken() - 1;
    CHECK(frame_write_step > steps_before + 1);
    CHECK_STATUS(ember_close(db), EMBER_OK);

    scratch_reset(directory);
    fault_arm(FAULT_HALT, frame_write_step);
    CHECK_STATUS(open_store(&db), EMBER_OK);
    put_filler(db, "a", EMBER_OK);
    put_filler(db, "b", EMBER_IO_ERROR);
    ember_close(db);
    fault_lose_unflushed_data(FAULT_DROP_UNFLUSHED);
    fault_arm(FAULT_NONE, 0);

    CHECK_STATUS(ember_verify(directory, &report), EMBER_OK);
    CHECK(report.segments == 2 && report.frames == 1 && !report.clean_close);
    for (int pass = 0; pass < 2; ++pass) {
        CHECK_STATUS(open_store(&db), EMBER_OK);
        CHECK_STATUS(ember_get_stats(db, &stats), EMBER_OK);
        CHECK(stats.keys == 1 && stats.opened_after_clean_close == (pass == 1));
        CHECK_STATUS(ember_close(db), EMBER_OK);
    }
}

static bool handle_still_accepts_writes(ember_db *db)
{
    return ember_sync(db) != EMBER_FAILED;
}

static void a_single_failure_never_loses_or_invents_data(void)
{
    uint64_t total = count_steps();
    uint64_t resumed = 0;
    for (uint64_t step = 1; step <= total; ++step) {
        outcome result = {0};
        ember_db *db;
        scratch_reset(directory);
        fault_arm(FAULT_FAIL_ONCE, step);
        if (open_store(&db) == EMBER_OK) {
            run_until_failure(db, &result);
            CHECK(model_matches(&result.before, db));
            if (result.completed < STEPS && handle_still_accepts_writes(db)) {
                run_until_failure(db, &result);
                CHECK(result.completed == STEPS);
                CHECK(model_matches(&result.before, db));
                ++resumed;
            }
            ember_close(db);
        }
        fault_arm(FAULT_NONE, 0);
        check_reopened_state(&result);
    }
    CHECK(resumed > 0);
    printf("   %llu failure points, %llu resumed on the same handle\n", (unsigned long long)total,
           (unsigned long long)resumed);
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    directory = scratch_path("faults");
    if (strcmp(argv[1], "halt") == 0) {
        RUN(dying_after_a_rotation_is_not_a_clean_close);
        RUN(stopping_at_any_step_keeps_acknowledged_writes);
    } else if (strcmp(argv[1], "drop") == 0) {
        RUN(losing_the_unflushed_tail_keeps_acknowledged_writes);
    } else if (strcmp(argv[1], "zero") == 0) {
        RUN(zeroing_the_unflushed_tail_keeps_acknowledged_writes);
    } else {
        CHECK(strcmp(argv[1], "once") == 0);
        RUN(a_single_failure_never_loses_or_invents_data);
    }
    scratch_reset(directory);
    free(directory);
    return 0;
}
