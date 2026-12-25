#ifndef EKV_PATHS_H
#define EKV_PATHS_H

#include <stdbool.h>
#include <stdint.h>

#define EKV_LOCK_NAME "LOCK"
#define EKV_MANIFEST_NAME "MANIFEST"
#define EKV_MANIFEST_TEMPORARY_NAME "MANIFEST.tmp"
#define EKV_SEGMENT_NAME_SIZE 24

char *ekv_join_path(const char *directory, const char *name);
void ekv_format_segment_name(char out[EKV_SEGMENT_NAME_SIZE], uint64_t id);
bool ekv_parse_segment_name(const char *name, uint64_t *out_id);

#endif
