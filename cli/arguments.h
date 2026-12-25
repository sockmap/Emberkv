#ifndef EMBER_CLI_ARGUMENTS_H
#define EMBER_CLI_ARGUMENTS_H

#include "emberkv/emberkv.h"

#include <stdbool.h>
#include <stdint.h>

typedef struct arguments {
    const char *command;
    const char *store;
    char **operands;
    int operand_count;
    const char *prefix;
    const char *file;
    uint64_t limit;
    uint64_t count;
    uint64_t value_size;
    uint64_t segment_size;
    ember_sync_mode sync_mode;
    bool has_sync_mode;
    bool keys_only;
    bool json;
    bool read_stdin;
    bool keep;
    bool discard_after_damage;
    bool help;
} arguments;

bool arguments_parse(int count, char **values, arguments *out);

#endif
