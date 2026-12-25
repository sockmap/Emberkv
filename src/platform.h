#ifndef EKV_PLATFORM_H
#define EKV_PLATFORM_H

#include "emberkv/emberkv.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct ekv_file {
    void *handle;
} ekv_file;

typedef struct ekv_rwlock {
    void *state;
} ekv_rwlock;

typedef enum ekv_open_mode {
    EKV_OPEN_READ,
    EKV_OPEN_READ_WRITE,
    EKV_OPEN_CREATE_NEW
} ekv_open_mode;

typedef bool (*ekv_directory_visitor)(void *context, const char *name);

ember_status ekv_platform_create_directory(const char *path);
ember_status ekv_platform_list_directory(const char *path, ekv_directory_visitor visit, void *context);

ember_status ekv_platform_open(const char *path, ekv_open_mode mode, ekv_file *out_file);
void ekv_platform_close(ekv_file *file);
bool ekv_platform_is_open(const ekv_file *file);
ember_status ekv_platform_size(const ekv_file *file, uint64_t *out_size);
ember_status ekv_platform_read_at(const ekv_file *file, uint64_t offset, void *data, size_t size);
ember_status ekv_platform_write_at(const ekv_file *file, uint64_t offset, const void *data, size_t size);
ember_status ekv_platform_truncate(const ekv_file *file, uint64_t size);
ember_status ekv_platform_flush(const ekv_file *file);

ember_status ekv_platform_replace(const char *from, const char *to);
ember_status ekv_platform_delete(const char *path);
ember_status ekv_platform_lock(const char *path, bool exclusive, bool create, ekv_file *out_file);
ember_status ekv_platform_random(void *data, size_t size);

void ekv_rwlock_init(ekv_rwlock *lock);
void ekv_rwlock_lock_shared(ekv_rwlock *lock);
void ekv_rwlock_unlock_shared(ekv_rwlock *lock);
void ekv_rwlock_lock_exclusive(ekv_rwlock *lock);
void ekv_rwlock_unlock_exclusive(ekv_rwlock *lock);

#endif
