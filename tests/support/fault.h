#ifndef EKV_TEST_FAULT_H
#define EKV_TEST_FAULT_H

#include "platform.h"

typedef enum fault_mode {
    FAULT_NONE,
    FAULT_FAIL_ONCE,
    FAULT_HALT
} fault_mode;

typedef enum fault_loss {
    FAULT_KEEP_UNFLUSHED,
    FAULT_DROP_UNFLUSHED,
    FAULT_ZERO_UNFLUSHED
} fault_loss;

void fault_arm(fault_mode mode, uint64_t trigger_step);
uint64_t fault_steps_taken(void);
bool fault_was_triggered(void);
void fault_lose_unflushed_data(fault_loss loss);
void fault_set_write_chunk(size_t bytes);

ember_status ekv_fault_open(const char *path, ekv_open_mode mode, ekv_file *out_file);
void ekv_fault_close(ekv_file *file);
ember_status ekv_fault_write_at(const ekv_file *file, uint64_t offset, const void *data, size_t size);
ember_status ekv_fault_truncate(const ekv_file *file, uint64_t size);
ember_status ekv_fault_flush(const ekv_file *file);
ember_status ekv_fault_replace(const char *from, const char *to);
ember_status ekv_fault_delete(const char *path);

#endif
