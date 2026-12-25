#ifndef EMBER_CLI_COMMANDS_H
#define EMBER_CLI_COMMANDS_H

#include "arguments.h"

#include <stdio.h>

typedef enum exit_code {
    EXIT_CODE_OK = 0,
    EXIT_CODE_NOT_FOUND = 1,
    EXIT_CODE_USAGE = 2,
    EXIT_CODE_CORRUPT = 3,
    EXIT_CODE_LOCKED = 4,
    EXIT_CODE_FAILURE = 5
} exit_code;

exit_code report_status(ember_status status, const char *subject);
exit_code report_usage(const char *message);
void format_bytes(uint64_t bytes, char *out, size_t size);

exit_code command_get(const arguments *args);
exit_code command_put(const arguments *args);
exit_code command_delete(const arguments *args);
exit_code command_scan(const arguments *args);
exit_code command_stats(const arguments *args);
exit_code command_verify(const arguments *args);
exit_code command_compact(const arguments *args);
exit_code command_repair(const arguments *args);
exit_code command_bench(const arguments *args);

#endif
