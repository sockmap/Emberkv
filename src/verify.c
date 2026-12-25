#include "manifest.h"
#include "paths.h"
#include "segment.h"

#include <stdlib.h>
#include <string.h>

static ember_status ignore_record(void *context, const ekv_record *record, uint64_t offset, uint64_t sequence)
{
    (void)context;
    (void)record;
    (void)offset;
    (void)sequence;
    return EMBER_OK;
}

static ember_status report_damage(ember_verify_report *report, uint64_t segment_id, uint64_t offset)
{
    report->damaged_segment = segment_id;
    report->damaged_offset = offset;
    return EMBER_CORRUPT;
}

static ember_status verify_open_segment(const ekv_segment *segment, bool is_active, uint64_t *next_sequence,
                                        ember_verify_report *report)
{
    ekv_replay_result result;
    if (*next_sequence != 0 && segment->base_sequence != *next_sequence) {
        return report_damage(report, segment->id, 0);
    }
    ember_status status = ekv_segment_replay(segment, ignore_record, NULL, &result);
    if (status != EMBER_OK) {
        return status;
    }
    *next_sequence = result.next_sequence;
    report->frames += result.frames;
    report->records += result.records;
    report->total_bytes += segment->size;
    if (result.is_damaged && (!is_active || result.has_frames_after_damage)) {
        return report_damage(report, segment->id, result.valid_end);
    }
    report->torn_tail_bytes = segment->size - result.valid_end;
    report->clean_close = !result.is_damaged && (result.ends_with_close_marker || report->frames == 0);
    return EMBER_OK;
}

static ember_status verify_segments(const char *directory, const ekv_manifest *manifest,
                                    ember_verify_report *report)
{
    uint64_t next_sequence = 0;
    for (size_t i = 0; i < manifest->segment_count; ++i) {
        ekv_segment segment;
        uint64_t id = manifest->segment_ids[i];
        ember_status status = ekv_segment_open(directory, id, false, &segment);
        if (status == EMBER_CORRUPT) {
            return report_damage(report, id, 0);
        }
        if (status != EMBER_OK) {
            return status;
        }
        ++report->segments;
        status = verify_open_segment(&segment, i + 1 == manifest->segment_count, &next_sequence, report);
        ekv_segment_close(&segment);
        if (status != EMBER_OK) {
            return status;
        }
    }
    return EMBER_OK;
}

ember_status ember_verify(const char *path_utf8, ember_verify_report *out_report)
{
    if (!path_utf8 || path_utf8[0] == '\0' || !out_report) {
        return EMBER_INVALID_ARGUMENT;
    }
    memset(out_report, 0, sizeof *out_report);
    char *lock_path = ekv_join_path(path_utf8, EKV_LOCK_NAME);
    if (!lock_path) {
        return EMBER_NO_MEMORY;
    }
    ekv_file lock_file;
    ember_status status = ekv_platform_lock(lock_path, false, false, &lock_file);
    free(lock_path);
    if (status != EMBER_OK) {
        return status;
    }
    ekv_manifest manifest;
    status = ekv_manifest_read(path_utf8, &manifest);
    if (status == EMBER_OK) {
        status = verify_segments(path_utf8, &manifest, out_report);
        ekv_manifest_destroy(&manifest);
    }
    ekv_platform_close(&lock_file);
    return status;
}
