#include "scratch.h"

#include "../harness.h"

#include <windows.h>

#include <string.h>

char *scratch_join(const char *directory, const char *name)
{
    size_t size = strlen(directory) + strlen(name) + 2;
    char *path = malloc(size);
    CHECK(path);
    snprintf(path, size, "%s\\%s", directory, name);
    return path;
}

char *scratch_path(const char *name)
{
    char unique[128];
    snprintf(unique, sizeof unique, "scratch-%lu-%s", (unsigned long)GetCurrentProcessId(), name);
    char *path = scratch_join(".", unique);
    scratch_reset(path);
    return path;
}

typedef void (*name_visitor)(void *context, const char *directory, const char *name);

static void for_each_file(const char *directory, name_visitor visit, void *context)
{
    WIN32_FIND_DATAA found;
    char *pattern = scratch_join(directory, "*");
    HANDLE search = FindFirstFileA(pattern, &found);
    free(pattern);
    if (search == INVALID_HANDLE_VALUE) {
        return;
    }
    do {
        if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            visit(context, directory, found.cFileName);
        }
    } while (FindNextFileA(search, &found));
    FindClose(search);
}

static void delete_file(void *context, const char *directory, const char *name)
{
    (void)context;
    char *path = scratch_join(directory, name);
    for (int attempt = 0; !DeleteFileA(path); ++attempt) {
        CHECK(attempt < 200);
        Sleep(10);
    }
    free(path);
}

void scratch_reset(const char *directory)
{
    for_each_file(directory, delete_file, NULL);
    for (int attempt = 0; !RemoveDirectoryA(directory); ++attempt) {
        if (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND) {
            return;
        }
        CHECK(attempt < 200);
        Sleep(10);
    }
}

static void copy_file(void *context, const char *directory, const char *name)
{
    char *from = scratch_join(directory, name);
    char *to = scratch_join(context, name);
    scratch_file file = scratch_read(from);
    scratch_write(to, file.data, file.size);
    scratch_file_free(&file);
    free(from);
    free(to);
}

void scratch_copy(const char *from, const char *to)
{
    char target[512];
    scratch_reset(to);
    CHECK(CreateDirectoryA(to, NULL));
    snprintf(target, sizeof target, "%s", to);
    for_each_file(from, copy_file, target);
}

scratch_file scratch_read(const char *path)
{
    scratch_file file = {0};
    FILE *stream = NULL;
    CHECK(fopen_s(&stream, path, "rb") == 0 && stream);
    CHECK(fseek(stream, 0, SEEK_END) == 0);
    long size = ftell(stream);
    CHECK(size >= 0);
    rewind(stream);
    file.size = (size_t)size;
    file.data = malloc(file.size + 1);
    CHECK(file.data);
    CHECK(fread(file.data, 1, file.size, stream) == file.size);
    fclose(stream);
    return file;
}

void scratch_write(const char *path, const void *data, size_t size)
{
    FILE *stream = NULL;
    for (int attempt = 0; fopen_s(&stream, path, "wb") != 0; ++attempt) {
        CHECK(attempt < 200);
        Sleep(10);
    }
    CHECK(fwrite(data, 1, size, stream) == size);
    CHECK(fclose(stream) == 0);
}

void scratch_file_free(scratch_file *file)
{
    free(file->data);
    file->data = NULL;
    file->size = 0;
}

typedef struct segment_names {
    char (*names)[64];
    size_t limit;
    size_t count;
} segment_names;

static void collect_segment(void *context, const char *directory, const char *name)
{
    (void)directory;
    segment_names *found = context;
    size_t length = strlen(name);
    if (length > 4 && strcmp(name + length - 4, ".seg") == 0) {
        CHECK(found->count < found->limit);
        snprintf(found->names[found->count++], 64, "%s", name);
    }
}

size_t scratch_list_segments(const char *directory, char names[][64], size_t limit)
{
    segment_names found = {names, limit, 0};
    for_each_file(directory, collect_segment, &found);
    return found.count;
}
