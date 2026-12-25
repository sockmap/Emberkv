#include "bytes.h"
#include "format.h"
#include "harness.h"
#include "support/model.h"
#include "support/scratch.h"

#include <windows.h>

#include <string.h>

enum { MAX_STEPS = 64, KEY_COUNT = 12 };

typedef struct recorded_log {
    char *path;
    char *segment_path;
    scratch_file bytes;
    size_t steps;
    size_t frame_ends[MAX_STEPS + 1];
    model states[MAX_STEPS + 1];
} recorded_log;

static recorded_log recording;

static ember_options quick_options(void)
{
    ember_options options;
    ember_options_init(&options);
    options.sync_mode = EMBER_SYNC_NONE;
    return options;
}

static ember_options read_only_options(void)
{
    ember_options options = quick_options();
    options.read_only = true;
    return options;
}

static ember_status try_open(const char *path, ember_options options, ember_db **out_db)
{
    return ember_open(path, &options, out_db);
}

static ember_stats stats_of(ember_db *db)
{
    ember_stats stats;
    CHECK_STATUS(ember_get_stats(db, &stats), EMBER_OK);
    return stats;
}

static void record_log(const char *name, size_t steps, uint32_t max_value_size)
{
    ember_db *db;
    memset(&recording, 0, sizeof recording);
    recording.path = scratch_path(name);
    recording.segment_path = scratch_join(recording.path, "0000000000000001.seg");
    recording.steps = steps;
    recording.frame_ends[0] = EKV_SEGMENT_HEADER_SIZE;
    CHECK_STATUS(try_open(recording.path, quick_options(), &db), EMBER_OK);
    for (size_t i = 0; i < steps; ++i) {
        model_step step = model_make_step(7, i, KEY_COUNT, max_value_size, 0);
        CHECK_STATUS(model_execute(db, &step), EMBER_OK);
        recording.states[i + 1] = recording.states[i];
        model_apply(&recording.states[i + 1], &step);
        recording.frame_ends[i + 1] = (size_t)stats_of(db).total_bytes;
    }
    CHECK_STATUS(ember_close(db), EMBER_OK);
    recording.bytes = scratch_read(recording.segment_path);
    CHECK(recording.bytes.size == recording.frame_ends[steps] + EKV_FRAME_HEADER_SIZE);
}

static void release_log(void)
{
    scratch_reset(recording.path);
    scratch_file_free(&recording.bytes);
    free(recording.segment_path);
    free(recording.path);
}

static size_t complete_steps_within(size_t size)
{
    size_t step = 0;
    while (step < recording.steps && recording.frame_ends[step + 1] <= size) {
        ++step;
    }
    return step;
}

static void check_recovered_store(size_t expected_step, uint64_t expected_discard)
{
    ember_db *db;
    ember_verify_report report;
    CHECK_STATUS(ember_verify(recording.path, &report), EMBER_OK);
    CHECK(report.torn_tail_bytes == expected_discard);
    CHECK_STATUS(try_open(recording.path, quick_options(), &db), EMBER_OK);
    CHECK(stats_of(db).discarded_tail_bytes == expected_discard);
    CHECK(model_matches(&recording.states[expected_step], db));

    model continued = recording.states[expected_step];
    model_step extra = model_make_step(8, expected_step, KEY_COUNT, 40, 0);
    CHECK_STATUS(model_execute(db, &extra), EMBER_OK);
    model_apply(&continued, &extra);
    CHECK_STATUS(ember_close(db), EMBER_OK);
    CHECK_STATUS(try_open(recording.path, quick_options(), &db), EMBER_OK);
    CHECK(stats_of(db).discarded_tail_bytes == 0);
    CHECK(model_matches(&continued, db));
    CHECK_STATUS(ember_close(db), EMBER_OK);
}

static void truncation_at_every_offset_keeps_all_complete_writes(void)
{
    record_log("truncate", 20, 60);
    for (size_t size = 0; size <= recording.bytes.size; ++size) {
        scratch_write(recording.segment_path, recording.bytes.data, size);
        if (size < EKV_SEGMENT_HEADER_SIZE) {
            ember_db *db;
            CHECK_STATUS(try_open(recording.path, quick_options(), &db), EMBER_CORRUPT);
            continue;
        }
        size_t step = complete_steps_within(size);
        bool whole = size == recording.bytes.size;
        check_recovered_store(step, whole ? 0 : size - recording.frame_ends[step]);
    }
    printf("   %zu offsets\n", recording.bytes.size + 1);
    release_log();
}

static void flip_bit(size_t bit)
{
    recording.bytes.data[bit / 8] ^= (uint8_t)(1u << (bit % 8));
}

static void every_flipped_bit_is_detected(void)
{
    record_log("flip", 14, 30);
    size_t data_end = recording.frame_ends[recording.steps];
    for (size_t bit = 0; bit < recording.bytes.size * 8; ++bit) {
        ember_db *db;
        ember_verify_report report;
        flip_bit(bit);
        scratch_write(recording.segment_path, recording.bytes.data, recording.bytes.size);
        flip_bit(bit);
        if (bit / 8 < data_end) {
            CHECK_STATUS(ember_verify(recording.path, &report), EMBER_CORRUPT);
            CHECK(report.damaged_segment == 1 && report.damaged_offset <= bit / 8);
            CHECK_STATUS(try_open(recording.path, read_only_options(), &db), EMBER_CORRUPT);
        } else {
            CHECK_STATUS(try_open(recording.path, read_only_options(), &db), EMBER_OK);
            CHECK(stats_of(db).discarded_tail_bytes == EKV_FRAME_HEADER_SIZE);
            CHECK(model_matches(&recording.states[recording.steps], db));
            CHECK_STATUS(ember_close(db), EMBER_OK);
        }
    }
    printf("   %zu bits\n", recording.bytes.size * 8);
    release_log();
}

static void damaged_logs_are_left_untouched_by_default(void)
{
    ember_db *db;
    record_log("untouched", 10, 30);
    flip_bit(recording.frame_ends[4] * 8 + 3);
    scratch_write(recording.segment_path, recording.bytes.data, recording.bytes.size);
    CHECK_STATUS(try_open(recording.path, quick_options(), &db), EMBER_CORRUPT);
    scratch_file after = scratch_read(recording.segment_path);
    CHECK(after.size == recording.bytes.size && memcmp(after.data, recording.bytes.data, after.size) == 0);
    scratch_file_free(&after);

    ember_options prefix = quick_options();
    prefix.recovery_mode = EMBER_RECOVER_PREFIX;
    CHECK_STATUS(try_open(recording.path, prefix, &db), EMBER_OK);
    CHECK(stats_of(db).discarded_tail_bytes == recording.bytes.size - recording.frame_ends[4]);
    CHECK(model_matches(&recording.states[4], db));
    CHECK_STATUS(ember_close(db), EMBER_OK);
    CHECK_STATUS(try_open(recording.path, quick_options(), &db), EMBER_OK);
    CHECK_STATUS(ember_close(db), EMBER_OK);
    release_log();
}

static void garbage_after_the_log_is_discarded(void)
{
    record_log("garbage", 12, 60);
    size_t size = recording.frame_ends[recording.steps];
    uint8_t *padded = malloc(size + 5000);
    CHECK(padded);
    for (int pattern = 0; pattern < 3; ++pattern) {
        random_source noise = {(uint64_t)pattern};
        memcpy(padded, recording.bytes.data, size);
        for (size_t i = 0; i < 5000; ++i) {
            padded[size + i] = pattern == 0 ? 0 : pattern == 1 ? 0xFF : (uint8_t)random_next(&noise);
        }
        scratch_write(recording.segment_path, padded, size + 5000);
        check_recovered_store(recording.steps, 5000);
    }
    free(padded);
    release_log();
}

static void values_holding_a_copy_of_the_log_do_not_confuse_recovery(void)
{
    ember_db *db;
    record_log("nested", 12, 60);
    CHECK_STATUS(try_open(recording.path, quick_options(), &db), EMBER_OK);
    CHECK_STATUS(ember_put(db, "log", 3, recording.bytes.data, recording.bytes.size), EMBER_OK);
    uint64_t end = stats_of(db).total_bytes;
    CHECK_STATUS(ember_close(db), EMBER_OK);
    scratch_file grown = scratch_read(recording.segment_path);
    scratch_write(recording.segment_path, grown.data, (size_t)end - 1);
    scratch_file_free(&grown);
    check_recovered_store(recording.steps, end - 1 - recording.bytes.size);
    release_log();
}

static char *build_segmented_store(const char *name, char names[][64], size_t limit, size_t *out_count)
{
    char *path = scratch_path(name);
    ember_options options = quick_options();
    ember_db *db;
    options.segment_size = EMBER_MIN_SEGMENT_SIZE;
    CHECK_STATUS(ember_open(path, &options, &db), EMBER_OK);
    for (uint64_t i = 0; i < 120; ++i) {
        model_step step = model_make_step(3, i, MODEL_KEYS, 150, 0);
        CHECK_STATUS(model_execute(db, &step), EMBER_OK);
    }
    CHECK_STATUS(ember_close(db), EMBER_OK);
    *out_count = scratch_list_segments(path, names, limit);
    CHECK(*out_count >= 4);
    return path;
}

static size_t last_frame_offset(const scratch_file *segment)
{
    size_t offset = EKV_SEGMENT_HEADER_SIZE;
    size_t previous = offset;
    while (offset < segment->size) {
        previous = offset;
        offset += EKV_FRAME_HEADER_SIZE + ekv_load_u32(segment->data + offset + 20);
    }
    return previous;
}

static void expect_corrupt(const char *path)
{
    ember_db *db;
    ember_verify_report report;
    ember_options prefix = quick_options();
    prefix.recovery_mode = EMBER_RECOVER_PREFIX;
    CHECK_STATUS(ember_verify(path, &report), EMBER_CORRUPT);
    CHECK_STATUS(try_open(path, quick_options(), &db), EMBER_CORRUPT);
    CHECK_STATUS(ember_open(path, &prefix, &db), EMBER_CORRUPT);
}

static void sealed_segments_may_not_lose_anything(void)
{
    char names[64][64];
    size_t count;
    char *path = build_segmented_store("sealed", names, 64, &count);
    for (size_t i = 0; i + 1 < count; ++i) {
        char *segment_path = scratch_join(path, names[i]);
        scratch_file original = scratch_read(segment_path);

        CHECK(DeleteFileA(segment_path));
        expect_corrupt(path);
        scratch_write(segment_path, original.data, last_frame_offset(&original));
        expect_corrupt(path);
        scratch_write(segment_path, original.data, original.size - 1);
        expect_corrupt(path);
        original.data[original.size - 1] ^= 1;
        scratch_write(segment_path, original.data, original.size);
        expect_corrupt(path);
        original.data[original.size - 1] ^= 1;
        scratch_write(segment_path, original.data, original.size);

        scratch_file_free(&original);
        free(segment_path);
    }
    ember_verify_report report;
    CHECK_STATUS(ember_verify(path, &report), EMBER_OK);
    CHECK(report.segments == count);
    scratch_reset(path);
    free(path);
}

static void a_missing_manifest_never_hides_data(void)
{
    ember_db *db;
    record_log("manifest", 5, 30);
    char *manifest = scratch_join(recording.path, "MANIFEST");
    CHECK(DeleteFileA(manifest));
    CHECK_STATUS(try_open(recording.path, quick_options(), &db), EMBER_CORRUPT);
    scratch_file segment = scratch_read(recording.segment_path);
    CHECK(segment.size == recording.bytes.size);
    scratch_file_free(&segment);
    free(manifest);
    release_log();
}

static void leftovers_are_removed_but_foreign_files_are_not(void)
{
    ember_db *db;
    record_log("orphans", 5, 30);
    char *orphan = scratch_join(recording.path, "00000000000000ff.seg");
    char *foreign = scratch_join(recording.path, "notes.txt");
    scratch_write(orphan, "partial", 7);
    scratch_write(foreign, "mine", 4);
    CHECK_STATUS(try_open(recording.path, quick_options(), &db), EMBER_OK);
    CHECK(model_matches(&recording.states[recording.steps], db));
    CHECK_STATUS(ember_compact(db), EMBER_OK);
    CHECK_STATUS(ember_close(db), EMBER_OK);
    CHECK(GetFileAttributesA(orphan) == INVALID_FILE_ATTRIBUTES);
    CHECK(GetFileAttributesA(foreign) != INVALID_FILE_ATTRIBUTES);
    free(orphan);
    free(foreign);
    release_log();
}

static void damage_under_an_open_handle_is_reported(void)
{
    ember_db *db;
    void *value;
    size_t size;
    char *path = scratch_path("live");
    CHECK_STATUS(try_open(path, quick_options(), &db), EMBER_OK);
    CHECK_STATUS(ember_put(db, "good", 4, "fine", 4), EMBER_OK);
    CHECK_STATUS(ember_put(db, "bad", 3, "rotten", 6), EMBER_OK);
    long position = (long)stats_of(db).total_bytes - 1;

    char *segment_path = scratch_join(path, "0000000000000001.seg");
    HANDLE file = CreateFileA(segment_path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, 0, NULL);
    CHECK(file != INVALID_HANDLE_VALUE);
    DWORD written;
    CHECK(SetFilePointer(file, position, NULL, FILE_BEGIN) != INVALID_SET_FILE_POINTER);
    CHECK(WriteFile(file, "X", 1, &written, NULL) && written == 1);
    CloseHandle(file);

    CHECK_STATUS(ember_get(db, "bad", 3, &value, &size), EMBER_CORRUPT);
    CHECK(value == NULL && size == 0);
    CHECK_STATUS(ember_compact(db), EMBER_CORRUPT);
    CHECK_STATUS(ember_get(db, "good", 4, &value, &size), EMBER_OK);
    ember_free(value);
    CHECK_STATUS(ember_put(db, "bad", 3, "fresh", 5), EMBER_OK);
    CHECK_STATUS(ember_compact(db), EMBER_OK);
    CHECK_STATUS(ember_get(db, "bad", 3, &value, &size), EMBER_OK);
    CHECK(size == 5 && memcmp(value, "fresh", 5) == 0);
    ember_free(value);
    CHECK_STATUS(ember_close(db), EMBER_OK);
    free(segment_path);
    scratch_reset(path);
    free(path);
}

static bool matches_some_prefix(ember_db *db)
{
    for (size_t step = 0; step <= recording.steps; ++step) {
        if (model_matches(&recording.states[step], db)) {
            return true;
        }
    }
    return false;
}

static void random_mutations_never_produce_wrong_data(void)
{
    record_log("mutate", 20, 60);
    random_source source = {2024};
    size_t recovered = 0;
    uint8_t *mutated = malloc(recording.bytes.size);
    CHECK(mutated);
    for (int round = 0; round < 2000; ++round) {
        ember_db *db;
        ember_options options = quick_options();
        options.recovery_mode = round % 2 ? EMBER_RECOVER_PREFIX : EMBER_RECOVER_TORN_TAIL;
        size_t size = recording.bytes.size - random_below(&source, 200) * (random_below(&source, 2));
        memcpy(mutated, recording.bytes.data, size);
        for (uint32_t edits = random_below(&source, 5); edits > 0; --edits) {
            mutated[random_below(&source, (uint32_t)size)] = (uint8_t)random_next(&source);
        }
        scratch_write(recording.segment_path, mutated, size);
        ember_status status = ember_open(recording.path, &options, &db);
        CHECK(status == EMBER_OK || status == EMBER_CORRUPT);
        if (status == EMBER_OK) {
            ++recovered;
            CHECK(matches_some_prefix(db));
            CHECK_STATUS(ember_close(db), EMBER_OK);
        }
    }
    CHECK(recovered > 0 && recovered < 2000);
    free(mutated);
    release_log();
}

static void run_damage_tests(void)
{
    RUN(damaged_logs_are_left_untouched_by_default);
    RUN(garbage_after_the_log_is_discarded);
    RUN(values_holding_a_copy_of_the_log_do_not_confuse_recovery);
    RUN(sealed_segments_may_not_lose_anything);
    RUN(a_missing_manifest_never_hides_data);
    RUN(leftovers_are_removed_but_foreign_files_are_not);
    RUN(damage_under_an_open_handle_is_reported);
    RUN(random_mutations_never_produce_wrong_data);
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    if (strcmp(argv[1], "truncation") == 0) {
        RUN(truncation_at_every_offset_keeps_all_complete_writes);
    } else if (strcmp(argv[1], "bitflips") == 0) {
        RUN(every_flipped_bit_is_detected);
    } else {
        CHECK(strcmp(argv[1], "damage") == 0);
        run_damage_tests();
    }
    return 0;
}
