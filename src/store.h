#ifndef EKV_STORE_H
#define EKV_STORE_H

#include "batch.h"
#include "bytes.h"
#include "index.h"
#include "segment.h"

struct ember_db {
    char *directory;
    ember_options options;
    ekv_rwlock lock;
    ekv_file lock_file;
    ekv_segment_list segments;
    ekv_index index;
    ember_batch single_write;
    uint64_t next_sequence;
    uint64_t next_segment_id;
    uint64_t live_bytes;
    uint64_t discarded_tail_bytes;
    bool opened_after_clean_close;
    bool needs_close_marker;
    bool has_failed;
};

static inline uint64_t ekv_entry_record_size(const ekv_entry *entry)
{
    return ekv_record_size(entry->key_size, entry->location.value_size);
}

ember_status ekv_store_load(ember_db *db);
ember_status ekv_store_check_writable(const ember_db *db);
ember_status ekv_store_save_manifest(ember_db *db, const ekv_segment_list *segments, uint64_t next_segment_id);
ember_status ekv_store_read_record(const ember_db *db, const ekv_entry *entry, ekv_buffer *buffer,
                                   ekv_record *out_record);
void ekv_store_apply_entry(ember_db *db, ekv_entry *entry);
void ekv_store_apply_delete(ember_db *db, const void *key, size_t key_size);

#endif
