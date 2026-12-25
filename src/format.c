#include "format.h"

#include "bytes.h"
#include "crc32c.h"

#include <string.h>

static const uint8_t segment_magic[8] = {'E', 'M', 'B', 'E', 'R', 'S', 'E', 'G'};
static const uint8_t frame_magic[4] = {0xE5, 'K', 'V', 0x1F};

static uint32_t salted_crc(uint64_t salt, uint64_t sequence, const void *data, size_t size)
{
    uint8_t context[16];
    ekv_store_u64(context, salt);
    ekv_store_u64(context + 8, sequence);
    return ekv_crc32c_extend(ekv_crc32c_extend(0, context, sizeof context), data, size);
}

void ekv_encode_segment_header(uint8_t *out, const ekv_segment_header *header)
{
    memcpy(out, segment_magic, sizeof segment_magic);
    ekv_store_u32(out + 8, EKV_FORMAT_VERSION);
    ekv_store_u64(out + 16, header->id);
    ekv_store_u64(out + 24, header->base_sequence);
    ekv_store_u64(out + 32, header->salt);
    ekv_store_u32(out + 12, salted_crc(EKV_FORMAT_VERSION, 0, out + 16, 24));
}

bool ekv_decode_segment_header(const uint8_t *in, ekv_segment_header *out)
{
    if (memcmp(in, segment_magic, sizeof segment_magic) != 0 ||
        ekv_load_u32(in + 8) != EKV_FORMAT_VERSION ||
        ekv_load_u32(in + 12) != salted_crc(EKV_FORMAT_VERSION, 0, in + 16, 24)) {
        return false;
    }
    out->id = ekv_load_u64(in + 16);
    out->base_sequence = ekv_load_u64(in + 24);
    out->salt = ekv_load_u64(in + 32);
    return true;
}

void ekv_encode_frame_header(uint8_t *out, uint64_t salt, const ekv_frame_header *header)
{
    memcpy(out, frame_magic, sizeof frame_magic);
    ekv_store_u64(out + 8, header->sequence);
    ekv_store_u32(out + 16, header->record_count);
    ekv_store_u32(out + 20, header->body_size);
    ekv_store_u32(out + 4, salted_crc(salt, header->sequence, out + 8, 16));
}

bool ekv_starts_with_frame_magic(const uint8_t *in)
{
    return memcmp(in, frame_magic, sizeof frame_magic) == 0;
}

bool ekv_decode_frame_header(const uint8_t *in, uint64_t salt, ekv_frame_header *out)
{
    if (!ekv_starts_with_frame_magic(in)) {
        return false;
    }
    out->sequence = ekv_load_u64(in + 8);
    out->record_count = ekv_load_u32(in + 16);
    out->body_size = ekv_load_u32(in + 20);
    return ekv_load_u32(in + 4) == salted_crc(salt, out->sequence, in + 8, 16);
}

void ekv_encode_record_header(uint8_t *out, ekv_record_type type, uint32_t key_size, uint32_t value_size)
{
    ekv_store_u32(out, 0);
    ekv_store_u32(out + 4, (uint32_t)type);
    ekv_store_u32(out + 8, key_size);
    ekv_store_u32(out + 12, value_size);
}

static size_t encoded_record_size(const uint8_t *record)
{
    return (size_t)ekv_record_size(ekv_load_u32(record + 8), ekv_load_u32(record + 12));
}

void ekv_seal_record(uint8_t *record, uint64_t salt, uint64_t sequence)
{
    ekv_store_u32(record, salted_crc(salt, sequence, record + 4, encoded_record_size(record) - 4));
}

static bool record_shape_is_valid(uint32_t type, uint32_t key_size, uint32_t value_size)
{
    if (key_size == 0 || key_size > EMBER_MAX_KEY_SIZE || value_size > EMBER_MAX_VALUE_SIZE) {
        return false;
    }
    return type == EKV_RECORD_PUT || (type == EKV_RECORD_DELETE && value_size == 0);
}

bool ekv_decode_record(const uint8_t *in, size_t available, uint64_t salt, uint64_t sequence, ekv_record *out)
{
    if (available < EKV_RECORD_HEADER_SIZE) {
        return false;
    }
    uint32_t type = ekv_load_u32(in + 4);
    uint32_t key_size = ekv_load_u32(in + 8);
    uint32_t value_size = ekv_load_u32(in + 12);
    if (!record_shape_is_valid(type, key_size, value_size) ||
        ekv_record_size(key_size, value_size) > available ||
        ekv_load_u32(in) != salted_crc(salt, sequence, in + 4, encoded_record_size(in) - 4)) {
        return false;
    }
    out->type = (ekv_record_type)type;
    out->key = in + EKV_RECORD_HEADER_SIZE;
    out->key_size = key_size;
    out->value = out->key + key_size;
    out->value_size = value_size;
    return true;
}

void ekv_seal_frame(uint8_t *frame, size_t frame_size, uint32_t record_count, uint64_t salt, uint64_t sequence)
{
    ekv_frame_header header = {sequence, record_count, (uint32_t)(frame_size - EKV_FRAME_HEADER_SIZE)};
    ekv_encode_frame_header(frame, salt, &header);
    for (size_t position = EKV_FRAME_HEADER_SIZE; position < frame_size;
         position += encoded_record_size(frame + position)) {
        ekv_seal_record(frame + position, salt, sequence);
    }
}

bool ekv_frame_body_is_valid(const uint8_t *body, const ekv_frame_header *header, uint64_t salt)
{
    size_t position = 0;
    for (uint32_t i = 0; i < header->record_count; ++i) {
        ekv_record record;
        if (!ekv_decode_record(body + position, header->body_size - position, salt, header->sequence, &record)) {
            return false;
        }
        position += (size_t)ekv_record_size(record.key_size, record.value_size);
    }
    return position == header->body_size;
}
