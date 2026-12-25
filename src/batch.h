#ifndef EKV_BATCH_H
#define EKV_BATCH_H

#include "buffer.h"
#include "emberkv/emberkv.h"
#include "format.h"

struct ember_batch {
    ekv_buffer frame;
    uint32_t record_count;
};

ember_status ekv_validate_key(const void *key, size_t key_size);
void ekv_batch_init(ember_batch *batch);
void ekv_batch_dispose(ember_batch *batch);

#endif
