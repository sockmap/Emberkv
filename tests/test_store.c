#include "harness.h"
#include "support/scratch.h"

#include "emberkv/emberkv.h"

#include <windows.h>

#include <string.h>

static ember_options fast_options(void)
{
    ember_options options;
    ember_options_init(&options);
    options.sync_mode = EMBER_SYNC_NONE;
    return options;
}

static ember_db *open_store(const char *path, const ember_options *options)
{
    ember_db *db;
    CHECK_STATUS(ember_open(path, options, &db), EMBER_OK);
    return db;
}

static void put_text(ember_db *db, const char *key, const char *value)
{
    CHECK_STATUS(ember_put(db, key, strlen(key), value, strlen(value)), EMBER_OK);
}

static void expect_text(ember_db *db, const char *key, const char *expected)
{
    void *value;
    size_t size;
    CHECK_STATUS(ember_get(db, key, strlen(key), &value, &size), expected ? EMBER_OK : EMBER_NOT_FOUND);
    if (expected) {
        CHECK(size == strlen(expected) && memcmp(value, expected, size) == 0);
    } else {
        CHECK(value == NULL && size == 0);
    }
    ember_free(value);
}

static ember_stats stats_of(ember_db *db)
{
    ember_stats stats;
    CHECK_STATUS(ember_get_stats(db, &stats), EMBER_OK);
    return stats;
}

static void values_survive_reopening(void)
{
    char *path = scratch_path("reopen");
    ember_db *db = open_store(path, NULL);
    put_text(db, "a", "1");
    put_text(db, "b", "2");
    put_text(db, "a", "3");
    put_text(db, "empty", "");
    CHECK_STATUS(ember_delete(db, "b", 1), EMBER_OK);
    CHECK_STATUS(ember_delete(db, "b", 1), EMBER_NOT_FOUND);
    CHECK_STATUS(ember_close(db), EMBER_OK);

    db = open_store(path, NULL);
    CHECK(stats_of(db).opened_after_clean_close);
    CHECK(stats_of(db).keys == 2);
    expect_text(db, "a", "3");
    expect_text(db, "b", NULL);
    expect_text(db, "empty", "");
    CHECK_STATUS(ember_close(db), EMBER_OK);
    scratch_reset(path);
    free(path);
}

static void clean_reopening_does_not_grow_the_log(void)
{
    char *path = scratch_path("idle");
    ember_db *db = open_store(path, NULL);
    put_text(db, "a", "1");
    CHECK_STATUS(ember_close(db), EMBER_OK);
    db = open_store(path, NULL);
    uint64_t size = stats_of(db).total_bytes;
    CHECK_STATUS(ember_close(db), EMBER_OK);
    db = open_store(path, NULL);
    CHECK(stats_of(db).total_bytes == size);
    CHECK_STATUS(ember_close(db), EMBER_OK);
    scratch_reset(path);
    free(path);
}

static void binary_and_extreme_sizes_round_trip(void)
{
    char *path = scratch_path("sizes");
    ember_options options = fast_options();
    ember_db *db = open_store(path, &options);
    size_t large_size = 80u * 1024u * 1024u;
    uint8_t *large = malloc(large_size);
    uint8_t *long_key = malloc(EMBER_MAX_KEY_SIZE + 1);
    CHECK(large && long_key);
    for (size_t i = 0; i < large_size; ++i) {
        large[i] = (uint8_t)(i * 2654435761u >> 24);
    }
    memset(long_key, 0, EMBER_MAX_KEY_SIZE + 1);
    CHECK_STATUS(ember_put(db, long_key, EMBER_MAX_KEY_SIZE, large, large_size), EMBER_OK);
    CHECK_STATUS(ember_put(db, long_key, EMBER_MAX_KEY_SIZE + 1, "", 0), EMBER_TOO_LARGE);
    CHECK_STATUS(ember_put(db, "\0\xFF\n", 3, "\0\0", 2), EMBER_OK);
    CHECK_STATUS(ember_close(db), EMBER_OK);

    db = open_store(path, &options);
    void *value;
    size_t size;
    CHECK_STATUS(ember_get(db, long_key, EMBER_MAX_KEY_SIZE, &value, &size), EMBER_OK);
    CHECK(size == large_size && memcmp(value, large, size) == 0);
    ember_free(value);
    CHECK_STATUS(ember_get(db, "\0\xFF\n", 3, &value, &size), EMBER_OK);
    CHECK(size == 2 && memcmp(value, "\0\0", 2) == 0);
    ember_free(value);
    CHECK_STATUS(ember_get(db, "\0\xFF", 2, &value, &size), EMBER_NOT_FOUND);
    CHECK_STATUS(ember_close(db), EMBER_OK);
    free(large);
    free(long_key);
    scratch_reset(path);
    free(path);
}

static void invalid_arguments_are_rejected(void)
{
    char *path = scratch_path("invalid");
    ember_options options = fast_options();
    ember_db *db;
    void *value;
    size_t size;
    CHECK_STATUS(ember_open(NULL, NULL, &db), EMBER_INVALID_ARGUMENT);
    CHECK_STATUS(ember_open("", NULL, &db), EMBER_INVALID_ARGUMENT);
    CHECK_STATUS(ember_open(path, NULL, NULL), EMBER_INVALID_ARGUMENT);
    CHECK_STATUS(ember_open("bad\xFFname", NULL, &db), EMBER_INVALID_ARGUMENT);
    options.segment_size = EMBER_MIN_SEGMENT_SIZE - 1;
    CHECK_STATUS(ember_open(path, &options, &db), EMBER_INVALID_ARGUMENT);
    options = fast_options();
    options.struct_size = 1;
    CHECK_STATUS(ember_open(path, &options, &db), EMBER_INVALID_ARGUMENT);
    options = fast_options();
    options.create_if_missing = false;
    CHECK_STATUS(ember_open(path, &options, &db), EMBER_NOT_FOUND);
    options.read_only = true;
    CHECK_STATUS(ember_open(path, &options, &db), EMBER_NOT_FOUND);
    CHECK_STATUS(ember_open("missing-parent\\child", NULL, &db), EMBER_NOT_FOUND);

    db = open_store(path, NULL);
    CHECK_STATUS(ember_put(db, "", 0, "v", 1), EMBER_INVALID_ARGUMENT);
    CHECK_STATUS(ember_put(db, "k", 1, NULL, 4), EMBER_INVALID_ARGUMENT);
    CHECK_STATUS(ember_put(NULL, "k", 1, "v", 1), EMBER_INVALID_ARGUMENT);
    CHECK_STATUS(ember_get(db, NULL, 1, &value, &size), EMBER_INVALID_ARGUMENT);
    CHECK_STATUS(ember_get(db, "k", 1, NULL, &size), EMBER_INVALID_ARGUMENT);
    CHECK_STATUS(ember_delete(db, "", 0), EMBER_INVALID_ARGUMENT);
    CHECK_STATUS(ember_write(db, NULL), EMBER_INVALID_ARGUMENT);
    CHECK_STATUS(ember_close(db), EMBER_OK);
    CHECK_STATUS(ember_close(NULL), EMBER_OK);
    scratch_reset(path);
    free(path);
}

static void batches_apply_in_order(void)
{
    char *path = scratch_path("batch");
    ember_db *db = open_store(path, NULL);
    ember_batch *batch;
    put_text(db, "gone", "x");
    CHECK_STATUS(ember_batch_create(&batch), EMBER_OK);
    CHECK_STATUS(ember_write(db, batch), EMBER_OK);
    CHECK_STATUS(ember_batch_put(batch, "a", 1, "1", 1), EMBER_OK);
    CHECK_STATUS(ember_batch_put(batch, "a", 1, "2", 1), EMBER_OK);
    CHECK_STATUS(ember_batch_put(batch, "b", 1, "3", 1), EMBER_OK);
    CHECK_STATUS(ember_batch_delete(batch, "b", 1), EMBER_OK);
    CHECK_STATUS(ember_batch_delete(batch, "gone", 4), EMBER_OK);
    CHECK_STATUS(ember_batch_delete(batch, "never", 5), EMBER_OK);
    CHECK_STATUS(ember_write(db, batch), EMBER_OK);
    CHECK_STATUS(ember_write(db, batch), EMBER_OK);
    ember_batch_destroy(batch);
    for (int pass = 0; pass < 2; ++pass) {
        expect_text(db, "a", "2");
        expect_text(db, "b", NULL);
        expect_text(db, "gone", NULL);
        CHECK(stats_of(db).keys == 1);
        CHECK_STATUS(ember_close(db), EMBER_OK);
        db = open_store(path, NULL);
    }
    CHECK_STATUS(ember_close(db), EMBER_OK);
    scratch_reset(path);
    free(path);
}

static void one_writer_or_many_readers(void)
{
    char *path = scratch_path("locking");
    ember_options reader = fast_options();
    reader.read_only = true;
    ember_db *writer = open_store(path, NULL);
    ember_db *other;
    ember_verify_report report;
    put_text(writer, "a", "1");
    CHECK_STATUS(ember_open(path, NULL, &other), EMBER_LOCKED);
    CHECK_STATUS(ember_open(path, &reader, &other), EMBER_LOCKED);
    CHECK_STATUS(ember_verify(path, &report), EMBER_LOCKED);
    CHECK_STATUS(ember_close(writer), EMBER_OK);

    ember_db *first = open_store(path, &reader);
    ember_db *second = open_store(path, &reader);
    CHECK_STATUS(ember_open(path, NULL, &other), EMBER_LOCKED);
    expect_text(first, "a", "1");
    expect_text(second, "a", "1");
    CHECK_STATUS(ember_put(first, "b", 1, "2", 1), EMBER_READ_ONLY);
    CHECK_STATUS(ember_delete(first, "a", 1), EMBER_READ_ONLY);
    CHECK_STATUS(ember_compact(first), EMBER_READ_ONLY);
    CHECK_STATUS(ember_sync(first), EMBER_READ_ONLY);
    CHECK_STATUS(ember_close(first), EMBER_OK);
    CHECK_STATUS(ember_close(second), EMBER_OK);
    scratch_reset(path);
    free(path);
}

static void iteration_is_sorted_and_filtered(void)
{
    char *path = scratch_path("iterate");
    ember_db *db = open_store(path, NULL);
    const char *keys[] = {"user:2", "user:10", "user", "order:1", "user:1", "zebra"};
    const char *expected[] = {"user:1", "user:10", "user:2"};
    for (size_t i = 0; i < 6; ++i) {
        put_text(db, keys[i], keys[i]);
    }
    ember_iterator *iterator;
    const void *key;
    const void *value;
    size_t key_size;
    size_t value_size;
    CHECK_STATUS(ember_iterator_create(db, "user:", 5, &iterator), EMBER_OK);
    for (size_t i = 0; i < 3; ++i) {
        CHECK_STATUS(ember_iterator_next(iterator, &key, &key_size, &value, &value_size), EMBER_OK);
        CHECK(key_size == strlen(expected[i]) && memcmp(key, expected[i], key_size) == 0);
        CHECK(value_size == key_size && memcmp(value, key, key_size) == 0);
    }
    CHECK_STATUS(ember_iterator_next(iterator, &key, &key_size, &value, &value_size), EMBER_NOT_FOUND);
    CHECK_STATUS(ember_iterator_next(iterator, &key, &key_size, &value, &value_size), EMBER_NOT_FOUND);
    ember_iterator_destroy(iterator);

    CHECK_STATUS(ember_iterator_create(db, NULL, 0, &iterator), EMBER_OK);
    CHECK_STATUS(ember_delete(db, "order:1", 7), EMBER_OK);
    put_text(db, "user", "changed");
    put_text(db, "aardvark", "added later");
    CHECK_STATUS(ember_compact(db), EMBER_OK);
    CHECK_STATUS(ember_iterator_next(iterator, &key, &key_size, &value, &value_size), EMBER_OK);
    CHECK(key_size == 4 && memcmp(value, "changed", 7) == 0);
    ember_iterator_destroy(iterator);
    ember_iterator_destroy(NULL);

    CHECK_STATUS(ember_iterator_create(db, "nothing", 7, &iterator), EMBER_OK);
    CHECK_STATUS(ember_iterator_next(iterator, &key, &key_size, &value, &value_size), EMBER_NOT_FOUND);
    ember_iterator_destroy(iterator);
    CHECK_STATUS(ember_close(db), EMBER_OK);
    scratch_reset(path);
    free(path);
}

static void compaction_reclaims_space_across_segments(void)
{
    char *path = scratch_path("compact");
    ember_options options = fast_options();
    options.segment_size = EMBER_MIN_SEGMENT_SIZE;
    ember_db *db = open_store(path, &options);
    char value[200];
    memset(value, 'v', sizeof value);
    for (int round = 0; round < 20; ++round) {
        for (int i = 0; i < 50; ++i) {
            CHECK_STATUS(ember_put(db, &i, sizeof i, value, sizeof value), EMBER_OK);
        }
    }
    ember_stats before = stats_of(db);
    CHECK(before.segments > 10);
    CHECK_STATUS(ember_compact(db), EMBER_OK);
    ember_stats after = stats_of(db);
    CHECK(after.keys == 50 && after.live_bytes == before.live_bytes);
    CHECK(after.segments < before.segments);
    CHECK(after.total_bytes < before.total_bytes / 10);
    char names[64][64];
    CHECK(scratch_list_segments(path, names, 64) == after.segments);
    CHECK_STATUS(ember_close(db), EMBER_OK);

    db = open_store(path, &options);
    for (int i = 0; i < 50; ++i) {
        void *loaded;
        size_t size;
        CHECK_STATUS(ember_get(db, &i, sizeof i, &loaded, &size), EMBER_OK);
        CHECK(size == sizeof value && memcmp(loaded, value, size) == 0);
        ember_free(loaded);
        CHECK_STATUS(ember_delete(db, &i, sizeof i), EMBER_OK);
    }
    CHECK_STATUS(ember_compact(db), EMBER_OK);
    CHECK(stats_of(db).keys == 0 && stats_of(db).live_bytes == 0 && stats_of(db).segments == 1);
    CHECK_STATUS(ember_close(db), EMBER_OK);
    db = open_store(path, &options);
    CHECK(stats_of(db).keys == 0);
    CHECK_STATUS(ember_close(db), EMBER_OK);
    scratch_reset(path);
    free(path);
}

static void unicode_paths_work(void)
{
    static const wchar_t wide_name[] = L"scratch-\u00e9\u6e2c\u8a66";
    static const wchar_t *files[] = {L"LOCK", L"MANIFEST", L"0000000000000001.seg"};
    char utf8[128];
    wchar_t file[128];
    CHECK(WideCharToMultiByte(CP_UTF8, 0, wide_name, -1, utf8, sizeof utf8, NULL, NULL) > 0);
    ember_db *db = open_store(utf8, NULL);
    put_text(db, "a", "1");
    CHECK_STATUS(ember_close(db), EMBER_OK);
    db = open_store(utf8, NULL);
    expect_text(db, "a", "1");
    CHECK_STATUS(ember_close(db), EMBER_OK);
    for (size_t i = 0; i < 3; ++i) {
        CHECK(swprintf_s(file, 128, L"%s\\%s", wide_name, files[i]) > 0);
        CHECK(DeleteFileW(file));
    }
    CHECK(RemoveDirectoryW(wide_name));
}

enum { THREADS = 6, WRITES_PER_THREAD = 1500 };

typedef struct worker {
    ember_db *db;
    uint32_t id;
} worker;

static DWORD WINAPI write_and_read_back(void *context)
{
    const worker *self = context;
    for (uint32_t i = 0; i < WRITES_PER_THREAD; ++i) {
        uint32_t key[2] = {self->id, i % 100};
        uint32_t value[2] = {self->id, i};
        void *loaded;
        size_t size;
        CHECK_STATUS(ember_put(self->db, key, sizeof key, value, sizeof value), EMBER_OK);
        CHECK_STATUS(ember_get(self->db, key, sizeof key, &loaded, &size), EMBER_OK);
        CHECK(size == sizeof value && memcmp(loaded, value, size) == 0);
        ember_free(loaded);
        if (i % 500 == 0) {
            CHECK_STATUS(ember_compact(self->db), EMBER_OK);
        }
    }
    return 0;
}

static void threads_can_share_a_handle(void)
{
    char *path = scratch_path("threads");
    ember_options options = fast_options();
    options.segment_size = 16384;
    ember_db *db = open_store(path, &options);
    HANDLE threads[THREADS];
    worker workers[THREADS];
    for (uint32_t i = 0; i < THREADS; ++i) {
        workers[i] = (worker){db, i};
        threads[i] = CreateThread(NULL, 0, write_and_read_back, &workers[i], 0, NULL);
        CHECK(threads[i]);
    }
    CHECK(WaitForMultipleObjects(THREADS, threads, TRUE, INFINITE) == WAIT_OBJECT_0);
    for (uint32_t i = 0; i < THREADS; ++i) {
        CloseHandle(threads[i]);
    }
    CHECK(stats_of(db).keys == THREADS * 100);
    CHECK_STATUS(ember_close(db), EMBER_OK);
    db = open_store(path, &options);
    CHECK(stats_of(db).keys == THREADS * 100);
    CHECK_STATUS(ember_close(db), EMBER_OK);
    scratch_reset(path);
    free(path);
}

int main(void)
{
    RUN(values_survive_reopening);
    RUN(clean_reopening_does_not_grow_the_log);
    RUN(binary_and_extreme_sizes_round_trip);
    RUN(invalid_arguments_are_rejected);
    RUN(batches_apply_in_order);
    RUN(one_writer_or_many_readers);
    RUN(iteration_is_sorted_and_filtered);
    RUN(compaction_reclaims_space_across_segments);
    RUN(unicode_paths_work);
    RUN(threads_can_share_a_handle);
    return 0;
}
