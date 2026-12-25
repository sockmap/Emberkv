#include "store.h"

#include <stdlib.h>
#include <string.h>

#define COMPACTION_FRAME_SIZE (1024u * 1024u)

typedef struct compaction {
    ember_db *db;
    ekv_segment_list outputs;
    ekv_index index;
    ember_batch batch;
    ekv_buffer record_buffer;
    ekv_entry **pending;
    size_t pending_count;
    size_t pending_capacity;
    uint64_t next_sequence;
} compaction;

static int compare_locations(const void *left, const void *right)
{
    const ekv_location *a = &(*(ekv_entry *const *)left)->location;
    const ekv_location *b = &(*(ekv_entry *const *)right)->location;
    if (a->segment != b->segment) {
        return a->segment < b->segment ? -1 : 1;
    }
    return (a->offset > b->offset) - (a->offset < b->offset);
}

static ember_status sorted_entries(const ekv_index *index, ekv_entry ***out_entries)
{
    ekv_entry **entries = calloc(index->count + 1, sizeof *entries);
    if (!entries) {
        return EMBER_NO_MEMORY;
    }
    size_t count = 0;
    for (size_t i = 0; i < index->capacity; ++i) {
        if (index->slots[i].entry) {
            entries[count++] = index->slots[i].entry;
        }
    }
    qsort(entries, count, sizeof *entries, compare_locations);
    *out_entries = entries;
    return EMBER_OK;
}

static ember_status add_output(compaction *run)
{
    if (!ekv_segment_list_reserve_one(&run->outputs)) {
        return EMBER_NO_MEMORY;
    }
    ekv_segment *segment = &run->outputs.items[run->outputs.count];
    ember_status status =
        ekv_segment_create(run->db->directory, run->db->next_segment_id++, run->next_sequence, segment);
    if (status == EMBER_OK) {
        ++run->outputs.count;
    }
    return status;
}

static ember_status add_output_if_full(compaction *run, size_t frame_size)
{
    ekv_segment *current = &run->outputs.items[run->outputs.count - 1];
    bool is_empty = current->size == EKV_SEGMENT_HEADER_SIZE;
    if (is_empty || current->size + frame_size <= run->db->options.segment_size) {
        return EMBER_OK;
    }
    ember_status status = ekv_platform_flush(&current->file);
    return status == EMBER_OK ? add_output(run) : status;
}

static void index_pending(compaction *run, uint64_t frame_offset)
{
    uint64_t offset = frame_offset + EKV_FRAME_HEADER_SIZE;
    for (size_t i = 0; i < run->pending_count; ++i) {
        ekv_entry *entry = run->pending[i];
        entry->location.offset = offset;
        entry->location.sequence = run->next_sequence;
        entry->location.segment = (uint32_t)(run->outputs.count - 1);
        offset += ekv_entry_record_size(entry);
        ekv_index_insert(&run->index, entry);
    }
    run->pending_count = 0;
}

static ember_status write_pending_frame(compaction *run)
{
    if (run->pending_count == 0) {
        return EMBER_OK;
    }
    ember_status status = add_output_if_full(run, run->batch.frame.size);
    if (status != EMBER_OK) {
        return status;
    }
    ekv_segment *output = &run->outputs.items[run->outputs.count - 1];
    uint64_t frame_offset = output->size;
    bool uncertain;
    ekv_seal_frame(run->batch.frame.data, run->batch.frame.size, run->batch.record_count, output->salt,
                   run->next_sequence);
    status = ekv_segment_append(output, run->batch.frame.data, run->batch.frame.size, &uncertain);
    if (status == EMBER_OK) {
        index_pending(run, frame_offset);
        ember_batch_clear(&run->batch);
        ++run->next_sequence;
    }
    return status;
}

static bool reserve_pending(compaction *run)
{
    if (run->pending_count < run->pending_capacity) {
        return true;
    }
    size_t capacity = run->pending_capacity ? run->pending_capacity * 2 : 256;
    ekv_entry **pending = realloc(run->pending, capacity * sizeof *pending);
    if (!pending) {
        return false;
    }
    run->pending = pending;
    run->pending_capacity = capacity;
    return true;
}

static uint64_t batch_size_limit(const compaction *run)
{
    uint64_t room = run->db->options.segment_size - EKV_SEGMENT_HEADER_SIZE;
    return room < COMPACTION_FRAME_SIZE ? room : COMPACTION_FRAME_SIZE;
}

static ember_status copy_entry(compaction *run, const ekv_entry *entry)
{
    ekv_record record;
    uint64_t combined_size = run->batch.frame.size + ekv_entry_record_size(entry);
    if (run->pending_count > 0 && combined_size > batch_size_limit(run)) {
        ember_status status = write_pending_frame(run);
        if (status != EMBER_OK) {
            return status;
        }
    }
    ember_status status = ekv_store_read_record(run->db, entry, &run->record_buffer, &record);
    if (status != EMBER_OK) {
        return status;
    }
    if (!reserve_pending(run)) {
        return EMBER_NO_MEMORY;
    }
    status = ember_batch_put(&run->batch, record.key, record.key_size, record.value, record.value_size);
    if (status != EMBER_OK) {
        return status;
    }
    ekv_entry *copy = ekv_entry_create(entry->key, entry->key_size, entry->location);
    if (!copy) {
        return EMBER_NO_MEMORY;
    }
    run->pending[run->pending_count++] = copy;
    return EMBER_OK;
}

static ember_status copy_live_records(compaction *run)
{
    ekv_entry **entries;
    size_t count = run->db->index.count;
    if (!ekv_index_reserve(&run->index, count)) {
        return EMBER_NO_MEMORY;
    }
    ember_status status = sorted_entries(&run->db->index, &entries);
    if (status != EMBER_OK) {
        return status;
    }
    for (size_t i = 0; i < count && status == EMBER_OK; ++i) {
        status = copy_entry(run, entries[i]);
    }
    free(entries);
    if (status == EMBER_OK) {
        status = write_pending_frame(run);
    }
    if (status == EMBER_OK) {
        status = ekv_platform_flush(&run->outputs.items[run->outputs.count - 1].file);
    }
    return status;
}

static void close_and_delete_segments(const char *directory, ekv_segment_list *segments)
{
    for (size_t i = 0; i < segments->count; ++i) {
        ekv_segment_close(&segments->items[i]);
        ekv_segment_delete(directory, segments->items[i].id);
    }
    ekv_segment_list_destroy(segments);
}

static void adopt_outputs(compaction *run)
{
    ember_db *db = run->db;
    ekv_segment_list old_segments = db->segments;
    ekv_index old_index = db->index;
    db->segments = run->outputs;
    db->index = run->index;
    db->next_sequence = run->next_sequence;
    db->needs_close_marker = db->index.count > 0;
    run->outputs = (ekv_segment_list){0};
    run->index = (ekv_index){0};
    ekv_index_destroy(&old_index);
    close_and_delete_segments(db->directory, &old_segments);
}

static void discard_outputs(compaction *run)
{
    if (run->db->has_failed) {
        ekv_segment_list_destroy(&run->outputs);
    } else {
        close_and_delete_segments(run->db->directory, &run->outputs);
    }
}

static void release(compaction *run)
{
    for (size_t i = 0; i < run->pending_count; ++i) {
        free(run->pending[i]);
    }
    free(run->pending);
    ekv_index_destroy(&run->index);
    ekv_batch_dispose(&run->batch);
    ekv_buffer_destroy(&run->record_buffer);
}

static ember_status compact_locked(ember_db *db)
{
    ember_status status = ekv_store_check_writable(db);
    if (status != EMBER_OK) {
        return status;
    }
    compaction run = {0};
    run.db = db;
    run.next_sequence = db->next_sequence;
    ekv_index_init(&run.index, db->index.seed);
    status = add_output(&run);
    if (status == EMBER_OK) {
        status = copy_live_records(&run);
    }
    if (status == EMBER_OK) {
        status = ekv_store_save_manifest(db, &run.outputs, db->next_segment_id);
    }
    if (status == EMBER_OK) {
        adopt_outputs(&run);
    } else {
        discard_outputs(&run);
    }
    release(&run);
    return status;
}

ember_status ember_compact(ember_db *db)
{
    if (!db) {
        return EMBER_INVALID_ARGUMENT;
    }
    ekv_rwlock_lock_exclusive(&db->lock);
    ember_status status = compact_locked(db);
    ekv_rwlock_unlock_exclusive(&db->lock);
    return status;
}
