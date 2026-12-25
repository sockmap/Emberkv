#include "batch.h"
#include "harness.h"

#include <string.h>

enum { SALT = 77, SEQUENCE = 9 };

static bool frame_is_valid(const uint8_t *frame, size_t size)
{
    ekv_frame_header header;
    return ekv_decode_frame_header(frame, SALT, &header) && header.sequence == SEQUENCE &&
           header.body_size == size - EKV_FRAME_HEADER_SIZE &&
           ekv_frame_body_is_valid(frame + EKV_FRAME_HEADER_SIZE, &header, SALT);
}

static ember_batch *sealed_batch(void)
{
    ember_batch *batch;
    CHECK_STATUS(ember_batch_create(&batch), EMBER_OK);
    CHECK_STATUS(ember_batch_put(batch, "alpha", 5, "one", 3), EMBER_OK);
    CHECK_STATUS(ember_batch_delete(batch, "beta", 4), EMBER_OK);
    CHECK_STATUS(ember_batch_put(batch, "gamma", 5, NULL, 0), EMBER_OK);
    CHECK(ember_batch_count(batch) == 3);
    ekv_seal_frame(batch->frame.data, batch->frame.size, batch->record_count, SALT, SEQUENCE);
    return batch;
}

static void sealed_frames_round_trip(void)
{
    ember_batch *batch = sealed_batch();
    CHECK(frame_is_valid(batch->frame.data, batch->frame.size));
    ekv_record record;
    CHECK(ekv_decode_record(batch->frame.data + EKV_FRAME_HEADER_SIZE, batch->frame.size, SALT, SEQUENCE, &record));
    CHECK(record.type == EKV_RECORD_PUT && record.key_size == 5 && record.value_size == 3);
    CHECK(memcmp(record.key, "alpha", 5) == 0 && memcmp(record.value, "one", 3) == 0);
    ember_batch_destroy(batch);
}

static void every_single_bit_flip_invalidates_a_frame(void)
{
    ember_batch *batch = sealed_batch();
    for (size_t bit = 0; bit < batch->frame.size * 8; ++bit) {
        batch->frame.data[bit / 8] ^= (uint8_t)(1u << (bit % 8));
        CHECK(!frame_is_valid(batch->frame.data, batch->frame.size));
        batch->frame.data[bit / 8] ^= (uint8_t)(1u << (bit % 8));
    }
    CHECK(frame_is_valid(batch->frame.data, batch->frame.size));
    ember_batch_destroy(batch);
}

static void frames_are_bound_to_their_segment_and_sequence(void)
{
    ember_batch *batch = sealed_batch();
    ekv_frame_header header;
    CHECK(!ekv_decode_frame_header(batch->frame.data, SALT + 1, &header));
    ekv_record record;
    const uint8_t *first = batch->frame.data + EKV_FRAME_HEADER_SIZE;
    CHECK(!ekv_decode_record(first, batch->frame.size, SALT, SEQUENCE + 1, &record));
    ember_batch_destroy(batch);
}

static void segment_headers_detect_every_bit_flip(void)
{
    uint8_t bytes[EKV_SEGMENT_HEADER_SIZE];
    ekv_segment_header header = {3, 100, 0xABCDEF0123456789ull};
    ekv_segment_header decoded;
    ekv_encode_segment_header(bytes, &header);
    CHECK(ekv_decode_segment_header(bytes, &decoded));
    CHECK(decoded.id == 3 && decoded.base_sequence == 100 && decoded.salt == header.salt);
    for (size_t bit = 0; bit < sizeof bytes * 8; ++bit) {
        bytes[bit / 8] ^= (uint8_t)(1u << (bit % 8));
        CHECK(!ekv_decode_segment_header(bytes, &decoded));
        bytes[bit / 8] ^= (uint8_t)(1u << (bit % 8));
    }
}

static void batches_reject_bad_arguments(void)
{
    static uint8_t long_key[EMBER_MAX_KEY_SIZE + 1];
    ember_batch *batch;
    CHECK_STATUS(ember_batch_create(NULL), EMBER_INVALID_ARGUMENT);
    CHECK_STATUS(ember_batch_create(&batch), EMBER_OK);
    CHECK_STATUS(ember_batch_put(batch, "", 0, "v", 1), EMBER_INVALID_ARGUMENT);
    CHECK_STATUS(ember_batch_put(batch, NULL, 3, "v", 1), EMBER_INVALID_ARGUMENT);
    CHECK_STATUS(ember_batch_put(batch, "k", 1, NULL, 1), EMBER_INVALID_ARGUMENT);
    CHECK_STATUS(ember_batch_put(NULL, "k", 1, "v", 1), EMBER_INVALID_ARGUMENT);
    CHECK_STATUS(ember_batch_put(batch, long_key, sizeof long_key, "v", 1), EMBER_TOO_LARGE);
    CHECK_STATUS(ember_batch_put(batch, "k", 1, "v", (size_t)EMBER_MAX_VALUE_SIZE + 1), EMBER_TOO_LARGE);
    CHECK_STATUS(ember_batch_delete(batch, "", 0), EMBER_INVALID_ARGUMENT);
    CHECK(ember_batch_count(batch) == 0);
    CHECK_STATUS(ember_batch_put(batch, long_key, EMBER_MAX_KEY_SIZE, "v", 1), EMBER_OK);
    ember_batch_clear(batch);
    CHECK(ember_batch_count(batch) == 0);
    ember_batch_destroy(batch);
    ember_batch_destroy(NULL);
}

int main(void)
{
    RUN(sealed_frames_round_trip);
    RUN(every_single_bit_flip_invalidates_a_frame);
    RUN(frames_are_bound_to_their_segment_and_sequence);
    RUN(segment_headers_detect_every_bit_flip);
    RUN(batches_reject_bad_arguments);
    return 0;
}
