#include "batch.h"

#include <stdlib.h>

ember_status ekv_validate_key(const void *key, size_t key_size)
{
    if (!key || key_size == 0) {
        return EMBER_INVALID_ARGUMENT;
    }
    return key_size > EMBER_MAX_KEY_SIZE ? EMBER_TOO_LARGE : EMBER_OK;
}

void ekv_batch_init(ember_batch *batch)
{
    batch->frame = (ekv_buffer){0};
    batch->record_count = 0;
}

void ekv_batch_dispose(ember_batch *batch)
{
    ekv_buffer_destroy(&batch->frame);
    batch->record_count = 0;
}

ember_status ember_batch_create(ember_batch **out_batch)
{
    if (!out_batch) {
        return EMBER_INVALID_ARGUMENT;
    }
    *out_batch = calloc(1, sizeof **out_batch);
    return *out_batch ? EMBER_OK : EMBER_NO_MEMORY;
}

void ember_batch_destroy(ember_batch *batch)
{
    if (batch) {
        ekv_batch_dispose(batch);
        free(batch);
    }
}

void ember_batch_clear(ember_batch *batch)
{
    if (batch) {
        batch->frame.size = 0;
        batch->record_count = 0;
    }
}

size_t ember_batch_count(const ember_batch *batch)
{
    return batch ? batch->record_count : 0;
}

static ember_status append_record(ember_batch *batch, ekv_record_type type, const void *key, size_t key_size,
                                  const void *value, size_t value_size)
{
    size_t start = batch->frame.size ? batch->frame.size : EKV_FRAME_HEADER_SIZE;
    uint64_t end = start + ekv_record_size(key_size, value_size);
    if (end > EMBER_MAX_BATCH_SIZE) {
        return EMBER_TOO_LARGE;
    }
    if (!ekv_buffer_reserve(&batch->frame, (size_t)end)) {
        return EMBER_NO_MEMORY;
    }
    ekv_encode_record_header(batch->frame.data + start, type, (uint32_t)key_size, (uint32_t)value_size);
    batch->frame.size = start + EKV_RECORD_HEADER_SIZE;
    ekv_buffer_append(&batch->frame, key, key_size);
    ekv_buffer_append(&batch->frame, value, value_size);
    ++batch->record_count;
    return EMBER_OK;
}

ember_status ember_batch_put(ember_batch *batch, const void *key, size_t key_size,
                             const void *value, size_t value_size)
{
    if (!batch || (!value && value_size > 0)) {
        return EMBER_INVALID_ARGUMENT;
    }
    ember_status status = ekv_validate_key(key, key_size);
    if (status != EMBER_OK) {
        return status;
    }
    if (value_size > EMBER_MAX_VALUE_SIZE) {
        return EMBER_TOO_LARGE;
    }
    return append_record(batch, EKV_RECORD_PUT, key, key_size, value, value_size);
}

ember_status ember_batch_delete(ember_batch *batch, const void *key, size_t key_size)
{
    if (!batch) {
        return EMBER_INVALID_ARGUMENT;
    }
    ember_status status = ekv_validate_key(key, key_size);
    return status == EMBER_OK ? append_record(batch, EKV_RECORD_DELETE, key, key_size, NULL, 0) : status;
}
