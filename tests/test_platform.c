#include "harness.h"
#include "manifest.h"
#include "paths.h"
#include "platform.h"
#include "support/scratch.h"

#include <string.h>

static char *directory;

static void files_can_be_written_read_and_truncated(void)
{
    char *path = scratch_join(directory, "file");
    ekv_file file;
    CHECK_STATUS(ekv_platform_open(path, EKV_OPEN_READ, &file), EMBER_NOT_FOUND);
    CHECK_STATUS(ekv_platform_open(path, EKV_OPEN_CREATE_NEW, &file), EMBER_OK);
    CHECK_STATUS(ekv_platform_write_at(&file, 0, "hello world", 11), EMBER_OK);
    CHECK_STATUS(ekv_platform_write_at(&file, 6, "there", 5), EMBER_OK);
    CHECK_STATUS(ekv_platform_flush(&file), EMBER_OK);
    char text[16] = {0};
    CHECK_STATUS(ekv_platform_read_at(&file, 0, text, 11), EMBER_OK);
    CHECK(strcmp(text, "hello there") == 0);
    CHECK_STATUS(ekv_platform_read_at(&file, 5, text, 7), EMBER_IO_ERROR);
    CHECK_STATUS(ekv_platform_truncate(&file, 5), EMBER_OK);
    uint64_t size;
    CHECK_STATUS(ekv_platform_size(&file, &size), EMBER_OK);
    CHECK(size == 5);
    ekv_platform_close(&file);
    CHECK(!ekv_platform_is_open(&file));
    CHECK_STATUS(ekv_platform_open(path, EKV_OPEN_CREATE_NEW, &file), EMBER_IO_ERROR);
    CHECK_STATUS(ekv_platform_delete(path), EMBER_OK);
    CHECK_STATUS(ekv_platform_delete(path), EMBER_NOT_FOUND);
    free(path);
}

static void locks_allow_many_readers_or_one_writer(void)
{
    char *path = scratch_join(directory, "LOCK");
    ekv_file first;
    ekv_file second;
    CHECK_STATUS(ekv_platform_lock(path, true, false, &first), EMBER_NOT_FOUND);
    CHECK_STATUS(ekv_platform_lock(path, true, true, &first), EMBER_OK);
    CHECK_STATUS(ekv_platform_lock(path, true, true, &second), EMBER_LOCKED);
    CHECK_STATUS(ekv_platform_lock(path, false, false, &second), EMBER_LOCKED);
    ekv_platform_close(&first);
    CHECK_STATUS(ekv_platform_lock(path, false, false, &first), EMBER_OK);
    CHECK_STATUS(ekv_platform_lock(path, false, false, &second), EMBER_OK);
    ekv_platform_close(&first);
    ekv_platform_close(&second);
    free(path);
}

static void segment_names_round_trip(void)
{
    char name[EKV_SEGMENT_NAME_SIZE];
    uint64_t id = 0;
    ekv_format_segment_name(name, 0xFEDCBA9876543210ull);
    CHECK(strcmp(name, "fedcba9876543210.seg") == 0);
    CHECK(ekv_parse_segment_name(name, &id) && id == 0xFEDCBA9876543210ull);
    CHECK(!ekv_parse_segment_name("notes.txt", &id));
    CHECK(!ekv_parse_segment_name("fedcba987654321g.seg", &id));
    CHECK(!ekv_parse_segment_name("fedcba9876543210.seg.bak", &id));
}

static void manifests_round_trip_and_reject_damage(void)
{
    uint64_t ids[] = {4, 9, 12};
    ekv_manifest written = {13, ids, 3};
    ekv_manifest loaded;
    bool uncertain;
    CHECK_STATUS(ekv_manifest_read(directory, &loaded), EMBER_NOT_FOUND);
    CHECK_STATUS(ekv_manifest_write(directory, &written, &uncertain), EMBER_OK);
    CHECK_STATUS(ekv_manifest_read(directory, &loaded), EMBER_OK);
    CHECK(loaded.next_segment_id == 13 && loaded.segment_count == 3);
    CHECK(memcmp(loaded.segment_ids, ids, sizeof ids) == 0);
    ekv_manifest_destroy(&loaded);

    char *path = scratch_join(directory, EKV_MANIFEST_NAME);
    scratch_file original = scratch_read(path);
    for (size_t size = 0; size < original.size; ++size) {
        scratch_write(path, original.data, size);
        CHECK_STATUS(ekv_manifest_read(directory, &loaded), EMBER_CORRUPT);
    }
    for (size_t bit = 0; bit < original.size * 8; ++bit) {
        original.data[bit / 8] ^= (uint8_t)(1u << (bit % 8));
        scratch_write(path, original.data, original.size);
        CHECK_STATUS(ekv_manifest_read(directory, &loaded), EMBER_CORRUPT);
        original.data[bit / 8] ^= (uint8_t)(1u << (bit % 8));
    }
    scratch_file_free(&original);
    free(path);
}

int main(void)
{
    directory = scratch_path("platform");
    CHECK_STATUS(ekv_platform_create_directory(directory), EMBER_OK);
    CHECK_STATUS(ekv_platform_create_directory(directory), EMBER_OK);
    RUN(files_can_be_written_read_and_truncated);
    RUN(locks_allow_many_readers_or_one_writer);
    RUN(segment_names_round_trip);
    RUN(manifests_round_trip_and_reject_damage);
    scratch_reset(directory);
    free(directory);
    return 0;
}
