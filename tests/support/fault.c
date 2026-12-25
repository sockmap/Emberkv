#include "fault.h"

#include "../harness.h"

#include <string.h>

enum { MAX_TRACKED_FILES = 256, PATH_CAPACITY = 260 };

typedef struct tracked_file {
    bool exists;
    void *handle;
    char path[PATH_CAPACITY];
    uint64_t durable_size;
} tracked_file;

static struct {
    fault_mode mode;
    uint64_t trigger_step;
    uint64_t steps;
    bool triggered;
    size_t write_chunk;
    tracked_file files[MAX_TRACKED_FILES];
} faults;

void fault_arm(fault_mode mode, uint64_t trigger_step)
{
    size_t chunk = faults.write_chunk;
    memset(&faults, 0, sizeof faults);
    faults.mode = mode;
    faults.trigger_step = trigger_step;
    faults.write_chunk = chunk;
}

uint64_t fault_steps_taken(void)
{
    return faults.steps;
}

bool fault_was_triggered(void)
{
    return faults.triggered;
}

void fault_set_write_chunk(size_t bytes)
{
    faults.write_chunk = bytes;
}

static bool step_fails(void)
{
    ++faults.steps;
    if (faults.mode == FAULT_NONE) {
        return false;
    }
    if (faults.steps == faults.trigger_step) {
        faults.triggered = true;
        return true;
    }
    return faults.mode == FAULT_HALT && faults.triggered;
}

static tracked_file *find_by_path(const char *path)
{
    for (size_t i = 0; i < MAX_TRACKED_FILES; ++i) {
        if (faults.files[i].exists && strcmp(faults.files[i].path, path) == 0) {
            return &faults.files[i];
        }
    }
    return NULL;
}

static tracked_file *find_by_handle(const ekv_file *file)
{
    size_t i = 0;
    while (i < MAX_TRACKED_FILES && !(faults.files[i].exists && faults.files[i].handle == file->handle)) {
        ++i;
    }
    CHECK(i < MAX_TRACKED_FILES);
    return &faults.files[i];
}

static void track(const char *path, const ekv_file *file)
{
    tracked_file *entry = find_by_path(path);
    for (size_t i = 0; !entry && i < MAX_TRACKED_FILES; ++i) {
        if (!faults.files[i].exists) {
            entry = &faults.files[i];
        }
    }
    CHECK(entry);
    entry->exists = true;
    entry->handle = file->handle;
    snprintf(entry->path, sizeof entry->path, "%s", path);
    CHECK_STATUS(ekv_platform_size(file, &entry->durable_size), EMBER_OK);
}

ember_status ekv_fault_open(const char *path, ekv_open_mode mode, ekv_file *out_file)
{
    if (mode == EKV_OPEN_CREATE_NEW && step_fails()) {
        out_file->handle = NULL;
        return EMBER_IO_ERROR;
    }
    ember_status status = ekv_platform_open(path, mode, out_file);
    if (status == EMBER_OK && mode != EKV_OPEN_READ) {
        track(path, out_file);
    }
    return status;
}

void ekv_fault_close(ekv_file *file)
{
    for (size_t i = 0; i < MAX_TRACKED_FILES; ++i) {
        if (file->handle && faults.files[i].handle == file->handle) {
            faults.files[i].handle = NULL;
        }
    }
    ekv_platform_close(file);
}

static ember_status write_in_chunks(const ekv_file *file, uint64_t offset, const uint8_t *data, size_t size)
{
    size_t chunk = faults.write_chunk ? faults.write_chunk : size;
    ember_status status = EMBER_OK;
    for (size_t done = 0; done < size && status == EMBER_OK; done += chunk) {
        size_t part = size - done < chunk ? size - done : chunk;
        status = ekv_platform_write_at(file, offset + done, data + done, part);
    }
    return status;
}

ember_status ekv_fault_write_at(const ekv_file *file, uint64_t offset, const void *data, size_t size)
{
    bool already_halted = faults.triggered;
    if (step_fails()) {
        if (!already_halted) {
            CHECK_STATUS(ekv_platform_write_at(file, offset, data, size / 2), EMBER_OK);
        }
        return EMBER_IO_ERROR;
    }
    return write_in_chunks(file, offset, data, size);
}

ember_status ekv_fault_truncate(const ekv_file *file, uint64_t size)
{
    if (step_fails()) {
        return EMBER_IO_ERROR;
    }
    tracked_file *entry = find_by_handle(file);
    if (entry->durable_size > size) {
        entry->durable_size = size;
    }
    return ekv_platform_truncate(file, size);
}

ember_status ekv_fault_flush(const ekv_file *file)
{
    if (step_fails()) {
        return EMBER_IO_ERROR;
    }
    return ekv_platform_size(file, &find_by_handle(file)->durable_size);
}

ember_status ekv_fault_replace(const char *from, const char *to)
{
    if (step_fails()) {
        return EMBER_IO_ERROR;
    }
    tracked_file *replaced = find_by_path(to);
    if (replaced) {
        replaced->exists = false;
    }
    tracked_file *moved = find_by_path(from);
    CHECK(moved);
    snprintf(moved->path, sizeof moved->path, "%s", to);
    return ekv_platform_replace(from, to);
}

ember_status ekv_fault_delete(const char *path)
{
    if (step_fails()) {
        return EMBER_IO_ERROR;
    }
    tracked_file *entry = find_by_path(path);
    if (entry) {
        entry->exists = false;
    }
    return ekv_platform_delete(path);
}

static void lose_tail(const tracked_file *entry, fault_loss loss)
{
    ekv_file file;
    uint64_t size;
    CHECK_STATUS(ekv_platform_open(entry->path, EKV_OPEN_READ_WRITE, &file), EMBER_OK);
    CHECK_STATUS(ekv_platform_size(&file, &size), EMBER_OK);
    if (size > entry->durable_size && loss == FAULT_DROP_UNFLUSHED) {
        CHECK_STATUS(ekv_platform_truncate(&file, entry->durable_size), EMBER_OK);
    }
    if (size > entry->durable_size && loss == FAULT_ZERO_UNFLUSHED) {
        size_t lost = (size_t)(size - entry->durable_size);
        void *zeros = calloc(lost, 1);
        CHECK(zeros);
        CHECK_STATUS(ekv_platform_write_at(&file, entry->durable_size, zeros, lost), EMBER_OK);
        free(zeros);
    }
    ekv_platform_close(&file);
}

void fault_lose_unflushed_data(fault_loss loss)
{
    for (size_t i = 0; loss != FAULT_KEEP_UNFLUSHED && i < MAX_TRACKED_FILES; ++i) {
        if (faults.files[i].exists) {
            lose_tail(&faults.files[i], loss);
        }
    }
}
