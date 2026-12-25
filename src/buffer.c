#include "buffer.h"

#include <stdlib.h>
#include <string.h>

bool ekv_buffer_reserve(ekv_buffer *buffer, size_t capacity)
{
    if (capacity <= buffer->capacity) {
        return true;
    }
    size_t grown = buffer->capacity + buffer->capacity / 2;
    size_t target = grown > capacity ? grown : capacity;
    uint8_t *data = realloc(buffer->data, target);
    if (!data) {
        return false;
    }
    buffer->data = data;
    buffer->capacity = target;
    return true;
}

void ekv_buffer_append(ekv_buffer *buffer, const void *data, size_t size)
{
    if (size > 0) {
        memcpy(buffer->data + buffer->size, data, size);
        buffer->size += size;
    }
}

void ekv_buffer_destroy(ekv_buffer *buffer)
{
    free(buffer->data);
    buffer->data = NULL;
    buffer->size = 0;
    buffer->capacity = 0;
}
