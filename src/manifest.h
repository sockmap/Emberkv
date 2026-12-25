#ifndef EKV_MANIFEST_H
#define EKV_MANIFEST_H

#include "emberkv/emberkv.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct ekv_manifest {
    uint64_t next_segment_id;
    uint64_t *segment_ids;
    size_t segment_count;
} ekv_manifest;

ember_status ekv_manifest_read(const char *directory, ekv_manifest *out_manifest);
ember_status ekv_manifest_write(const char *directory, const ekv_manifest *manifest, bool *out_uncertain);
void ekv_manifest_destroy(ekv_manifest *manifest);

#endif
