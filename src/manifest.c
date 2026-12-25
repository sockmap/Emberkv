#include "manifest.h"

#include "bytes.h"
#include "crc32c.h"
#include "paths.h"
#include "platform.h"

#include <stdlib.h>
#include <string.h>

#define FIXED_SIZE 24u
#define CHECKSUM_SIZE 4u
#define MAX_MANIFEST_SIZE (64u * 1024u * 1024u)
#define MANIFEST_VERSION 1u

static const uint8_t manifest_magic[8] = {'E', 'M', 'B', 'E', 'R', 'M', 'A', 'N'};

static size_t encoded_size(size_t segment_count)
{
    return FIXED_SIZE + segment_count * 8 + CHECKSUM_SIZE;
}

static void encode(uint8_t *out, const ekv_manifest *manifest)
{
    size_t size = encoded_size(manifest->segment_count);
    memcpy(out, manifest_magic, sizeof manifest_magic);
    ekv_store_u32(out + 8, MANIFEST_VERSION);
    ekv_store_u32(out + 12, (uint32_t)manifest->segment_count);
    ekv_store_u64(out + 16, manifest->next_segment_id);
    for (size_t i = 0; i < manifest->segment_count; ++i) {
        ekv_store_u64(out + FIXED_SIZE + i * 8, manifest->segment_ids[i]);
    }
    ekv_store_u32(out + size - CHECKSUM_SIZE, ekv_crc32c_extend(0, out, size - CHECKSUM_SIZE));
}

static bool is_well_formed(const uint8_t *in, size_t size)
{
    return size >= encoded_size(1) && memcmp(in, manifest_magic, sizeof manifest_magic) == 0 &&
           ekv_load_u32(in + 8) == MANIFEST_VERSION && encoded_size(ekv_load_u32(in + 12)) == size &&
           ekv_load_u32(in + size - CHECKSUM_SIZE) == ekv_crc32c_extend(0, in, size - CHECKSUM_SIZE);
}

static ember_status decode(const uint8_t *in, size_t size, ekv_manifest *out)
{
    if (!is_well_formed(in, size)) {
        return EMBER_CORRUPT;
    }
    out->segment_count = ekv_load_u32(in + 12);
    out->next_segment_id = ekv_load_u64(in + 16);
    out->segment_ids = calloc(out->segment_count, sizeof *out->segment_ids);
    if (!out->segment_ids) {
        return EMBER_NO_MEMORY;
    }
    for (size_t i = 0; i < out->segment_count; ++i) {
        out->segment_ids[i] = ekv_load_u64(in + FIXED_SIZE + i * 8);
    }
    return EMBER_OK;
}

static ember_status read_open_manifest(const ekv_file *file, ekv_manifest *out)
{
    uint64_t size;
    ember_status status = ekv_platform_size(file, &size);
    if (status != EMBER_OK) {
        return status;
    }
    if (size < encoded_size(1) || size > MAX_MANIFEST_SIZE) {
        return EMBER_CORRUPT;
    }
    uint8_t *bytes = malloc((size_t)size);
    if (!bytes) {
        return EMBER_NO_MEMORY;
    }
    status = ekv_platform_read_at(file, 0, bytes, (size_t)size);
    if (status == EMBER_OK) {
        status = decode(bytes, (size_t)size, out);
    }
    free(bytes);
    return status;
}

ember_status ekv_manifest_read(const char *directory, ekv_manifest *out_manifest)
{
    memset(out_manifest, 0, sizeof *out_manifest);
    char *path = ekv_join_path(directory, EKV_MANIFEST_NAME);
    if (!path) {
        return EMBER_NO_MEMORY;
    }
    ekv_file file;
    ember_status status = ekv_platform_open(path, EKV_OPEN_READ, &file);
    free(path);
    if (status == EMBER_OK) {
        status = read_open_manifest(&file, out_manifest);
        ekv_platform_close(&file);
    }
    return status;
}

static ember_status write_temporary(const char *path, const uint8_t *bytes, size_t size)
{
    ekv_file file;
    ember_status status = ekv_platform_delete(path);
    if (status != EMBER_OK && status != EMBER_NOT_FOUND) {
        return status;
    }
    status = ekv_platform_open(path, EKV_OPEN_CREATE_NEW, &file);
    if (status != EMBER_OK) {
        return status;
    }
    status = ekv_platform_write_at(&file, 0, bytes, size);
    if (status == EMBER_OK) {
        status = ekv_platform_flush(&file);
    }
    ekv_platform_close(&file);
    return status;
}

static ember_status write_and_replace(const char *temporary, const char *final, const ekv_manifest *manifest,
                                      bool *out_uncertain)
{
    size_t size = encoded_size(manifest->segment_count);
    uint8_t *bytes = malloc(size);
    if (!bytes) {
        return EMBER_NO_MEMORY;
    }
    encode(bytes, manifest);
    ember_status status = write_temporary(temporary, bytes, size);
    free(bytes);
    if (status == EMBER_OK) {
        status = ekv_platform_replace(temporary, final);
        *out_uncertain = status != EMBER_OK;
    }
    return status;
}

ember_status ekv_manifest_write(const char *directory, const ekv_manifest *manifest, bool *out_uncertain)
{
    char *temporary = ekv_join_path(directory, EKV_MANIFEST_TEMPORARY_NAME);
    char *final = ekv_join_path(directory, EKV_MANIFEST_NAME);
    *out_uncertain = false;
    ember_status status = EMBER_NO_MEMORY;
    if (temporary && final) {
        status = write_and_replace(temporary, final, manifest, out_uncertain);
    }
    free(temporary);
    free(final);
    return status;
}

void ekv_manifest_destroy(ekv_manifest *manifest)
{
    free(manifest->segment_ids);
    memset(manifest, 0, sizeof *manifest);
}
