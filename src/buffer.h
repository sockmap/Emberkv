#ifndef EKV_BUFFER_H
#define EKV_BUFFER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct ekv_buffer {
    uint8_t *data;
    size_t size;
    size_t capacity;
} ekv_buffer;

bool ekv_buffer_reserve(ekv_buffer *buffer, size_t capacity);
void ekv_buffer_append(ekv_buffer *buffer, const void *data, size_t size);
void ekv_buffer_destroy(ekv_buffer *buffer);

#endif
