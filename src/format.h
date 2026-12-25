#ifndef EKV_FORMAT_H
#define EKV_FORMAT_H

#include "emberkv/emberkv.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define EKV_FORMAT_VERSION 1u
#define EKV_SEGMENT_HEADER_SIZE 40u
#define EKV_FRAME_HEADER_SIZE 24u
#define EKV_RECORD_HEADER_SIZE 16u

typedef enum ekv_record_type {
    EKV_RECORD_PUT = 1,
    EKV_RECORD_DELETE = 2
} ekv_record_type;

typedef struct ekv_segment_header {
    uint64_t id;
    uint64_t base_sequence;
    uint64_t salt;
} ekv_segment_header;

typedef struct ekv_frame_header {
    uint64_t sequence;
    uint32_t record_count;
    uint32_t body_size;
} ekv_frame_header;

typedef struct ekv_record {
    ekv_record_type type;
    const uint8_t *key;
    uint32_t key_size;
    const uint8_t *value;
    uint32_t value_size;
} ekv_record;

static inline uint64_t ekv_record_size(uint64_t key_size, uint64_t value_size)
{
    return EKV_RECORD_HEADER_SIZE + key_size + value_size;
}

void ekv_encode_segment_header(uint8_t *out, const ekv_segment_header *header);
bool ekv_decode_segment_header(const uint8_t *in, ekv_segment_header *out);

void ekv_encode_frame_header(uint8_t *out, uint64_t salt, const ekv_frame_header *header);
bool ekv_decode_frame_header(const uint8_t *in, uint64_t salt, ekv_frame_header *out);
bool ekv_starts_with_frame_magic(const uint8_t *in);

void ekv_encode_record_header(uint8_t *out, ekv_record_type type, uint32_t key_size, uint32_t value_size);
void ekv_seal_record(uint8_t *record, uint64_t salt, uint64_t sequence);
bool ekv_decode_record(const uint8_t *in, size_t available, uint64_t salt, uint64_t sequence, ekv_record *out);

void ekv_seal_frame(uint8_t *frame, size_t frame_size, uint32_t record_count, uint64_t salt, uint64_t sequence);
bool ekv_frame_body_is_valid(const uint8_t *body, const ekv_frame_header *header, uint64_t salt);

#endif
