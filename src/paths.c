#include "paths.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HEX_DIGITS 16

static const char segment_suffix[] = ".seg";

char *ekv_join_path(const char *directory, const char *name)
{
    size_t size = strlen(directory) + strlen(name) + 2;
    char *joined = malloc(size);
    if (joined) {
        snprintf(joined, size, "%s\\%s", directory, name);
    }
    return joined;
}

void ekv_format_segment_name(char out[EKV_SEGMENT_NAME_SIZE], uint64_t id)
{
    snprintf(out, EKV_SEGMENT_NAME_SIZE, "%016llx%s", (unsigned long long)id, segment_suffix);
}

static int hex_digit_value(char digit)
{
    if (digit >= '0' && digit <= '9') {
        return digit - '0';
    }
    return digit >= 'a' && digit <= 'f' ? digit - 'a' + 10 : -1;
}

bool ekv_parse_segment_name(const char *name, uint64_t *out_id)
{
    uint64_t id = 0;
    if (strlen(name) != HEX_DIGITS + sizeof segment_suffix - 1 || strcmp(name + HEX_DIGITS, segment_suffix) != 0) {
        return false;
    }
    for (int i = 0; i < HEX_DIGITS; ++i) {
        int digit = hex_digit_value(name[i]);
        if (digit < 0) {
            return false;
        }
        id = id << 4 | (uint64_t)digit;
    }
    *out_id = id;
    return true;
}
