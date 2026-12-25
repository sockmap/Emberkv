#ifndef EKV_CRC32C_H
#define EKV_CRC32C_H

#include <stddef.h>
#include <stdint.h>

uint32_t ekv_crc32c_extend(uint32_t crc, const void *data, size_t size);
uint32_t ekv_crc32c_extend_portable(uint32_t crc, const void *data, size_t size);

#endif
