#ifndef EKV_TEST_SCRATCH_H
#define EKV_TEST_SCRATCH_H

#include <stddef.h>
#include <stdint.h>

typedef struct scratch_file {
    uint8_t *data;
    size_t size;
} scratch_file;

char *scratch_path(const char *name);
char *scratch_join(const char *directory, const char *name);
void scratch_reset(const char *directory);
void scratch_copy(const char *from, const char *to);

scratch_file scratch_read(const char *path);
void scratch_write(const char *path, const void *data, size_t size);
void scratch_file_free(scratch_file *file);

size_t scratch_list_segments(const char *directory, char names[][64], size_t limit);

#endif
