#include "store.h"

#include "manifest.h"
#include "paths.h"

#include <stdlib.h>
#include <string.h>

void ember_options_init(ember_options *options)
{
    if (options) {
        memset(options, 0, sizeof *options);
        options->struct_size = sizeof *options;
        options->sync_mode = EMBER_SYNC_ALWAYS;
        options->recovery_mode = EMBER_RECOVER_TORN_TAIL;
        options->segment_size = EMBER_DEFAULT_SEGMENT_SIZE;
        options->create_if_missing = true;
    }
}

void ember_free(void *value)
{
    free(value);
}

static bool options_are_valid(const ember_options *options)
{
    return options->struct_size == sizeof *options &&
           (options->sync_mode == EMBER_SYNC_ALWAYS || options->sync_mode == EMBER_SYNC_NONE) &&
           (options->recovery_mode == EMBER_RECOVER_TORN_TAIL || options->recovery_mode == EMBER_RECOVER_PREFIX) &&
           options->segment_size >= EMBER_MIN_SEGMENT_SIZE;
}

static void destroy_db(ember_db *db)
{
    ekv_segment_list_destroy(&db->segments);
    ekv_index_destroy(&db->index);
    ekv_batch_dispose(&db->single_write);
    ekv_platform_close(&db->lock_file);
    free(db->directory);
    free(db);
}

static ember_status acquire_store_lock(ember_db *db)
{
    bool may_create = db->options.create_if_missing && !db->options.read_only;
    if (may_create) {
        ember_status status = ekv_platform_create_directory(db->directory);
        if (status != EMBER_OK) {
            return status;
        }
    }
    char *path = ekv_join_path(db->directory, EKV_LOCK_NAME);
    if (!path) {
        return EMBER_NO_MEMORY;
    }
    ember_status status = ekv_platform_lock(path, !db->options.read_only, may_create, &db->lock_file);
    free(path);
    return status;
}

static ember_status prepare_db(ember_db *db, const char *path)
{
    ekv_hash_seed seed;
    ember_status status = ekv_platform_random(&seed, sizeof seed);
    if (status != EMBER_OK) {
        return status;
    }
    ekv_index_init(&db->index, seed);
    ekv_rwlock_init(&db->lock);
    ekv_batch_init(&db->single_write);
    size_t path_size = strlen(path) + 1;
    db->directory = malloc(path_size);
    if (!db->directory) {
        return EMBER_NO_MEMORY;
    }
    memcpy(db->directory, path, path_size);
    status = acquire_store_lock(db);
    return status == EMBER_OK ? ekv_store_load(db) : status;
}

ember_status ember_open(const char *path_utf8, const ember_options *options, ember_db **out_db)
{
    ember_options effective;
    if (!out_db) {
        return EMBER_INVALID_ARGUMENT;
    }
    *out_db = NULL;
    ember_options_init(&effective);
    if (options) {
        effective = *options;
    }
    if (!path_utf8 || path_utf8[0] == '\0' || !options_are_valid(&effective)) {
        return EMBER_INVALID_ARGUMENT;
    }
    ember_db *db = calloc(1, sizeof *db);
    if (!db) {
        return EMBER_NO_MEMORY;
    }
    db->options = effective;
    ember_status status = prepare_db(db, path_utf8);
    if (status != EMBER_OK) {
        destroy_db(db);
        return status;
    }
    *out_db = db;
    return EMBER_OK;
}

static ekv_segment *active_segment(ember_db *db)
{
    return &db->segments.items[db->segments.count - 1];
}

static ember_status flush_active(ember_db *db)
{
    ember_status status = ekv_platform_flush(&active_segment(db)->file);
    if (status != EMBER_OK) {
        db->has_failed = true;
    }
    return status;
}

static ember_status append_frame(ember_db *db, uint8_t *frame, size_t size, uint32_t record_count)
{
    ekv_segment *segment = active_segment(db);
    bool uncertain;
    ekv_seal_frame(frame, size, record_count, segment->salt, db->next_sequence);
    ember_status status = ekv_segment_append(segment, frame, size, &uncertain);
    if (uncertain) {
        db->has_failed = true;
    }
    return status;
}

static ember_status write_close_marker(ember_db *db)
{
    uint8_t marker[EKV_FRAME_HEADER_SIZE];
    if (db->needs_close_marker) {
        ember_status status = append_frame(db, marker, sizeof marker, 0);
        if (status != EMBER_OK) {
            return status;
        }
        db->needs_close_marker = false;
        return flush_active(db);
    }
    return EMBER_OK;
}

ember_status ember_close(ember_db *db)
{
    if (!db) {
        return EMBER_OK;
    }
    ember_status status = EMBER_OK;
    if (db->has_failed) {
        status = EMBER_FAILED;
    } else if (!db->options.read_only) {
        status = write_close_marker(db);
    }
    destroy_db(db);
    return status;
}

ember_status ekv_store_check_writable(const ember_db *db)
{
    if (db->options.read_only) {
        return EMBER_READ_ONLY;
    }
    return db->has_failed ? EMBER_FAILED : EMBER_OK;
}

ember_status ekv_store_save_manifest(ember_db *db, const ekv_segment_list *segments, uint64_t next_segment_id)
{
    bool uncertain;
    ekv_manifest manifest = {next_segment_id, calloc(segments->count, sizeof(uint64_t)), segments->count};
    if (!manifest.segment_ids) {
        return EMBER_NO_MEMORY;
    }
    for (size_t i = 0; i < segments->count; ++i) {
        manifest.segment_ids[i] = segments->items[i].id;
    }
    ember_status status = ekv_manifest_write(db->directory, &manifest, &uncertain);
    if (uncertain) {
        db->has_failed = true;
    }
    ekv_manifest_destroy(&manifest);
    return status;
}

static ember_status rotate_segment(ember_db *db)
{
    if (!ekv_segment_list_reserve_one(&db->segments)) {
        return EMBER_NO_MEMORY;
    }
    ember_status status = flush_active(db);
    if (status != EMBER_OK) {
        return status;
    }
    uint64_t id = db->next_segment_id++;
    ekv_segment *segment = &db->segments.items[db->segments.count];
    status = ekv_segment_create(db->directory, id, db->next_sequence, segment);
    if (status != EMBER_OK) {
        return status;
    }
    ++db->segments.count;
    status = ekv_store_save_manifest(db, &db->segments, db->next_segment_id);
    if (status != EMBER_OK) {
        --db->segments.count;
        ekv_segment_close(segment);
        if (!db->has_failed) {
            ekv_segment_delete(db->directory, id);
        }
    }
    return status;
}

static ember_status rotate_if_full(ember_db *db, size_t frame_size)
{
    uint64_t used = active_segment(db)->size;
    bool is_empty = used == EKV_SEGMENT_HEADER_SIZE;
    return !is_empty && used + frame_size > db->options.segment_size ? rotate_segment(db) : EMBER_OK;
}

void ekv_store_apply_entry(ember_db *db, ekv_entry *entry)
{
    db->live_bytes += ekv_entry_record_size(entry);
    ekv_entry *replaced = ekv_index_insert(&db->index, entry);
    if (replaced) {
        db->live_bytes -= ekv_entry_record_size(replaced);
        free(replaced);
    }
}

void ekv_store_apply_delete(ember_db *db, const void *key, size_t key_size)
{
    ekv_entry *removed = ekv_index_remove(&db->index, key, key_size);
    if (removed) {
        db->live_bytes -= ekv_entry_record_size(removed);
        free(removed);
    }
}

static void free_entries(ekv_entry **entries, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        free(entries[i]);
    }
    free(entries);
}

static ekv_record next_batch_record(const ember_batch *batch, size_t *position)
{
    ekv_record record = {0};
    const uint8_t *bytes = batch->frame.data + *position;
    record.type = (ekv_record_type)ekv_load_u32(bytes + 4);
    record.key_size = ekv_load_u32(bytes + 8);
    record.value_size = ekv_load_u32(bytes + 12);
    record.key = bytes + EKV_RECORD_HEADER_SIZE;
    record.value = record.key + record.key_size;
    *position += (size_t)ekv_record_size(record.key_size, record.value_size);
    return record;
}

static ember_status prepare_entries(ember_db *db, const ember_batch *batch, ekv_entry ***out_entries)
{
    if (!ekv_index_reserve(&db->index, batch->record_count)) {
        return EMBER_NO_MEMORY;
    }
    ekv_entry **entries = calloc(batch->record_count, sizeof *entries);
    if (!entries) {
        return EMBER_NO_MEMORY;
    }
    uint32_t segment_index = (uint32_t)(db->segments.count - 1);
    uint64_t frame_offset = active_segment(db)->size;
    size_t position = EKV_FRAME_HEADER_SIZE;
    for (uint32_t i = 0; i < batch->record_count; ++i) {
        ekv_location location = {frame_offset + position, db->next_sequence, segment_index, 0};
        ekv_record record = next_batch_record(batch, &position);
        location.value_size = record.value_size;
        if (record.type == EKV_RECORD_PUT) {
            entries[i] = ekv_entry_create(record.key, record.key_size, location);
            if (!entries[i]) {
                free_entries(entries, i);
                return EMBER_NO_MEMORY;
            }
        }
    }
    *out_entries = entries;
    return EMBER_OK;
}

static void apply_batch(ember_db *db, const ember_batch *batch, ekv_entry **entries)
{
    size_t position = EKV_FRAME_HEADER_SIZE;
    for (uint32_t i = 0; i < batch->record_count; ++i) {
        ekv_record record = next_batch_record(batch, &position);
        if (entries[i]) {
            ekv_store_apply_entry(db, entries[i]);
        } else {
            ekv_store_apply_delete(db, record.key, record.key_size);
        }
    }
}

static ember_status commit_batch(ember_db *db, ember_batch *batch)
{
    ember_status status = ekv_store_check_writable(db);
    if (status != EMBER_OK || batch->record_count == 0) {
        return status;
    }
    status = rotate_if_full(db, batch->frame.size);
    if (status != EMBER_OK) {
        return status;
    }
    ekv_entry **entries;
    status = prepare_entries(db, batch, &entries);
    if (status != EMBER_OK) {
        return status;
    }
    status = append_frame(db, batch->frame.data, batch->frame.size, batch->record_count);
    if (status == EMBER_OK && db->options.sync_mode == EMBER_SYNC_ALWAYS) {
        status = flush_active(db);
    }
    if (status != EMBER_OK) {
        free_entries(entries, batch->record_count);
        return status;
    }
    apply_batch(db, batch, entries);
    free(entries);
    ++db->next_sequence;
    db->needs_close_marker = true;
    return EMBER_OK;
}

ember_status ember_write(ember_db *db, ember_batch *batch)
{
    if (!db || !batch) {
        return EMBER_INVALID_ARGUMENT;
    }
    ekv_rwlock_lock_exclusive(&db->lock);
    ember_status status = commit_batch(db, batch);
    ekv_rwlock_unlock_exclusive(&db->lock);
    return status;
}

ember_status ember_put(ember_db *db, const void *key, size_t key_size, const void *value, size_t value_size)
{
    if (!db) {
        return EMBER_INVALID_ARGUMENT;
    }
    ekv_rwlock_lock_exclusive(&db->lock);
    ember_batch_clear(&db->single_write);
    ember_status status = ember_batch_put(&db->single_write, key, key_size, value, value_size);
    if (status == EMBER_OK) {
        status = commit_batch(db, &db->single_write);
    }
    ekv_rwlock_unlock_exclusive(&db->lock);
    return status;
}

static ember_status delete_locked(ember_db *db, const void *key, size_t key_size)
{
    ember_status status = ekv_store_check_writable(db);
    if (status != EMBER_OK) {
        return status;
    }
    if (!ekv_index_find(&db->index, key, key_size)) {
        return EMBER_NOT_FOUND;
    }
    ember_batch_clear(&db->single_write);
    status = ember_batch_delete(&db->single_write, key, key_size);
    return status == EMBER_OK ? commit_batch(db, &db->single_write) : status;
}

ember_status ember_delete(ember_db *db, const void *key, size_t key_size)
{
    if (!db) {
        return EMBER_INVALID_ARGUMENT;
    }
    ember_status status = ekv_validate_key(key, key_size);
    if (status != EMBER_OK) {
        return status;
    }
    ekv_rwlock_lock_exclusive(&db->lock);
    status = delete_locked(db, key, key_size);
    ekv_rwlock_unlock_exclusive(&db->lock);
    return status;
}

ember_status ekv_store_read_record(const ember_db *db, const ekv_entry *entry, ekv_buffer *buffer,
                                   ekv_record *out_record)
{
    const ekv_segment *segment = &db->segments.items[entry->location.segment];
    size_t size = (size_t)ekv_entry_record_size(entry);
    if (!ekv_buffer_reserve(buffer, size)) {
        return EMBER_NO_MEMORY;
    }
    ember_status status = ekv_platform_read_at(&segment->file, entry->location.offset, buffer->data, size);
    if (status != EMBER_OK) {
        return status;
    }
    bool valid = ekv_decode_record(buffer->data, size, segment->salt, entry->location.sequence, out_record) &&
                 out_record->type == EKV_RECORD_PUT && out_record->key_size == entry->key_size &&
                 out_record->value_size == entry->location.value_size &&
                 memcmp(out_record->key, entry->key, entry->key_size) == 0;
    return valid ? EMBER_OK : EMBER_CORRUPT;
}

static ember_status get_locked(ember_db *db, const void *key, size_t key_size, void **out_value,
                               size_t *out_value_size)
{
    const ekv_entry *entry = ekv_index_find(&db->index, key, key_size);
    if (!entry) {
        return EMBER_NOT_FOUND;
    }
    ekv_buffer buffer = {0};
    ekv_record record;
    ember_status status = ekv_store_read_record(db, entry, &buffer, &record);
    if (status != EMBER_OK) {
        ekv_buffer_destroy(&buffer);
        return status;
    }
    *out_value_size = record.value_size;
    memmove(buffer.data, record.value, record.value_size);
    *out_value = buffer.data;
    return EMBER_OK;
}

ember_status ember_get(ember_db *db, const void *key, size_t key_size, void **out_value, size_t *out_value_size)
{
    if (!db || !out_value || !out_value_size) {
        return EMBER_INVALID_ARGUMENT;
    }
    *out_value = NULL;
    *out_value_size = 0;
    ember_status status = ekv_validate_key(key, key_size);
    if (status != EMBER_OK) {
        return status;
    }
    ekv_rwlock_lock_shared(&db->lock);
    status = get_locked(db, key, key_size, out_value, out_value_size);
    ekv_rwlock_unlock_shared(&db->lock);
    return status;
}

ember_status ember_sync(ember_db *db)
{
    if (!db) {
        return EMBER_INVALID_ARGUMENT;
    }
    ekv_rwlock_lock_exclusive(&db->lock);
    ember_status status = ekv_store_check_writable(db);
    if (status == EMBER_OK) {
        status = flush_active(db);
    }
    ekv_rwlock_unlock_exclusive(&db->lock);
    return status;
}

ember_status ember_get_stats(ember_db *db, ember_stats *out_stats)
{
    if (!db || !out_stats) {
        return EMBER_INVALID_ARGUMENT;
    }
    memset(out_stats, 0, sizeof *out_stats);
    ekv_rwlock_lock_shared(&db->lock);
    out_stats->keys = db->index.count;
    out_stats->segments = db->segments.count;
    for (size_t i = 0; i < db->segments.count; ++i) {
        out_stats->total_bytes += db->segments.items[i].size;
    }
    out_stats->live_bytes = db->live_bytes;
    out_stats->next_sequence = db->next_sequence;
    out_stats->discarded_tail_bytes = db->discarded_tail_bytes;
    out_stats->opened_after_clean_close = db->opened_after_clean_close;
    ekv_rwlock_unlock_shared(&db->lock);
    return EMBER_OK;
}
