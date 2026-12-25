#ifndef EMBER_CLI_TERMINAL_H
#define EMBER_CLI_TERMINAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef enum terminal_style {
    STYLE_EMBER,
    STYLE_AMBER,
    STYLE_ASH,
    STYLE_BOLD,
    STYLE_GOOD,
    STYLE_BAD
} terminal_style;

bool terminal_init(void);
bool terminal_output_is_interactive(void);
const char *terminal_begin(FILE *stream, terminal_style style);
const char *terminal_end(FILE *stream);

char **terminal_utf8_arguments(int count, wchar_t **wide);
uint64_t terminal_nanoseconds(void);
void terminal_processor_name(char *out, size_t size);
bool terminal_path_exists(const char *path);
bool terminal_remove_store(const char *path);
FILE *terminal_open_for_reading(const char *path);

#endif
