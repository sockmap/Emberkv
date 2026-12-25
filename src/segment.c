#include "segment.h"

#include "buffer.h"
#include "paths.h"

#include <stdlib.h>
#include <string.h>

#define WINDOW_SIZE (1024u * 1024u)

typedef struct file_window {
    const ekv_file *file;
    uint64_t file_size;
    uint64_t start;
    ekv_buffer buffer;
} file_window;

static char *segment_path(const char *directory, uint64_t id)
{
    char name[EKV_SEGMENT_NAME_SIZE];
    ekv_format_segment_name(name, id);
    return ekv_join_path(directory, name);
}

static ember_status write_segment_header(ekv_segment *segment)
{
    uint8_t bytes[EKV_SEGMENT_HEADER_SIZE];
    ekv_segment_header header = {segment->id, segment->base_sequence, segment->salt};
    ekv_encode_segment_header(bytes, &header);
    ember_status status = ekv_platform_write_at(&segment->file, 0, bytes, sizeof bytes);
    if (status == EMBER_OK) {
        status = ekv_platform_flush(&segment->file);
    }
    segment->size = sizeof bytes;
    return status;
}

ember_status ekv_segment_create(const char *directory, uint64_t id, uint64_t base_sequence, ekv_segment *out)
{
    memset(out, 0, sizeof *out);
    out->id = id;
    out->base_sequence = base_sequence;
    ember_status status = ekv_platform_random(&out->salt, sizeof out->salt);
    if (status != EMBER_OK) {
        return status;
    }
    char *path = segment_path(directory, id);
    if (!path) {
        return EMBER_NO_MEMORY;
    }
    status = ekv_platform_open(path, EKV_OPEN_CREATE_NEW, &out->file);
    if (status == EMBER_OK) {
        status = write_segment_header(out);
        if (status != EMBER_OK) {
            ekv_segment_close(out);
            ekv_platform_delete(path);
        }
    }
    free(path);
    return status;
}

static ember_status read_segment_header(ekv_segment *segment)
{
    uint8_t bytes[EKV_SEGMENT_HEADER_SIZE];
    ekv_segment_header header;
    ember_status status = ekv_platform_size(&segment->file, &segment->size);
    if (status != EMBER_OK) {
        return status;
    }
    if (segment->size < sizeof bytes) {
        return EMBER_CORRUPT;
    }
    status = ekv_platform_read_at(&segment->file, 0, bytes, sizeof bytes);
    if (status != EMBER_OK) {
        return status;
    }
    if (!ekv_decode_segment_header(bytes, &header) || header.id != segment->id) {
        return EMBER_CORRUPT;
    }
    segment->base_sequence = header.base_sequence;
    segment->salt = header.salt;
    return EMBER_OK;
}

ember_status ekv_segment_open(const char *directory, uint64_t id, bool writable, ekv_segment *out)
{
    memset(out, 0, sizeof *out);
    out->id = id;
    char *path = segment_path(directory, id);
    if (!path) {
        return EMBER_NO_MEMORY;
    }
    ember_status status = ekv_platform_open(path, writable ? EKV_OPEN_READ_WRITE : EKV_OPEN_READ, &out->file);
    free(path);
    if (status != EMBER_OK) {
        return status == EMBER_NOT_FOUND ? EMBER_CORRUPT : status;
    }
    status = read_segment_header(out);
    if (status != EMBER_OK) {
        ekv_segment_close(out);
    }
    return status;
}

void ekv_segment_close(ekv_segment *segment)
{
    ekv_platform_close(&segment->file);
}

ember_status ekv_segment_delete(const char *directory, uint64_t id)
{
    char *path = segment_path(directory, id);
    if (!path) {
        return EMBER_NO_MEMORY;
    }
    ember_status status = ekv_platform_delete(path);
    free(path);
    return status;
}

ember_status ekv_segment_append(ekv_segment *segment, const uint8_t *frame, size_t size, bool *out_uncertain)
{
    *out_uncertain = false;
    ember_status status = ekv_platform_write_at(&segment->file, segment->size, frame, size);
    if (status == EMBER_OK) {
        segment->size += size;
    } else {
        *out_uncertain = ekv_platform_truncate(&segment->file, segment->size) != EMBER_OK;
    }
    return status;
}

static ember_status window_view(file_window *window, uint64_t offset, size_t size, const uint8_t **out)
{
    if (offset >= window->start && offset + size <= window->start + window->buffer.size) {
        *out = window->buffer.data + (offset - window->start);
        return EMBER_OK;
    }
    uint64_t remaining = window->file_size - offset;
    size_t wanted = size > WINDOW_SIZE ? size : WINDOW_SIZE;
    if (wanted > remaining) {
        wanted = (size_t)remaining;
    }
    if (!ekv_buffer_reserve(&window->buffer, wanted)) {
        return EMBER_NO_MEMORY;
    }
    window->buffer.size = 0;
    ember_status status = ekv_platform_read_at(window->file, offset, window->buffer.data, wanted);
    if (status == EMBER_OK) {
        window->start = offset;
        window->buffer.size = wanted;
        *out = window->buffer.data;
    }
    return status;
}

static ember_status read_frame(file_window *window, const ekv_segment *segment, uint64_t offset, uint64_t sequence,
                               ekv_frame_header *out_header, const uint8_t **out_body, bool *out_valid)
{
    const uint8_t *bytes;
    *out_valid = false;
    if (segment->size - offset < EKV_FRAME_HEADER_SIZE) {
        return EMBER_OK;
    }
    ember_status status = window_view(window, offset, EKV_FRAME_HEADER_SIZE, &bytes);
    if (status != EMBER_OK) {
        return status;
    }
    if (!ekv_decode_frame_header(bytes, segment->salt, out_header) || out_header->sequence != sequence ||
        out_header->body_size > segment->size - offset - EKV_FRAME_HEADER_SIZE) {
        return EMBER_OK;
    }
    status = window_view(window, offset, EKV_FRAME_HEADER_SIZE + (size_t)out_header->body_size, &bytes);
    if (status == EMBER_OK) {
        *out_body = bytes + EKV_FRAME_HEADER_SIZE;
        *out_valid = ekv_frame_body_is_valid(*out_body, out_header, segment->salt);
    }
    return status;
}

static ember_status visit_records(const uint8_t *body, const ekv_frame_header *header, uint64_t salt,
                                  uint64_t body_offset, ekv_record_visitor visit, void *context)
{
    size_t position = 0;
    ember_status status = EMBER_OK;
    for (uint32_t i = 0; i < header->record_count && status == EMBER_OK; ++i) {
        ekv_record record;
        if (!ekv_decode_record(body + position, header->body_size - position, salt, header->sequence, &record)) {
            return EMBER_CORRUPT;
        }
        status = visit(context, &record, body_offset + position, header->sequence);
        position += (size_t)ekv_record_size(record.key_size, record.value_size);
    }
    return status;
}

static ember_status find_later_frame(file_window *window, const ekv_segment *segment, uint64_t damage_offset,
                                     uint64_t damaged_sequence, bool *out_found)
{
    *out_found = false;
    for (uint64_t offset = damage_offset + 1; offset + EKV_FRAME_HEADER_SIZE <= segment->size; ++offset) {
        const uint8_t *bytes;
        ekv_frame_header header;
        ember_status status = window_view(window, offset, EKV_FRAME_HEADER_SIZE, &bytes);
        if (status != EMBER_OK) {
            return status;
        }
        if (ekv_decode_frame_header(bytes, segment->salt, &header) && header.sequence > damaged_sequence) {
            *out_found = true;
            return EMBER_OK;
        }
    }
    return EMBER_OK;
}

static ember_status replay_frames(file_window *window, const ekv_segment *segment, ekv_record_visitor visit,
                                  void *context, ekv_replay_result *out)
{
    while (out->valid_end < segment->size) {
        ekv_frame_header header;
        const uint8_t *body = NULL;
        bool valid;
        ember_status status =
            read_frame(window, segment, out->valid_end, out->next_sequence, &header, &body, &valid);
        if (status != EMBER_OK) {
            return status;
        }
        if (!valid) {
            out->is_damaged = true;
            return find_later_frame(window, segment, out->valid_end, out->next_sequence,
                                    &out->has_frames_after_damage);
        }
        uint64_t body_offset = out->valid_end + EKV_FRAME_HEADER_SIZE;
        status = visit_records(body, &header, segment->salt, body_offset, visit, context);
        if (status != EMBER_OK) {
            return status;
        }
        out->valid_end = body_offset + header.body_size;
        out->ends_with_close_marker = header.record_count == 0;
        out->records += header.record_count;
        ++out->next_sequence;
        ++out->frames;
    }
    return EMBER_OK;
}

ember_status ekv_segment_replay(const ekv_segment *segment, ekv_record_visitor visit, void *context,
                                ekv_replay_result *out)
{
    file_window window = {&segment->file, segment->size, 0, {0}};
    memset(out, 0, sizeof *out);
    out->valid_end = EKV_SEGMENT_HEADER_SIZE;
    out->next_sequence = segment->base_sequence;
    ember_status status = replay_frames(&window, segment, visit, context, out);
    ekv_buffer_destroy(&window.buffer);
    return status;
}

bool ekv_segment_list_reserve_one(ekv_segment_list *list)
{
    if (list->count < list->capacity) {
        return true;
    }
    size_t capacity = list->capacity ? list->capacity * 2 : 8;
    ekv_segment *items = realloc(list->items, capacity * sizeof *items);
    if (!items) {
        return false;
    }
    list->items = items;
    list->capacity = capacity;
    return true;
}

void ekv_segment_list_destroy(ekv_segment_list *list)
{
    for (size_t i = 0; i < list->count; ++i) {
        ekv_segment_close(&list->items[i]);
    }
    free(list->items);
    memset(list, 0, sizeof *list);
}
