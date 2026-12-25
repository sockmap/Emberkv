#ifndef EMBERKV_EMBERKV_H
#define EMBERKV_EMBERKV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(EMBERKV_SHARED)
#if defined(EMBERKV_BUILDING)
#define EMBER_API __declspec(dllexport)
#else
#define EMBER_API __declspec(dllimport)
#endif
#else
#define EMBER_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define EMBER_VERSION_STRING "1.0.0"
#define EMBER_MAX_KEY_SIZE 65535u
#define EMBER_MAX_VALUE_SIZE (256u * 1024u * 1024u)
#define EMBER_MAX_BATCH_SIZE (1024u * 1024u * 1024u)
#define EMBER_MIN_SEGMENT_SIZE 4096u
#define EMBER_DEFAULT_SEGMENT_SIZE (64u * 1024u * 1024u)

typedef enum ember_status {
    EMBER_OK = 0,
    EMBER_NOT_FOUND = 1,
    EMBER_INVALID_ARGUMENT = 2,
    EMBER_CORRUPT = 3,
    EMBER_LOCKED = 4,
    EMBER_IO_ERROR = 5,
    EMBER_NO_MEMORY = 6,
    EMBER_TOO_LARGE = 7,
    EMBER_READ_ONLY = 8,
    EMBER_FAILED = 9
} ember_status;

typedef enum ember_sync_mode {
    EMBER_SYNC_ALWAYS = 0,
    EMBER_SYNC_NONE = 1
} ember_sync_mode;

typedef enum ember_recovery_mode {
    EMBER_RECOVER_TORN_TAIL = 0,
    EMBER_RECOVER_PREFIX = 1
} ember_recovery_mode;

typedef struct ember_db ember_db;
typedef struct ember_batch ember_batch;
typedef struct ember_iterator ember_iterator;

typedef struct ember_options {
    size_t struct_size;
    ember_sync_mode sync_mode;
    ember_recovery_mode recovery_mode;
    uint64_t segment_size;
    bool create_if_missing;
    bool read_only;
} ember_options;

typedef struct ember_stats {
    uint64_t keys;
    uint64_t segments;
    uint64_t total_bytes;
    uint64_t live_bytes;
    uint64_t next_sequence;
    uint64_t discarded_tail_bytes;
    bool opened_after_clean_close;
} ember_stats;

typedef struct ember_verify_report {
    uint64_t segments;
    uint64_t frames;
    uint64_t records;
    uint64_t total_bytes;
    uint64_t torn_tail_bytes;
    uint64_t damaged_segment;
    uint64_t damaged_offset;
    bool clean_close;
} ember_verify_report;

EMBER_API const char *ember_version(void);
EMBER_API const char *ember_status_string(ember_status status);
EMBER_API void ember_options_init(ember_options *options);

EMBER_API ember_status ember_open(const char *path_utf8, const ember_options *options, ember_db **out_db);
EMBER_API ember_status ember_close(ember_db *db);

EMBER_API ember_status ember_put(ember_db *db, const void *key, size_t key_size,
                                 const void *value, size_t value_size);
EMBER_API ember_status ember_get(ember_db *db, const void *key, size_t key_size,
                                 void **out_value, size_t *out_value_size);
EMBER_API ember_status ember_delete(ember_db *db, const void *key, size_t key_size);
EMBER_API void ember_free(void *value);

EMBER_API ember_status ember_batch_create(ember_batch **out_batch);
EMBER_API ember_status ember_batch_put(ember_batch *batch, const void *key, size_t key_size,
                                       const void *value, size_t value_size);
EMBER_API ember_status ember_batch_delete(ember_batch *batch, const void *key, size_t key_size);
EMBER_API size_t ember_batch_count(const ember_batch *batch);
EMBER_API void ember_batch_clear(ember_batch *batch);
EMBER_API void ember_batch_destroy(ember_batch *batch);
EMBER_API ember_status ember_write(ember_db *db, ember_batch *batch);

EMBER_API ember_status ember_iterator_create(ember_db *db, const void *prefix, size_t prefix_size,
                                             ember_iterator **out_iterator);
EMBER_API ember_status ember_iterator_next(ember_iterator *iterator,
                                           const void **out_key, size_t *out_key_size,
                                           const void **out_value, size_t *out_value_size);
EMBER_API void ember_iterator_destroy(ember_iterator *iterator);

EMBER_API ember_status ember_sync(ember_db *db);
EMBER_API ember_status ember_compact(ember_db *db);
EMBER_API ember_status ember_get_stats(ember_db *db, ember_stats *out_stats);
EMBER_API ember_status ember_verify(const char *path_utf8, ember_verify_report *out_report);

#ifdef __cplusplus
}
#endif

#endif
