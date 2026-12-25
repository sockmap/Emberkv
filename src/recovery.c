#include "manifest.h"
#include "paths.h"
#include "store.h"

#include <stdlib.h>
#include <string.h>

typedef struct replay_target {
    ember_db *db;
    uint32_t segment_index;
} replay_target;

typedef struct found_segments {
    uint64_t *ids;
    size_t count;
    size_t capacity;
    bool out_of_memory;
} found_segments;

static ember_status apply_replayed_record(void *context, const ekv_record *record, uint64_t offset,
                                          uint64_t sequence)
{
    replay_target *target = context;
    if (record->type == EKV_RECORD_DELETE) {
        ekv_store_apply_delete(target->db, record->key, record->key_size);
        return EMBER_OK;
    }
    ekv_location location = {offset, sequence, target->segment_index, record->value_size};
    if (!ekv_index_reserve(&target->db->index, 1)) {
        return EMBER_NO_MEMORY;
    }
    ekv_entry *entry = ekv_entry_create(record->key, record->key_size, location);
    if (!entry) {
        return EMBER_NO_MEMORY;
    }
    ekv_store_apply_entry(target->db, entry);
    return EMBER_OK;
}

static bool collect_segment_id(void *context, const char *name)
{
    found_segments *found = context;
    uint64_t id;
    if (!ekv_parse_segment_name(name, &id)) {
        return true;
    }
    if (found->count == found->capacity) {
        size_t capacity = found->capacity ? found->capacity * 2 : 16;
        uint64_t *ids = realloc(found->ids, capacity * sizeof *ids);
        if (!ids) {
            found->out_of_memory = true;
            return false;
        }
        found->ids = ids;
        found->capacity = capacity;
    }
    found->ids[found->count++] = id;
    return true;
}

static ember_status find_segments(const char *directory, found_segments *out)
{
    memset(out, 0, sizeof *out);
    ember_status status = ekv_platform_list_directory(directory, collect_segment_id, out);
    return out->out_of_memory ? EMBER_NO_MEMORY : status;
}

static bool manifest_contains(const ekv_manifest *manifest, uint64_t id)
{
    for (size_t i = 0; i < manifest->segment_count; ++i) {
        if (manifest->segment_ids[i] == id) {
            return true;
        }
    }
    return false;
}

static ember_status remove_orphans(ember_db *db, const ekv_manifest *manifest)
{
    found_segments found;
    ember_status status = find_segments(db->directory, &found);
    for (size_t i = 0; i < found.count && status == EMBER_OK; ++i) {
        if (!manifest_contains(manifest, found.ids[i])) {
            ekv_segment_delete(db->directory, found.ids[i]);
            if (found.ids[i] >= db->next_segment_id) {
                db->next_segment_id = found.ids[i] + 1;
            }
        }
    }
    free(found.ids);
    return status;
}

static ember_status refuse_if_segment_has_data(const char *directory, uint64_t id)
{
    ekv_file file;
    uint64_t size = 0;
    char name[EKV_SEGMENT_NAME_SIZE];
    ekv_format_segment_name(name, id);
    char *path = ekv_join_path(directory, name);
    if (!path) {
        return EMBER_NO_MEMORY;
    }
    ember_status status = ekv_platform_open(path, EKV_OPEN_READ, &file);
    free(path);
    if (status != EMBER_OK) {
        return status;
    }
    status = ekv_platform_size(&file, &size);
    ekv_platform_close(&file);
    return status == EMBER_OK && size > EKV_SEGMENT_HEADER_SIZE ? EMBER_CORRUPT : status;
}

static ember_status clear_interrupted_creation(ember_db *db)
{
    found_segments found;
    ember_status status = find_segments(db->directory, &found);
    if (status == EMBER_OK && found.count > 1) {
        status = EMBER_CORRUPT;
    }
    if (status == EMBER_OK && found.count == 1) {
        status = refuse_if_segment_has_data(db->directory, found.ids[0]);
        if (status == EMBER_OK) {
            status = ekv_segment_delete(db->directory, found.ids[0]);
        }
    }
    free(found.ids);
    return status;
}

static ember_status create_store(ember_db *db)
{
    ember_status status = clear_interrupted_creation(db);
    if (status != EMBER_OK) {
        return status;
    }
    if (!ekv_segment_list_reserve_one(&db->segments)) {
        return EMBER_NO_MEMORY;
    }
    db->next_sequence = 1;
    db->next_segment_id = 2;
    db->opened_after_clean_close = true;
    status = ekv_segment_create(db->directory, 1, db->next_sequence, &db->segments.items[0]);
    if (status != EMBER_OK) {
        return status;
    }
    db->segments.count = 1;
    return ekv_store_save_manifest(db, &db->segments, db->next_segment_id);
}

static bool damage_is_recoverable(const ember_db *db, const ekv_replay_result *result, bool is_active)
{
    if (!is_active) {
        return false;
    }
    return !result->has_frames_after_damage || db->options.recovery_mode == EMBER_RECOVER_PREFIX;
}

static ember_status discard_tail(ember_db *db, ekv_segment *segment, uint64_t valid_end)
{
    db->discarded_tail_bytes = segment->size - valid_end;
    if (!db->options.read_only) {
        ember_status status = ekv_platform_truncate(&segment->file, valid_end);
        if (status != EMBER_OK) {
            return status;
        }
    }
    segment->size = valid_end;
    return EMBER_OK;
}

static ember_status finish_active_segment(ember_db *db, ekv_segment *segment, const ekv_replay_result *result)
{
    bool holds_nothing = result->frames == 0 && db->segments.count == 1;
    db->opened_after_clean_close = !result->is_damaged && (result->ends_with_close_marker || holds_nothing);
    db->needs_close_marker = !result->ends_with_close_marker && !holds_nothing;
    if (db->options.read_only || db->opened_after_clean_close) {
        return EMBER_OK;
    }
    return ekv_platform_flush(&segment->file);
}

static ember_status load_segment(ember_db *db, uint64_t id, bool is_first, bool is_active)
{
    if (!ekv_segment_list_reserve_one(&db->segments)) {
        return EMBER_NO_MEMORY;
    }
    ekv_segment *segment = &db->segments.items[db->segments.count];
    ember_status status = ekv_segment_open(db->directory, id, is_active && !db->options.read_only, segment);
    if (status != EMBER_OK) {
        return status;
    }
    replay_target target = {db, (uint32_t)db->segments.count++};
    if (!is_first && segment->base_sequence != db->next_sequence) {
        return EMBER_CORRUPT;
    }
    ekv_replay_result result;
    status = ekv_segment_replay(segment, apply_replayed_record, &target, &result);
    if (status != EMBER_OK) {
        return status;
    }
    db->next_sequence = result.next_sequence;
    if (result.is_damaged) {
        if (!damage_is_recoverable(db, &result, is_active)) {
            return EMBER_CORRUPT;
        }
        status = discard_tail(db, segment, result.valid_end);
    }
    return status == EMBER_OK && is_active ? finish_active_segment(db, segment, &result) : status;
}

static ember_status load_from_manifest(ember_db *db, const ekv_manifest *manifest)
{
    db->next_segment_id = manifest->next_segment_id;
    for (size_t i = 0; i < manifest->segment_count; ++i) {
        ember_status status =
            load_segment(db, manifest->segment_ids[i], i == 0, i + 1 == manifest->segment_count);
        if (status != EMBER_OK) {
            return status;
        }
    }
    return db->options.read_only ? EMBER_OK : remove_orphans(db, manifest);
}

ember_status ekv_store_load(ember_db *db)
{
    ekv_manifest manifest;
    ember_status status = ekv_manifest_read(db->directory, &manifest);
    if (status == EMBER_NOT_FOUND && db->options.create_if_missing && !db->options.read_only) {
        return create_store(db);
    }
    if (status == EMBER_OK) {
        status = load_from_manifest(db, &manifest);
        ekv_manifest_destroy(&manifest);
    }
    return status;
}
