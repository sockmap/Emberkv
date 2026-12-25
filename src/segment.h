#ifndef EKV_SEGMENT_H
#define EKV_SEGMENT_H

#include "format.h"
#include "platform.h"

typedef struct ekv_segment {
    uint64_t id;
    uint64_t base_sequence;
    uint64_t salt;
    uint64_t size;
    ekv_file file;
} ekv_segment;

typedef struct ekv_segment_list {
    ekv_segment *items;
    size_t count;
    size_t capacity;
} ekv_segment_list;

typedef struct ekv_replay_result {
    uint64_t valid_end;
    uint64_t next_sequence;
    uint64_t frames;
    uint64_t records;
    bool is_damaged;
    bool has_frames_after_damage;
    bool ends_with_close_marker;
} ekv_replay_result;

typedef ember_status (*ekv_record_visitor)(void *context, const ekv_record *record, uint64_t offset,
                                           uint64_t sequence);

ember_status ekv_segment_create(const char *directory, uint64_t id, uint64_t base_sequence, ekv_segment *out);
ember_status ekv_segment_open(const char *directory, uint64_t id, bool writable, ekv_segment *out);
void ekv_segment_close(ekv_segment *segment);
ember_status ekv_segment_delete(const char *directory, uint64_t id);
ember_status ekv_segment_append(ekv_segment *segment, const uint8_t *frame, size_t size, bool *out_uncertain);
ember_status ekv_segment_replay(const ekv_segment *segment, ekv_record_visitor visit, void *context,
                                ekv_replay_result *out);

bool ekv_segment_list_reserve_one(ekv_segment_list *list);
void ekv_segment_list_destroy(ekv_segment_list *list);

#endif
